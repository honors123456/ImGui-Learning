#include "Camera.h"
#include "toupcam.h"
#include <cmath>
#include <chrono>
#ifdef _WIN32
#include <windows.h> // WideCharToMultiByte（设备名 wchar_t → UTF-8）
#endif

#ifndef TDIBWIDTHBYTES
#define TDIBWIDTHBYTES(bits) ((unsigned)(((bits) + 31) & (~31)) / 8)
#endif

// 录像帧队列上限：磁盘跟不上时的安全阀，超出即丢帧（CFR 靠时间戳仍能对齐）。
// 约 1 秒缓冲（按 30fps 估），避免无界增长吃满内存。
static constexpr size_t kMaxRecordQueue = 30;

std::vector<std::string> Camera::EnumerateDevices() {
    std::vector<std::string> names;
    ToupcamDeviceV2 devs[TOUPCAM_MAX] = {};
    unsigned n = Toupcam_EnumV2(devs);
    for (unsigned i = 0; i < n; ++i) {
#ifdef _WIN32
        char buf[128] = {};
        WideCharToMultiByte(CP_UTF8, 0, devs[i].displayname, -1, buf,
                            (int)sizeof(buf), nullptr, nullptr);
        names.emplace_back(buf);
#else
        names.emplace_back(devs[i].displayname);
#endif
    }
    return names;
}

Camera::Camera() = default;

Camera::~Camera() {
    Close();
}

bool Camera::Open(int deviceIndex) {
    if (m_IsConnected)
        return true;

    ToupcamDeviceV2 devs[TOUPCAM_MAX] = {};
    unsigned num = Toupcam_EnumV2(devs);
    if (num == 0 || deviceIndex < 0 || (unsigned)deviceIndex >= num)
    {
        std::cerr << "No camera found or invalid device index: " << deviceIndex << std::endl;
        return false;
    }

    HToupcam h = Toupcam_Open(devs[deviceIndex].id);
    if (h == nullptr)
    {
        std::cerr << "Failed to open camera: " << devs[deviceIndex].id << std::endl;
        return false;
    }

    Toupcam_put_Option(h, TOUPCAM_OPTION_BYTEORDER, 1); // 0=RGB, 1=BGR

    m_hCam = h;
    RefreshFinalSize(); // 用最终尺寸（考虑旋转/ROI/binning）
    m_DeviceLost = false;
    m_IsConnected = true;
    return true;
}

void Camera::Close() {
    StopRecording(); // 先收尾录像，确保视频文件正确写出
    StopVideoStream();

    if (m_hCam) {
        Toupcam_Close((HToupcam)m_hCam);
        m_hCam = nullptr;
    }
    m_IsConnected = false;

    std::lock_guard<std::mutex> lock(m_FrameMutex);
    m_CurrentFrame.release();
}

bool Camera::IsOpen() const {
    return m_IsConnected;
}

bool Camera::StartVideoStream() {
    if (!m_IsConnected || m_IsStreaming)
        return false;

    const int stride = TDIBWIDTHBYTES(24 * m_Width);
    m_RawBuffer.resize((size_t)stride * m_Height);

    HRESULT hr = Toupcam_StartPullModeWithCallback(
        (HToupcam)m_hCam, &Camera::EventCallback, this);
    if (FAILED(hr))
        return false;

    m_IsStreaming = true;
    return true;
}

void Camera::StopVideoStream() {
    if (m_hCam && m_IsStreaming) {
        Toupcam_Stop((HToupcam)m_hCam);
        m_IsStreaming = false;
    }
}

bool Camera::IsVideoStreamRunning() const {
    return m_IsStreaming;
}

void __stdcall Camera::EventCallback(unsigned nEvent, void* pCallbackCtx) {
    Camera* self = static_cast<Camera*>(pCallbackCtx);
    if (nEvent == TOUPCAM_EVENT_IMAGE) {
        self->OnImageEvent();
    } else if (nEvent == TOUPCAM_EVENT_DISCONNECTED ||
               nEvent == TOUPCAM_EVENT_ERROR) {
        // 热插拔/致命错误：仅置位，真正的断开由 UI 线程处理（不可在回调线程 Close）。
        // 注意不把 NOFRAMETIMEOUT 当断线：长曝光时帧稀疏会误触发。
        self->m_DeviceLost = true;
    }
}

