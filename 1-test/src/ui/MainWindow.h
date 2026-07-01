#pragma once
#include "UIWindow.h"
#include "device/Camera.h"
#include "processing/ImageProcessor.h"
#include <atomic>
#include <future>
#include <mutex>

struct ImVec2;
struct ImDrawList;

class MainWindow : public UIWindow {
public:
  MainWindow();
  ~MainWindow() override = default;

  void OnImGuiRender() override;

private:
  // ---- 子渲染函数 ----
  void DrawPreviewArea();
  void DrawMockScene(ImDrawList* drawList, ImVec2 p0, ImVec2 p1);
  void DrawOSD(ImDrawList* drawList, ImVec2 p0, ImVec2 p1);
  void DrawRecordingIndicator(ImDrawList* drawList, ImVec2 p0);
  void DrawFlashEffect(ImDrawList* drawList, ImVec2 p0, ImVec2 p1);
  void DrawControlPanel();
  void DrawDeviceSection();
  void DrawImageAdjustments();
  void DrawResolutionSettings();
  void DrawActionButtons();
  void DrawPostProcessing();
  void DrawHistogram();
  void DrawStatus();

  // 参数持久化
  void SaveSettings();
  void LoadSettings();
  void ApplyCameraSettings(); // 把已加载的相机参数下发到设备（需已连接）

  void UpdatePreviewTexture();

  void RequestConnect();
  void RequestDisconnect();

  void InitCameraParamsFromDevice();
  void RefreshDevices(); // 枚举真实设备填充下拉

  // 相机连接
  bool m_IsConnected = false;
  int m_SelectedDevice = 0;
  std::vector<std::string> m_DeviceNames; // 真实枚举的设备名
  bool m_DeviceLostMsg = false;           // 断线提示

  // 曝光（微秒）
  bool m_AutoExposure = true;
  unsigned m_ExposureUs = 10000;
  unsigned m_ExpMin = 100, m_ExpMax = 1000000, m_ExpDef = 10000;

  // 增益（百分比，100=1x）
  int m_Gain = 100;
  int m_GainMin = 100, m_GainMax = 100, m_GainDef = 100;

  // 白平衡（色温/色调）
  int m_Temp = 6503, m_Tint = 1000;
  Camera::ParamRange m_TempRange{2000, 15000, 6503};
  Camera::ParamRange m_TintRange{200, 2500, 1000};

  // 翻转 / 旋转
  bool m_HFlip = false, m_VFlip = false;
  int m_Rotate = 0; // 0/90/180/270

  // ROI 感兴趣区（像素；全 0 = 全画幅）
  int m_RoiX = 0, m_RoiY = 0, m_RoiW = 0, m_RoiH = 0;

  // 触发模式：0 视频流, 1 软件触发, 2 外部触发
  int m_TriggerMode = 0;

  // 拍照格式
  int m_PhotoFormat = 0; // 0 PNG, 1 JPG, 2 BMP
  int m_JpgQuality = 95;

  // 分辨率（设备预设档位，连接后从相机枚举）
  int m_SelectedResolution = 0;
  std::vector<std::string> m_ResLabels;

  // 速度档位（帧率相关）
  int m_Speed = 0;
  int m_MaxSpeed = 0;

  // 预览后处理参数
  ProcessSettings m_Proc;

  std::mutex m_ProcMutex;
  ProcessSettings m_ProcShared;

  bool m_ShowHistogram = true;
  float m_Hist[3][256] = {};

  // 录像状态
  bool m_IsRecording = false;
  double m_RecordStartTime = 0.0; // 本次录制起始时刻 (ImGui::GetTime)

  // 拍照快门闪光（秒）
  float m_FlashTimer = 0.0f;

  // 真实预览纹理
  unsigned int m_RealTextureID = 0;
  int m_TexW = 0; // 当前纹理尺寸，用于判断是重建还是局部更新
  int m_TexH = 0;
  unsigned long long m_LastFrameSeq = 0; // 上次上传的帧序号，避免重复上传同一帧

  // 预览视图变换：在 fit 适配基础上叠加用户缩放与平移
  float m_ViewZoom = 1.0f;  // 1.0 = 适配填充；>1 放大
  float m_ViewOffX = 0.0f;  // 图像中心相对预览区中心的像素偏移
  float m_ViewOffY = 0.0f;

  // 相机设备
  Camera m_Camera;

  // 连接状态机（原子，UI 线程读、后台任务写）
  enum class ConnState { Disconnected, Connecting, Connected, Disconnecting };
  std::atomic<ConnState> m_ConnState{ConnState::Disconnected};

  std::future<void> m_ConnTask;
};
