#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPoint>
#include <QString>

// P16 水印引擎：文字 / 图片两种水印源，九宫格定位 + 偏移、不透明度、平铺。
// 纯函数（QPainter 合成），可被批处理经 IWatermarkService 复用。
namespace watermark {

enum class Anchor {
    TopLeft, TopCenter, TopRight,
    MiddleLeft, Center, MiddleRight,
    BottomLeft, BottomCenter, BottomRight,
};

// 定位与混合参数。pos = 九宫格锚点左上角 + offset（正向右/下）。
struct Placement {
    Anchor anchor  = Anchor::BottomRight;
    QPoint offset;                 // 自锚点的像素偏移
    double opacity = 1.0;          // 0..1
    bool   tile    = false;        // 平铺覆盖整图
    int    tileGap = 0;            // 平铺间距（额外像素）
    int    rotationDeg = 0;        // 旋转 -90..90（绕水印中心，设计 P16）
    int    margin = 0;             // 锚点内缩边距（像素；居中轴不受影响）
};

// 文字水印样式：字体、颜色、描边、阴影、底板（设计效果四选一，可组合）。
struct TextStyle {
    QString text;
    QFont   font;
    QColor  color       = Qt::white;
    int     strokeWidth = 0;
    QColor  strokeColor = Qt::black;
    bool    shadow      = false;
    QPoint  shadowOffset{2, 2};
    QColor  shadowColor = QColor(0, 0, 0, 160);
    bool    backplate   = false;                    // 圆角半透明底板
    QColor  backplateColor = QColor(0, 0, 0, 110);
};

// 把 mark 合成到 base，返回新图；base 或 mark 为空返回 base 的拷贝。
QImage applyImageWatermark(const QImage& base, const QImage& mark, const Placement& p);

// 把文字渲染为水印合成到 base；base 为空或 text 为空返回 base 的拷贝。
QImage applyTextWatermark(const QImage& base, const TextStyle& style, const Placement& p);

}  // namespace watermark
