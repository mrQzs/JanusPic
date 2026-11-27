#include "janus/core/ExrDisplay.h"

#include <QColorSpace>
#include <QFloat16>
#include <QRgb>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace janus::core {
namespace {

inline float sanitizePositive(float v) noexcept {
    if (std::isnan(v) || v <= 0.0f) return 0.0f;
    if (std::isinf(v)) return 1e6f;
    return std::min(v, 1e6f);
}

inline float sanitizeAlpha(float a) noexcept {
    if (!std::isfinite(a)) return 1.0f;
    return std::clamp(a, 0.0f, 1.0f);
}

inline float applyToneMap(float x, ToneMapMode mode) noexcept {
    if (std::isnan(x) || x <= 0.0f) return 0.0f;
    if (std::isinf(x)) return 1.0f;
    // Clamp before quadratic curve so extreme finite float highlights saturate to white
    // rather than overflowing to Inf / Inf = NaN.
    x = std::min(x, 1e6f);
    switch (mode) {
    case ToneMapMode::Aces: {
        // Narkowicz 2015 fitted ACES filmic curve.
        constexpr float a = 2.51f;
        constexpr float b = 0.03f;
        constexpr float c = 2.43f;
        constexpr float d = 0.59f;
        constexpr float e = 0.14f;
        const float num = x * (a * x + b);
        const float den = x * (c * x + d) + e;
        return den > 0.0f ? std::clamp(num / den, 0.0f, 1.0f) : 0.0f;
    }
    case ToneMapMode::Reinhard:
        return std::clamp(x / (1.0f + x), 0.0f, 1.0f);
    case ToneMapMode::Linear:
        return std::clamp(x, 0.0f, 1.0f);
    }
    return std::clamp(x, 0.0f, 1.0f);
}

inline quint8 linearToSrgb8(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    const float encoded = (c <= 0.0031308f)
        ? (12.92f * c)
        : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return quint8(std::clamp(int(std::lround(encoded * 255.0f)), 0, 255));
}

inline quint8 linearToLinear8(float c) noexcept {
    c = std::clamp(c, 0.0f, 1.0f);
    return quint8(std::clamp(int(std::lround(c * 255.0f)), 0, 255));
}

inline void readPixelFloat(const QImage& img, int x, int y,
                           float& r, float& g, float& b, float& a) noexcept {
    switch (img.format()) {
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBX32FPx4: {
        const auto* row = reinterpret_cast<const float*>(img.constScanLine(y));
        const qsizetype off = qsizetype(x) * 4;
        r = row[off + 0];
        g = row[off + 1];
        b = row[off + 2];
        a = img.format() == QImage::Format_RGBX32FPx4 ? 1.0f : row[off + 3];
        return;
    }
    case QImage::Format_RGBA32FPx4_Premultiplied: {
        const auto* row = reinterpret_cast<const float*>(img.constScanLine(y));
        const qsizetype off = qsizetype(x) * 4;
        a = sanitizeAlpha(row[off + 3]);
        const float inv = a > 1e-6f ? (1.0f / a) : 0.0f;
        r = row[off + 0] * inv;
        g = row[off + 1] * inv;
        b = row[off + 2] * inv;
        return;
    }
    case QImage::Format_RGBA16FPx4:
    case QImage::Format_RGBX16FPx4: {
        const auto* row = reinterpret_cast<const qfloat16*>(img.constScanLine(y));
        const qsizetype off = qsizetype(x) * 4;
        r = float(row[off + 0]);
        g = float(row[off + 1]);
        b = float(row[off + 2]);
        a = img.format() == QImage::Format_RGBX16FPx4 ? 1.0f : float(row[off + 3]);
        return;
    }
    case QImage::Format_RGBA16FPx4_Premultiplied: {
        const auto* row = reinterpret_cast<const qfloat16*>(img.constScanLine(y));
        const qsizetype off = qsizetype(x) * 4;
        a = sanitizeAlpha(float(row[off + 3]));
        const float inv = a > 1e-6f ? (1.0f / a) : 0.0f;
        r = float(row[off + 0]) * inv;
        g = float(row[off + 1]) * inv;
        b = float(row[off + 2]) * inv;
        return;
    }
    default:
        r = g = b = 0.0f;
        a = 1.0f;
        return;
    }
}

}  // namespace

bool isFloatImageFormat(QImage::Format format) noexcept {
    switch (format) {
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

QImage renderFloatPreview(const QImage& floatImage, const FloatPreviewOptions& options) {
    if (floatImage.isNull()) return {};
    if (!isFloatImageFormat(floatImage.format()))
        return floatImage.convertToFormat(QImage::Format_ARGB32);

    const int w = floatImage.width();
    const int h = floatImage.height();
    QImage out(w, h, QImage::Format_ARGB32);
    if (out.isNull()) return {};
    out.setColorSpace(QColorSpace::SRgb);

    const float clampedEv = std::clamp(
        std::isfinite(options.exposureEv) ? options.exposureEv : 0.0f, -6.0f, 6.0f);
    const float gain = std::pow(2.0f, clampedEv);

    for (int y = 0; y < h; ++y) {
        auto* dst = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < w; ++x) {
            float r = 0.0f, g = 0.0f, b = 0.0f, a = 1.0f;
            readPixelFloat(floatImage, x, y, r, g, b, a);
            const float sr = sanitizePositive(r) * gain;
            const float sg = sanitizePositive(g) * gain;
            const float sb = sanitizePositive(b) * gain;
            const float sa = sanitizeAlpha(a);

            switch (options.channel) {
            case PreviewChannel::Rgb: {
                const quint8 ro = linearToSrgb8(applyToneMap(sr, options.toneMap));
                const quint8 go = linearToSrgb8(applyToneMap(sg, options.toneMap));
                const quint8 bo = linearToSrgb8(applyToneMap(sb, options.toneMap));
                const quint8 ao = linearToLinear8(sa);
                dst[x] = qRgba(ro, go, bo, ao);
                break;
            }
            case PreviewChannel::Red: {
                const quint8 v = linearToSrgb8(applyToneMap(sr, options.toneMap));
                dst[x] = qRgba(v, v, v, 255);
                break;
            }
            case PreviewChannel::Green: {
                const quint8 v = linearToSrgb8(applyToneMap(sg, options.toneMap));
                dst[x] = qRgba(v, v, v, 255);
                break;
            }
            case PreviewChannel::Blue: {
                const quint8 v = linearToSrgb8(applyToneMap(sb, options.toneMap));
                dst[x] = qRgba(v, v, v, 255);
                break;
            }
            case PreviewChannel::Alpha: {
                const quint8 v = linearToLinear8(sa);
                dst[x] = qRgba(v, v, v, 255);
                break;
            }
            case PreviewChannel::Luminance: {
                const float luma = 0.2126f * sr + 0.7152f * sg + 0.0722f * sb;
                const quint8 v = linearToSrgb8(applyToneMap(luma, options.toneMap));
                dst[x] = qRgba(v, v, v, 255);
                break;
            }
            }
        }
    }
    return out;
}

}  // namespace janus::core
