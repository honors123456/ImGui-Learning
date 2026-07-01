#include "MainWindow.h"
#include "imgui.h"
#include <GLFW/glfw3.h> // 带入 OpenGL 1.1 函数声明 (glGenTextures 等)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>
#include <unordered_map>

// 这几个常量属于 GL 1.2，Windows 自带的 gl.h 只到 1.1，可能未定义；
// 运行期驱动都支持，这里补上数值即可。
#ifndef GL_BGR
#define GL_BGR 0x80E0
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

MainWindow::MainWindow() : UIWindow("Main Window") {

  m_Camera.SetRecordProcessor([this](const cv::Mat &f) {
    ProcessSettings snap;
    {
      std::lock_guard<std::mutex> lk(m_ProcMutex);
      snap = m_ProcShared;
    }
    return ImageProcessor::Process(f, snap);
  });

  RefreshDevices();  // 启动即枚举一次真实设备
  LoadSettings();    // 恢复上次的后处理/拍照等设置（软件项立即生效）
}

// ============================================================
// 参数持久化（settings.ini，key=value）
// ============================================================
void MainWindow::SaveSettings() {
  std::ofstream f("settings.ini");
  if (!f)
    return;
  auto W = [&](const char *k, double v) { f << k << '=' << v << '\n'; };
  const ProcessSettings &p = m_Proc;
  W("bc", p.enableBrightnessContrast);
  W("contrast", p.contrast);
  W("brightness", p.brightness);
  W("gamma_en", p.enableGamma);
  W("gamma", p.gamma);
  W("hist_stretch", p.enableHistStretch);
  W("lut_en", p.enableLut);
  W("lut", p.lutType);
  W("denoise_en", p.enableDenoise);
  W("denoise_k", p.denoiseKernel);
  W("sharpen_en", p.enableSharpen);
  W("sharpen", p.sharpenAmount);
  W("filter_en", p.enableFilter);
  W("filter", p.filterType);
  W("false_en", p.enableFalseColor);
  W("colormap", p.colormap);
  W("histogram", m_ShowHistogram);
  W("photofmt", m_PhotoFormat);
  W("jpgq", m_JpgQuality);
  // 相机参数（Load 时若已连接会下发到设备）
  W("autoexp", m_AutoExposure);
  W("expus", (double)m_ExposureUs);
  W("gain", m_Gain);
  W("temp", m_Temp);
  W("tint", m_Tint);
  W("hflip", m_HFlip);
  W("vflip", m_VFlip);
  W("rotate", m_Rotate);
}

void MainWindow::LoadSettings() {
  std::ifstream f("settings.ini");
  if (!f)
    return;
  std::unordered_map<std::string, double> m;
  std::string line;
  while (std::getline(f, line)) {
    auto eq = line.find('=');
    if (eq == std::string::npos)
      continue;
    m[line.substr(0, eq)] = std::atof(line.substr(eq + 1).c_str());
  }
  auto R = [&](const char *k, double def) {
    auto it = m.find(k);
    return it != m.end() ? it->second : def;
  };
  ProcessSettings &p = m_Proc;
  p.enableBrightnessContrast = R("bc", 0) != 0;
  p.contrast = (float)R("contrast", 1);
  p.brightness = (int)R("brightness", 0);
  p.enableGamma = R("gamma_en", 0) != 0;
  p.gamma = (float)R("gamma", 1);
  p.enableHistStretch = R("hist_stretch", 0) != 0;
  p.enableLut = R("lut_en", 0) != 0;
  p.lutType = (int)R("lut", 0);
  p.enableDenoise = R("denoise_en", 0) != 0;
  p.denoiseKernel = (int)R("denoise_k", 3);
  p.enableSharpen = R("sharpen_en", 0) != 0;
  p.sharpenAmount = (float)R("sharpen", 1);
  p.enableFilter = R("filter_en", 0) != 0;
  p.filterType = (int)R("filter", 0);
  p.enableFalseColor = R("false_en", 0) != 0;
  p.colormap = (int)R("colormap", 2);
  m_ShowHistogram = R("histogram", 1) != 0;
  m_PhotoFormat = (int)R("photofmt", 0);
  m_JpgQuality = (int)R("jpgq", 95);
  m_AutoExposure = R("autoexp", 1) != 0;
  m_ExposureUs = (unsigned)R("expus", 10000);
  m_Gain = (int)R("gain", 100);
  m_Temp = (int)R("temp", 6503);
  m_Tint = (int)R("tint", 1000);
  m_HFlip = R("hflip", 0) != 0;
  m_VFlip = R("vflip", 0) != 0;
  m_Rotate = (int)R("rotate", 0);

  if (m_IsConnected)
    ApplyCameraSettings(); // 已连接则立即下发相机参数
}

void MainWindow::ApplyCameraSettings() {
  m_Camera.SetAutoExposure(m_AutoExposure);
  if (!m_AutoExposure)
    m_Camera.SetExposureTime(m_ExposureUs);
  m_Camera.SetGain((unsigned short)m_Gain);
  m_Camera.SetTempTint(m_Temp, m_Tint);
  m_Camera.SetHFlip(m_HFlip);
  m_Camera.SetVFlip(m_VFlip);
  m_Camera.SetRotate(m_Rotate);
}

