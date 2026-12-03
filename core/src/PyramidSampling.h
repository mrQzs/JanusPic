#pragma once

#include <QImage>
#include <QList>
#include <QtGui/qrgbafloat.h>

#include <algorithm>
#include <cmath>

namespace janus::core::detail {

constexpr bool isFloat32Format(QImage::Format format) noexcept {
    return format == QImage::Format_RGBA32FPx4 || format == QImage::Format_RGBX32FPx4
        || format == QImage::Format_RGBA32FPx4_Premultiplied;
}

constexpr bool isFloat16Format(QImage::Format format) noexcept {
    return format == QImage::Format_RGBA16FPx4 || format == QImage::Format_RGBX16FPx4
        || format == QImage::Format_RGBA16FPx4_Premultiplied;
}

struct AreaSample {
    double red = 0;
    double green = 0;
    double blue = 0;
    double alpha = 0;
};

inline AreaSample integerSample(QRgba64 value) noexcept {
    return {double(value.red()), double(value.green()), double(value.blue()), double(value.alpha())};
}

template <QImage::Format Format>
inline AreaSample samplePixel(const QImage& image, const uchar* row, int x, int y) {
    if constexpr (Format == QImage::Format_RGBA32FPx4 || Format == QImage::Format_RGBX32FPx4
                  || Format == QImage::Format_RGBA32FPx4_Premultiplied) {
        auto value = reinterpret_cast<const QRgbaFloat32*>(row)[x];
        if constexpr (Format == QImage::Format_RGBA32FPx4_Premultiplied) value = value.unpremultiplied();
        return {value.red() * 65535.0, value.green() * 65535.0, value.blue() * 65535.0, value.alpha() * 65535.0};
    } else if constexpr (Format == QImage::Format_RGBA16FPx4 || Format == QImage::Format_RGBX16FPx4
                         || Format == QImage::Format_RGBA16FPx4_Premultiplied) {
        auto value = reinterpret_cast<const QRgbaFloat16*>(row)[x];
        if constexpr (Format == QImage::Format_RGBA16FPx4_Premultiplied) value = value.unpremultiplied();
        return {value.red() * 65535.0, value.green() * 65535.0, value.blue() * 65535.0, value.alpha() * 65535.0};
    } else if constexpr (Format == QImage::Format_RGBA64 || Format == QImage::Format_RGBX64
                         || Format == QImage::Format_RGBA64_Premultiplied) {
        auto value = reinterpret_cast<const QRgba64*>(row)[x];
        if constexpr (Format == QImage::Format_RGBX64) value.setAlpha(65535);
        if constexpr (Format == QImage::Format_RGBA64_Premultiplied) value = value.unpremultiplied();
        return integerSample(value);
    } else if constexpr (Format == QImage::Format_ARGB32 || Format == QImage::Format_RGB32
                         || Format == QImage::Format_ARGB32_Premultiplied) {
        auto value = QRgba64::fromArgb32(reinterpret_cast<const QRgb*>(row)[x]);
        if constexpr (Format == QImage::Format_RGB32) value.setAlpha(65535);
        if constexpr (Format == QImage::Format_ARGB32_Premultiplied) value = value.unpremultiplied();
        return integerSample(value);
    } else if constexpr (Format == QImage::Format_RGBA8888 || Format == QImage::Format_RGBX8888
                         || Format == QImage::Format_RGBA8888_Premultiplied) {
        const auto* value = row + qsizetype(x) * 4;
        auto rgba = qRgba64(quint16(value[0] * 257), quint16(value[1] * 257), quint16(value[2] * 257),
                            Format == QImage::Format_RGBX8888 ? quint16(65535) : quint16(value[3] * 257));
        if constexpr (Format == QImage::Format_RGBA8888_Premultiplied) rgba = rgba.unpremultiplied();
        return integerSample(rgba);
    } else if constexpr (Format == QImage::Format_RGB888 || Format == QImage::Format_BGR888) {
        const auto* value = row + qsizetype(x) * 3;
        return {double(value[Format == QImage::Format_RGB888 ? 0 : 2] * 257), double(value[1] * 257),
                double(value[Format == QImage::Format_RGB888 ? 2 : 0] * 257), 65535};
    } else if constexpr (Format == QImage::Format_Grayscale16) {
        const double value = reinterpret_cast<const quint16*>(row)[x];
        return {value, value, value, 65535};
    } else if constexpr (Format == QImage::Format_Grayscale8) {
        const double value = row[x] * 257;
        return {value, value, value, 65535};
    } else if constexpr (Format == QImage::Format_Alpha8) {
        return {0, 0, 0, double(row[x] * 257)};
    } else {
        return integerSample(image.pixelColor(x, y).rgba64());
    }
}

struct AreaFootprint {
    double left;
    double right;
    int first;
    int last;
    double firstWeight;
    double lastWeight;
};

inline QList<AreaFootprint> computeHorizontalFootprints(int origin, int count, int sourceWidth, int targetWidth) {
    QList<AreaFootprint> result;
    result.reserve(count);
    const double scale = double(sourceWidth) / targetWidth;
    for (int x = 0; x < count; ++x) {
        const double left = (origin + x) * scale;
        const double right = (origin + x + 1.0) * scale;
        const int first = int(std::floor(left));
        const int last = std::min(sourceWidth, int(std::ceil(right)));
        result.append({left, right, first, last,
            std::min(right, first + 1.0) - std::max(left, double(first)),
            std::min(right, double(last)) - std::max(left, double(last - 1))});
    }
    return result;
}

template <bool Fp32, bool Fp16, bool AlphaOnly>
inline void writeAreaPixel(uchar* destination, QImage::Format outputFormat, int x,
                           double sumRed, double sumGreen, double sumBlue, double sumAlpha,
                           double pixelArea) {
    if constexpr (Fp32 || Fp16) {
        const float a = float(sumAlpha / (pixelArea * 65535.0));
        const float r = sumAlpha > 0 ? float(sumRed / sumAlpha / 65535.0) : 0;
        const float g = sumAlpha > 0 ? float(sumGreen / sumAlpha / 65535.0) : 0;
        const float b = sumAlpha > 0 ? float(sumBlue / sumAlpha / 65535.0) : 0;
        if constexpr (Fp32) reinterpret_cast<QRgbaFloat32*>(destination)[x] = {r, g, b, a};
        else reinterpret_cast<QRgbaFloat16*>(destination)[x] = {qfloat16(r), qfloat16(g), qfloat16(b), qfloat16(a)};
    } else {
        const auto channel = [](double value) { return quint16(std::clamp(std::lround(value), 0L, 65535L)); };
        const auto a = channel(sumAlpha / pixelArea);
        const auto r = channel(sumAlpha > 0 ? sumRed / sumAlpha : 0);
        const auto g = channel(sumAlpha > 0 ? sumGreen / sumAlpha : 0);
        const auto b = channel(sumAlpha > 0 ? sumBlue / sumAlpha : 0);
        if (outputFormat == QImage::Format_RGBA64) {
            reinterpret_cast<QRgba64*>(destination)[x] = qRgba64(r, g, b, a);
        } else if (outputFormat == QImage::Format_ARGB32) {
            reinterpret_cast<QRgb*>(destination)[x] = qRgba((r + 128) / 257, (g + 128) / 257, (b + 128) / 257, (a + 128) / 257);
        } else if (outputFormat == QImage::Format_Grayscale16) {
            reinterpret_cast<quint16*>(destination)[x] = r;
        } else {
            destination[x] = uchar(((AlphaOnly ? a : r) + 128) / 257);
        }
    }
}

template <typename Fn>
inline decltype(auto) dispatchPyramidFormat(QImage::Format format, Fn&& render) {
    switch (format) {
    case QImage::Format_RGB32: return render.template operator()<QImage::Format_RGB32>();
    case QImage::Format_ARGB32: return render.template operator()<QImage::Format_ARGB32>();
    case QImage::Format_ARGB32_Premultiplied: return render.template operator()<QImage::Format_ARGB32_Premultiplied>();
    case QImage::Format_RGB888: return render.template operator()<QImage::Format_RGB888>();
    case QImage::Format_BGR888: return render.template operator()<QImage::Format_BGR888>();
    case QImage::Format_RGBX8888: return render.template operator()<QImage::Format_RGBX8888>();
    case QImage::Format_RGBA8888: return render.template operator()<QImage::Format_RGBA8888>();
    case QImage::Format_RGBA8888_Premultiplied: return render.template operator()<QImage::Format_RGBA8888_Premultiplied>();
    case QImage::Format_RGBX64: return render.template operator()<QImage::Format_RGBX64>();
    case QImage::Format_RGBA64: return render.template operator()<QImage::Format_RGBA64>();
    case QImage::Format_RGBA64_Premultiplied: return render.template operator()<QImage::Format_RGBA64_Premultiplied>();
    case QImage::Format_Grayscale8: return render.template operator()<QImage::Format_Grayscale8>();
    case QImage::Format_Grayscale16: return render.template operator()<QImage::Format_Grayscale16>();
    case QImage::Format_Alpha8: return render.template operator()<QImage::Format_Alpha8>();
    case QImage::Format_RGBX16FPx4: return render.template operator()<QImage::Format_RGBX16FPx4>();
    case QImage::Format_RGBA16FPx4: return render.template operator()<QImage::Format_RGBA16FPx4>();
    case QImage::Format_RGBA16FPx4_Premultiplied: return render.template operator()<QImage::Format_RGBA16FPx4_Premultiplied>();
    case QImage::Format_RGBX32FPx4: return render.template operator()<QImage::Format_RGBX32FPx4>();
    case QImage::Format_RGBA32FPx4: return render.template operator()<QImage::Format_RGBA32FPx4>();
    case QImage::Format_RGBA32FPx4_Premultiplied: return render.template operator()<QImage::Format_RGBA32FPx4_Premultiplied>();
    default: return render.template operator()<QImage::Format_Invalid>();
    }
}

}  // namespace janus::core::detail
