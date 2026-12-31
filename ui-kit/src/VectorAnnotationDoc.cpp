#include "janus/uikit/VectorAnnotationDoc.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ImageFilterSimd.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/Precision.h"

#include <QBrush>
#include <QColorSpace>
#include <QFont>
#include <QFontMetrics>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QUndoCommand>
#include <QUndoStack>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace janus::uikit {

namespace {

constexpr int kMaxJsonItems = 10000;
constexpr int kMaxItemPoints = 65536;
constexpr int kMaxCoordinateAbs = 100000;

QString fillModeToKey(VectorFillMode mode) {
    switch (mode) {
    case VectorFillMode::None:        return QStringLiteral("none");
    case VectorFillMode::Translucent: return QStringLiteral("translucent");
    case VectorFillMode::Solid:       return QStringLiteral("solid");
    }
    return QStringLiteral("none");
}

bool keyToFillMode(const QString& key, VectorFillMode& out) {
    const QString k = key.trimmed().toLower();
    if (k == QStringLiteral("none"))        { out = VectorFillMode::None; return true; }
    if (k == QStringLiteral("translucent")) { out = VectorFillMode::Translucent; return true; }
    if (k == QStringLiteral("solid"))       { out = VectorFillMode::Solid; return true; }
    return false;
}

QString arrowCapToKey(VectorArrowCap cap) {
    switch (cap) {
    case VectorArrowCap::Single: return QStringLiteral("single");
    case VectorArrowCap::Both:   return QStringLiteral("both");
    case VectorArrowCap::None:   return QStringLiteral("none");
    }
    return QStringLiteral("single");
}

bool keyToArrowCap(const QString& key, VectorArrowCap& out) {
    const QString k = key.trimmed().toLower();
    if (k == QStringLiteral("single")) { out = VectorArrowCap::Single; return true; }
    if (k == QStringLiteral("both"))   { out = VectorArrowCap::Both; return true; }
    if (k == QStringLiteral("none"))   { out = VectorArrowCap::None; return true; }
    return false;
}

QString blurModeToKey(VectorBlurMode mode) {
    switch (mode) {
    case VectorBlurMode::Gaussian: return QStringLiteral("gaussian");
    case VectorBlurMode::Mosaic:   return QStringLiteral("mosaic");
    case VectorBlurMode::Cover:    return QStringLiteral("cover");
    }
    return QStringLiteral("gaussian");
}

bool keyToBlurMode(const QString& key, VectorBlurMode& out) {
    const QString k = key.trimmed().toLower();
    if (k == QStringLiteral("gaussian") || k == QStringLiteral("blur")) {
        out = VectorBlurMode::Gaussian;
        return true;
    }
    if (k == QStringLiteral("mosaic")) {
        out = VectorBlurMode::Mosaic;
        return true;
    }
    if (k == QStringLiteral("cover")) {
        out = VectorBlurMode::Cover;
        return true;
    }
    return false;
}

QString configPrefixForTool(VectorAnnotationType type) {
    return QStringLiteral("screenshot/annotation/tool/") + VectorAnnotationDoc::typeToKey(type);
}

int stepBadgeDiameter(const VectorAnnotationItem& it) {
    return std::max(20, it.fontPointSize + 10);
}

QRect calloutBox(const VectorAnnotationItem& it) {
    const int fs = std::clamp(it.fontPointSize, 8, 144);
    const qsizetype maxChars = std::max(it.text.size(), it.text2.size());
    const int w = std::max(132, static_cast<int>((maxChars + 2) * fs * 0.62));
    const int lineH = fs + 6;
    const int h = 10 + lineH + (it.text2.isEmpty() ? 0 : lineH) + 6;
    return QRect(it.points.value(0), QSize(std::min(w, 320), h));
}

const QImage& referenceFontImageDevice() {
    static const QImage s_ref(1, 1, QImage::Format_RGBA8888);
    return s_ref;
}

QRect textBoundingBox(const VectorAnnotationItem& it) {
    if (it.points.isEmpty())
        return {};
    QFont f;
    f.setPixelSize(std::clamp(it.fontPointSize, 8, 144));
    const QFontMetrics fm(f, &referenceFontImageDevice());
    const QStringList lines = it.text.isEmpty()
        ? QStringList{QStringLiteral("T")}
        : it.text.split(QLatin1Char('\n'));
    const QPoint anchor = it.points.first();
    const int lineStep = fm.lineSpacing();
    QRect unionRect(anchor.x(), anchor.y() - fm.ascent(), 8, fm.height());
    for (int i = 0; i < lines.size(); ++i) {
        const QString& ln = lines[i];
        const QPoint base(anchor.x(), anchor.y() + i * lineStep);
        const int adv = std::max(8, fm.horizontalAdvance(ln));
        unionRect = unionRect.united(QRect(base.x(), base.y() - fm.ascent(), adv, fm.height()));
        if (!ln.isEmpty())
            unionRect = unionRect.united(fm.boundingRect(ln).translated(base));
    }
    if (it.textBackplate)
        unionRect.adjust(-6, -4, 6, 4);
    return unionRect;
}

QRect computeItemBoundingRect(const VectorAnnotationItem& it) {
    if (it.points.isEmpty())
        return {};
    if (it.type == VectorAnnotationType::Callout)
        return calloutBox(it);
    if (it.type == VectorAnnotationType::StepNumber) {
        const int r = stepBadgeDiameter(it) / 2;
        return QRect(it.points.first() - QPoint(r, r), QSize(2 * r, 2 * r));
    }
    if (it.type == VectorAnnotationType::Text)
        return textBoundingBox(it);

    QRect r(it.points.first(), it.points.first());
    for (const QPoint& p : it.points)
        r = r.united(QRect(p, p));
    const int strokeW = (it.type == VectorAnnotationType::Highlight && (it.highlightStroke || it.points.size() > 2))
        ? std::max(12, it.lineWidth * 4)
        : std::max(1, it.lineWidth);
    const int pad = std::max(strokeW, 4);
    return r.adjusted(-pad, -pad, pad, pad);
}

double distToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    if (len2 <= 0.0)
        return std::hypot(p.x() - a.x(), p.y() - a.y());
    double t = ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF proj = a + ab * t;
    return std::hypot(p.x() - proj.x(), p.y() - proj.y());
}

bool hitsPath(const QVector<QPoint>& pts, const QPointF& fp, double tol) {
    if (pts.isEmpty())
        return false;
    if (pts.size() == 1)
        return std::hypot(fp.x() - pts[0].x(), fp.y() - pts[0].y()) <= tol;
    for (int i = 1; i < pts.size(); ++i) {
        if (distToSegment(fp, QPointF(pts[i - 1]), QPointF(pts[i])) <= tol)
            return true;
    }
    return false;
}