void MainWindow::RefreshDevices() {
  m_DeviceNames = Camera::EnumerateDevices();
  if (m_SelectedDevice >= (int)m_DeviceNames.size())
    m_SelectedDevice = 0;
}

// 生成带时间戳的文件名，如 record_20260701_153012.avi / capture_20260701_153012.png
static std::string MakeTimestampName(const std::string &prefix,
                                     const std::string &ext) {
  std::time_t t = std::time(nullptr);
  std::tm tmv{};
  localtime_s(&tmv, &t);
  char ts[32];
  std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmv);
  return prefix + "_" + ts + "." + ext;
}

void MainWindow::RequestConnect() {
  if (m_ConnState.load() != ConnState::Disconnected)
    return;

  m_DeviceLostMsg = false;
  m_ConnState = ConnState::Connecting;
  const int dev = m_SelectedDevice;
  m_ConnTask = std::async(std::launch::async, [this, dev]() {
    // 后台只做可能耗时的打开/开流；参数回读交给 UI 线程在连上后做，避免数据竞争
    bool ok = m_Camera.Open(dev) && m_Camera.StartVideoStream();
    m_ConnState = ok ? ConnState::Connected : ConnState::Disconnected;
  });
}

void MainWindow::RequestDisconnect() {
  if (m_ConnState.load() != ConnState::Connected)
    return;

  m_IsRecording = false; // UI 状态，主线程先复位
  m_ConnState = ConnState::Disconnecting;
  m_ConnTask = std::async(std::launch::async, [this]() {
    m_Camera.Close();
    m_ConnState = ConnState::Disconnected;
  });
}

void MainWindow::InitCameraParamsFromDevice() {
  m_Camera.ExposureTimeRange(m_ExpMin, m_ExpMax, m_ExpDef);
  m_AutoExposure = m_Camera.GetAutoExposure();
  m_ExposureUs = m_Camera.GetExposureTime();

  // 增益
  unsigned short gmn = 100, gmx = 100, gdef = 100;
  m_Camera.GainRange(gmn, gmx, gdef);
  m_GainMin = gmn;
  m_GainMax = gmx;
  m_GainDef = gdef;
  m_Gain = m_Camera.GetGain();

  // 白平衡
  m_TempRange = m_Camera.TempRange();
  m_TintRange = m_Camera.TintRange();
  m_Camera.GetTempTint(m_Temp, m_Tint);

  // 翻转 / 旋转
  m_HFlip = m_Camera.GetHFlip();
  m_VFlip = m_Camera.GetVFlip();
  m_Rotate = m_Camera.GetRotate();

  // ROI / 触发
  unsigned rx, ry, rw, rh;
  m_Camera.GetRoi(rx, ry, rw, rh);
  m_RoiX = rx; m_RoiY = ry; m_RoiW = rw; m_RoiH = rh;
  m_TriggerMode = m_Camera.GetTriggerMode();

  // 枚举分辨率预设档位
  m_ResLabels.clear();
  unsigned resN = m_Camera.ResolutionCount();
  for (unsigned i = 0; i < resN; ++i) {
    int w = 0, h = 0;
    m_Camera.GetResolution(i, w, h);
    char b[32];
    snprintf(b, sizeof(b), "%d x %d", w, h);
    m_ResLabels.emplace_back(b);
  }
  m_SelectedResolution = (int)m_Camera.GetResolutionIndex();

  // 速度档位
  m_MaxSpeed = (int)m_Camera.MaxSpeed();
  m_Speed = (int)m_Camera.GetSpeed();
}

void MainWindow::UpdatePreviewTexture() {
  cv::Mat frame;
  if (!m_Camera.GetFrameIfNewer(m_LastFrameSeq, frame))
    return;

  static const int kPreviewMaxDim = 1280;
  const int longSide = frame.cols > frame.rows ? frame.cols : frame.rows;
  if (longSide > kPreviewMaxDim) {
    const double s = (double)kPreviewMaxDim / longSide;
    cv::Mat small;
    cv::resize(frame, small, cv::Size(), s, s, cv::INTER_LINEAR);
    frame = small;
  }

  frame = ImageProcessor::Process(frame, m_Proc);

  if (m_ShowHistogram && frame.type() == CV_8UC3) {
    cv::Mat bgr[3];
    cv::split(frame, bgr);
    const int bins = 256;
    const float range[] = {0.0f, 256.0f};
    const float *ranges = range;
    for (int c = 0; c < 3; ++c) {
      cv::Mat h;
      cv::calcHist(&bgr[c], 1, nullptr, cv::Mat(), h, 1, &bins, &ranges);
      double mx = 0.0;
      cv::minMaxLoc(h, nullptr, &mx);
      const float inv = mx > 0.0 ? (float)(1.0 / mx) : 0.0f;
      for (int i = 0; i < bins; ++i)
        m_Hist[c][i] = h.at<float>(i) * inv;
    }
  }

  if (!frame.isContinuous())
    frame = frame.clone();

  if (m_RealTextureID == 0) {
    glGenTextures(1, &m_RealTextureID);
    glBindTexture(GL_TEXTURE_2D, m_RealTextureID);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  } else {
    glBindTexture(GL_TEXTURE_2D, m_RealTextureID);
  }

  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

  if (frame.cols != m_TexW || frame.rows != m_TexH) {
    // 尺寸变化（首帧或换分辨率）→ 重新分配纹理
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, frame.cols, frame.rows, 0, GL_BGR,
                 GL_UNSIGNED_BYTE, frame.data);
    m_TexW = frame.cols;
    m_TexH = frame.rows;
  } else {
    // 尺寸不变 → 只更新像素，更快
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame.cols, frame.rows, GL_BGR,
                    GL_UNSIGNED_BYTE, frame.data);
  }
}

