#pragma once

// janus::imgkernel — CLAHE(T11 片6,设计 §2.2④/§3)。
// 语义对齐旧 cv 路径(BGR→Lab → createCLAHE(clip, tiles) 作用 L 通道
// → Lab→BGR):sRGB↔Lab 用 D65 float 精确公式(不复刻 cv 的 8U 量化
// 表,视觉等价由 tAlgoParity 验),L 量化 256 bin;clip 阈
// max(1, clipLimit·tileArea/256),裁剪量均匀回填;tile CDF LUT 后按
// 像素在 tile 中心网格上的双线性混合 4 邻 LUT;非整除边缘 REFLECT_101
// 扩到整 tile(cv copyMakeBorder 同思路)。a/b 通道原样回写,alpha
// 原样保留(引擎侧另有回贴,库内不丢)。入参 ARGB32,出参同格式。

#include <QImage>
#include <QSize>

namespace janus::imgkernel {

QImage claheLab(const QImage& argb32, double clipLimit, const QSize& tiles);

}  // namespace janus::imgkernel
