#pragma once
#include <opencv2/opencv.hpp>

// 预览后处理参数。每个阶段可独立开关，按固定顺序组成流水线。
struct ProcessSettings {
    // 亮度 / 对比度（线性：out = contrast * in + brightness）
    bool  enableBrightnessContrast = false;
    float contrast = 1.0f;   // alpha, 0..3
    int   brightness = 0;    // beta, -100..100

    // Gamma（幂曲线，经 LUT 实现）
    bool  enableGamma = false;
    float gamma = 1.0f;      // 0.1..3.0

    // 直方图拉伸（min-max 归一到全量程）
    bool  enableHistStretch = false;

    // LUT 色调曲线预设
    bool  enableLut = false;
    int   lutType = 0;       // 0 反相, 1 对数, 2 S 曲线

    // 去噪（轻量：高斯）
    bool  enableDenoise = false;
    int   denoiseKernel = 3; // 奇数, 3..15

    // 锐化（USM）
    bool  enableSharpen = false;
    float sharpenAmount = 1.0f; // 0..3

    // 通用滤镜
    bool  enableFilter = false;
    int   filterType = 0;    // 0 中值, 1 双边, 2 边缘(Laplacian), 3 浮雕

    // 伪彩（灰度 → colormap）
    bool  enableFalseColor = false;
    int   colormap = 2;      // 对应 cv::COLORMAP_*（2 = JET）
};

class ImageProcessor {
public:
    // 输入 BGR 8UC3，返回处理后的 BGR 8UC3（新 Mat）。
    // 未启用任何阶段时原样返回输入（浅引用）；启用的每个阶段都产生新 Mat，不改动输入。
    static cv::Mat Process(const cv::Mat& src, const ProcessSettings& s);
};
