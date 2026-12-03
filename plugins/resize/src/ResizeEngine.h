#pragma once

#include "janus/plugin/IResizeService.h"

#include <QImage>
#include <QSize>

// P12 缩放引擎：纯函数。T11:插值核由 janus::imgkernel 提供(四档语义
// 对齐旧 cv::resize),OpenCV 退场,全配置同一实现无降级档。
namespace resize_engine {

using Algorithm = janus::plugin::IResizeService::Algorithm;

// 目标尺寸缩放；src 为空或 target 任一边 <1 时返回空图。
QImage resize(const QImage& src, const QSize& target, Algorithm algo);

// 按百分比换算目标尺寸（四舍五入，钳制每边 ≥1）；percent<=0 返回无效尺寸。
QSize scaledSize(const QSize& src, double percent);

}  // namespace resize_engine
