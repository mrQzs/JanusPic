#include "FrameEngine.h"

#include "janus/core/Precision.h"   // 16h:高位深画布中转(设计 D8)

#include <QGuiApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

namespace frame {

namespace {

// 16h:画布格式跟随源位深——deep 用 RGBA64_Premultiplied(QPainter 64-bit
// 快路径,合成 16-bit 域),8-bit 维持 ARGB32;出口统一由 apply() 转回。
// 保真边界:不透明像素预乘往返位级无损;半透明像素 unpremul 舍入随
// 1/alpha 放大,不承诺位级保真(照片源通常全不透明)。
QImage::Format canvasFormatFor(const QImage& img) {
    return janus::core::isDeepColor(img)
        ? QImage::Format_RGBA64_Premultiplied
        : QImage::Format_ARGB32;
}

// 输出圆角:按 radius 对整图 alpha 裁切。
QImage roundClip(const QImage& img, int radius) {
    if (radius <= 0) return img;
    QImage out(img.size(), canvasFormatFor(img));
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(img.rect()), radius, radius);
    p.setClipPath(path);
    p.drawImage(0, 0, img);
    p.end();
    return out;
}

// 软投影:透明画布扩 pad,多层递减 alpha 圆角矩形近似高斯影,再叠图。
QImage withShadow(const QImage& img, int strength, int cornerRadius) {
    if (strength <= 0) return img;
    const int pad = qMax(6, strength / 3);           // 影半径按强度
    QImage out(img.width() + pad * 2, img.height() + pad * 2 + pad / 2,
               canvasFormatFor(img));
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    const int layers = 8;
    // 峰值语义:每层等 alpha,中心 8 层叠合成 1-(1-a)^8 ≈ maxAlpha
    // (小 alpha 近似;Codex review:maxAlpha 即为近似峰值上限)。
    const double maxAlpha = 110.0 * strength / 100.0;
    const int layerAlpha = qMax(1, int(maxAlpha / layers));
    for (int i = layers; i >= 1; --i) {
        const double k = double(i) / layers;
        const int grow = int(pad * k);
        QPainterPath path;
        path.addRoundedRect(
            QRectF(pad - grow, pad - grow + pad / 4.0,
                   img.width() + grow * 2, img.height() + grow * 2),
            cornerRadius + grow, cornerRadius + grow);
        p.fillPath(path, QColor(0, 0, 0, layerAlpha));
    }
    p.drawImage(pad, pad, img);
    p.end();
    return out;
}

// 胶片齿孔:上下黑边带内画白色圆角孔阵列。
void drawFilmPerforations(QPainter& p, const QRect& band) {
    if (band.height() < 8) return;
    const int holeH = band.height() * 4 / 10;
    const int holeW = qMax(6, holeH * 3 / 4);
    const int gap = holeW;                       // 孔距 = 孔宽
    const int y = band.top() + (band.height() - holeH) / 2;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(245, 245, 245));
    for (int x = band.left() + gap / 2; x + holeW <= band.right(); x += holeW + gap)
        p.drawRoundedRect(QRect(x, y, holeW, holeH), 2, 2);
}

}  // namespace

