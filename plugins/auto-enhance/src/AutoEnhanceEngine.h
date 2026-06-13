#pragma once

#include <QImage>

// P14 自动色彩增强引擎：一键白平衡/对比/Gamma，三策略可选。
// - GrayWorld：灰世界假设白平衡（纯 Qt，始终可用）。
// - Retinex：单尺度 Retinex（log 域局部对比，夜拍/逆光），需 OpenCV。
// - Clahe：LAB L 通道限制对比度自适应直方图均衡（老照片），需 OpenCV。
namespace auto_enhance {

enum class Strategy { GrayWorld, Retinex, Clahe };

// 应用增强；src 为空返回空图；alpha 保持。策略不可用（无 OpenCV）时返回空图。
QImage enhance(const QImage& src, Strategy strategy);

// 本构建是否支持该策略（GrayWorld 恒真；Retinex/Clahe 依赖 OpenCV）。
bool strategyAvailable(Strategy strategy) noexcept;

}  // namespace auto_enhance
