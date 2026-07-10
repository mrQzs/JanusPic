#pragma once

// janus::imgkernel — 单尺度 Retinex/SSR(T11 片7,设计 §2.2⑤/§3)。
// 语义对齐旧 cv 路径:f=I+1(避 log(0))→ 大 σ 高斯 → log(f)−log(blur)
// → 全局(跨 3 通道)minmax 归一 0..255(cv::normalize NORM_MINMAX 同
// 口径)。大 σ 高斯**禁止直接卷积**,用 3 次迭代 box blur 近似(SVG 规范
// boxes-for-gauss 宽度公式),滑动窗口 O(1)/px 且窗口可大于图像;边界
// REFLECT_101(cv GaussianBlur 默认边界,设计门一审中④:边界暗带会被
// 全局 minmax 放大,必须对齐)。float 3 通道;alpha 原样保留。
// 入参 ARGB32,出参同格式;sigma 由引擎按 maxEdge/8+1 算好传入。

#include <QImage>

namespace janus::imgkernel {

QImage ssr(const QImage& argb32, double sigma);

}  // namespace janus::imgkernel
