#pragma once

#include <QImage>
#include <QRect>

// P15 马赛克涂抹引擎：对矩形区域施加遮蔽效果，纯函数（纯 Qt，无外部依赖）。
// 三风格：像素块（cell 内取均值）、高斯模糊（3 趟箱式近似）、黑块（纯黑填充）。
namespace mosaic {

enum class Style { PixelBlock, GaussianBlur, BlackBlock };

// 对 src 的 rect 区域施加 style 效果，返回新图（区域外原样保留，alpha 保持）。
// strength：像素块的 cell 边长 / 模糊半径（钳制 ≥1）。rect 与图像取交集；
// 交集为空或 src 为空返回 src 的拷贝（空图返回空图）。
QImage applyRegion(const QImage& src, const QRect& rect, Style style, int strength);

}  // namespace mosaic
