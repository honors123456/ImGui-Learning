# ImGui 相机控制软件

基于 **Dear ImGui + OpenGL** 的桌面相机控制上位机,驱动 **ToupTek(toupcam)工业相机**,提供实时预览、参数调节、拍照录像与 OpenCV 图像后处理。面向 Windows / MSVC,CMake 构建。

![界面截图](docs/screenshot.png)

> 真机运行(2048×2048 @ 42 FPS):左侧控制面板,右侧预览开启伪彩(Jet)+ OSD 叠层,底部实时直方图。

## 技术栈

- **UI**:Dear ImGui(GLFW + OpenGL3 后端)
- **相机**:toupcam SDK(拉模式 + 回调)
- **图像**:OpenCV(`cv::Mat` 处理 + `VideoWriter` 录像)
- **构建**:CMake

## 目录结构

```
imgui_Test/
├── 1-test/                 # 主工程
│   ├── src/
│   │   ├── device/Camera.*         # 相机 I/O:连接/取流/参数/录像
│   │   ├── processing/ImageProcessor.*  # OpenCV 后处理流水线（纯函数）
│   │   ├── ui/MainWindow.*         # ImGui 界面、交互、纹理上传
│   │   ├── App.*  main.cpp
│   │   └── ...
│   └── CMakeLists.txt
├── imgui/                  # Dear ImGui 源码
├── include/               # GLFW / glad / glm / KHR / toupcam.h
└── lib/                   # glfw3.lib / toupcam.lib / opengl32.dll ...
```

## 架构（三层，职责分离）

| 层 | 模块 | 职责 |
|---|---|---|
| 设备 | `Camera` | 相机 I/O：连接、取流、参数、录像 |
| 处理 | `ImageProcessor` | OpenCV 后处理，纯函数、无副作用 |
| 界面 | `MainWindow` | ImGui 布局、交互、`cv::Mat` → GL 纹理上传 |

### 设计亮点

- **帧驱动预览**：相机回调线程产帧（单帧"信箱"，最新覆盖）；UI 线程按帧序号**仅在有新帧时**上传 GPU，与刷新率解耦、零多余拷贝。
- **异步连接**：`Open/Close` 放后台线程 + 原子状态机，UI 全程不卡顿。
- **录像不丢帧**：回调只入队，独立写线程做 CFR（恒定帧率）对齐 + 后处理（所见即所录），队列满时有丢帧兜底。
- **线程安全**：`cv::Mat` 引用计数 + 互斥锁；跨线程参数用快照发布；成员析构顺序保证写线程不悬垂。

## 功能

- **设备**：真实枚举、异步连接、热插拔断线检测
- **成像**：曝光（自动/手动）、增益、白平衡（一键/手动色温色调）、翻转/旋转、分辨率档位/速度、ROI、触发模式
- **预览**：滚轮缩放 / 拖拽平移 / 双击复位、OSD 叠层、实时 RGB 直方图
- **后处理**（预览与录像一致）：Gamma / LUT / 伪彩 / 直方图拉伸 / 锐化 / 去噪 / 滤镜
- **输出**：拍照（PNG/JPG/BMP，含后处理）、录像（CFR `.avi`）、参数持久化（`settings.ini`）

## 构建

### 依赖

- Visual Studio 2022（MSVC，x64）
- CMake ≥ 3.16
- **OpenCV 4.4.0**，默认路径写死为 `E:\opencv\build`（如不同请改 `1-test/CMakeLists.txt` 的 `OPENCV_DIR`）
- **toupcam SDK**：`include/toupcam.h`、`lib/toupcam.lib`、运行期 `toupcam.dll`

### 步骤

```bash
cd 1-test
cmake -S . -B build
cmake --build build --config Release
```

可执行文件输出到 `1-test/bin/`。**首次运行前**需把运行期 DLL 放到 `bin/`：
`toupcam.dll`、`opencv_world440.dll`（Release）/`opencv_world440d.dll`（Debug）、`opengl32.dll` 等。

> 提示：Debug 版 OpenCV 明显偏慢，开后处理时预览会卡；实时预览请用 **Release** 构建。

## 已知约束

- OpenCV 路径与版本写死（`E:\opencv` / 4.4.0）。
- `build/`、`bin/` 已被 `.gitignore` 排除（含超过 GitHub 100MB 限制的大 DLL），需本地自备。
- 旋转 / ROI / 触发模式等逻辑已实现，但各机型 SDK 行为有差异，**建议接真机验证**。
