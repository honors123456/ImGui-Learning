#pragma once

#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <functional>
#include <chrono>
#include <thread>
#include <condition_variable>
#include <queue>
#include <opencv2/opencv.hpp>

class Camera {
public:
    Camera();
    ~Camera();

    // 枚举当前已连接的设备显示名（无需打开相机）
    static std::vector<std::string> EnumerateDevices();

    bool Open(int deviceIndex);
    void Close();
    bool IsOpen() const;

    // 设备是否已丢失（热插拔/错误）。由回调线程置位，UI 线程轮询后主动断开。
    bool DeviceLost() const;

    bool StartVideoStream();
    void StopVideoStream();
    bool IsVideoStreamRunning() const;

    cv::Mat GetFrame();

    bool GetFrameIfNewer(unsigned long long& lastSeq, cv::Mat& out);

    void SetFrameCallback(std::function<void(const cv::Mat&)> callback);

    int Width() const { return m_Width; }
    int Height() const { return m_Height; }

    struct ParamRange { int min = 0; int max = 0; int def = 0; };

    ParamRange BrightnessRange() const; // SDK 固定常量
    ParamRange ContrastRange() const;
    ParamRange SaturationRange() const;

    void SetBrightness(int value);
    void SetContrast(int value);
    void SetSaturation(int value);
    int  GetBrightness() const;
    int  GetContrast() const;
    int  GetSaturation() const;

    // 曝光：微秒。范围与设备相关，需向 SDK 查询。
    void ExposureTimeRange(unsigned& mn, unsigned& mx, unsigned& def) const;
    void SetAutoExposure(bool enable);
    bool GetAutoExposure() const;
    void SetExposureTime(unsigned microsec);
    unsigned GetExposureTime() const;

    // 模拟增益（百分比，100 = 1.0x）。范围与设备相关。
    void GainRange(unsigned short& mn, unsigned short& mx, unsigned short& def) const;
    void SetGain(unsigned short gain);
    unsigned short GetGain() const;

    // 白平衡（色温/色调模型）
    ParamRange TempRange() const; // 色温，SDK 固定常量
    ParamRange TintRange() const; // 色调
    void AwbOnce();               // 一键自动白平衡
    void SetTempTint(int temp, int tint);
    void GetTempTint(int& temp, int& tint) const;

    // 翻转（硬件级，自动作用于预览/录像/拍照）
    void SetHFlip(bool on);
    bool GetHFlip() const;
    void SetVFlip(bool on);
    bool GetVFlip() const;

    // 录像队列因磁盘跟不上而丢弃的帧数（诊断用）
    size_t DroppedFrames() const;

    // 旋转（0/90/180/270 顺时针）。停流→改→重启。
    void SetRotate(int degrees);
    int  GetRotate() const;

    // ROI 感兴趣区。SetRoi 传 (0,0,0,0) 复位为全画幅。停流→改→重启。
    bool SetRoi(unsigned x, unsigned y, unsigned w, unsigned h);
    void GetRoi(unsigned& x, unsigned& y, unsigned& w, unsigned& h) const;
    void ResetRoi();

    // 触发模式：0=视频流, 1=软件触发, 2=外部触发。停流→改→重启。
    void SetTriggerMode(int mode);
    int  GetTriggerMode() const;
    void TriggerOnce(); // 软件触发一帧

    // ---- 分辨率（设备预设档位）----
    unsigned ResolutionCount() const;                       // 预设档位数量
    void GetResolution(unsigned index, int& w, int& h) const; // 某档位的宽高
    unsigned GetResolutionIndex() const;                    // 当前档位
    bool SetResolution(unsigned index);                     // 切档：停流→put_eSize→重启流

    // ---- 速度档位（影响帧率；实际 fps 还受曝光/分辨率制约）----
    unsigned MaxSpeed() const;
    void SetSpeed(unsigned level);
    unsigned GetSpeed() const;

    // 实测帧率（由 SDK 统计）
    float MeasuredFps() const;
    bool StartRecording(const std::string& filename, double fps = 0.0);
    void StopRecording();
    bool IsRecording() const;
    void SetRecordProcessor(std::function<cv::Mat(const cv::Mat&)> fn);

private:
    static void __stdcall EventCallback(unsigned nEvent, void* pCallbackCtx);
    void OnImageEvent();
    void WriterLoop();   // 录像写盘消费线程
    void RefreshFinalSize(); // 用 get_FinalSize 更新 m_Width/m_Height（含旋转/ROI）
    void ApplyStopped(const std::function<void()>& fn); // 停流→fn→刷新尺寸→按需重启

    void* m_hCam = nullptr;                  
    int   m_Width = 0;
    int   m_Height = 0;
    std::vector<unsigned char> m_RawBuffer;  

    mutable std::mutex m_FrameMutex;
    cv::Mat    m_CurrentFrame;
    unsigned long long m_FrameSeq = 0; // 帧序号，受 m_FrameMutex 保护
    std::function<void(const cv::Mat&)> m_FrameCallback;

    std::atomic<bool> m_IsConnected{false};
    std::atomic<bool> m_IsStreaming{false};
    std::atomic<bool> m_DeviceLost{false}; // 回调线程置位，UI 线程处理

    // 录像：回调线程只把帧入队，写盘由独立的 WriterLoop 线程完成，
    // 避免磁盘 I/O 阻塞相机回调线程导致丢帧/卡顿。
    struct RecordFrame {
        cv::Mat frame;                                 // 引用计数，入队几乎零拷贝
        std::chrono::steady_clock::time_point ts;      // 帧到达时刻，用于 CFR 对齐
    };
    std::mutex                    m_QueueMutex;
    std::condition_variable       m_QueueCv;
    std::queue<RecordFrame>       m_RecordQueue;       // 受 m_QueueMutex 保护
    std::thread                   m_WriterThread;
    bool                          m_WriterStop = false; // 受 m_QueueMutex 保护
    std::atomic<bool>             m_Recording{false};
    std::atomic<size_t>           m_DroppedFrames{0};   // 队列满丢弃计数（诊断用）

    // 录像处理钩子（UI 线程写、写线程读）
    std::mutex                                m_RecordProcMutex;
    std::function<cv::Mat(const cv::Mat&)>    m_RecordProcessor;

    // 以下仅在 WriterLoop 线程内访问（StartRecording 在启动线程前初始化，happens-before）
    cv::VideoWriter   m_Writer;
    cv::Size          m_RecordSize;                     // 录制起始尺寸
    double            m_RecordFps = 0.0;               // 目标录制帧率
    std::chrono::steady_clock::time_point m_RecordStart; // 时间基准（首帧到达时刷新）
    long long         m_FramesWritten = 0;             // 已写入文件的帧数
};