bool hitsVectorItem(const VectorAnnotationItem& it, const QPoint& p) {
    if (it.points.isEmpty())
        return false;
    const double tol = std::max(it.lineWidth, 3) / 2.0 + 4.0;
    const QPointF fp(p);

    switch (it.type) {
    case VectorAnnotationType::Line:
    case VectorAnnotationType::Arrow:
        if (it.points.size() >= 2)
            return distToSegment(fp, QPointF(it.points[0]), QPointF(it.points[1])) <= tol;
        return false;

    case VectorAnnotationType::Freehand:
        return hitsPath(it.points, fp, tol);

    case VectorAnnotationType::Highlight:
        if (it.highlightStroke || it.points.size() > 2) {
            const double hiTol = std::max(12, it.lineWidth * 4) / 2.0 + 3.0;
            return hitsPath(it.points, fp, hiTol);
        }
        if (it.points.size() >= 2) {
            return QRect(it.points[0], it.points[1]).normalized()
                .adjusted(int(-tol), int(-tol), int(tol), int(tol)).contains(p);
        }
        return false;

    case VectorAnnotationType::Mosaic:
    case VectorAnnotationType::GaussianBlur:
        if (it.points.size() >= 2) {
            return QRect(it.points[0], it.points[1]).normalized()
                .adjusted(int(-tol), int(-tol), int(tol), int(tol)).contains(p);
        }
        return false;

    case VectorAnnotationType::Rect:
        if (it.points.size() >= 2) {
            const QRect r = QRect(it.points[0], it.points[1]).normalized();
            const int itol = static_cast<int>(std::ceil(tol));
            if (it.fillMode != VectorFillMode::None)
                return r.adjusted(-itol, -itol, itol, itol).contains(p);
            const QRect inner = r.adjusted(itol, itol, -itol, -itol);
            return r.adjusted(-itol, -itol, itol, itol).contains(p) && !inner.contains(p);
        }
        return false;

    case VectorAnnotationType::Ellipse:
        if (it.points.size() >= 2) {
            const QRectF r = QRect(it.points[0], it.points[1]).normalized();
            if (r.width() <= 0.0 || r.height() <= 0.0)
                return false;
            const QPointF c = r.center();
            const double rx = r.width() / 2.0;
            const double ry = r.height() / 2.0;
            const auto inside = [&](double padX, double padY) {
                const double ex = rx + padX;
                const double ey = ry + padY;
                if (ex <= 0.0 || ey <= 0.0)
                    return false;
                const double nx = (fp.x() - c.x()) / ex;
                const double ny = (fp.y() - c.y()) / ey;
                return (nx * nx + ny * ny) <= 1.0;
            };
            if (it.fillMode != VectorFillMode::None)
                return inside(tol, tol);
            return inside(tol, tol) && !inside(-tol, -tol);
        }
        return false;

    case VectorAnnotationType::Text:
    case VectorAnnotationType::Callout:
    case VectorAnnotationType::StepNumber:
        return computeItemBoundingRect(it).contains(p);
    }
    return false;
}

QBrush makeFillBrush(const VectorAnnotationItem& it) {
    switch (it.fillMode) {
    case VectorFillMode::None:
        return Qt::NoBrush;
    case VectorFillMode::Translucent: {
        QColor c = it.color;
        c.setAlpha(102);
        return QBrush(c);
    }
    case VectorFillMode::Solid:
        return QBrush(it.color);
    }
    return Qt::NoBrush;
}

void drawArrowHead(QPainter& p, const QPoint& from, const QPoint& to, int lineWidth) {
    const double angle = std::atan2(double(to.y() - from.y()), double(to.x() - from.x()));
    const double len = 7.0 + std::max(1, lineWidth) * 2.2;
    const double spread = M_PI / 7.0;
    const QPointF tip(to);
    const QPointF a = tip - QPointF(std::cos(angle - spread) * len, std::sin(angle - spread) * len);
    const QPointF b = tip - QPointF(std::cos(angle + spread) * len, std::sin(angle + spread) * len);
    QPolygonF head;
    head << tip << a << b;
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(p.pen().color());
    p.drawPolygon(head);
    p.restore();
}

// Applies grid mosaic pixelation over region while strictly preserving per-pixel alpha!
void applyMosaicRegionPremul(QImage& outPremul, const QRect& rawRegion, int strength, bool deep) {
    const QRect region = rawRegion.normalized().intersected(outPremul.rect());
    if (region.width() < 2 || region.height() < 2)
        return;

    const int cell = std::clamp(strength, 2, 64);
    for (int by = region.top(); by <= region.bottom(); by += cell) {
        const int yEnd = std::min(by + cell - 1, region.bottom());
        for (int bx = region.left(); bx <= region.right(); bx += cell) {
            const int xEnd = std::min(bx + cell - 1, region.right());

            if (deep) {
                quint64 sumRp = 0, sumGp = 0, sumBp = 0, sumA = 0;
                for (int y = by; y <= yEnd; ++y) {
                    const auto* row = reinterpret_cast<const QRgba64*>(outPremul.constScanLine(y));
                    for (int x = bx; x <= xEnd; ++x) {
                        const QRgba64 px = row[x];
                        sumRp += px.red();
                        sumGp += px.green();
                        sumBp += px.blue();
                        sumA  += px.alpha();
                    }
                }
                if (sumA == 0)
                    continue;
                for (int y = by; y <= yEnd; ++y) {
                    auto* row = reinterpret_cast<QRgba64*>(outPremul.scanLine(y));
                    for (int x = bx; x <= xEnd; ++x) {
                        const quint16 a = row[x].alpha();
                        if (a == 0)
                            continue;
                        const quint16 rp = static_cast<quint16>(
                            std::min<quint64>(a, (sumRp * a + sumA / 2) / sumA));
                        const quint16 gp = static_cast<quint16>(
                            std::min<quint64>(a, (sumGp * a + sumA / 2) / sumA));
                        const quint16 bp = static_cast<quint16>(
                            std::min<quint64>(a, (sumBp * a + sumA / 2) / sumA));
                        row[x] = QRgba64::fromRgba64(rp, gp, bp, a);
                    }
                }
            } else {
                // Format_RGBA8888_Premultiplied: byte order [R_p, G_p, B_p, A]
                quint64 sumRp = 0, sumGp = 0, sumBp = 0, sumA = 0;
                for (int y = by; y <= yEnd; ++y) {
                    const uchar* row = outPremul.constScanLine(y);
                    for (int x = bx; x <= xEnd; ++x) {
                        const uchar* px = row + x * 4;
                        sumRp += px[0];
                        sumGp += px[1];
                        sumBp += px[2];
                        sumA  += px[3];
                    }
                }
                if (sumA == 0)
                    continue;
                for (int y = by; y <= yEnd; ++y) {
                    uchar* row = outPremul.scanLine(y);
                    for (int x = bx; x <= xEnd; ++x) {
                        uchar* px = row + x * 4;
                        const uchar a = px[3];
                        if (a == 0)
                            continue;
                        px[0] = static_cast<uchar>(std::min<quint64>(a, (sumRp * a + sumA / 2) / sumA));
                        px[1] = static_cast<uchar>(std::min<quint64>(a, (sumGp * a + sumA / 2) / sumA));
                        px[2] = static_cast<uchar>(std::min<quint64>(a, (sumBp * a + sumA / 2) / sumA));
                    }
                }
            }
        }
    }
}

