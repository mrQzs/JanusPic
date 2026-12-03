#pragma once

#include "janus/plugin/IAutoEnhanceService.h"

#include <QImage>

// P14 自动色彩增强引擎：一键白平衡/对比/Gamma，三策略可选。
// - GrayWorld：灰世界假设白平衡（纯 Qt）。
// - Retinex：单尺度 Retinex（log 域局部对比，夜拍/逆光）。
// - Clahe：LAB L 通道限制对比度自适应直方图均衡（老照片）。
// T11:Retinex/Clahe 由 janus::imgkernel 自研提供(OpenCV 退场),
// 三策略全配置可用。
namespace auto_enhance {

using Strategy = janus::plugin::IAutoEnhanceService::Strategy;

// 应用增强；src 为空返回空图；alpha 保持。
QImage enhance(const QImage& src, Strategy strategy);

// 本构建是否支持该策略(T11 起恒真;探针保留防调用方接口面变动)。
bool strategyAvailable(Strategy strategy) noexcept;

}  // namespace auto_enhance
