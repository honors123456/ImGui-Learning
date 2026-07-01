#include "ImageProcessor.h"
#include <cmath>
#include <functional>

// 构建 1x256 的 8 位查找表
static cv::Mat MakeLut(const std::function<double(int)>& f) {
    cv::Mat lut(1, 256, CV_8U);
    uchar* p = lut.ptr();
    for (int i = 0; i < 256; ++i)
        p[i] = cv::saturate_cast<uchar>(f(i));
    return lut;
}

cv::Mat ImageProcessor::Process(const cv::Mat& src, const ProcessSettings& s) {
    if (src.empty())
        return src;

    // img 起初是输入的浅引用；每个启用阶段都赋新 Mat，绝不原地改到输入
    cv::Mat img = src;

    // 1. 亮度 / 对比度（线性）
    if (s.enableBrightnessContrast) {
        cv::Mat t;
        img.convertTo(t, -1, s.contrast, s.brightness);
        img = t;
    }

    // 2. Gamma（LUT）
    if (s.enableGamma && s.gamma > 0.0f) {
        const double inv = 1.0 / s.gamma;
        cv::Mat lut = MakeLut([inv](int i) {
            return std::pow(i / 255.0, inv) * 255.0;
        });
        cv::Mat t;
        cv::LUT(img, lut, t);
        img = t;
    }

    // 3. 直方图拉伸（min-max 归一）
    if (s.enableHistStretch) {
        cv::Mat t;
        cv::normalize(img, t, 0, 255, cv::NORM_MINMAX);
        img = t;
    }

    // 4. LUT 色调曲线预设
    if (s.enableLut) {
        cv::Mat lut = MakeLut([&s](int i) -> double {
            switch (s.lutType) {
            case 0: return 255.0 - i;                                    // 反相
            case 1: return std::log(1.0 + i) / std::log(256.0) * 255.0;  // 对数
            default: {                                                   // S 曲线
                double x = i / 255.0;
                return 1.0 / (1.0 + std::exp(-10.0 * (x - 0.5))) * 255.0;
            }
            }
        });
        cv::Mat t;
        cv::LUT(img, lut, t);
        img = t;
    }

    // 5. 去噪（轻量：高斯）
    if (s.enableDenoise) {
        int k = s.denoiseKernel | 1; // 强制奇数
        if (k < 3) k = 3;
        cv::Mat t;
        cv::GaussianBlur(img, t, cv::Size(k, k), 0);
        img = t;
    }

    // 6. 锐化（USM：原图 + amount*(原图 - 模糊)）
    if (s.enableSharpen) {
        cv::Mat blur, t;
        cv::GaussianBlur(img, blur, cv::Size(0, 0), 3.0);
        cv::addWeighted(img, 1.0 + s.sharpenAmount, blur, -(double)s.sharpenAmount,
                        0.0, t);
        img = t;
    }

    // 7. 通用滤镜
    if (s.enableFilter) {
        cv::Mat t;
        switch (s.filterType) {
        case 0:
            cv::medianBlur(img, t, 5);
            break;
        case 1:
            cv::bilateralFilter(img, t, 9, 75, 75);
            break;
        case 2: { // 边缘（Laplacian）
            cv::Mat lap;
            cv::Laplacian(img, lap, CV_16S, 3);
            cv::convertScaleAbs(lap, t);
            break;
        }
        case 3: { // 浮雕
            cv::Mat k = (cv::Mat_<float>(3, 3) << -2, -1, 0, -1, 1, 1, 0, 1, 2);
            cv::filter2D(img, t, -1, k);
            break;
        }
        default:
            t = img;
            break;
        }
        img = t;
    }

    // 8. 伪彩（灰度 → colormap）
    if (s.enableFalseColor) {
        cv::Mat gray, cm;
        cv::cvtColor(img, gray, cv::COLOR_BGR2GRAY);
        cv::applyColorMap(gray, cm, s.colormap);
        img = cm;
    }

    return img;
}
