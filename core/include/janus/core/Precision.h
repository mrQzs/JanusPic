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
// rgba 长度 ≥ width()*4)。写入端对超界值钳制到 [0,1]、NaN 归 0,再按位深
// 舍入。16-bit 值经 float 往返位级无损:f32 含隐藏位有 24 位有效精度,可精确
// 表示 ≤2^24 的整数,covers 0..65535(2^16-1)且除/乘 65535 的舍入余量充足。
// 契约:行级通道只处理两种**非预乘**工作格式(ARGB32/RGBA64);
// RGBA64_Premultiplied 仅作 QPainter 画布中转格式,进出中转由调用方
// convertToFormat 负责(16h),不进入行级读写。违反前置(格式/y 越界)即断言。
JANUS_CORE_API void readNormalizedRow(const QImage& image, int y, float* rgba);
JANUS_CORE_API void writeNormalizedRow(QImage& image, int y, const float* rgba);

// 行级 code value 读写:统一 0..65535 整数域(顺序/长度/前置同上),供
// 65536 级 LUT 直索引(设计 D3),免去「整数→float→整数索引」的往返与
// 舍入耦合。8-bit 图读出 v×257(求值点与 8-bit 路径重合:x=v×257/65535=v/255),
// 写回 qRound(c/257)——v×257 精确还原;16-bit 图原生直通。写入端钳 [0,65535]。
JANUS_CORE_API void readCodeValueRow(const QImage& image, int y, int* rgba);
JANUS_CORE_API void writeCodeValueRow(QImage& image, int y, const int* rgba);

// Returns true iff image has an alpha channel and at least one pixel has
// effective 8-bit display alpha < 255. Zero-allocation fast paths cover
// ARGB32/RGBA8888/RGBA64/Alpha8 so worker threads can precompute transparency.
JANUS_CORE_API bool imageHasNonOpaqueAlpha(const QImage& image);

}  // namespace janus::core
