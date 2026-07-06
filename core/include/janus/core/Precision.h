#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>

namespace janus::core {

// A1 16-bit 精度管线(16a):内核精度工具。
// 编辑链两种工作格式:8-bit 源 → Format_ARGB32(现状路径),高位深源 →
// Format_RGBA64。引擎遵循「归一化浮点数学在中间、位深适配在两端」,行级
// 读写是 16-bit 路径唯一的像素通道(禁 QRgb/scanLine<QRgb> 直访 64 位数据)。
// 命名与位深解耦(设计护栏):将来浮点图(Format_RGBA32FPx4)进同一判定,
// 仅扩 workingFormatFor 的映射,签名不变。

// 源是否为高位深(任一通道 >8bpc:16-bit 整数或半精度/单精度浮点格式)。
// 空图返回 false。
JANUS_CORE_API bool isDeepColor(const QImage& image);

// 编辑链工作格式:高位深源 → Format_RGBA64,其余(含空图)→ Format_ARGB32。
JANUS_CORE_API QImage::Format workingFormatFor(const QImage& source);

// 转换到工作格式;已是工作格式或空图时原样返回(隐式共享,零拷贝)。
JANUS_CORE_API QImage toWorkingFormat(const QImage& source);

// 行级归一化读写:工作格式一行 ↔ float RGBA [0,1](非预乘,顺序 R,G,B,A,
// rgba 长度 ≥ width()*4)。写入端对超界值钳制到 [0,1] 后按位深舍入;
// 16-bit 值经 float 往返位级无损(f32 尾数 24 位 > 16 位)。
// 前置:image 为 ARGB32 或 RGBA64 且 0 <= y < height(),违反即断言。
JANUS_CORE_API void readNormalizedRow(const QImage& image, int y, float* rgba);
JANUS_CORE_API void writeNormalizedRow(QImage& image, int y, const float* rgba);

}  // namespace janus::core
