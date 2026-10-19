#include "janus/core/IImagePyramid.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/Precision.h"
#include "janus/base/PerfTrace.h"

#include <QColorSpace>
#include <QtGui/qrgbafloat.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace janus::core {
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
Sample integerSample(QRgba64 value) {
    return {double(value.red()), double(value.green()), double(value.blue()), double(value.alpha())};
}
template<QImage::Format Format>
Sample sampleAt(const QImage& image, const uchar* row, int x, int y) {
    if constexpr (Format == QImage::Format_RGBA32FPx4 || Format == QImage::Format_RGBX32FPx4
                  || Format == QImage::Format_RGBA32FPx4_Premultiplied) {
        auto value = reinterpret_cast<const QRgbaFloat32*>(row)[x];
        if constexpr (Format == QImage::Format_RGBA32FPx4_Premultiplied) value = value.unpremultiplied();
        // Preserve the original FP kernel, including the stored RGBX alpha and
        // out-of-range finite channels; do not round through QColor/QRgba64.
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
        // pixelColor expands to 16 bits BEFORE unpremultiplication. Using the
        // 8-bit qUnpremultiply shortcut here would change low-alpha colors.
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
        // Packed, indexed and monochrome layouts retain Qt's exact conversion
        // semantics. No whole-image conversion or additional image is held.
        return integerSample(image.pixelColor(x, y).rgba64());
    }
}

struct Footprint {
    double left, right;
    int first, last;
    double firstWeight, lastWeight;
};

// The list is bounded by the requested tile width (at most 512), not the size
// of level zero. Interior coverage is exactly one; edge weights are computed
// once, using the same floating-point expressions as the original area kernel.
QList<Footprint> horizontalFootprints(int origin, int count, int sourceWidth, int targetWidth) {
    QList<Footprint> result;
    result.reserve(count);
    const double scale = double(sourceWidth) / targetWidth;
    for (int x = 0; x < count; ++x) {
        const double left = (origin + x) * scale, right = (origin + x + 1.0) * scale;
        const int first = int(std::floor(left)), last = std::min(sourceWidth, int(std::ceil(right)));
        result.append({left, right, first, last,
            std::min(right, first + 1.0) - std::max(left, double(first)),
            std::min(right, double(last)) - std::max(left, double(last - 1))});
    }
    return result;
}