bool Camera::DeviceLost() const {
    return m_DeviceLost;
}

void Camera::OnImageEvent() {
    ToupcamFrameInfoV4 info = {};
    HRESULT hr = Toupcam_PullImageV4(
        (HToupcam)m_hCam, m_RawBuffer.data(), 0, 24, 0, &info);
    if (FAILED(hr))
        return;

    const int stride = TDIBWIDTHBYTES(24 * m_Width);
    cv::Mat view(m_Height, m_Width, CV_8UC3, m_RawBuffer.data(), stride);
    cv::Mat frame = view.clone();

    std::function<void(const cv::Mat&)> cb;
    {
        std::lock_guard<std::mutex> lock(m_FrameMutex);
        m_CurrentFrame = frame; // 引用计数，不深拷
        ++m_FrameSeq; // 标记有新帧到达，供消费者比对
        cb = m_FrameCallback;
    }

    // 录像：回调线程只入队（cv::Mat 引用计数，开销极小）并立即返回，
    // 写盘/缩放/CFR 补帧全部在 WriterLoop 线程完成，避免阻塞相机回调。
    if (m_Recording.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        if (m_RecordQueue.size() >= kMaxRecordQueue) {
            // 磁盘跟不上 → 丢弃本帧，CFR 靠时间戳仍能对齐（写盘线程会复制补齐）
            m_DroppedFrames.fetch_add(1, std::memory_order_relaxed);
        } else {
            m_RecordQueue.push({frame, std::chrono::steady_clock::now()});
            m_QueueCv.notify_one();
        }
    }

    if (cb)
        cb(frame);
}

void Camera::WriterLoop() {
    for (;;) {
        RecordFrame item;
        {
            std::unique_lock<std::mutex> lock(m_QueueMutex);
            m_QueueCv.wait(lock, [this] {
                return m_WriterStop || !m_RecordQueue.empty();
            });
            if (m_RecordQueue.empty()) {
                if (m_WriterStop)
                    return; // 已停止且队列排空 → 退出
                continue;
            }
            item = std::move(m_RecordQueue.front());
            m_RecordQueue.pop();
        }

        if (!m_Writer.isOpened() || m_RecordFps <= 0.0)
            continue;

        // 后处理（在写线程做，不影响相机回调）。钩子为空则写原始帧。
        std::function<cv::Mat(const cv::Mat&)> proc;
        {
            std::lock_guard<std::mutex> lk(m_RecordProcMutex);
            proc = m_RecordProcessor;
        }
        cv::Mat processed = proc ? proc(item.frame) : item.frame;

        // 分辨率中途变化 → 缩放到起始尺寸，保证视频帧尺寸一致
        const cv::Mat* out = &processed;
        cv::Mat resized;
        if (processed.size() != m_RecordSize) {
            cv::resize(processed, resized, m_RecordSize);
            out = &resized;
        }

        // 首帧：写入一帧并以其到达时刻为时间基准，
        // 既保证极短录制也有内容，又消除“开始→首帧”延迟造成的开头空档。
        if (m_FramesWritten == 0) {
            m_Writer.write(*out);
            m_FramesWritten = 1;
            m_RecordStart = item.ts;
            continue;
        }

        // 以帧到达时间对齐写入帧数（CFR），使播放时长≈真实时长：
        // 实测慢则复制补齐，实测快则本帧可能不写（跳过）。
        const double elapsed =
            std::chrono::duration<double>(item.ts - m_RecordStart).count();
        long long target = (long long)std::llround(elapsed * m_RecordFps) + 1;
        if (target < m_FramesWritten) target = m_FramesWritten; // 时钟回退保护
        while (m_FramesWritten < target) {
            m_Writer.write(*out);
            ++m_FramesWritten;
        }
    }
}

cv::Mat Camera::GetFrame() {
    std::lock_guard<std::mutex> lock(m_FrameMutex);
    return m_CurrentFrame.clone();
}

bool Camera::GetFrameIfNewer(unsigned long long& lastSeq, cv::Mat& out) {
    std::lock_guard<std::mutex> lock(m_FrameMutex);
    if (m_CurrentFrame.empty() || m_FrameSeq == lastSeq)
        return false;
    out = m_CurrentFrame;
    lastSeq = m_FrameSeq;
    return true;
}

