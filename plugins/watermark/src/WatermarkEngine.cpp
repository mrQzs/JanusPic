#include "WatermarkEngine.h"

#include "janus/core/Precision.h"   // 16h:高位深底图判定(设计 D8)

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QTransform>

namespace watermark {

namespace {

// 九宫格锚点左上角 + offset → 水印在 base 中的左上角坐标。
QPoint anchorTopLeft(const QSize& base, const QSize& mark, const Placement& p) {
    int x = 0, y = 0;
    const int m = qMax(0, p.margin);   // 边缘侧向内缩,居中轴不动
    switch (p.anchor) {
    case Anchor::TopLeft:     case Anchor::MiddleLeft:  case Anchor::BottomLeft:   x = m; break;
    case Anchor::TopCenter:   case Anchor::Center:      case Anchor::BottomCenter: x = (base.width() - mark.width()) / 2; break;
    case Anchor::TopRight:    case Anchor::MiddleRight:  case Anchor::BottomRight:  x = base.width() - mark.width() - m; break;
    }
    switch (p.anchor) {
    case Anchor::TopLeft:     case Anchor::TopCenter:    case Anchor::TopRight:     y = m; break;
    case Anchor::MiddleLeft:  case Anchor::Center:       case Anchor::MiddleRight:  y = (base.height() - mark.height()) / 2; break;
    case Anchor::BottomLeft:  case Anchor::BottomCenter: case Anchor::BottomRight:  y = base.height() - mark.height() - m; break;
    }
    return QPoint(x, y) + p.offset;
}

// 把 mark（已含自身 alpha）按 placement 画到 painter；tile 时平铺整图。
void paintMark(QPainter& painter, const QSize& base, const QImage& mark,
               const Placement& p) {
    painter.setOpacity(qBound(0.0, p.opacity, 1.0));
    if (p.tile) {
        const int stepX = mark.width() + qMax(0, p.tileGap);
        const int stepY = mark.height() + qMax(0, p.tileGap);
        if (stepX <= 0 || stepY <= 0) return;
        // offset 作为相位偏移：起点取 offset 对 step 取模，再回退一格保证
        // 左/上边缘仍被覆盖（Codex review P2）。
        auto phaseStart = [](int offset, int step) {
            int s = offset % step;
            if (s > 0) s -= step;
            return s;
        };
        for (int y = phaseStart(p.offset.y(), stepY); y < base.height(); y += stepY)
            for (int x = phaseStart(p.offset.x(), stepX); x < base.width(); x += stepX)
                painter.drawImage(QPoint(x, y), mark);
    } else {
        painter.drawImage(anchorTopLeft(base, mark.size(), p), mark);
    }
}

}  // namespace

QImage applyImageWatermark(const QImage& base, const QImage& mark, const Placement& p) {
    if (base.isNull()) return {};
    if (mark.isNull()) return base;
    QImage stamp = mark.convertToFormat(QImage::Format_ARGB32);
    // 旋转:预先把水印图绕中心旋出新图(单点与平铺共用)。
    const int deg = qBound(-90, p.rotationDeg, 90);
    if (deg != 0)
        stamp = stamp.transformed(QTransform().rotate(deg),
                                  Qt::SmoothTransformation);
    // 16h(设计 D8):高位深底图经 RGBA64_Premultiplied 画布中转——QPainter
    // 64-bit 快路径,合成在 16-bit 域执行,底图未覆盖区精度保留,出口转回
    // 非预乘工作格式(16a 契约:premul 仅作画布中转)。水印素材保持 8-bit
    // (内容语义即 8-bit)。保真边界(Codex 16h 复核):不透明像素
    // (a=65535)预乘往返位级无损;半透明像素 unpremul 舍入误差随 1/alpha
    // 放大(a≈50% 约 ±1LSB,低 alpha 可显著漂移)——半透明底图未覆盖区
    // 不承诺位级保真;照片底图通常全不透明,取舍可接受。8-bit 路径不动。
    const bool deep = janus::core::isDeepColor(base);
    QImage out = base.convertToFormat(deep ? QImage::Format_RGBA64_Premultiplied
                                           : QImage::Format_ARGB32);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    paintMark(painter, out.size(), stamp, p);
    painter.end();
    return deep ? out.convertToFormat(QImage::Format_RGBA64) : out;
}

QImage applyTextWatermark(const QImage& base, const TextStyle& style, const Placement& p) {
    if (base.isNull()) return {};
    if (style.text.isEmpty()) return base;

    // 文字先渲染到透明小图（含描边/阴影），再当作图片水印合成，复用定位/平铺/不透明度。
    const QFontMetrics fm(style.font);
    const QRect textRect = fm.boundingRect(style.text);
    int pad = qMax(style.strokeWidth, style.shadow
                       ? qMax(qAbs(style.shadowOffset.x()), qAbs(style.shadowOffset.y()))
                       : 0) + 2;
    // 底板留白:约 1/3 字高,保证圆角底板包住文字。
    if (style.backplate) pad += qMax(3, fm.height() / 3);
    const QSize markSize(textRect.width() + 2 * pad, fm.height() + 2 * pad);
    if (markSize.isEmpty()) return base;

    QImage mark(markSize, QImage::Format_ARGB32);
    mark.fill(Qt::transparent);
    {
        QPainter tp(&mark);
        tp.setRenderHint(QPainter::Antialiasing, true);
        tp.setRenderHint(QPainter::TextAntialiasing, true);
        const QPointF baseline(pad - textRect.left(), pad + fm.ascent());

        QPainterPath path;
        path.addText(baseline, style.font, style.text);

        if (style.backplate) {
            const qreal radius = qMax(3, fm.height() / 4);
            tp.setPen(Qt::NoPen);
            tp.setBrush(style.backplateColor);
            tp.drawRoundedRect(QRectF(QPointF(0, 0), QSizeF(markSize)),
                               radius, radius);
        }
        if (style.shadow) {
            QPainterPath shadowPath;
            shadowPath.addText(baseline + QPointF(style.shadowOffset), style.font, style.text);
            tp.fillPath(shadowPath, style.shadowColor);
        }
        if (style.strokeWidth > 0) {
            QPen pen(style.strokeColor);
            pen.setWidth(style.strokeWidth);
            pen.setJoinStyle(Qt::RoundJoin);
            tp.strokePath(path, pen);
        }
        tp.fillPath(path, style.color);
    }

    Placement imgPlacement = p;
    return applyImageWatermark(base, mark, imgPlacement);
}

}  // namespace watermark
