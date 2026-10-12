// Frozen pre-stage-2 area kernel. Keep independent of production scanline dispatch.
#pragma once
#include "janus/core/IImagePyramid.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/Precision.h"

#include <QColorSpace>
#include <QtGui/qrgbafloat.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace pyramid_reference {
using namespace janus::core;
namespace {
constexpr qint64 kPreviewBytes = 16LL * 1024 * 1024;
bool cancelled(const std::atomic_bool* flag) { return flag && flag->load(std::memory_order_relaxed); }
bool validRegion(QSize size, const QRect& region) {
    return region.x() >= 0 && region.y() >= 0 && region.width() > 0 && region.height() > 0
        && region.width() <= 512 && region.height() <= 512
        && qint64(region.x()) + region.width() <= size.width()
        && qint64(region.y()) + region.height() <= size.height();
}
bool validLevels(const QList<QSize>& sizes) {
    if (sizes.isEmpty() || sizes.size() > 64) return false;
    QSize previous;
    for (const auto& size : sizes) {
        if (size.width() <= 0 || size.height() <= 0) return false;
        if (!previous.isEmpty() && (size.width() > previous.width() || size.height() > previous.height() || size == previous)) return false;
        previous = size;
    }
    return true;
}
void copyMetadata(const QImage& source, QImage& target) {
    copyImageAttributes(source, target);
    // Pyramid coordinates and dimensions always describe physical pixels.
    target.setDevicePixelRatio(1.0);
    target.setColorTable(source.colorTable());
}
struct Sample { double red, green, blue, alpha; };
Sample sampleAt(const QImage& image, int x, int y) {
    const auto format = image.format();
    if (format == QImage::Format_RGBA32FPx4 || format == QImage::Format_RGBX32FPx4 || format == QImage::Format_RGBA32FPx4_Premultiplied) {
        auto value = reinterpret_cast<const QRgbaFloat32*>(image.constScanLine(y))[x];
        if (format == QImage::Format_RGBA32FPx4_Premultiplied) value = value.unpremultiplied();
        return {value.red() * 65535.0, value.green() * 65535.0, value.blue() * 65535.0, value.alpha() * 65535.0};
    }
    if (format == QImage::Format_RGBA16FPx4 || format == QImage::Format_RGBX16FPx4 || format == QImage::Format_RGBA16FPx4_Premultiplied) {
        auto value = reinterpret_cast<const QRgbaFloat16*>(image.constScanLine(y))[x];
        if (format == QImage::Format_RGBA16FPx4_Premultiplied) value = value.unpremultiplied();
        return {value.red() * 65535.0, value.green() * 65535.0, value.blue() * 65535.0, value.alpha() * 65535.0};
    }
    const QRgba64 value = image.pixelColor(x, y).rgba64();
    return {double(value.red()), double(value.green()), double(value.blue()), double(value.alpha())};
}

class ReferenceMemoryPyramid final : public IImagePyramid {
public:
    explicit ReferenceMemoryPyramid(QImage image) : m_image(std::move(image)) {
        QSize size = m_image.size();
        while (!size.isEmpty()) {
            m_sizes.append(size);
            if (size == QSize(1, 1)) break;
            size = QSize(size.width() / 2 + size.width() % 2, size.height() / 2 + size.height() % 2);
        }
    }
    QList<QSize> levelSizes() const override { return m_sizes; }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        if (cancelled(cancel) || level < 0 || level >= m_sizes.size() || !validRegion(m_sizes[level], region)) return {};
        try {
            if (level == 0) {
                auto image = m_image.copy(region);
                image.setDevicePixelRatio(1.0);
                return cancelled(cancel) ? QImage{} : image;
            }
            const auto sourceFormat = m_image.format();
            const bool gray = sourceFormat == QImage::Format_Grayscale8 || sourceFormat == QImage::Format_Grayscale16;
            const bool alphaOnly = sourceFormat == QImage::Format_Alpha8;
            const bool float32 = sourceFormat == QImage::Format_RGBX32FPx4 || sourceFormat == QImage::Format_RGBA32FPx4
                || sourceFormat == QImage::Format_RGBA32FPx4_Premultiplied;
            const bool float16 = sourceFormat == QImage::Format_RGBX16FPx4 || sourceFormat == QImage::Format_RGBA16FPx4
                || sourceFormat == QImage::Format_RGBA16FPx4_Premultiplied;
            const auto format = float32 ? QImage::Format_RGBA32FPx4 : float16 ? QImage::Format_RGBA16FPx4 : gray || alphaOnly ? sourceFormat
                : isDeepColor(m_image) ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
            QImage output(region.size(), format);
            if (output.isNull()) return {};
            copyMetadata(m_image, output);
            // Every destination pixel uses its global footprint in level zero.
            // Independent tile requests therefore share exactly the same area
            // filter at their boundaries, including odd-sized source images.
            const double sx = double(m_image.width()) / m_sizes[level].width();
            const double sy = double(m_image.height()) / m_sizes[level].height();
            for (int y = 0; y < region.height(); ++y) {
                if (cancelled(cancel)) return {};
                const double top = (region.y() + y) * sy, bottom = (region.y() + y + 1.0) * sy;
                const int firstY = int(std::floor(top)), lastY = std::min(m_image.height(), int(std::ceil(bottom)));
                for (int x = 0; x < region.width(); ++x) {
                    const double left = (region.x() + x) * sx, right = (region.x() + x + 1.0) * sx;
                    const int firstX = int(std::floor(left)), lastX = std::min(m_image.width(), int(std::ceil(right)));
                    double red = 0, green = 0, blue = 0, alpha = 0;
                    for (int iy = firstY; iy < lastY; ++iy) {
                        if (cancelled(cancel)) return {};
                        const double wy = std::min(bottom, iy + 1.0) - std::max(top, double(iy));
                        for (int ix = firstX; ix < lastX; ++ix) {
                            if ((ix & 4095) == 0 && cancelled(cancel)) return {};
                            const double weight = wy * (std::min(right, ix + 1.0) - std::max(left, double(ix)));
                            const auto value = sampleAt(m_image, ix, iy);
                            if (!std::isfinite(value.red) || !std::isfinite(value.green) || !std::isfinite(value.blue) || !std::isfinite(value.alpha)) return {};
                            const double weightedAlpha = weight * value.alpha;
                            alpha += weightedAlpha;
                            red += weightedAlpha * value.red; green += weightedAlpha * value.green; blue += weightedAlpha * value.blue;
                        }
                    }
                    if (float32 || float16) {
                        const float a = float(alpha / ((right - left) * (bottom - top) * 65535.0));
                        const float r = alpha > 0 ? float(red / alpha / 65535.0) : 0;
                        const float g = alpha > 0 ? float(green / alpha / 65535.0) : 0;
                        const float b = alpha > 0 ? float(blue / alpha / 65535.0) : 0;
                        if (float32) reinterpret_cast<QRgbaFloat32*>(output.scanLine(y))[x] = {r, g, b, a};
                        else reinterpret_cast<QRgbaFloat16*>(output.scanLine(y))[x] = {qfloat16(r), qfloat16(g), qfloat16(b), qfloat16(a)};
                        continue;
                    }
                    const auto channel = [](double value) { return quint16(std::clamp(std::lround(value), 0L, 65535L)); };
                    const auto a = channel(alpha / ((right - left) * (bottom - top)));
                    const auto r = channel(alpha > 0 ? red / alpha : 0);
                    const auto g = channel(alpha > 0 ? green / alpha : 0);
                    const auto b = channel(alpha > 0 ? blue / alpha : 0);
                    if (format == QImage::Format_RGBA64) reinterpret_cast<QRgba64*>(output.scanLine(y))[x] = qRgba64(r, g, b, a);
                    else if (format == QImage::Format_ARGB32) reinterpret_cast<QRgb*>(output.scanLine(y))[x] = qRgba((r + 128) / 257, (g + 128) / 257, (b + 128) / 257, (a + 128) / 257);
                    else if (format == QImage::Format_Grayscale16) reinterpret_cast<quint16*>(output.scanLine(y))[x] = r;
                    else output.scanLine(y)[x] = uchar(((alphaOnly ? a : r) + 128) / 257);
                }
            }
            return cancelled(cancel) ? QImage{} : output;
        } catch (...) { return {}; }
    }
private:
    QImage m_image;
    QList<QSize> m_sizes;
};
} // namespace

} // namespace pyramid_reference