void Camera::SetFrameCallback(std::function<void(const cv::Mat&)> callback) {
    std::lock_guard<std::mutex> lock(m_FrameMutex);
    m_FrameCallback = std::move(callback);
}

Camera::ParamRange Camera::BrightnessRange() const {
    return {TOUPCAM_BRIGHTNESS_MIN, TOUPCAM_BRIGHTNESS_MAX, TOUPCAM_BRIGHTNESS_DEF};
}
Camera::ParamRange Camera::ContrastRange() const {
    return {TOUPCAM_CONTRAST_MIN, TOUPCAM_CONTRAST_MAX, TOUPCAM_CONTRAST_DEF};
}
Camera::ParamRange Camera::SaturationRange() const {
    return {TOUPCAM_SATURATION_MIN, TOUPCAM_SATURATION_MAX, TOUPCAM_SATURATION_DEF};
}

void Camera::SetBrightness(int value) {
    if (m_hCam) Toupcam_put_Brightness((HToupcam)m_hCam, value);
}
void Camera::SetContrast(int value) {
    if (m_hCam) Toupcam_put_Contrast((HToupcam)m_hCam, value);
}
void Camera::SetSaturation(int value) {
    if (m_hCam) Toupcam_put_Saturation((HToupcam)m_hCam, value);
}

int Camera::GetBrightness() const {
    int v = TOUPCAM_BRIGHTNESS_DEF;
    if (m_hCam) Toupcam_get_Brightness((HToupcam)m_hCam, &v);
    return v;
}
int Camera::GetContrast() const {
    int v = TOUPCAM_CONTRAST_DEF;
    if (m_hCam) Toupcam_get_Contrast((HToupcam)m_hCam, &v);
    return v;
}
int Camera::GetSaturation() const {
    int v = TOUPCAM_SATURATION_DEF;
    if (m_hCam) Toupcam_get_Saturation((HToupcam)m_hCam, &v);
    return v;
}

void Camera::ExposureTimeRange(unsigned& mn, unsigned& mx, unsigned& def) const {
    mn = 0; mx = 0; def = 0;
    if (m_hCam) Toupcam_get_ExpTimeRange((HToupcam)m_hCam, &mn, &mx, &def);
}
void Camera::SetAutoExposure(bool enable) {
    if (m_hCam) Toupcam_put_AutoExpoEnable((HToupcam)m_hCam, enable ? 1 : 0);
}
bool Camera::GetAutoExposure() const {
    int en = 0;
    if (m_hCam) Toupcam_get_AutoExpoEnable((HToupcam)m_hCam, &en);
    return en != 0;
}
void Camera::SetExposureTime(unsigned microsec) {
    if (m_hCam) Toupcam_put_ExpoTime((HToupcam)m_hCam, microsec);
}
unsigned Camera::GetExposureTime() const {
    unsigned t = 0;
    if (m_hCam) Toupcam_get_ExpoTime((HToupcam)m_hCam, &t);
    return t;
}

// ============================================================
// 增益
// ============================================================
void Camera::GainRange(unsigned short& mn, unsigned short& mx,
                       unsigned short& def) const {
    mn = 100; mx = 100; def = 100;
    if (m_hCam) Toupcam_get_ExpoAGainRange((HToupcam)m_hCam, &mn, &mx, &def);
}
void Camera::SetGain(unsigned short gain) {
    if (m_hCam) Toupcam_put_ExpoAGain((HToupcam)m_hCam, gain);
}
unsigned short Camera::GetGain() const {
    unsigned short g = 100;
    if (m_hCam) Toupcam_get_ExpoAGain((HToupcam)m_hCam, &g);
    return g;
}