// Applies 3-pass SIMD separable box blur (approximating Gaussian) via janus::core::boxBlurRgb3Pass
// while preserving each pixel's original alpha channel so transparent window corners never turn black.
void applySimdGaussianBlurRegionPremul(QImage& outPremul, const QRect& rawRegion, int strength, bool deep) {
    const QRect region = rawRegion.normalized().intersected(outPremul.rect());
    if (region.width() < 2 || region.height() < 2)
        return;

    const int radius = std::clamp(strength, 1, 48);
    const int pad = std::min(3 * radius, 96);
    const QRect padded = region.adjusted(-pad, -pad, pad, pad).intersected(outPremul.rect());
    const int offX = region.left() - padded.left();
    const int offY = region.top() - padded.top();

    if (deep) {
        QImage sub(padded.size(), QImage::Format_RGBA64);
        for (int y = 0; y < padded.height(); ++y) {
            const auto* srcRow = reinterpret_cast<const QRgba64*>(
                outPremul.constScanLine(padded.top() + y)) + padded.left();
            auto* dstRow = reinterpret_cast<QRgba64*>(sub.scanLine(y));
            for (int x = 0; x < padded.width(); ++x) {
                const QRgba64 u = srcRow[x].unpremultiplied();
                dstRow[x] = QRgba64::fromRgba64(u.red(), u.green(), u.blue(), 65535);
            }
        }
        const QImage blurred = janus::core::boxBlurRgb3Pass(sub, radius);
        if (blurred.size() != sub.size())
            return;

        for (int y = 0; y < region.height(); ++y) {
            const auto* bRow = reinterpret_cast<const QRgba64*>(
                blurred.constScanLine(offY + y)) + offX;
            auto* dstRow = reinterpret_cast<QRgba64*>(
                outPremul.scanLine(region.top() + y)) + region.left();
            for (int x = 0; x < region.width(); ++x) {
                const quint16 a = dstRow[x].alpha();
                if (a == 0)
                    continue;
                const QRgba64 b = bRow[x];
                const quint16 rp = static_cast<quint16>((quint64(b.red()) * a + 32767u) / 65535u);
                const quint16 gp = static_cast<quint16>((quint64(b.green()) * a + 32767u) / 65535u);
                const quint16 bp = static_cast<quint16>((quint64(b.blue()) * a + 32767u) / 65535u);
                dstRow[x] = QRgba64::fromRgba64(rp, gp, bp, a);
            }
        }
    } else {
        QImage sub(padded.size(), QImage::Format_ARGB32);
        for (int y = 0; y < padded.height(); ++y) {
            const uchar* srcRow = outPremul.constScanLine(padded.top() + y) + padded.left() * 4;
            auto* dstRow = reinterpret_cast<QRgb*>(sub.scanLine(y));
            for (int x = 0; x < padded.width(); ++x) {
                const uchar* px = srcRow + x * 4;
                const uchar a = px[3];
                if (a == 0) {
                    dstRow[x] = qRgba(0, 0, 0, 255);
                } else if (a == 255) {
                    dstRow[x] = qRgba(px[0], px[1], px[2], 255);
                } else {
                    const int r = std::min(255, (int(px[0]) * 255 + a / 2) / a);
                    const int g = std::min(255, (int(px[1]) * 255 + a / 2) / a);
                    const int b = std::min(255, (int(px[2]) * 255 + a / 2) / a);
                    dstRow[x] = qRgba(r, g, b, 255);
                }
            }
        }
        const QImage blurred = janus::core::boxBlurRgb3Pass(sub, radius);
        if (blurred.size() != sub.size())
            return;

        for (int y = 0; y < region.height(); ++y) {
            const auto* bRow = reinterpret_cast<const QRgb*>(
                blurred.constScanLine(offY + y)) + offX;
            uchar* dstRow = outPremul.scanLine(region.top() + y) + region.left() * 4;
            for (int x = 0; x < region.width(); ++x) {
                uchar* px = dstRow + x * 4;
                const uchar a = px[3];
                if (a == 0)
                    continue;
                const QRgb b = bRow[x];
                px[0] = static_cast<uchar>((qRed(b) * a + 127) / 255);
                px[1] = static_cast<uchar>((qGreen(b) * a + 127) / 255);
                px[2] = static_cast<uchar>((qBlue(b) * a + 127) / 255);
            }
        }
    }
}

void applyFilterItemPremul(QImage& outPremul, const VectorAnnotationItem& it, bool deep) {
    if (it.points.size() < 2)
        return;
    const QRect region = QRect(it.points[0], it.points[1]).normalized().intersected(outPremul.rect());
    if (region.isEmpty())
        return;

    if (it.type == VectorAnnotationType::Mosaic || it.blurMode == VectorBlurMode::Mosaic) {
        applyMosaicRegionPremul(outPremul, region, it.blurStrength, deep);
        return;
    }
    if (it.blurMode == VectorBlurMode::Cover) {
        QPainter p(&outPremul);
        p.fillRect(region, QColor(0x1C, 0x24, 0x30));
        return;
    }
    applySimdGaussianBlurRegionPremul(outPremul, region, it.blurStrength, deep);
}

