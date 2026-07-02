#pragma once

#include <QColor>
#include <QImage>
#include <QString>

// P18 加边框相框引擎：四边独立宽度、纯色/渐变填充、底边可嵌入 EXIF 文字。
// 纯函数（QPainter）。Polaroid 风格 = 四窄边 + 厚底边（由调用方设宽度实现）。
namespace frame {

enum class Fill { Solid, VerticalGradient };

// 设计 P18 六样式:无/纯色/细线(内描边)/拍立得(厚底)/胶片(齿孔)/浮影(仅投影)。
enum class Look { None, Solid, Thin, Polaroid, Film, Shadow };

// EXIF 卡布局:精简(单行)/详细(双行,含镜头)/徽标(双色徽标+单行)。
enum class ExifLayout { Compact, Detailed, Badge };

struct Spec {
    int    left = 0, top = 0, right = 0, bottom = 0;   // 各边宽度（像素）
    Fill   fill = Fill::Solid;
    QColor color = Qt::white;          // Solid 用；渐变用作起色
    QColor color2 = QColor(200, 200, 200);  // VerticalGradient 终色
    QString caption;                   // 嵌入底边的文字（如相机型号 + 光圈快门 ISO）
    QColor  captionColor = QColor(60, 60, 60);
    // ---- P18 扩容 ----
    Look   look = Look::Solid;
    int    cornerRadius = 0;           // 0..40 输出圆角(alpha 裁切)
    int    shadowStrength = 0;         // 0..100 投影(Shadow 样式或叠加)
    ExifLayout exifLayout = ExifLayout::Compact;
    QString captionLine2;              // Detailed 第二行(镜头等)
};

// 返回带边框的新图（画布按四边宽度扩张，原图居中合成）；src 为空返回空图；
// 四边全 0 返回原图拷贝。
QImage apply(const QImage& src, const Spec& spec);

}  // namespace frame
