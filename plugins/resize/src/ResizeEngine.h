#pragma once

#include <QImage>
#include <QSize>

// P12 缩放引擎：纯函数。OpenCV cv::resize 提供最近邻/双线性/双三次/Lanczos4；
// 无 OpenCV 构建降级为 Qt scaled（Nearest→Fast，其余→Smooth）。
// （Mitchell 核 OpenCV 无内置实现，暂缓——见 PRD 切片 17 备注。）
namespace resize_engine {

enum class Algorithm { Nearest, Bilinear, Bicubic, Lanczos };

// 目标尺寸缩放；src 为空或 target 任一边 <1 时返回空图。
QImage resize(const QImage& src, const QSize& target, Algorithm algo);

// 按百分比换算目标尺寸（四舍五入，钳制每边 ≥1）；percent<=0 返回无效尺寸。
QSize scaledSize(const QSize& src, double percent);

// 本构建是否由 OpenCV 提供插值核（false = Qt 降级路径）。
bool openCvBacked() noexcept;

}  // namespace resize_engine