template<QImage::Format SourceFormat>
QImage areaRegion(const QImage& image, QImage output, QSize target, const QRect& region,
                  const QList<Footprint>& columns, const std::atomic_bool* cancel) {
    const auto format = output.format();
    constexpr bool float32 = SourceFormat == QImage::Format_RGBX32FPx4 || SourceFormat == QImage::Format_RGBA32FPx4
        || SourceFormat == QImage::Format_RGBA32FPx4_Premultiplied;
    constexpr bool float16 = SourceFormat == QImage::Format_RGBX16FPx4 || SourceFormat == QImage::Format_RGBA16FPx4
        || SourceFormat == QImage::Format_RGBA16FPx4_Premultiplied;
    constexpr bool alphaOnly = SourceFormat == QImage::Format_Alpha8;
    const double sy = double(image.height()) / target.height();
    const auto* bits = image.constBits();
    const qsizetype stride = image.bytesPerLine();
    for (int y = 0; y < region.height(); ++y) {
        if (cancelled(cancel)) return {};
        auto* destination = output.scanLine(y);
        const double top = (region.y() + y) * sy, bottom = (region.y() + y + 1.0) * sy;
        const int firstY = int(std::floor(top)), lastY = std::min(image.height(), int(std::ceil(bottom)));
        for (int x = 0; x < region.width(); ++x) {
            const auto& column = columns[x];
            double red = 0, green = 0, blue = 0, alpha = 0;
            for (int iy = firstY; iy < lastY; ++iy) {
                if (cancelled(cancel)) return {};
                const auto* row = bits + qsizetype(iy) * stride;
                const double wy = std::min(bottom, iy + 1.0) - std::max(top, double(iy));
                for (int ix = column.first; ix < column.last; ++ix) {
                    if ((ix & 4095) == 0 && cancelled(cancel)) return {};
                    const double wx = ix == column.first ? column.firstWeight : ix == column.last - 1 ? column.lastWeight : 1.0;
                    const double weight = wy * wx;
                    const auto value = sampleAt<SourceFormat>(image, row, ix, iy);
                    if constexpr (float32 || float16) {
                        if (!std::isfinite(value.red) || !std::isfinite(value.green) || !std::isfinite(value.blue) || !std::isfinite(value.alpha)) return {};
                    }
                    const double weightedAlpha = weight * value.alpha;
                    alpha += weightedAlpha;
                    red += weightedAlpha * value.red; green += weightedAlpha * value.green; blue += weightedAlpha * value.blue;
                }
            }
            if constexpr (float32 || float16) {
                const float a = float(alpha / ((column.right - column.left) * (bottom - top) * 65535.0));
                const float r = alpha > 0 ? float(red / alpha / 65535.0) : 0;
                const float g = alpha > 0 ? float(green / alpha / 65535.0) : 0;
                const float b = alpha > 0 ? float(blue / alpha / 65535.0) : 0;
                if constexpr (float32) reinterpret_cast<QRgbaFloat32*>(destination)[x] = {r, g, b, a};
                else reinterpret_cast<QRgbaFloat16*>(destination)[x] = {qfloat16(r), qfloat16(g), qfloat16(b), qfloat16(a)};
            } else {
                const auto channel = [](double value) { return quint16(std::clamp(std::lround(value), 0L, 65535L)); };
                const auto a = channel(alpha / ((column.right - column.left) * (bottom - top)));
                const auto r = channel(alpha > 0 ? red / alpha : 0);
                const auto g = channel(alpha > 0 ? green / alpha : 0);
                const auto b = channel(alpha > 0 ? blue / alpha : 0);
                if (format == QImage::Format_RGBA64) reinterpret_cast<QRgba64*>(destination)[x] = qRgba64(r, g, b, a);
                else if (format == QImage::Format_ARGB32) reinterpret_cast<QRgb*>(destination)[x] = qRgba((r + 128) / 257, (g + 128) / 257, (b + 128) / 257, (a + 128) / 257);
                else if (format == QImage::Format_Grayscale16) reinterpret_cast<quint16*>(destination)[x] = r;
                else destination[x] = uchar(((alphaOnly ? a : r) + 128) / 257);
            }
        }
    }
    return cancelled(cancel) ? QImage{} : output;
}

class MemoryPyramid final : public IImagePyramid {
public:
    explicit MemoryPyramid(QImage image) : m_image(std::move(image)) {
        QSize size = m_image.size();
        while (!size.isEmpty()) {
            m_sizes.append(size);
            if (size == QSize(1, 1)) break;
            size = QSize(size.width() / 2 + size.width() % 2, size.height() / 2 + size.height() % 2);
        }
    }
    QList<QSize> levelSizes() const override { return m_sizes; }
    bool matchesBackingProof(const ExactImageBackingProof& proof) const { return proof.matchesSource(m_image); }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        janus::base::PerfScope trace("pyramid.memory.read_region");
        trace.outcome("failed");
        janus::base::perfCounter("pyramid.memory.level", level);
        if (cancelled(cancel) || level < 0 || level >= m_sizes.size() || !validRegion(m_sizes[level], region)) return {};
        try {
            if (level == 0) {
                auto image = m_image.copy(region);
                image.setDevicePixelRatio(1.0);
                trace.outcome(cancelled(cancel) ? "cancelled" : image.isNull() ? "failed" : "ok");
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
            // Keep the global footprint and accumulation order identical across
            // whole images and independent tile requests, including odd sizes.
            const auto columns = horizontalFootprints(region.x(), region.width(), m_image.width(), m_sizes[level].width());
            auto render = [&]<QImage::Format Format>() {
                return areaRegion<Format>(m_image, std::move(output), m_sizes[level], region, columns, cancel);
            };
            QImage result;
#define JANUS_PYRAMID_SCANLINE(Format) case QImage::Format: result = render.template operator()<QImage::Format>(); break
            switch (sourceFormat) {
                JANUS_PYRAMID_SCANLINE(Format_RGB32);
                JANUS_PYRAMID_SCANLINE(Format_ARGB32);
                JANUS_PYRAMID_SCANLINE(Format_ARGB32_Premultiplied);
                JANUS_PYRAMID_SCANLINE(Format_RGB888);
                JANUS_PYRAMID_SCANLINE(Format_BGR888);
                JANUS_PYRAMID_SCANLINE(Format_RGBX8888);
                JANUS_PYRAMID_SCANLINE(Format_RGBA8888);
                JANUS_PYRAMID_SCANLINE(Format_RGBA8888_Premultiplied);
                JANUS_PYRAMID_SCANLINE(Format_RGBX64);
                JANUS_PYRAMID_SCANLINE(Format_RGBA64);
                JANUS_PYRAMID_SCANLINE(Format_RGBA64_Premultiplied);
                JANUS_PYRAMID_SCANLINE(Format_Grayscale8);
                JANUS_PYRAMID_SCANLINE(Format_Grayscale16);
                JANUS_PYRAMID_SCANLINE(Format_Alpha8);
                JANUS_PYRAMID_SCANLINE(Format_RGBX16FPx4);
                JANUS_PYRAMID_SCANLINE(Format_RGBA16FPx4);
                JANUS_PYRAMID_SCANLINE(Format_RGBA16FPx4_Premultiplied);
                JANUS_PYRAMID_SCANLINE(Format_RGBX32FPx4);
                JANUS_PYRAMID_SCANLINE(Format_RGBA32FPx4);
                JANUS_PYRAMID_SCANLINE(Format_RGBA32FPx4_Premultiplied);
            default: result = render.template operator()<QImage::Format_Invalid>(); break;
            }
#undef JANUS_PYRAMID_SCANLINE
            trace.outcome(cancelled(cancel) ? "cancelled" : result.isNull() ? "failed" : "ok");
            return result;
        } catch (...) { return {}; }
    }
private:
    QImage m_image;
    QList<QSize> m_sizes;
};
} // namespace

