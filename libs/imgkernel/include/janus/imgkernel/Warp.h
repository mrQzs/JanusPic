#pragma once

// janus::imgkernel — 任意角旋转核(T11 片4,设计 §2.2②/§3)。
// 复刻旧 cv::warpAffine(getRotationMatrix2D(center, -degrees) + expand
// 平移,INTER_LANCZOS4,BORDER_CONSTANT 全透明)的逆映射采样:
//   正向 dst = A·(src−center) + center + shift,A=[c,−s;s,c](c/s 取
//   degrees 弧度,对外顺时针为正的既有约定由此矩阵承载);
//   逆向 src = Aᵀ·(dst−center−shift) + center。
// 8×8 Lanczos4 可分离外积权重,32 相位 LUT(cv INTER_BITS=5 同粒度,
// 每相位归一);界外 tap 贡献常量 0(全透明,权重不重归一——透明边缘
// 渐隐与旧 warpAffine 一致)。非预乘直插值(既有取舍:透明边缘晕染
// 语义不变);入参 ARGB32 或 RGBA64(引擎负责格式分派),出参同格式。
// dsize/center/shift 由引擎算好传入(expandCanvas 尺寸公式留在引擎)。
// T12:输出行块并行(像素纯 gather 行间零依赖),并行与串行逐位一致;
// workers:0=auto(硬件并发+护栏)、1=串行、≥2=显式条带数(测试/限流)。

#include <QImage>
#include <QPointF>
#include <QSize>

namespace janus::imgkernel {

QImage rotateLanczos(const QImage& straight, double degrees,
                     const QSize& dsize, const QPointF& center,
                     const QPointF& shift, int workers = 0);

}  // namespace janus::imgkernel