QImage apply(const QImage& src, const Spec& spec) {
    if (src.isNull()) return {};
    // 16h(设计 D8):高位深源保 RGBA64 进画布链(中间画布 premul 中转),
    // 出口统一转回非预乘工作格式;8-bit 路径不变。
    const bool deep = janus::core::isDeepColor(src);
    const QImage in = deep ? janus::core::toWorkingFormat(src)
                           : src.convertToFormat(QImage::Format_ARGB32);
    const auto finish = [deep](QImage img) {
        return deep ? img.convertToFormat(QImage::Format_RGBA64) : img;
    };

    // 浮影:无边框,圆角图+软投影。
    if (spec.look == Look::Shadow) {
        const QImage rounded = roundClip(in, spec.cornerRadius);
        return finish(withShadow(rounded, qMax(1, spec.shadowStrength), spec.cornerRadius));
    }

    const int l = qMax(0, spec.left), t = qMax(0, spec.top);
    const int r = qMax(0, spec.right), b = qMax(0, spec.bottom);
    if (l == 0 && t == 0 && r == 0 && b == 0) {
        // 无边框:仍可圆角/投影。
        QImage out = roundClip(in, spec.cornerRadius);
        if (spec.shadowStrength > 0)
            out = withShadow(out, spec.shadowStrength, spec.cornerRadius);
        return finish(out);
    }

    QImage out(in.width() + l + r, in.height() + t + b, canvasFormatFor(in));

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, false);

    // 边框背景：纯色或竖向渐变（覆盖整张画布，原图随后盖在中间）。
    // 胶片样式底色恒深黑。
    if (spec.look == Look::Film) {
        p.fillRect(out.rect(), QColor(16, 16, 18));
    } else if (spec.fill == Fill::VerticalGradient) {
        QLinearGradient g(0, 0, 0, out.height());
        g.setColorAt(0.0, spec.color);
        g.setColorAt(1.0, spec.color2);
        p.fillRect(out.rect(), g);
    } else {
        p.fillRect(out.rect(), spec.color);
    }

    p.drawImage(QPoint(l, t), in);   // 原图居中（按四边偏移）

    // 细线样式:贴图片边缘画 1px 内描边(与底色反差的深线)。
    if (spec.look == Look::Thin) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 90), 1));
        p.drawRect(QRect(l, t, in.width() - 1, in.height() - 1));
        p.setPen(QPen(QColor(0, 0, 0, 40), 1));
        p.drawRect(out.rect().adjusted(0, 0, -1, -1));   // 外轮廓弱线
    }

    // 胶片齿孔:上下边带。
    if (spec.look == Look::Film) {
        if (t > 0) drawFilmPerforations(p, QRect(0, 0, out.width(), t));
        if (b > 0) drawFilmPerforations(p, QRect(0, out.height() - b, out.width(), b));
    }

    // 底边文字（EXIF 摘要）：布局三选(精简/详细/徽标)。
    // 胶片同样渲染 caption(设计 border.js 只看 EXIF 开关,不排除 film)。
    if (!spec.caption.isEmpty() && b > 0) {
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(spec.captionColor);
        QFont f = QGuiApplication::font();
        const bool twoLines = spec.exifLayout == ExifLayout::Detailed
                              && !spec.captionLine2.isEmpty();
        f.setPointSize(qMax(7, qMin(twoLines ? b / 2 - 4 : b - 4, 18)));
        p.setFont(f);
        const QRect bottomBand(0, out.height() - b, out.width(), b);
        if (twoLines) {
            const QRect top(bottomBand.left(), bottomBand.top(),
                            bottomBand.width(), bottomBand.height() / 2);
            const QRect low(bottomBand.left(),
                            bottomBand.top() + bottomBand.height() / 2,
                            bottomBand.width(), bottomBand.height() / 2);
            p.drawText(top, Qt::AlignCenter, spec.caption);
            QFont f2 = f;
            f2.setPointSize(qMax(6, f.pointSize() * 3 / 4));
            p.setFont(f2);
            p.drawText(low, Qt::AlignCenter, spec.captionLine2);
        } else if (spec.exifLayout == ExifLayout::Badge) {
            // 徽标:文字左侧两枚青/品红小圆点。
            const QFontMetrics fm(f);
            const int tw = fm.horizontalAdvance(spec.caption);
            const int dot = qMax(4, fm.height() / 3);
            const int cx = bottomBand.center().x() - tw / 2 - dot * 3;
            const int cy = bottomBand.center().y();
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x19, 0xb3, 0xc4));
            p.drawEllipse(QPoint(cx, cy), dot / 2, dot / 2);
            p.setBrush(QColor(0xe0, 0x45, 0x7b));
            p.drawEllipse(QPoint(cx + dot, cy), dot / 2, dot / 2);
            p.setPen(spec.captionColor);
            p.drawText(bottomBand, Qt::AlignCenter, spec.caption);
        } else {
            p.drawText(bottomBand, Qt::AlignCenter, spec.caption);
        }
    }

    p.end();

    QImage result = roundClip(out, spec.cornerRadius);
    if (spec.shadowStrength > 0 && spec.look != Look::Shadow)
        result = withShadow(result, spec.shadowStrength, spec.cornerRadius);
    return finish(result);
}

}  // namespace frame