void MainWindow::OnImGuiRender() {
  if (!m_IsOpen)
    return;

  // 由状态机驱动连接标志：仅「完全连接」时才显示预览、启用控制项
  const bool connected = (m_ConnState.load() == ConnState::Connected);
  if (connected && !m_IsConnected)
    InitCameraParamsFromDevice(); // 上升沿：刚连上，UI 线程安全回读参数
  m_IsConnected = connected;

  // 热插拔/错误：回调线程置位后，UI 线程在此主动断开并提示，刷新设备列表
  if (connected && m_Camera.DeviceLost()) {
    m_DeviceLostMsg = true;
    RequestDisconnect();
    RefreshDevices();
  }

  // 固定铺满宿主窗口：跟随主视口大小，不可移动/缩放，避免超出窗口边界
  const ImGuiViewport *vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::Begin(m_Name, &m_IsOpen,
               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse |
                   ImGuiWindowFlags_NoDecoration);

  if (ImGui::BeginTable("MainCameraLayout", 2)) {
    ImGui::TableSetupColumn("Controls", ImGuiTableColumnFlags_WidthStretch,
                            0.2f);
    ImGui::TableSetupColumn("Preview", ImGuiTableColumnFlags_WidthStretch,
                            0.8f);
    // 开始下一行
    ImGui::TableNextRow();

    // 开始下一列
    ImGui::TableNextColumn();
    DrawControlPanel(); // 第一行，第一列

    // 开始下一列
    ImGui::TableNextColumn();
    DrawPreviewArea(); // 第一行，第二列

    ImGui::EndTable();
  }

  ImGui::End();

  // 发布本帧的后处理参数快照，供录像写线程读取（预览与录像效果一致）
  {
    std::lock_guard<std::mutex> lk(m_ProcMutex);
    m_ProcShared = m_Proc;
  }
}