// ============================================================
// 白平衡（色温/色调）
// ============================================================
Camera::ParamRange Camera::TempRange() const {
    return {TOUPCAM_TEMP_MIN, TOUPCAM_TEMP_MAX, TOUPCAM_TEMP_DEF};
}
Camera::ParamRange Camera::TintRange() const {
    return {TOUPCAM_TINT_MIN, TOUPCAM_TINT_MAX, TOUPCAM_TINT_DEF};
}
void Camera::AwbOnce() {
    if (m_hCam) Toupcam_AwbOnce((HToupcam)m_hCam, nullptr, nullptr);
}
void Camera::SetTempTint(int temp, int tint) {
    if (m_hCam) Toupcam_put_TempTint((HToupcam)m_hCam, temp, tint);
}
void Camera::GetTempTint(int& temp, int& tint) const {
    temp = TOUPCAM_TEMP_DEF; tint = TOUPCAM_TINT_DEF;
    if (m_hCam) Toupcam_get_TempTint((HToupcam)m_hCam, &temp, &tint);
}

// ============================================================
// 翻转 / 诊断
// ============================================================
void Camera::SetHFlip(bool on) {
    if (m_hCam) Toupcam_put_HFlip((HToupcam)m_hCam, on ? 1 : 0);
}
bool Camera::GetHFlip() const {
    int v = 0;
    if (m_hCam) Toupcam_get_HFlip((HToupcam)m_hCam, &v);
    return v != 0;
}
void Camera::SetVFlip(bool on) {
    if (m_hCam) Toupcam_put_VFlip((HToupcam)m_hCam, on ? 1 : 0);
}
bool Camera::GetVFlip() const {
    int v = 0;
    if (m_hCam) Toupcam_get_VFlip((HToupcam)m_hCam, &v);
    return v != 0;
}
size_t Camera::DroppedFrames() const {
    return m_DroppedFrames.load(std::memory_order_relaxed);
}

// ============================================================
// 旋转 / ROI / 触发（都需在停流状态下改，改完刷新最终尺寸再重启）
// ============================================================
void Camera::RefreshFinalSize() {
    if (m_hCam) Toupcam_get_FinalSize((HToupcam)m_hCam, &m_Width, &m_Height);
}

void Camera::ApplyStopped(const std::function<void()>& fn) {
    if (!m_hCam) return;
    const bool was = m_IsStreaming;
    if (was) StopVideoStream();
    fn();
    RefreshFinalSize();          // 旋转 90/270、ROI 都会改变最终宽高
    if (was) StartVideoStream(); // 内部按新尺寸重分配缓冲并重挂回调
}

void Camera::SetRotate(int degrees) {
    ApplyStopped([this, degrees]() {
        Toupcam_put_Option((HToupcam)m_hCam, TOUPCAM_OPTION_ROTATE, degrees);
    });
}
int Camera::GetRotate() const {
    int v = 0;
    if (m_hCam) Toupcam_get_Option((HToupcam)m_hCam, TOUPCAM_OPTION_ROTATE, &v);
    return v;
}

bool Camera::SetRoi(unsigned x, unsigned y, unsigned w, unsigned h) {
    if (!m_hCam) return false;
    bool ok = true;
    ApplyStopped([&]() {
        ok = SUCCEEDED(Toupcam_put_Roi((HToupcam)m_hCam, x, y, w, h));
    });
    return ok;
}
void Camera::GetRoi(unsigned& x, unsigned& y, unsigned& w, unsigned& h) const {
    x = y = w = h = 0;
    if (m_hCam) Toupcam_get_Roi((HToupcam)m_hCam, &x, &y, &w, &h);
}
void Camera::ResetRoi() {
    ApplyStopped([this]() {
        Toupcam_put_Roi((HToupcam)m_hCam, 0, 0, 0, 0); // 全 0 = 全画幅
    });
}

void Camera::SetTriggerMode(int mode) {
    ApplyStopped([this, mode]() {
        Toupcam_put_Option((HToupcam)m_hCam, TOUPCAM_OPTION_TRIGGER, mode);
    });
}
int Camera::GetTriggerMode() const {
    int v = 0;
    if (m_hCam) Toupcam_get_Option((HToupcam)m_hCam, TOUPCAM_OPTION_TRIGGER, &v);
    return v;
}
void Camera::TriggerOnce() {
    if (m_hCam) Toupcam_Trigger((HToupcam)m_hCam, 1);
}

// ============================================================
// 分辨率与速度
// ============================================================
unsigned Camera::ResolutionCount() const {
    if (!m_hCam) return 0;
    int n = Toupcam_get_ResolutionNumber((HToupcam)m_hCam);
    return n > 0 ? (unsigned)n : 0;
}