void drawVectorItem(QPainter& p, const VectorAnnotationItem& it) {
    if (it.points.isEmpty())
        return;

    p.setOpacity(std::clamp(it.opacity, 0.0, 1.0));
    QPen pen(it.color);
    pen.setWidth(std::clamp(it.lineWidth, 1, 96));
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    p.setBrush(makeFillBrush(it));

    switch (it.type) {
    case VectorAnnotationType::Line:
        if (it.points.size() >= 2)
            p.drawLine(it.points[0], it.points[1]);
        break;

    case VectorAnnotationType::Arrow:
        if (it.points.size() >= 2) {
            p.drawLine(it.points[0], it.points[1]);
            if (it.arrowCap != VectorArrowCap::None)
                drawArrowHead(p, it.points[0], it.points[1], it.lineWidth);
            if (it.arrowCap == VectorArrowCap::Both)
                drawArrowHead(p, it.points[1], it.points[0], it.lineWidth);
        }
        break;

    case VectorAnnotationType::Rect:
        if (it.points.size() >= 2)
            p.drawRect(QRect(it.points[0], it.points[1]).normalized());
        break;

    case VectorAnnotationType::Ellipse:
        if (it.points.size() >= 2)
            p.drawEllipse(QRect(it.points[0], it.points[1]).normalized());
        break;

    case VectorAnnotationType::Freehand: {
        p.setBrush(Qt::NoBrush);
        if (it.smooth && it.points.size() >= 3) {
            p.drawPath(VectorAnnotationDoc::buildCatmullRomPath(it.points));
        } else if (it.points.size() == 1) {
            p.drawPoint(it.points.first());
        } else {
            QPainterPath path(it.points.first());
            for (int i = 1; i < it.points.size(); ++i)
                path.lineTo(it.points[i]);
            p.drawPath(path);
        }
        break;
    }

    case VectorAnnotationType::Highlight: {
        p.save();
        p.setCompositionMode(QPainter::CompositionMode_Multiply);
        p.setOpacity(std::clamp(it.opacity, 0.0, 1.0) * 0.48);
        if (it.highlightStroke || it.points.size() > 2) {
            QPen hiPen(it.color);
            hiPen.setWidth(std::max(12, it.lineWidth * 4));
            hiPen.setCapStyle(Qt::RoundCap);
            hiPen.setJoinStyle(Qt::RoundJoin);
            p.setPen(hiPen);
            p.setBrush(Qt::NoBrush);
            if (it.smooth && it.points.size() >= 3) {
                p.drawPath(VectorAnnotationDoc::buildCatmullRomPath(it.points));
            } else if (it.points.size() == 1) {
                p.drawPoint(it.points.first());
            } else {
                QPainterPath path(it.points.first());
                for (int i = 1; i < it.points.size(); ++i)
                    path.lineTo(it.points[i]);
                p.drawPath(path);
            }
        } else if (it.points.size() >= 2) {
            p.setPen(Qt::NoPen);
            p.setBrush(it.color);
            p.drawRect(QRect(it.points[0], it.points[1]).normalized());
        }
        p.restore();
        break;
    }

    case VectorAnnotationType::Text: {
        if (it.text.isEmpty())
            break;
        QFont f = p.font();
        f.setPixelSize(std::clamp(it.fontPointSize, 8, 144));
        p.setFont(f);
        const QFontMetrics fm = p.fontMetrics();
        const QStringList lines = it.text.split(QLatin1Char('\n'));
        if (it.textBackplate) {
            const QRect plate = textBoundingBox(it);
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(20, 24, 32, 178));
            p.drawRoundedRect(plate, 5.0, 5.0);
            p.restore();
            p.setPen(pen);
        }
        const QPoint basePt = it.points.first();
        const int step = fm.lineSpacing();
        for (int i = 0; i < lines.size(); ++i) {
            p.drawText(QPoint(basePt.x(), basePt.y() + i * step), lines[i]);
        }
        break;
    }

    case VectorAnnotationType::StepNumber: {
        const int d = stepBadgeDiameter(it);
        const QRect circle(it.points.first() - QPoint(d / 2, d / 2), QSize(d, d));
        p.setPen(Qt::NoPen);
        p.setBrush(it.color);
        p.drawEllipse(circle);
        p.setPen(QPen(QColor(255, 255, 255, 220), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(circle.adjusted(2, 2, -2, -2));
        QFont f = p.font();
        f.setPixelSize(std::max(10, d * 14 / 26));
        f.setBold(true);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(circle, Qt::AlignCenter, QString::number(it.number));
        break;
    }

    case VectorAnnotationType::Callout: {
        const QRect box = calloutBox(it);
        const QPoint tail = it.points.value(1, box.center() + QPoint(0, box.height()));
        QPainterPath path;
        path.addRoundedRect(box, 6.0, 6.0);
        const QPoint anchor(box.center().x(), box.bottom());
        QPolygonF tri;
        tri << QPointF(anchor.x() - 7, box.bottom())
            << QPointF(anchor.x() + 7, box.bottom())
            << QPointF(tail);
        path.addPolygon(tri);
        p.setPen(QPen(it.color, std::max(1, it.lineWidth)));
        p.setBrush(QColor(255, 255, 255, 244));
        p.drawPath(path.simplified());

        QFont f = p.font();
        const int fs = std::clamp(it.fontPointSize, 8, 144);
        f.setPixelSize(fs);
        f.setBold(true);
        p.setFont(f);
        p.setPen(QColor(30, 35, 48));
        const int lineH = fs + 6;
        p.drawText(QRect(box.left() + 8, box.top() + 4, box.width() - 16, lineH),
                   Qt::AlignLeft | Qt::AlignVCenter, it.text);
        if (!it.text2.isEmpty()) {
            f.setBold(false);
            p.setFont(f);
            p.setPen(QColor(96, 104, 118));
            p.drawText(QRect(box.left() + 8, box.top() + 4 + lineH, box.width() - 16, lineH),
                       Qt::AlignLeft | Qt::AlignVCenter, it.text2);
        }
        break;
    }

    case VectorAnnotationType::Mosaic:
    case VectorAnnotationType::GaussianBlur:
        break;
    }
}

}  // namespace

// ---- QUndoCommand implementations ----

class AddVectorItemCmd final : public QUndoCommand {
public:
    AddVectorItemCmd(VectorAnnotationDoc* doc, VectorAnnotationDoc::Entry entry)
        : m_doc(doc), m_entry(std::move(entry)) {}

    void redo() override { m_doc->insertEntryRaw(int(m_doc->m_entries.size()), m_entry); }
    void undo() override { m_doc->removeEntryRaw(m_entry.id); }

private:
    VectorAnnotationDoc*       m_doc = nullptr;
    VectorAnnotationDoc::Entry m_entry;
};

class RemoveVectorItemCmd final : public QUndoCommand {
public:
    RemoveVectorItemCmd(VectorAnnotationDoc* doc, int index, VectorAnnotationDoc::Entry entry)
        : m_doc(doc), m_index(index), m_entry(std::move(entry)) {}

    void redo() override { m_doc->removeEntryRaw(m_entry.id); }
    void undo() override { m_doc->insertEntryRaw(m_index, m_entry); }

private:
    VectorAnnotationDoc*       m_doc = nullptr;
    int                        m_index = 0;
    VectorAnnotationDoc::Entry m_entry;
};

class MoveVectorItemCmd final : public QUndoCommand {
public:
    MoveVectorItemCmd(VectorAnnotationDoc* doc, int id, QPoint delta, int mergeGroupId)
        : m_doc(doc), m_id(id), m_delta(delta), m_mergeGroupId(mergeGroupId) {}

    int id() const override { return m_mergeGroupId >= 0 ? (0x4A00 + m_mergeGroupId) : -1; }

    bool mergeWith(const QUndoCommand* other) override {
        if (m_mergeGroupId < 0 || other->id() != id())
            return false;
        const auto* mv = static_cast<const MoveVectorItemCmd*>(other);
        if (mv->m_id != m_id)
            return false;
        m_delta += mv->m_delta;
        return true;
    }

    void redo() override { m_doc->translateEntryRaw(m_id, m_delta); }
    void undo() override { m_doc->translateEntryRaw(m_id, -m_delta); }

private:
    VectorAnnotationDoc* m_doc = nullptr;
    int                  m_id = 0;
    QPoint               m_delta;
    int                  m_mergeGroupId = -1;
};

class UpdateVectorItemCmd final : public QUndoCommand {
public:
    UpdateVectorItemCmd(VectorAnnotationDoc* doc,
                        int id,
                        VectorAnnotationItem before,
                        VectorAnnotationItem after)
        : m_doc(doc), m_id(id), m_before(std::move(before)), m_after(std::move(after)) {}

    void redo() override { m_doc->replaceEntryItemRaw(m_id, m_after); }
    void undo() override { m_doc->replaceEntryItemRaw(m_id, m_before); }

private:
    VectorAnnotationDoc* m_doc = nullptr;
    int                  m_id = 0;
    VectorAnnotationItem m_before;
    VectorAnnotationItem m_after;
};

class RaiseVectorItemCmd final : public QUndoCommand {
public:
    RaiseVectorItemCmd(VectorAnnotationDoc* doc, int fromIndex, int toIndex)
        : m_doc(doc), m_from(fromIndex), m_to(toIndex) {}

    void redo() override { m_doc->moveEntryIndexRaw(m_from, m_to); }
    void undo() override { m_doc->moveEntryIndexRaw(m_to, m_from); }

private:
    VectorAnnotationDoc* m_doc = nullptr;
    int                  m_from = 0;
    int                  m_to = 0;
};

class ClearVectorItemsCmd final : public QUndoCommand {
public:
    ClearVectorItemsCmd(VectorAnnotationDoc* doc, QList<VectorAnnotationDoc::Entry> snapshot)
        : m_doc(doc), m_snapshot(std::move(snapshot)) {}

    void redo() override { m_doc->m_entries.clear(); }
    void undo() override { m_doc->m_entries = m_snapshot; }

private:
    VectorAnnotationDoc*              m_doc = nullptr;
    QList<VectorAnnotationDoc::Entry> m_snapshot;
};

// ---- VectorToolStyle ----