// ============================================================
// 左栏：预览区域（计算画幅 → 绘制画面/OSD/闪光）
// ============================================================
void MainWindow::DrawPreviewArea() {

  ImGui::BeginChild("PreviewPanelSub", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar);
  // 获取有区域
  ImVec2 avail = ImGui::GetContentRegionAvail();

  float w = avail.x;
  float h = avail.y;

  // 获取光标位置,起点和终点位置
  ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImVec2 p1 = ImVec2(p0.x + w, p0.y + h);

  // 获取绘图命令
  ImDrawList *dl = ImGui::GetWindowDrawList();

  // 黑色背景
  dl->AddRectFilled(p0, p1, IM_COL32(15, 15, 15, 255));

  if (m_IsConnected) {
    UpdatePreviewTexture();

    // 交互层：透明按钮覆盖整个预览区，捕获滚轮/拖拽
    ImGui::SetCursorScreenPos(p0);
    ImGui::InvisibleButton("preview_canvas", ImVec2(w, h),
                           ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ImGuiIO &io = ImGui::GetIO();

    if (m_RealTextureID != 0 && m_TexW > 0 && m_TexH > 0) {
      const ImVec2 areaCenter((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);

      // 基础适配缩放（fit：按比例填满预览区）
      float fitScale = w / (float)m_TexW;
      if ((float)m_TexH * fitScale > h)
        fitScale = h / (float)m_TexH;

      // 双击复位
      if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        m_ViewZoom = 1.0f;
        m_ViewOffX = m_ViewOffY = 0.0f;
      }

      // 滚轮缩放（以光标为中心：光标下的像素保持不动）
      if (hovered && io.MouseWheel != 0.0f) {
        const float newZoom = std::clamp(
            m_ViewZoom * std::pow(1.1f, io.MouseWheel), 1.0f, 20.0f);
        const float f = newZoom / m_ViewZoom;
        const float cx = areaCenter.x + m_ViewOffX;
        const float cy = areaCenter.y + m_ViewOffY;
        m_ViewOffX = (io.MousePos.x + (cx - io.MousePos.x) * f) - areaCenter.x;
        m_ViewOffY = (io.MousePos.y + (cy - io.MousePos.y) * f) - areaCenter.y;
        m_ViewZoom = newZoom;
      }

      // 左键拖拽平移
      if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        m_ViewOffX += io.MouseDelta.x;
        m_ViewOffY += io.MouseDelta.y;
      }

      // 未放大（fit）时不允许平移，回正居中
      if (m_ViewZoom <= 1.0f) {
        m_ViewOffX = m_ViewOffY = 0.0f;
      }

      const float scale = fitScale * m_ViewZoom;
      const float dispW = m_TexW * scale;
      const float dispH = m_TexH * scale;
      ImVec2 q0(areaCenter.x + m_ViewOffX - dispW * 0.5f,
                areaCenter.y + m_ViewOffY - dispH * 0.5f);
      ImVec2 q1(q0.x + dispW, q0.y + dispH);

      // 裁剪到预览区，放大后不溢出到其它面板
      dl->PushClipRect(p0, p1, true);
      dl->AddImage((void *)(intptr_t)m_RealTextureID, q0, q1);
      DrawOSD(dl, q0, q1);
      DrawRecordingIndicator(dl, q0);
      dl->PopClipRect();

      // 缩放倍率提示
      if (m_ViewZoom > 1.0f) {
        char zb[24];
        snprintf(zb, sizeof(zb), "%.1fx", m_ViewZoom);
        dl->AddText(ImVec2(p0.x + 10, p1.y - 22), IM_COL32(255, 255, 0, 220),
                    zb);
      }
    } else {
      // 还没拿到真实帧（刚连接/无信号）→ 退回测试图案
      DrawMockScene(dl, p0, p1);
      DrawOSD(dl, p0, p1);
      DrawRecordingIndicator(dl, p0);
    }
  } else {
    // 未连接提示
    ImVec2 center((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
    dl->AddText(ImVec2(center.x - 90.0f, center.y - 15.0f),
                IM_COL32(255, 100, 100, 255), "CAMERA DISCONNECTED");
    dl->AddText(ImVec2(center.x - 125.0f, center.y + 10.0f),
                IM_COL32(200, 200, 200, 200),
                "Select device and click Connect");
  }

  DrawFlashEffect(dl, p0, p1);

  ImGui::EndChild();
}

// ============================================================
// 模拟测试图案
// ============================================================
void MainWindow::DrawMockScene(ImDrawList *dl, ImVec2 p0, ImVec2 p1) {
  ImVec2 center((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);

  ImU32 testColor = IM_COL32(120, 160, 200, 255);

  dl->AddCircleFilled(center, 70.0f, testColor, 64);
  dl->AddCircle(center, 90.0f, IM_COL32(255, 255, 255, 40), 64, 2.0f);
  dl->AddTriangleFilled(ImVec2(center.x - 120.0f, center.y + 110.0f),
                        ImVec2(center.x, center.y + 15.0f),
                        ImVec2(center.x + 120.0f, center.y + 110.0f),
                        IM_COL32(50, 50, 50, 180));
}

// ============================================================
// OSD 叠层：网格线、角标、准星、参数文字
// ============================================================
void MainWindow::DrawOSD(ImDrawList *dl, ImVec2 p0, ImVec2 p1) {
  float w = p1.x - p0.x;
  float h = p1.y - p0.y;

  // 三等分构图网格
  ImU32 gridCol = IM_COL32(255, 255, 255, 35);
  float cw = w / 3.0f, rh = h / 3.0f;
  dl->AddLine(ImVec2(p0.x + cw, p0.y), ImVec2(p0.x + cw, p1.y), gridCol);
  dl->AddLine(ImVec2(p0.x + cw * 2, p0.y), ImVec2(p0.x + cw * 2, p1.y),
              gridCol);
  dl->AddLine(ImVec2(p0.x, p0.y + rh), ImVec2(p1.x, p0.y + rh), gridCol);
  dl->AddLine(ImVec2(p0.x, p0.y + rh * 2), ImVec2(p1.x, p0.y + rh * 2),
              gridCol);

  // 四角方括号
  float bLen = 20.0f, bThick = 2.0f;
  ImU32 bCol = IM_COL32(255, 255, 255, 160);
  // 左上
  dl->AddLine(p0, ImVec2(p0.x + bLen, p0.y), bCol, bThick);
  dl->AddLine(p0, ImVec2(p0.x, p0.y + bLen), bCol, bThick);
  // 右上
  dl->AddLine(ImVec2(p1.x, p0.y), ImVec2(p1.x - bLen, p0.y), bCol, bThick);
  dl->AddLine(ImVec2(p1.x, p0.y), ImVec2(p1.x, p0.y + bLen), bCol, bThick);
  // 左下
  dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p0.x + bLen, p1.y), bCol, bThick);
  dl->AddLine(ImVec2(p0.x, p1.y), ImVec2(p0.x, p1.y - bLen), bCol, bThick);
  // 右下
  dl->AddLine(p1, ImVec2(p1.x - bLen, p1.y), bCol, bThick);
  dl->AddLine(p1, ImVec2(p1.x, p1.y - bLen), bCol, bThick);

  // 中心准星
  ImVec2 center((p0.x + p1.x) * 0.5f, (p0.y + p1.y) * 0.5f);
  ImU32 crossCol = IM_COL32(0, 255, 0, 180);
  dl->AddLine(ImVec2(center.x - 12, center.y), ImVec2(center.x + 12, center.y),
              crossCol, 1.5f);
  dl->AddLine(ImVec2(center.x, center.y - 12), ImVec2(center.x, center.y + 12),
              crossCol, 1.5f);

  // 右上角：分辨率与帧率
  char buf[64];
  snprintf(buf, sizeof(buf), "%d x %d  %.0f FPS", m_Camera.Width(),
           m_Camera.Height(), m_Camera.MeasuredFps());
  dl->AddText(ImVec2(p1.x - 170, p0.y + 22), IM_COL32(255, 255, 255, 220), buf);

  // 左下角：曝光时长（ms）与自动/手动
  snprintf(buf, sizeof(buf), "EXP %.1f ms %s", m_ExposureUs / 1000.0f,
           m_AutoExposure ? "AUTO" : "MANUAL");
  dl->AddText(ImVec2(p0.x + 30, p1.y - 35), IM_COL32(255, 255, 255, 200), buf);

  // 右下角：电量
  dl->AddText(ImVec2(p1.x - 110, p1.y - 35), IM_COL32(255, 255, 255, 200),
              "POWER 100%");
}

// ============================================================
// 录制指示灯 + 时间码
// ============================================================
void MainWindow::DrawRecordingIndicator(ImDrawList *dl, ImVec2 p0) {
  if (m_IsRecording) {
    long long ms = (long long)((ImGui::GetTime() - m_RecordStartTime) * 1000.0);

    // 闪烁红点
    if ((ms % 1000) < 500) {
      dl->AddCircleFilled(ImVec2(p0.x + 30, p0.y + 30), 7.0f,
                          IM_COL32(255, 0, 0, 255));
    }

    dl->AddText(ImVec2(p0.x + 45, p0.y + 22), IM_COL32(255, 255, 255, 255),
                "REC");

    // 时间码
    long long sec = ms / 1000;
    char tc[32];
    snprintf(tc, sizeof(tc), "TC %02d:%02d:%02d", (int)(sec / 3600),
             (int)((sec % 3600) / 60), (int)(sec % 60));
    dl->AddText(ImVec2(p0.x + 30, p0.y + 50), IM_COL32(255, 255, 255, 200), tc);

  } else {
    dl->AddCircleFilled(ImVec2(p0.x + 30, p0.y + 30), 7.0f,
                        IM_COL32(0, 255, 0, 255));
    dl->AddText(ImVec2(p0.x + 45, p0.y + 22), IM_COL32(255, 255, 255, 255),
                "STANDBY");
  }
}

// ============================================================
// 拍照快门闪光特效
// ============================================================
void MainWindow::DrawFlashEffect(ImDrawList *dl, ImVec2 p0, ImVec2 p1) {
  if (m_FlashTimer <= 0.0f)
    return;

  float alpha = m_FlashTimer / 0.4f;
  dl->AddRectFilled(p0, p1, IM_COL32(255, 255, 255, (int)(alpha * 255)));

  m_FlashTimer -= (1.0f / 60.0f);
  if (m_FlashTimer < 0.0f)
    m_FlashTimer = 0.0f;
}

// ============================================================
// 右栏：控制面板总入口
// ============================================================
void MainWindow::DrawControlPanel() {
  // 允许纵向滚动：控制项较多（含后处理），窗口小时可滚动查看
  ImGui::BeginChild("ControlsPanelSub", ImVec2(0, 0), true);

  DrawStatus();
  DrawDeviceSection();
  DrawImageAdjustments();
  DrawResolutionSettings();
  DrawActionButtons();
  DrawPostProcessing();
  DrawHistogram();

  ImGui::EndChild();
}

// ============================================================
// 状态栏：实时帧率 / 录像丢帧
// ============================================================
void MainWindow::DrawStatus() {
  if (ImGui::SmallButton("Save Settings"))
    SaveSettings();
  ImGui::SameLine();
  if (ImGui::SmallButton("Load Settings"))
    LoadSettings();
  ImGui::Spacing();

  // FPS/分辨率不在此重复显示（预览 OSD 已有）；仅在录像时显示丢帧诊断
  if (m_IsConnected && m_IsRecording) {
    size_t dropped = m_Camera.DroppedFrames();
    ImVec4 col = dropped > 0 ? ImVec4(1.0f, 0.6f, 0.3f, 1.0f)
                             : ImVec4(0.7f, 0.7f, 0.7f, 1.0f);
    ImGui::TextColored(col, "REC  dropped: %zu", dropped);
  }
  ImGui::Separator();
  ImGui::Spacing();
}

// ============================================================
// 设备选择与连接/断开
// ============================================================
void MainWindow::DrawDeviceSection() {
  ImGui::Text("DEVICE CONFIGURATION");
  ImGui::Separator();
  ImGui::Spacing();

  const ConnState st = m_ConnState.load();

  // 连接/断开进行中禁止切换设备
  if (st != ConnState::Disconnected)
    ImGui::BeginDisabled();

  // 真实设备列表
  const char *cur = (m_SelectedDevice >= 0 &&
                     m_SelectedDevice < (int)m_DeviceNames.size())
                        ? m_DeviceNames[m_SelectedDevice].c_str()
                        : "(no device)";
  if (ImGui::BeginCombo("Device", cur)) {
    for (int i = 0; i < (int)m_DeviceNames.size(); ++i) {
      bool sel = (i == m_SelectedDevice);
      if (ImGui::Selectable(m_DeviceNames[i].c_str(), sel))
        m_SelectedDevice = i;
      if (sel)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Refresh"))
    RefreshDevices();

  if (st != ConnState::Disconnected)
    ImGui::EndDisabled();

  if (m_DeviceNames.empty())
    ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "No camera detected");
  if (m_DeviceLostMsg && st == ConnState::Disconnected)
    ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Device lost / disconnected");

  switch (st) {
  case ConnState::Connected:
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(180, 50, 50, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(210, 70, 70, 255));
    if (ImGui::Button("Disconnect Device", ImVec2(-1, 32)))
      RequestDisconnect(); // 后台关闭，不卡 UI
    ImGui::PopStyleColor(2);
    break;

  case ConnState::Disconnected:
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(50, 130, 50, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(70, 160, 70, 255));
    if (ImGui::Button("Connect Device", ImVec2(-1, 32)))
      RequestConnect(); // 后台打开+开流，不卡 UI
    ImGui::PopStyleColor(2);
    break;

  case ConnState::Connecting:
    ImGui::BeginDisabled();
    ImGui::Button("Connecting...", ImVec2(-1, 32));
    ImGui::EndDisabled();
    break;

  case ConnState::Disconnecting:
    ImGui::BeginDisabled();
    ImGui::Button("Disconnecting...", ImVec2(-1, 32));
    ImGui::EndDisabled();
    break;
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
}

// ============================================================
// 画面参数调节
// ============================================================
void MainWindow::DrawImageAdjustments() {
  if (!m_IsConnected)
    ImGui::BeginDisabled();

  ImGui::Text("EXPOSURE & COLOR");
  ImGui::Spacing();

  // 曝光：自动开关 + 手动曝光时长（微秒）
  if (ImGui::Checkbox("Auto Exposure", &m_AutoExposure)) {
    if (m_AutoExposure) {
      m_Camera.SetAutoExposure(true);
    } else {
      // 关自动曝光时，先读到当前实际曝光，再关闭并显式写回手动寄存器。
      // 否则相机会切回手动寄存器里的上电默认值（可能是极长曝光），
      // 导致帧率骤降、预览像卡死。
      unsigned cur = m_Camera.GetExposureTime();
      m_Camera.SetAutoExposure(false);
      m_Camera.SetExposureTime(cur);
      m_ExposureUs = cur;
    }
  }

  if (m_AutoExposure) {
    ImGui::BeginDisabled(); // 自动曝光开启时，手动时长只读并实时回显
    m_ExposureUs = m_Camera.GetExposureTime();
  }
  // 用毫秒浮点对数滑条：曝光上限（µs）可能超过 INT_MAX，
  // 整型滑条会强转成负数，且 ImGui 整型对数滑条要求 max<=IM_U32_MAX/2。
  // 浮点路径无此限制，"%.3f ms" 仍保留 1µs 精度。µs 作为源数据传给 SDK。
  //
  // 相机报的上限可能极大（几十分钟级），会把常用短曝光区挤在最左端难以精调。
  // 故给滑条设一个实用上限（5s），不超过相机真实上限；写入时仍 clamp 到相机范围。
  const unsigned kPracticalMaxUs = 5000000u; // 5s
  const unsigned sliderMaxUs =
      m_ExpMax < kPracticalMaxUs ? m_ExpMax : kPracticalMaxUs;
  float expMs = m_ExposureUs / 1000.0f;
  const float minMs = m_ExpMin / 1000.0f;
  const float maxMs = sliderMaxUs / 1000.0f;
  if (ImGui::SliderFloat("Exposure (ms)", &expMs, minMs, maxMs, "%.3f ms",
                         ImGuiSliderFlags_Logarithmic)) {
    long long us = std::llround((double)expMs * 1000.0);
    if (us < (long long)m_ExpMin) us = m_ExpMin;
    if (us > (long long)m_ExpMax) us = m_ExpMax;
    m_ExposureUs = (unsigned)us;
    m_Camera.SetExposureTime(m_ExposureUs);
  }
  if (m_AutoExposure)
    ImGui::EndDisabled();

  // 增益（自动曝光时通常由相机接管，这里始终允许手动微调）
  if (ImGui::SliderInt("Gain (%)", &m_Gain, m_GainMin, m_GainMax))
    m_Camera.SetGain((unsigned short)m_Gain);

  ImGui::Spacing();

  // 白平衡
  ImGui::Text("WHITE BALANCE");
  if (ImGui::Button("Auto WB (one-push)", ImVec2(-1, 0))) {
    m_Camera.AwbOnce();
    m_Camera.GetTempTint(m_Temp, m_Tint); // 回读计算结果
  }
  if (ImGui::SliderInt("Temp", &m_Temp, m_TempRange.min, m_TempRange.max))
    m_Camera.SetTempTint(m_Temp, m_Tint);
  if (ImGui::SliderInt("Tint", &m_Tint, m_TintRange.min, m_TintRange.max))
    m_Camera.SetTempTint(m_Temp, m_Tint);

  ImGui::Spacing();

  // 翻转/旋转（硬件级，预览/录像/拍照一致生效）
  ImGui::Text("ORIENTATION");
  if (ImGui::Checkbox("Mirror (H-Flip)", &m_HFlip))
    m_Camera.SetHFlip(m_HFlip);
  ImGui::SameLine();
  if (ImGui::Checkbox("Flip (V-Flip)", &m_VFlip))
    m_Camera.SetVFlip(m_VFlip);

  const char *rots[] = {"0", "90", "180", "270"};
  int rotIdx = m_Rotate / 90;
  if (ImGui::Combo("Rotate", &rotIdx, rots, IM_ARRAYSIZE(rots))) {
    m_Rotate = rotIdx * 90;
    m_Camera.SetRotate(m_Rotate); // 停流→改→重启（会改变宽高）
  }

  if (!m_IsConnected)
    ImGui::EndDisabled();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
}

// ============================================================
// 分辨率与速度档位（真实设备参数）
// ============================================================
void MainWindow::DrawResolutionSettings() {
  if (!m_IsConnected)
    ImGui::BeginDisabled();

  ImGui::Text("RESOLUTION & SPEED");
  ImGui::Spacing();

  // 分辨率：设备真实预设档位，切换会停流→切档→重启流
  const char *cur = (m_SelectedResolution >= 0 &&
                     m_SelectedResolution < (int)m_ResLabels.size())
                        ? m_ResLabels[m_SelectedResolution].c_str()
                        : "N/A";
  if (ImGui::BeginCombo("Resolution", cur)) {
    for (int i = 0; i < (int)m_ResLabels.size(); ++i) {
      bool sel = (i == m_SelectedResolution);
      if (ImGui::Selectable(m_ResLabels[i].c_str(), sel) &&
          i != m_SelectedResolution) {
        if (m_Camera.SetResolution((unsigned)i)) {
          m_SelectedResolution = i;
          m_LastFrameSeq = 0; // 促使纹理按新尺寸尽快重建
        }
      }
      if (sel)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }

  // 速度档位（0..MaxSpeed）
  if (m_MaxSpeed > 0) {
    if (ImGui::SliderInt("Speed", &m_Speed, 0, m_MaxSpeed))
      m_Camera.SetSpeed((unsigned)m_Speed);
  }

  ImGui::Spacing();

  // ROI 感兴趣区（数值输入 + 应用/复位；全 0 = 全画幅）
  ImGui::Text("ROI (0 = full)");
  ImGui::InputInt4("XYWH", &m_RoiX);
  if (ImGui::Button("Apply ROI")) {
    if (m_Camera.SetRoi((unsigned)std::max(0, m_RoiX), (unsigned)std::max(0, m_RoiY),
                        (unsigned)std::max(0, m_RoiW), (unsigned)std::max(0, m_RoiH)))
      m_LastFrameSeq = 0;
  }
  ImGui::SameLine();
  if (ImGui::Button("Reset ROI")) {
    m_Camera.ResetRoi();
    m_RoiX = m_RoiY = m_RoiW = m_RoiH = 0;
    m_LastFrameSeq = 0;
  }

  ImGui::Spacing();

  // 触发模式
  const char *trigs[] = {"Video", "Software Trigger", "External Trigger"};
  if (ImGui::Combo("Trigger Mode", &m_TriggerMode, trigs, IM_ARRAYSIZE(trigs)))
    m_Camera.SetTriggerMode(m_TriggerMode);
  if (m_TriggerMode == 1) {
    if (ImGui::Button("Trigger (grab 1 frame)", ImVec2(-1, 0)))
      m_Camera.TriggerOnce();
  }

  if (!m_IsConnected)
    ImGui::EndDisabled();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
}

void MainWindow::DrawActionButtons() {
  if (!m_IsConnected)
    ImGui::BeginDisabled();

  ImGui::Text("TRIGGER ACTIONS");
  ImGui::Spacing();

  // 拍照格式
  const char *fmts[] = {"PNG", "JPG", "BMP"};
  ImGui::Combo("Photo Fmt", &m_PhotoFormat, fmts, IM_ARRAYSIZE(fmts));
  if (m_PhotoFormat == 1)
    ImGui::SliderInt("JPG Quality", &m_JpgQuality, 1, 100);

  if (ImGui::Button("Capture Photo", ImVec2(-1, 35))) {
    m_FlashTimer = 0.4f;
    // 抓拍：全分辨率原始帧 → 套后处理 → 按选定格式/时间戳保存
    cv::Mat shot = m_Camera.GetFrame();
    if (!shot.empty()) {
      shot = ImageProcessor::Process(shot, m_Proc);
      const char *exts[] = {"png", "jpg", "bmp"};
      std::vector<int> params;
      if (m_PhotoFormat == 1)
        params = {cv::IMWRITE_JPEG_QUALITY, m_JpgQuality};
      cv::imwrite(MakeTimestampName("capture", exts[m_PhotoFormat]), shot,
                  params);
    }
  }

  if (m_IsRecording) {
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(200, 30, 30, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(230, 50, 50, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(170, 20, 20, 255));
    if (ImGui::Button("Stop Recording", ImVec2(-1, 35))) {
      m_Camera.StopRecording();
      m_IsRecording = false;
    }
    ImGui::PopStyleColor(3);
  } else {
    if (ImGui::Button("Record Video", ImVec2(-1, 35))) {
      // 时间戳文件名，避免覆盖；每帧在相机回调里写入，一帧不丢
      if (m_Camera.StartRecording(MakeTimestampName("record", "avi"))) {
        m_IsRecording = true;
        m_RecordStartTime = ImGui::GetTime(); // 每次开始录制都重新计时
      }
    }
  }

  if (!m_IsConnected)
    ImGui::EndDisabled();
}

void MainWindow::DrawPostProcessing() {
  if (!m_IsConnected)
    ImGui::BeginDisabled();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::Text("POST-PROCESSING (preview)");
  ImGui::Spacing();

  ImGui::Checkbox("Brightness / Contrast", &m_Proc.enableBrightnessContrast);
  if (m_Proc.enableBrightnessContrast) {
    ImGui::SliderFloat("Contrast##pp", &m_Proc.contrast, 0.0f, 3.0f, "%.2f");
    ImGui::SliderInt("Brightness##pp", &m_Proc.brightness, -100, 100);
  }

  ImGui::Checkbox("Gamma", &m_Proc.enableGamma);
  if (m_Proc.enableGamma)
    ImGui::SliderFloat("Gamma##pp", &m_Proc.gamma, 0.1f, 3.0f, "%.2f");

  ImGui::Checkbox("Histogram Stretch", &m_Proc.enableHistStretch);

  ImGui::Checkbox("LUT Curve", &m_Proc.enableLut);
  if (m_Proc.enableLut) {
    const char *luts[] = {"Invert", "Log", "S-Curve"};
    ImGui::Combo("LUT##pp", &m_Proc.lutType, luts, IM_ARRAYSIZE(luts));
  }

  ImGui::Checkbox("Denoise (light)", &m_Proc.enableDenoise);
  if (m_Proc.enableDenoise)
    ImGui::SliderInt("Kernel##pp", &m_Proc.denoiseKernel, 1, 15);

  ImGui::Checkbox("Sharpen", &m_Proc.enableSharpen);
  if (m_Proc.enableSharpen)
    ImGui::SliderFloat("Amount##pp", &m_Proc.sharpenAmount, 0.0f, 3.0f, "%.2f");

  ImGui::Checkbox("Filter", &m_Proc.enableFilter);
  if (m_Proc.enableFilter) {
    const char *filters[] = {"Median", "Bilateral", "Edge", "Emboss"};
    ImGui::Combo("Filter##pp", &m_Proc.filterType, filters,
                 IM_ARRAYSIZE(filters));
  }

  ImGui::Checkbox("False Color", &m_Proc.enableFalseColor);
  if (m_Proc.enableFalseColor) {
    const char *cms[] = {"Autumn", "Bone",   "Jet",  "Winter",
                         "Rainbow", "Ocean", "Summer", "Spring",
                         "Cool",    "HSV",   "Pink", "Hot"};
    ImGui::Combo("Colormap##pp", &m_Proc.colormap, cms, IM_ARRAYSIZE(cms));
  }

  if (!m_IsConnected)
    ImGui::EndDisabled();
}

void MainWindow::DrawHistogram() {
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::Checkbox("Histogram", &m_ShowHistogram);
  if (!m_ShowHistogram)
    return;

  ImVec2 size(ImGui::GetContentRegionAvail().x, 110.0f);
  ImGui::BeginChild("HistPanel", size, true, ImGuiWindowFlags_NoScrollbar);

  ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImVec2 avail = ImGui::GetContentRegionAvail();
  ImDrawList *dl = ImGui::GetWindowDrawList();

  dl->AddRectFilled(p0, ImVec2(p0.x + avail.x, p0.y + avail.y),
                    IM_COL32(18, 18, 18, 255));

  // B、G、R 三条曲线（注意 m_Hist 通道序为 BGR）
  const ImU32 colors[3] = {IM_COL32(90, 140, 255, 220),  // B
                           IM_COL32(90, 230, 120, 220),   // G
                           IM_COL32(255, 90, 90, 220)};   // R
  for (int c = 0; c < 3; ++c) {
    for (int i = 0; i < 255; ++i) {
      float x0 = p0.x + (i / 255.0f) * avail.x;
      float x1 = p0.x + ((i + 1) / 255.0f) * avail.x;
      float y0 = p0.y + avail.y * (1.0f - m_Hist[c][i]);
      float y1 = p0.y + avail.y * (1.0f - m_Hist[c][i + 1]);
      dl->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), colors[c], 1.0f);
    }
  }

  ImGui::EndChild();
}
