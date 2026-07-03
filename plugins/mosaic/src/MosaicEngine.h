#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QRect>
#include <QVector>

// P15 马赛克涂抹引擎：对矩形/椭圆区域施加遮蔽效果，纯函数（纯 Qt）。
// 五方式：像素块（cell 均值）、高斯模糊（3 趟箱式近似）、黑块、纯色
// （可配色）、磨砂（坐标哈希随机位移采样,毛玻璃颗粒）。支持边缘羽化
// （0-40,效果与原图按边缘距离渐变混合）。
namespace mosaic {

enum class Style { PixelBlock, GaussianBlur, BlackBlock, SolidColor, Frost };
enum class Shape { Rect, Ellipse, Brush };

// 单区域规格(P15 扩容:形状/纯色/羽化;C3 画笔)。
struct RegionSpec {
    QRect  rect;
    Shape  shape      = Shape::Rect;
    Style  style      = Style::PixelBlock;
    int    strength   = 12;               // 块大小/模糊半径/位移半径
    int    feather    = 0;                // 0..40 边缘羽化(像素)
    QColor solidColor = Qt::black;        // SolidColor 用
    // C3 Brush:折线笔画(像素坐标)+ 笔刷半径。Brush 时 rect 被忽略,
    // 效果区取笔画包围盒外扩(半径+羽化);单点笔画画圆斑。
    QVector<QPointF> stroke;
    int    brushRadius = 16;              // ≥1
};

// 对 src 的 rect 区域施加 style 效果，返回新图（区域外原样保留，alpha 保持）。
// strength：像素块的 cell 边长 / 模糊半径（钳制 ≥1）。rect 与图像取交集；
// 交集为空或 src 为空返回 src 的拷贝（空图返回空图）。
QImage applyRegion(const QImage& src, const QRect& rect, Style style, int strength);

// 全规格版本:椭圆遮罩/羽化/纯色可配。
QImage applyRegionSpec(const QImage& src, const RegionSpec& spec);

}  // namespace mosaic