VectorToolStyle VectorToolStyle::defaultForTool(VectorAnnotationType type) noexcept {
    VectorToolStyle s;
    switch (type) {
    case VectorAnnotationType::Highlight:
        s.color = QColor(0xF2, 0xC3, 0x4A);
        s.lineWidth = 4;
        s.opacity = 1.0;
        break;
    case VectorAnnotationType::Mosaic:
        s.blurStrength = 10;
        break;
    case VectorAnnotationType::GaussianBlur:
        s.blurStrength = 12;
        break;
    case VectorAnnotationType::Text:
    case VectorAnnotationType::Callout:
        s.color = QColor(0xE8, 0x48, 0x3C);
        s.fontPointSize = 18;
        s.textBackplate = true;
        break;
    case VectorAnnotationType::StepNumber:
        s.color = QColor(0xE8, 0x48, 0x3C);
        s.fontPointSize = 16;
        break;
    default:
        s.color = QColor(0xE8, 0x48, 0x3C);
        s.lineWidth = 3;
        s.opacity = 1.0;
        break;
    }
    return s;
}

VectorToolStyle VectorToolStyle::loadForTool(const janus::base::IConfigStore* config,
                                             VectorAnnotationType type) {
    VectorToolStyle s = defaultForTool(type);
    if (!config)
        return s;

    const QString prefix = configPrefixForTool(type);
    const QColor c(config->get(prefix + QStringLiteral("/color"), s.color.name(QColor::HexArgb)).toString());
    if (c.isValid())
        s.color = c;
    s.lineWidth     = std::clamp(config->get(prefix + QStringLiteral("/lineWidth"), s.lineWidth).toInt(), 1, 48);
    s.opacity       = std::clamp(config->get(prefix + QStringLiteral("/opacity"), s.opacity).toDouble(), 0.1, 1.0);
    s.fontPointSize = std::clamp(config->get(prefix + QStringLiteral("/fontPointSize"), s.fontPointSize).toInt(), 8, 144);
    s.textBackplate = config->get(prefix + QStringLiteral("/textBackplate"), s.textBackplate).toBool();
    s.blurStrength  = std::clamp(config->get(prefix + QStringLiteral("/blurStrength"), s.blurStrength).toInt(), 1, 64);

    VectorFillMode fm = s.fillMode;
    if (keyToFillMode(config->get(prefix + QStringLiteral("/fillMode"), fillModeToKey(s.fillMode)).toString(), fm))
        s.fillMode = fm;

    VectorArrowCap cap = s.arrowCap;
    if (keyToArrowCap(config->get(prefix + QStringLiteral("/arrowCap"), arrowCapToKey(s.arrowCap)).toString(), cap))
        s.arrowCap = cap;

    return s;
}

void VectorToolStyle::saveForTool(janus::base::IConfigStore* config,
                                  VectorAnnotationType type,
                                  const VectorToolStyle& style) {
    if (!config)
        return;

    const QString prefix = configPrefixForTool(type);
    if (style.color.isValid())
        config->set(prefix + QStringLiteral("/color"), style.color.name(QColor::HexArgb));
    config->set(prefix + QStringLiteral("/lineWidth"), std::clamp(style.lineWidth, 1, 48));
    config->set(prefix + QStringLiteral("/opacity"), std::clamp(style.opacity, 0.1, 1.0));
    config->set(prefix + QStringLiteral("/fillMode"), fillModeToKey(style.fillMode));
    config->set(prefix + QStringLiteral("/arrowCap"), arrowCapToKey(style.arrowCap));
    config->set(prefix + QStringLiteral("/fontPointSize"), std::clamp(style.fontPointSize, 8, 144));
    config->set(prefix + QStringLiteral("/textBackplate"), style.textBackplate);
    config->set(prefix + QStringLiteral("/blurStrength"), std::clamp(style.blurStrength, 1, 64));
}

// ---- VectorAnnotationItem ----

bool VectorAnnotationItem::operator==(const VectorAnnotationItem& o) const noexcept {
    return type == o.type
        && points == o.points
        && color == o.color
        && lineWidth == o.lineWidth
        && qFuzzyCompare(opacity + 1.0, o.opacity + 1.0)
        && fillMode == o.fillMode
        && arrowCap == o.arrowCap
        && text == o.text
        && text2 == o.text2
        && fontPointSize == o.fontPointSize
        && textBackplate == o.textBackplate
        && number == o.number
        && blurMode == o.blurMode
        && blurStrength == o.blurStrength
        && smooth == o.smooth
        && highlightStroke == o.highlightStroke
        && visible == o.visible;
}

// ---- VectorAnnotationDoc ----

VectorAnnotationDoc::VectorAnnotationDoc()
    : m_undoStack(std::make_unique<QUndoStack>()) {}

VectorAnnotationDoc::~VectorAnnotationDoc() = default;

VectorAnnotationDoc::VectorAnnotationDoc(const VectorAnnotationDoc& other)
    : m_entries(other.m_entries),
      m_nextId(other.m_nextId),
      m_undoStack(std::make_unique<QUndoStack>()) {}

VectorAnnotationDoc& VectorAnnotationDoc::operator=(const VectorAnnotationDoc& other) {
    if (this != &other) {
        m_entries = other.m_entries;
        m_nextId  = other.m_nextId;
        m_undoStack = std::make_unique<QUndoStack>();
    }
    return *this;
}

VectorAnnotationDoc::VectorAnnotationDoc(VectorAnnotationDoc&& other) noexcept = default;
VectorAnnotationDoc& VectorAnnotationDoc::operator=(VectorAnnotationDoc&& other) noexcept = default;

int VectorAnnotationDoc::indexOfId(int id) const noexcept {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id)
            return i;
    }
    return -1;
}

void VectorAnnotationDoc::insertEntryRaw(int index, const Entry& entry) {
    const int clamped = std::clamp(index, 0, int(m_entries.size()));
    m_entries.insert(clamped, entry);
}

bool VectorAnnotationDoc::removeEntryRaw(int id, int* removedIndexOut, Entry* removedEntryOut) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    if (removedIndexOut)
        *removedIndexOut = idx;
    if (removedEntryOut)
        *removedEntryOut = m_entries[idx];
    m_entries.removeAt(idx);
    return true;
}

bool VectorAnnotationDoc::translateEntryRaw(int id, const QPoint& delta) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    for (QPoint& pt : m_entries[idx].item.points)
        pt += delta;
    return true;
}

bool VectorAnnotationDoc::replaceEntryItemRaw(int id, const VectorAnnotationItem& item) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    m_entries[idx].item = item;
    return true;
}

bool VectorAnnotationDoc::moveEntryIndexRaw(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= m_entries.size()
        || toIndex < 0 || toIndex >= m_entries.size()
        || fromIndex == toIndex) {
        return false;
    }
    Entry e = m_entries.takeAt(fromIndex);
    m_entries.insert(toIndex, std::move(e));
    return true;
}

int VectorAnnotationDoc::addItem(const VectorAnnotationItem& item) {
    VectorAnnotationItem normalized = item;
    if (normalized.type == VectorAnnotationType::Mosaic)
        normalized.blurMode = VectorBlurMode::Mosaic;
    const int id = m_nextId++;
    m_undoStack->push(new AddVectorItemCmd(this, Entry{id, std::move(normalized)}));
    return id;
}

bool VectorAnnotationDoc::removeItem(int id) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    m_undoStack->push(new RemoveVectorItemCmd(this, idx, m_entries[idx]));
    return true;
}

