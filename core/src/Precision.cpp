#include "janus/core/Precision.h"

#include <QRgb>
#include <QRgba64>

namespace janus::core {

bool isDeepColor(const QImage& image) {
    switch (image.format()) {
    case QImage::Format_Grayscale16:
    case QImage::Format_RGBX64:
    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
    case QImage::Format_RGBX16FPx4:
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBA16FPx4_Premultiplied:
    case QImage::Format_RGBX32FPx4:
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBA32FPx4_Premultiplied:
        return true;
    default:
        return false;
    }
}

QImage::Format workingFormatFor(const QImage& source) {
    return isDeepColor(source) ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
}

QImage toWorkingFormat(const QImage& source) {
    if (source.isNull()) return source;
    const QImage::Format target = workingFormatFor(source);
    if (source.format() == target) return source;
    return source.convertToFormat(target);
}

void readNormalizedRow(const QImage& image, int y, float* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        const auto* row = reinterpret_cast<const QRgba64*>(image.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgba64 px = row[x];
            rgba[x * 4 + 0] = px.red()   / 65535.0f;
            rgba[x * 4 + 1] = px.green() / 65535.0f;
            rgba[x * 4 + 2] = px.blue()  / 65535.0f;
            rgba[x * 4 + 3] = px.alpha() / 65535.0f;
        }
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for (int x = 0; x < w; ++x) {
        const QRgb px = row[x];
        rgba[x * 4 + 0] = qRed(px)   / 255.0f;
        rgba[x * 4 + 1] = qGreen(px) / 255.0f;
        rgba[x * 4 + 2] = qBlue(px)  / 255.0f;
        rgba[x * 4 + 3] = qAlpha(px) / 255.0f;
    }
}

namespace {
inline float clamp01(float v) {
    // !(v >= 0):NaN 与负值统一归 0(NaN 一切比较为 false,不能只写 v < 0)。
    if (!(v >= 0.0f)) return 0.0f;
    return v > 1.0f ? 1.0f : v;
}

inline int clampCode(int c) {
    return c < 0 ? 0 : (c > 65535 ? 65535 : c);
}
}  // namespace

void writeNormalizedRow(QImage& image, int y, const float* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            row[x] = qRgba64(quint16(qRound(clamp01(rgba[x * 4 + 0]) * 65535.0f)),
                             quint16(qRound(clamp01(rgba[x * 4 + 1]) * 65535.0f)),
                             quint16(qRound(clamp01(rgba[x * 4 + 2]) * 65535.0f)),
                             quint16(qRound(clamp01(rgba[x * 4 + 3]) * 65535.0f)));
        }
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < w; ++x) {
        row[x] = qRgba(qRound(clamp01(rgba[x * 4 + 0]) * 255.0f),
                       qRound(clamp01(rgba[x * 4 + 1]) * 255.0f),
                       qRound(clamp01(rgba[x * 4 + 2]) * 255.0f),
                       qRound(clamp01(rgba[x * 4 + 3]) * 255.0f));
    }
}

void readCodeValueRow(const QImage& image, int y, int* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        const auto* row = reinterpret_cast<const QRgba64*>(image.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgba64 px = row[x];
            rgba[x * 4 + 0] = px.red();
            rgba[x * 4 + 1] = px.green();
            rgba[x * 4 + 2] = px.blue();
            rgba[x * 4 + 3] = px.alpha();
        }
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
    for (int x = 0; x < w; ++x) {
        const QRgb px = row[x];
        rgba[x * 4 + 0] = qRed(px)   * 257;
        rgba[x * 4 + 1] = qGreen(px) * 257;
        rgba[x * 4 + 2] = qBlue(px)  * 257;
        rgba[x * 4 + 3] = qAlpha(px) * 257;
    }
}

void writeCodeValueRow(QImage& image, int y, const int* rgba) {
    Q_ASSERT(y >= 0 && y < image.height());
    const int w = image.width();
    if (image.format() == QImage::Format_RGBA64) {
        auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            row[x] = qRgba64(quint16(clampCode(rgba[x * 4 + 0])),
                             quint16(clampCode(rgba[x * 4 + 1])),
                             quint16(clampCode(rgba[x * 4 + 2])),
                             quint16(clampCode(rgba[x * 4 + 3])));
        }
        return;
    }
    Q_ASSERT(image.format() == QImage::Format_ARGB32);
    auto* row = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < w; ++x) {
        row[x] = qRgba(qRound(clampCode(rgba[x * 4 + 0]) / 257.0),
                       qRound(clampCode(rgba[x * 4 + 1]) / 257.0),
                       qRound(clampCode(rgba[x * 4 + 2]) / 257.0),
                       qRound(clampCode(rgba[x * 4 + 3]) / 257.0));
    }
}

}  // namespace janus::core