std::shared_ptr<const IImagePyramid> makeMemoryPyramid(const QImage& image) {
    if (image.isNull()) return {};
    try { return std::make_shared<MemoryPyramid>(image); }
    catch (...) { return {}; }
}

bool memoryPyramidMatchesBackingProof(const std::shared_ptr<const IImagePyramid>& pyramid,
                                     const ExactImageBackingProof& proof) {
    const auto* memory = dynamic_cast<const MemoryPyramid*>(pyramid.get());
    return memory && memory->matchesBackingProof(proof);
}

QImage pyramidPreview(const std::shared_ptr<const IImagePyramid>& pyramid, const std::atomic_bool* cancel) {
    janus::base::PerfScope trace("pyramid.preview");
    trace.outcome("failed");
    if (!pyramid || cancelled(cancel)) return {};
    try {
        const auto sizes = pyramid->levelSizes();
        if (!validLevels(sizes)) return {};
        for (int level = 0; level < sizes.size(); ++level) {
            const QSize size = sizes[level];
            if (size.width() > 2048 || size.height() > 2048) continue;
            if (cancelled(cancel)) return {};
            const auto sample = pyramid->readRegion(level, QRect(0, 0, 1, 1), cancel);
            if (sample.size() != QSize(1, 1) || cancelled(cancel)) return {};
            const qint64 stride = ((qint64(size.width()) * sample.depth() + 31) / 32) * 4;
            if (stride * size.height() > kPreviewBytes) continue;
            QImage output(size, sample.format());
            if (output.isNull() || output.sizeInBytes() > kPreviewBytes) return {};
            copyMetadata(sample, output);
            for (int y = 0; y < size.height(); y += 512) {
                for (int x = 0; x < size.width(); x += 512) {
                    if (cancelled(cancel)) return {};
                    const QRect region(x, y, std::min(512, size.width() - x), std::min(512, size.height() - y));
                    const auto tile = pyramid->readRegion(level, region, cancel);
                    if (tile.size() != region.size() || tile.format() != sample.format() || tile.colorSpace() != sample.colorSpace()
                        || tile.colorTable() != sample.colorTable() || cancelled(cancel)) return {};
                    if (output.depth() >= 8) {
                        const qsizetype rowBytes = qsizetype(region.width()) * output.depth() / 8;
                        for (int row = 0; row < region.height(); ++row)
                            std::memcpy(output.scanLine(y + row) + qsizetype(x) * output.depth() / 8, tile.constScanLine(row), size_t(rowBytes));
                    } else {
                        for (int row = 0; row < region.height(); ++row)
                            for (int column = 0; column < region.width(); ++column)
                                output.setPixel(x + column, y + row, tile.pixelIndex(column, row));
                    }
                }
            }
            trace.outcome(cancelled(cancel) ? "cancelled" : "ok");
            return cancelled(cancel) ? QImage{} : output;
        }
    } catch (...) { return {}; }
    return {};
}
} // namespace janus::core