bool VectorAnnotationDoc::moveItem(int id, const QPoint& delta, int mergeGroupId) {
    if (indexOfId(id) < 0)
        return false;
    if (delta.isNull())
        return true;
    m_undoStack->push(new MoveVectorItemCmd(this, id, delta, mergeGroupId));
    return true;
}

bool VectorAnnotationDoc::updateItem(int id, const VectorAnnotationItem& updated) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    VectorAnnotationItem normalized = updated;
    if (normalized.type == VectorAnnotationType::Mosaic)
        normalized.blurMode = VectorBlurMode::Mosaic;
    if (m_entries[idx].item == normalized)
        return false;
    m_undoStack->push(new UpdateVectorItemCmd(this, id, m_entries[idx].item, std::move(normalized)));
    return true;
}

bool VectorAnnotationDoc::setItemVisible(int id, bool visible) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    if (m_entries[idx].item.visible == visible)
        return true;
    VectorAnnotationItem next = m_entries[idx].item;
    next.visible = visible;
    m_undoStack->push(new UpdateVectorItemCmd(this, id, m_entries[idx].item, std::move(next)));
    return true;
}

bool VectorAnnotationDoc::raiseItemToTop(int id) {
    const int idx = indexOfId(id);
    if (idx < 0)
        return false;
    const int topIdx = int(m_entries.size()) - 1;
    if (idx == topIdx)
        return true;
    m_undoStack->push(new RaiseVectorItemCmd(this, idx, topIdx));
    return true;
}

void VectorAnnotationDoc::clearAll() {
    if (m_entries.isEmpty())
        return;
    m_undoStack->push(new ClearVectorItemsCmd(this, m_entries));
}

void VectorAnnotationDoc::undo() {
    if (m_undoStack)
        m_undoStack->undo();
}

void VectorAnnotationDoc::redo() {
    if (m_undoStack)
        m_undoStack->redo();
}

bool VectorAnnotationDoc::canUndo() const noexcept {
    return m_undoStack && m_undoStack->canUndo();
}

bool VectorAnnotationDoc::canRedo() const noexcept {
    return m_undoStack && m_undoStack->canRedo();
}

void VectorAnnotationDoc::clearUndoStack() {
    if (m_undoStack)
        m_undoStack->clear();
}

QUndoStack* VectorAnnotationDoc::undoStack() noexcept {
    return m_undoStack.get();
}

int VectorAnnotationDoc::count() const noexcept {
    return int(m_entries.size());
}

bool VectorAnnotationDoc::isEmpty() const noexcept {
    return m_entries.isEmpty();
}

bool VectorAnnotationDoc::hasVisibleItems() const noexcept {
    return std::any_of(m_entries.cbegin(), m_entries.cend(),
                       [](const Entry& e) { return e.item.visible; });
}

const VectorAnnotationItem* VectorAnnotationDoc::item(int id) const noexcept {
    const int idx = indexOfId(id);
    return idx >= 0 ? &m_entries[idx].item : nullptr;
}

QList<int> VectorAnnotationDoc::idsByZ() const {
    QList<int> ids;
    ids.reserve(m_entries.size());
    for (const Entry& e : m_entries)
        ids.push_back(e.id);
    return ids;
}

int VectorAnnotationDoc::maxStepNumber() const noexcept {
    int maxN = 0;
    for (const Entry& e : m_entries) {
        if (e.item.type == VectorAnnotationType::StepNumber)
            maxN = std::max(maxN, e.item.number);
    }
    return maxN;
}

QRect VectorAnnotationDoc::itemBoundingRect(int id) const {
    const VectorAnnotationItem* it = item(id);
    return it ? computeItemBoundingRect(*it) : QRect{};
}

int VectorAnnotationDoc::hitTest(const QPoint& imagePos) const {
    for (int i = int(m_entries.size()) - 1; i >= 0; --i) {
        if (!m_entries[i].item.visible)
            continue;
        if (hitsVectorItem(m_entries[i].item, imagePos))
            return m_entries[i].id;
    }
    return -1;
}

QPainterPath VectorAnnotationDoc::buildCatmullRomPath(const QVector<QPoint>& points) {
    QPainterPath path;
    if (points.isEmpty())
        return path;
    if (points.size() == 1) {
        const QPointF p0(points.first());
        path.moveTo(p0);
        path.lineTo(p0 + QPointF(0.01, 0.0));
        return path;
    }
    if (points.size() == 2) {
        path.moveTo(QPointF(points[0]));
        path.lineTo(QPointF(points[1]));
        return path;
    }

    path.moveTo(QPointF(points[0]));
    const int n = int(points.size());
    for (int i = 0; i < n - 1; ++i) {
        const QPointF p0(points[std::max(0, i - 1)]);
        const QPointF p1(points[i]);
        const QPointF p2(points[i + 1]);
        const QPointF p3(points[std::min(n - 1, i + 2)]);

        const QPointF c1 = p1 + (p2 - p0) / 6.0;
        const QPointF c2 = p2 - (p3 - p1) / 6.0;
        path.cubicTo(c1, c2, p2);
    }
    return path;
}

QImage VectorAnnotationDoc::flatten(const QImage& base, bool antialias) const {
    if (base.isNull())
        return {};
    if (!hasVisibleItems())
        return base;

    const QColorSpace origCs = base.colorSpace();
    const qreal origDpr = base.devicePixelRatio();
    const int origDpmX = base.dotsPerMeterX();
    const int origDpmY = base.dotsPerMeterY();
    const bool deep = janus::core::isDeepColor(base);

    const QImage straightBase = janus::core::JxlLosslessCodec::normalizeToStraightRgba(base);
    QImage workPremul = straightBase.convertToFormat(
        deep ? QImage::Format_RGBA64_Premultiplied
             : QImage::Format_RGBA8888_Premultiplied);
    if (workPremul.isNull())
        return {};
    // All vector coordinates, hitTest(), font bounding boxes, and filter regions are stored in
    // physical pixels [0..width()-1, 0..height()-1] measured at default QImage DPI; reset the
    // working paint device DPR to 1.0 and default dotsPerMeter so QPainter never scales geometry
    // or point-sized text a second time on HiDPI captures or custom-pHYs PNGs.
    workPremul.setDevicePixelRatio(1.0);
    const QImage defaultDpiProbe(1, 1, QImage::Format_RGBA8888);
    workPremul.setDotsPerMeterX(defaultDpiProbe.dotsPerMeterX());
    workPremul.setDotsPerMeterY(defaultDpiProbe.dotsPerMeterY());

    QPainter painter(&workPremul);
    painter.setRenderHint(QPainter::Antialiasing, antialias);
    painter.setRenderHint(QPainter::TextAntialiasing, antialias);

    for (const Entry& e : m_entries) {
        if (!e.item.visible)
            continue;
        if (e.item.type == VectorAnnotationType::Mosaic
            || e.item.type == VectorAnnotationType::GaussianBlur) {
            painter.end();
            applyFilterItemPremul(workPremul, e.item, deep);
            painter.begin(&workPremul);
            painter.setRenderHint(QPainter::Antialiasing, antialias);
            painter.setRenderHint(QPainter::TextAntialiasing, antialias);
            continue;
        }
        painter.save();
        drawVectorItem(painter, e.item);
        painter.restore();
    }
    painter.end();

    QImage out = workPremul.convertToFormat(
        deep ? QImage::Format_RGBA64 : QImage::Format_RGBA8888);
    if (out.isNull())
        return {};

    // Restore untouched invisible RGB where both straightBase and out remain fully transparent (A == 0).
    if (deep) {
        for (int y = 0; y < out.height(); ++y) {
            const auto* srcRow = reinterpret_cast<const QRgba64*>(straightBase.constScanLine(y));
            auto* dstRow = reinterpret_cast<QRgba64*>(out.scanLine(y));
            for (int x = 0; x < out.width(); ++x) {
                if (dstRow[x].alpha() == 0 && srcRow[x].alpha() == 0)
                    dstRow[x] = srcRow[x];
            }
        }
    } else {
        for (int y = 0; y < out.height(); ++y) {
            const uchar* srcRow = straightBase.constScanLine(y);
            uchar* dstRow = out.scanLine(y);
            for (int x = 0; x < out.width(); ++x) {
                if (dstRow[x * 4 + 3] == 0 && srcRow[x * 4 + 3] == 0)
                    std::memcpy(dstRow + x * 4, srcRow + x * 4, 4);
            }
        }
    }

    if (origCs.isValid())
        out.setColorSpace(origCs);
    if (origDpmX > 0)
        out.setDotsPerMeterX(origDpmX);
    if (origDpmY > 0)
        out.setDotsPerMeterY(origDpmY);
    if (std::isfinite(origDpr) && origDpr > 0.0)
        out.setDevicePixelRatio(origDpr);
    return out;
}

