#include "FrameEngine.h"

#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>

namespace frame {

QImage apply(const QImage& src, const Spec& spec) {
    if (src.isNull()) return {};
    const int l = qMax(0, spec.left), t = qMax(0, spec.top);
    const int r = qMax(0, spec.right), b = qMax(0, spec.bottom);
    if (l == 0 && t == 0 && r == 0 && b == 0) return src;

    const QImage in = src.convertToFormat(QImage::Format_ARGB32);
    QImage out(in.width() + l + r, in.height() + t + b, QImage::Format_ARGB32);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, false);

    // 边框背景：纯色或竖向渐变（覆盖整张画布，原图随后盖在中间）。
    if (spec.fill == Fill::VerticalGradient) {
        QLinearGradient g(0, 0, 0, out.height());
        g.setColorAt(0.0, spec.color);
        g.setColorAt(1.0, spec.color2);
        p.fillRect(out.rect(), g);
    } else {
        p.fillRect(out.rect(), spec.color);
    }

    p.drawImage(QPoint(l, t), in);   // 原图居中（按四边偏移）

    // 底边文字（EXIF 摘要）：垂直居中于底边带，水平居中。
    if (!spec.caption.isEmpty() && b > 0) {
        p.setPen(spec.captionColor);
        QFont f = QGuiApplication::font();
        f.setPointSize(qMax(7, qMin(b - 4, 18)));
        p.setFont(f);
        const QRect bottomBand(0, out.height() - b, out.width(), b);
        p.drawText(bottomBand, Qt::AlignCenter, spec.caption);
    }

    p.end();
    return out;
}

}  // namespace frame
