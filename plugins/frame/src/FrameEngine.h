#pragma once

#include <QColor>
#include <QImage>
#include <QString>

// P18 加边框相框引擎：四边独立宽度、纯色/渐变填充、底边可嵌入 EXIF 文字。
// 纯函数（QPainter）。Polaroid 风格 = 四窄边 + 厚底边（由调用方设宽度实现）。
namespace frame {

enum class Fill { Solid, VerticalGradient };

struct Spec {
    int    left = 0, top = 0, right = 0, bottom = 0;   // 各边宽度（像素）
    Fill   fill = Fill::Solid;
    QColor color = Qt::white;          // Solid 用；渐变用作起色
    QColor color2 = QColor(200, 200, 200);  // VerticalGradient 终色
    QString caption;                   // 嵌入底边的文字（如相机型号 + 光圈快门 ISO）
    QColor  captionColor = QColor(60, 60, 60);
};

// 返回带边框的新图（画布按四边宽度扩张，原图居中合成）；src 为空返回空图；
// 四边全 0 返回原图拷贝。
QImage apply(const QImage& src, const Spec& spec);

}  // namespace frame