void VectorAnnotationDoc::paintSelectionFrame(QPainter& painter,
                                              int selectedId,
                                              qreal invViewScale) const {
    const VectorAnnotationItem* it = item(selectedId);
    if (!it || !it->visible)
        return;
    const QRect box = computeItemBoundingRect(*it);
    if (box.isEmpty())
        return;

    const qreal pad = 4.0 * std::max<qreal>(0.25, invViewScale);
    const QRectF frame = QRectF(box).adjusted(-pad, -pad, pad, pad);
    painter.save();
    QPen dashPen(QColor(0x2E, 0xA8, 0xD8, 235), std::max<qreal>(1.0, 1.5 * invViewScale), Qt::DashLine);
    painter.setPen(dashPen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(frame);

    const qreal hs = 6.0 * std::max<qreal>(0.25, invViewScale);
    painter.setPen(QPen(QColor(0x2E, 0xA8, 0xD8), std::max<qreal>(1.0, invViewScale)));
    painter.setBrush(Qt::white);
    const QPointF corners[4] = {frame.topLeft(), frame.topRight(), frame.bottomLeft(), frame.bottomRight()};
    for (const QPointF& c : corners) {
        painter.drawRect(QRectF(c.x() - hs / 2.0, c.y() - hs / 2.0, hs, hs));
    }
    painter.restore();
}

QString VectorAnnotationDoc::typeToKey(VectorAnnotationType type) {
    switch (type) {
    case VectorAnnotationType::Rect:         return QStringLiteral("rect");
    case VectorAnnotationType::Ellipse:      return QStringLiteral("ellipse");
    case VectorAnnotationType::Arrow:        return QStringLiteral("arrow");
    case VectorAnnotationType::Line:         return QStringLiteral("line");
    case VectorAnnotationType::Freehand:     return QStringLiteral("freehand");
    case VectorAnnotationType::Highlight:    return QStringLiteral("highlight");
    case VectorAnnotationType::Text:         return QStringLiteral("text");
    case VectorAnnotationType::StepNumber:   return QStringLiteral("step_number");
    case VectorAnnotationType::Mosaic:       return QStringLiteral("mosaic");
    case VectorAnnotationType::GaussianBlur: return QStringLiteral("gaussian_blur");
    case VectorAnnotationType::Callout:      return QStringLiteral("callout");
    }
    return QStringLiteral("rect");
}

bool VectorAnnotationDoc::keyToType(const QString& key, VectorAnnotationType& outType) {
    const QString k = key.trimmed().toLower();
    if (k == QStringLiteral("rect"))          { outType = VectorAnnotationType::Rect; return true; }
    if (k == QStringLiteral("ellipse"))       { outType = VectorAnnotationType::Ellipse; return true; }
    if (k == QStringLiteral("arrow"))         { outType = VectorAnnotationType::Arrow; return true; }
    if (k == QStringLiteral("line"))          { outType = VectorAnnotationType::Line; return true; }
    if (k == QStringLiteral("freehand"))      { outType = VectorAnnotationType::Freehand; return true; }
    if (k == QStringLiteral("highlight"))     { outType = VectorAnnotationType::Highlight; return true; }
    if (k == QStringLiteral("text"))          { outType = VectorAnnotationType::Text; return true; }
    if (k == QStringLiteral("step_number"))   { outType = VectorAnnotationType::StepNumber; return true; }
    if (k == QStringLiteral("mosaic"))        { outType = VectorAnnotationType::Mosaic; return true; }
    if (k == QStringLiteral("gaussian_blur") || k == QStringLiteral("blur")) {
        outType = VectorAnnotationType::GaussianBlur;
        return true;
    }
    if (k == QStringLiteral("callout"))       { outType = VectorAnnotationType::Callout; return true; }
    return false;
}

QString VectorAnnotationDoc::toJson(bool compact) const {
    QJsonArray itemsArr;
    for (const Entry& e : m_entries) {
        const VectorAnnotationItem& it = e.item;
        QJsonArray ptsArr;
        for (const QPoint& pt : it.points) {
            QJsonArray pair;
            pair.append(pt.x());
            pair.append(pt.y());
            ptsArr.append(pair);
        }

        QJsonObject obj;
        obj.insert(QStringLiteral("id"), e.id);
        obj.insert(QStringLiteral("type"), typeToKey(it.type));
        obj.insert(QStringLiteral("points"), ptsArr);
        obj.insert(QStringLiteral("color"), it.color.name(QColor::HexArgb).toUpper());
        obj.insert(QStringLiteral("lineWidth"), it.lineWidth);
        obj.insert(QStringLiteral("opacity"), it.opacity);
        obj.insert(QStringLiteral("fillMode"), fillModeToKey(it.fillMode));
        obj.insert(QStringLiteral("arrowCap"), arrowCapToKey(it.arrowCap));
        obj.insert(QStringLiteral("text"), it.text);
        if (!it.text2.isEmpty())
            obj.insert(QStringLiteral("text2"), it.text2);
        obj.insert(QStringLiteral("fontPointSize"), it.fontPointSize);
        obj.insert(QStringLiteral("textBackplate"), it.textBackplate);
        obj.insert(QStringLiteral("number"), it.number);
        obj.insert(QStringLiteral("blurMode"), blurModeToKey(it.blurMode));
        obj.insert(QStringLiteral("blurStrength"), it.blurStrength);
        obj.insert(QStringLiteral("smooth"), it.smooth);
        if (it.highlightStroke)
            obj.insert(QStringLiteral("highlightStroke"), true);
        obj.insert(QStringLiteral("visible"), it.visible);
        itemsArr.append(obj);
    }

    QJsonObject root;
    root.insert(QStringLiteral("schemaVersion"), kSchemaVersion);
    root.insert(QStringLiteral("items"), itemsArr);
    return QString::fromUtf8(QJsonDocument(root).toJson(
        compact ? QJsonDocument::Compact : QJsonDocument::Indented));
}

bool VectorAnnotationDoc::fromJson(const QString& jsonText, QString* errorOut) {
    const QByteArray utf8 = jsonText.trimmed().toUtf8();
    if (utf8.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Annotation JSON is empty.");
        return false;
    }

    QJsonParseError parseErr{};
    const QJsonDocument doc = QJsonDocument::fromJson(utf8, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (errorOut) *errorOut = QStringLiteral("Invalid annotation JSON syntax: ") + parseErr.errorString();
        return false;
    }

    const QJsonObject root = doc.object();
    if (!root.contains(QStringLiteral("schemaVersion"))
        || !root.value(QStringLiteral("schemaVersion")).isDouble()) {
        if (errorOut) *errorOut = QStringLiteral("Missing numeric schemaVersion in annotation JSON.");
        return false;
    }
    const int ver = root.value(QStringLiteral("schemaVersion")).toInt(-1);
    if (ver != kSchemaVersion) {
        if (errorOut) {
            *errorOut = QStringLiteral("Unsupported annotation JSON schemaVersion: %1").arg(ver);
        }
        return false;
    }

    const QJsonValue itemsVal = root.value(QStringLiteral("items"));
    if (!itemsVal.isArray()) {
        if (errorOut) *errorOut = QStringLiteral("Missing 'items' array in annotation JSON.");
        return false;
    }
    const QJsonArray itemsArr = itemsVal.toArray();
    if (itemsArr.size() > kMaxJsonItems) {
        if (errorOut) *errorOut = QStringLiteral("Annotation JSON exceeds maximum item limit.");
        return false;
    }

    QList<Entry> parsedEntries;
    parsedEntries.reserve(itemsArr.size());
    int maxId = 0;

    for (qsizetype i = 0; i < itemsArr.size(); ++i) {
        if (!itemsArr.at(i).isObject()) {
            if (errorOut) *errorOut = QStringLiteral("Annotation item #%1 is not an object.").arg(i);
            return false;
        }
        const QJsonObject obj = itemsArr.at(i).toObject();

        VectorAnnotationItem it;
        if (!keyToType(obj.value(QStringLiteral("type")).toString(), it.type)) {
            if (errorOut) {
                *errorOut = QStringLiteral("Unknown annotation item type at #%1: %2")
                                .arg(i)
                                .arg(obj.value(QStringLiteral("type")).toString());
            }
            return false;
        }

        const QJsonValue ptsVal = obj.value(QStringLiteral("points"));
        if (!ptsVal.isArray()) {
            if (errorOut) *errorOut = QStringLiteral("Missing points array at item #%1.").arg(i);
            return false;
        }
        const QJsonArray ptsArr = ptsVal.toArray();
        if (ptsArr.isEmpty() || ptsArr.size() > kMaxItemPoints) {
            if (errorOut) *errorOut = QStringLiteral("Invalid point count at item #%1.").arg(i);
            return false;
        }
        it.points.reserve(ptsArr.size());
        for (qsizetype pIdx = 0; pIdx < ptsArr.size(); ++pIdx) {
            if (!ptsArr.at(pIdx).isArray()) {
                if (errorOut) *errorOut = QStringLiteral("Point is not [x,y] pair at item #%1.").arg(i);
                return false;
            }
            const QJsonArray pair = ptsArr.at(pIdx).toArray();
            if (pair.size() != 2 || !pair.at(0).isDouble() || !pair.at(1).isDouble()) {
                if (errorOut) *errorOut = QStringLiteral("Non-numeric point coordinate at item #%1.").arg(i);
                return false;
            }
            const double dx = pair.at(0).toDouble();
            const double dy = pair.at(1).toDouble();
            if (!std::isfinite(dx) || !std::isfinite(dy)
                || std::abs(dx) > kMaxCoordinateAbs || std::abs(dy) > kMaxCoordinateAbs) {
                if (errorOut) *errorOut = QStringLiteral("Coordinate out of bounds at item #%1.").arg(i);
                return false;
            }
            it.points.push_back(QPoint(qRound(dx), qRound(dy)));
        }

        if (obj.contains(QStringLiteral("color"))) {
            const QColor col(obj.value(QStringLiteral("color")).toString());
            if (!col.isValid()) {
                if (errorOut) *errorOut = QStringLiteral("Invalid color value at item #%1.").arg(i);
                return false;
            }
            it.color = col;
        }

        it.lineWidth = std::clamp(obj.value(QStringLiteral("lineWidth")).toInt(3), 1, 96);
        const double rawOpacity = obj.value(QStringLiteral("opacity")).toDouble(1.0);
        if (!std::isfinite(rawOpacity)) {
            if (errorOut) *errorOut = QStringLiteral("Invalid opacity at item #%1.").arg(i);
            return false;
        }
        it.opacity = std::clamp(rawOpacity, 0.0, 1.0);

        if (obj.contains(QStringLiteral("fillMode"))) {
            if (!keyToFillMode(obj.value(QStringLiteral("fillMode")).toString(), it.fillMode)) {
                if (errorOut) *errorOut = QStringLiteral("Invalid fillMode at item #%1.").arg(i);
                return false;
            }
        }
        if (obj.contains(QStringLiteral("arrowCap"))) {
            if (!keyToArrowCap(obj.value(QStringLiteral("arrowCap")).toString(), it.arrowCap)) {
                if (errorOut) *errorOut = QStringLiteral("Invalid arrowCap at item #%1.").arg(i);
                return false;
            }
        }
        if (obj.contains(QStringLiteral("blurMode"))) {
            if (!keyToBlurMode(obj.value(QStringLiteral("blurMode")).toString(), it.blurMode)) {
                if (errorOut) *errorOut = QStringLiteral("Invalid blurMode at item #%1.").arg(i);
                return false;
            }
        }
        if (it.type == VectorAnnotationType::Mosaic)
            it.blurMode = VectorBlurMode::Mosaic;

        it.text            = obj.value(QStringLiteral("text")).toString();
        it.text2           = obj.value(QStringLiteral("text2")).toString();
        it.fontPointSize   = std::clamp(obj.value(QStringLiteral("fontPointSize")).toInt(18), 8, 144);
        it.textBackplate   = obj.value(QStringLiteral("textBackplate")).toBool(true);
        it.number          = std::clamp(obj.value(QStringLiteral("number")).toInt(1), 1, 9999);
        it.blurStrength    = std::clamp(obj.value(QStringLiteral("blurStrength")).toInt(12), 1, 64);
        it.smooth          = obj.value(QStringLiteral("smooth")).toBool(true);
        it.highlightStroke = obj.value(QStringLiteral("highlightStroke")).toBool(false);
        it.visible         = obj.value(QStringLiteral("visible")).toBool(true);

        int entryId = obj.value(QStringLiteral("id")).toInt(int(i) + 1);
        if (entryId <= 0)
            entryId = maxId + 1;
        for (const Entry& existing : parsedEntries) {
            if (existing.id == entryId) {
                entryId = maxId + 1;
                break;
            }
        }
        maxId = std::max(maxId, entryId);
        parsedEntries.push_back(Entry{entryId, std::move(it)});
    }

    m_entries = std::move(parsedEntries);
    m_nextId  = maxId + 1;
    clearUndoStack();
    return true;
}

QImage VectorAnnotationDoc::compositeBaseWithJson(const QImage& rawBaseRgba,
                                                  const QString& annotationJson) {
    if (rawBaseRgba.isNull() || annotationJson.trimmed().isEmpty())
        return rawBaseRgba;
    VectorAnnotationDoc doc;
    if (!doc.fromJson(annotationJson))
        return rawBaseRgba;
    return doc.flatten(rawBaseRgba);
}

}  // namespace janus::uikit