void Camera::GetResolution(unsigned index, int& w, int& h) const {
    w = 0; h = 0;
    if (m_hCam) Toupcam_get_Resolution((HToupcam)m_hCam, index, &w, &h);
}

unsigned Camera::GetResolutionIndex() const {
    unsigned idx = 0;
    if (m_hCam) Toupcam_get_eSize((HToupcam)m_hCam, &idx);
    return idx;
}

bool Camera::SetResolution(unsigned index) {
    if (!m_hCam) return false;

    // 切换档位需要在停流状态下进行，改完再按需重启
    const bool wasStreaming = m_IsStreaming;
    if (wasStreaming) StopVideoStream();

    HRESULT hr = Toupcam_put_eSize((HToupcam)m_hCam, index);
    if (SUCCEEDED(hr))
        RefreshFinalSize();

    bool ok = SUCCEEDED(hr);
    if (wasStreaming)
        ok = StartVideoStream() && ok; // 内部会按新尺寸重分配缓冲并重挂回调
    return ok;
}

unsigned Camera::MaxSpeed() const {
    if (!m_hCam) return 0;
    int n = Toupcam_get_MaxSpeed((HToupcam)m_hCam);
    return n > 0 ? (unsigned)n : 0;
}

void Camera::SetSpeed(unsigned level) {
    if (m_hCam) Toupcam_put_Speed((HToupcam)m_hCam, (unsigned short)level);
}

unsigned Camera::GetSpeed() const {
    unsigned short s = 0;
    if (m_hCam) Toupcam_get_Speed((HToupcam)m_hCam, &s);
    return s;
}

float Camera::MeasuredFps() const {
    if (!m_hCam) return 0.0f;
    unsigned nFrame = 0, nTime = 0, nTotal = 0;
    if (SUCCEEDED(Toupcam_get_FrameRate((HToupcam)m_hCam, &nFrame, &nTime, &nTotal)) &&
        nTime > 0)
        return nFrame * 1000.0f / nTime;
    return 0.0f;
}

bool Camera::StartRecording(const std::string& filename, double fps) {
    if (!m_IsConnected || m_Recording)
        return false;
    if (m_Width <= 0 || m_Height <= 0)
        return false;

    if (fps <= 0.0) {
        fps = MeasuredFps();
        if (fps <= 1.0)
            fps = 30.0;
    }

    // 写盘线程此刻尚未启动，这些成员可安全初始化（线程启动构成 happens-before）
    m_RecordSize = cv::Size(m_Width, m_Height);
    int fourcc = cv::VideoWriter::fourcc('M', 'J', 'P', 'G'); // 兼容性好，无需额外编码器
    if (!m_Writer.open(filename, fourcc, fps, m_RecordSize, true))
        return false;

    m_RecordFps = fps;                                 // 文件元数据与写帧节奏用同一 fps
    m_RecordStart = std::chrono::steady_clock::now();  // 时间基准（首帧到达时刷新）
    m_FramesWritten = 0;
    m_DroppedFrames.store(0, std::memory_order_relaxed);

    // 清空可能的残留队列并复位停止标志
    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        std::queue<RecordFrame> empty;
        m_RecordQueue.swap(empty);
        m_WriterStop = false;
    }

    m_Recording.store(true, std::memory_order_release);
    m_WriterThread = std::thread(&Camera::WriterLoop, this);
    return true;
}

void Camera::StopRecording() {
    // 注意：StartRecording/StopRecording 约定只从 UI 线程调用，无需担心并发启停。
    if (!m_Recording.exchange(false))
        return; // 未在录像

    // 通知写盘线程：排空剩余队列后退出
    {
        std::lock_guard<std::mutex> lock(m_QueueMutex);
        m_WriterStop = true;
    }
    m_QueueCv.notify_all();
    if (m_WriterThread.joinable())
        m_WriterThread.join();

    // 此时写盘线程已退出，可安全释放 writer
    if (m_Writer.isOpened())
        m_Writer.release();
}

bool Camera::IsRecording() const {
    return m_Recording.load(std::memory_order_acquire);
}

void Camera::SetRecordProcessor(std::function<cv::Mat(const cv::Mat&)> fn) {
    std::lock_guard<std::mutex> lk(m_RecordProcMutex);
    m_RecordProcessor = std::move(fn);
}
