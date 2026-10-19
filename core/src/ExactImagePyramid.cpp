#include "janus/core/ExactImagePyramid.h"

#include <QtGui/qrgbafloat.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <utility>

namespace janus::core {
namespace {
using Backing = ExactImageBacking;
using Error = Backing::Error;
constexpr qint64 ChunkBytes = 64 * 1024;
// One metadata hash read, one <=512-pixel source row, <=512 footprints and
// accumulators. Pixel work is bounded independently of level-zero dimensions.
constexpr qint64 SamplingScratchBytes = 128 * 1024;
bool canceled(const std::atomic_bool* cancel) { return cancel && cancel->load(std::memory_order_relaxed); }
bool validRegion(QSize size, const QRect& region) {
    return region.x() >= 0 && region.y() >= 0 && region.width() > 0 && region.height() > 0
        && region.width() <= 512 && region.height() <= 512
        && qint64(region.x()) + region.width() <= size.width()
        && qint64(region.y()) + region.height() <= size.height();
}
bool floating32(QImage::Format format) {
    return format == QImage::Format_RGBA32FPx4 || format == QImage::Format_RGBX32FPx4
        || format == QImage::Format_RGBA32FPx4_Premultiplied;
}
bool floating16(QImage::Format format) {
    return format == QImage::Format_RGBA16FPx4 || format == QImage::Format_RGBX16FPx4
        || format == QImage::Format_RGBA16FPx4_Premultiplied;
}
QImage::Format levelFormat(QImage::Format source) {
    if (floating32(source)) return QImage::Format_RGBA32FPx4;
    if (floating16(source)) return QImage::Format_RGBA16FPx4;
    if (source == QImage::Format_Grayscale8 || source == QImage::Format_Grayscale16 || source == QImage::Format_Alpha8)
        return source;
    if (source == QImage::Format_RGBA64 || source == QImage::Format_RGBX64 || source == QImage::Format_RGBA64_Premultiplied)
        return QImage::Format_RGBA64;
    return QImage::Format_ARGB32;
}
void attributes(const Backing::Descriptor& descriptor, QImage& image) {
    image.setColorSpace(descriptor.colorSpace);
    image.setDotsPerMeterX(descriptor.dotsPerMeterX); image.setDotsPerMeterY(descriptor.dotsPerMeterY);
    image.setDevicePixelRatio(1);
    image.setOffset(descriptor.offset);
    image.setColorTable(descriptor.colorTable);
    for (auto it = descriptor.text.cbegin(); it != descriptor.text.cend(); ++it) image.setText(it.key(), it.value());
}

// Same channel expansion, premultiplication and rounding as ImagePyramid.cpp.
// The source row is a bounded window of exact bytes, never an 8-bit display tile.
struct Sample { double red = 0, green = 0, blue = 0, alpha = 0; };
Sample integerSample(QRgba64 value) {
    return {double(value.red()), double(value.green()), double(value.blue()), double(value.alpha())};
}
template<QImage::Format Format>
Sample sampleAt(const QImage& image, int x) {
    const auto* row = image.constScanLine(0);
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
        return integerSample(image.pixelColor(x, 0).rgba64());
    }
}
struct Footprint { double left, right; int first, last; double firstWeight, lastWeight; };
QList<Footprint> footprints(int origin, int count, int sourceWidth, int targetWidth) {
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
struct SourceRow {
    Backing::Reader& reader;
    int sourceWidth;
    const std::atomic_bool* cancel;
    QImage pixels;
    int left = -1, row = -1;
    Error error = Error::None;
    bool ensure(int x, int y) {
        if (row == y && x >= left && x < left + pixels.width()) return true;
        const int origin = (x / 512) * 512;
        auto result = reader.readRegion({origin, y, std::min(512, sourceWidth - origin), 1},
                                        cancel, 8192, false);
        if (!result.succeeded()) { error = result.error; return false; }
        pixels = std::move(result.image); left = origin; row = y;
        return true;
    }
};
template<QImage::Format SourceFormat>
Error area(SourceRow& source, QSize full, QSize target, const QRect& region,
           QImage& output, const std::atomic_bool* cancel) {
    constexpr bool fp32 = SourceFormat == QImage::Format_RGBX32FPx4 || SourceFormat == QImage::Format_RGBA32FPx4
        || SourceFormat == QImage::Format_RGBA32FPx4_Premultiplied;
    constexpr bool fp16 = SourceFormat == QImage::Format_RGBX16FPx4 || SourceFormat == QImage::Format_RGBA16FPx4
        || SourceFormat == QImage::Format_RGBA16FPx4_Premultiplied;
    constexpr bool alphaOnly = SourceFormat == QImage::Format_Alpha8;
    const auto columns = footprints(region.x(), region.width(), full.width(), target.width());
    QList<Sample> sums(region.width());
    const double sy = double(full.height()) / target.height();
    for (int y = 0; y < region.height(); ++y) {
        std::fill(sums.begin(), sums.end(), Sample{});
        const double top = (region.y() + y) * sy, bottom = (region.y() + y + 1.0) * sy;
        const int firstY = int(std::floor(top)), lastY = std::min(full.height(), int(std::ceil(bottom)));
        // Interleave output columns within a source row. Every individual
        // pixel still accumulates iy->ix in the exact MemoryPyramid order,
        // while reads advance along the file instead of revisiting each row.
        for (int iy = firstY; iy < lastY; ++iy) {
            if (canceled(cancel)) return Error::Canceled;
            const double wy = std::min(bottom, iy + 1.0) - std::max(top, double(iy));
            for (int x = 0; x < region.width(); ++x) {
                const auto& column = columns[x];
                auto& sum = sums[x];
                for (int ix = column.first; ix < column.last; ++ix) {
                    if ((ix & 4095) == 0 && canceled(cancel)) return Error::Canceled;
                    if (!source.ensure(ix, iy)) return source.error;
                    const auto value = sampleAt<SourceFormat>(source.pixels, ix - source.left);
                    if constexpr (fp32 || fp16)
                        if (!std::isfinite(value.red) || !std::isfinite(value.green)
                            || !std::isfinite(value.blue) || !std::isfinite(value.alpha)) return Error::InvalidInput;
                    const double wx = ix == column.first ? column.firstWeight : ix == column.last - 1 ? column.lastWeight : 1.0;
                    const double weight = wy * wx;
                    const double weightedAlpha = weight * value.alpha;
                    sum.alpha += weightedAlpha;
                    sum.red += weightedAlpha * value.red; sum.green += weightedAlpha * value.green; sum.blue += weightedAlpha * value.blue;
                }
            }
        }
        auto* destination = output.scanLine(y);
        for (int x = 0; x < region.width(); ++x) {
            const auto& column = columns[x]; const auto& sum = sums[x];
            if constexpr (fp32 || fp16) {
                const float a = float(sum.alpha / ((column.right - column.left) * (bottom - top) * 65535.0));
                const float r = sum.alpha > 0 ? float(sum.red / sum.alpha / 65535.0) : 0;
                const float g = sum.alpha > 0 ? float(sum.green / sum.alpha / 65535.0) : 0;
                const float b = sum.alpha > 0 ? float(sum.blue / sum.alpha / 65535.0) : 0;
                if constexpr (fp32) reinterpret_cast<QRgbaFloat32*>(destination)[x] = {r, g, b, a};
                else reinterpret_cast<QRgbaFloat16*>(destination)[x] = {qfloat16(r), qfloat16(g), qfloat16(b), qfloat16(a)};
            } else {
                const auto channel = [](double value) { return quint16(std::clamp(std::lround(value), 0L, 65535L)); };
                const auto a = channel(sum.alpha / ((column.right - column.left) * (bottom - top)));
                const auto r = channel(sum.alpha > 0 ? sum.red / sum.alpha : 0);
                const auto g = channel(sum.alpha > 0 ? sum.green / sum.alpha : 0);
                const auto b = channel(sum.alpha > 0 ? sum.blue / sum.alpha : 0);
                if (output.format() == QImage::Format_RGBA64) reinterpret_cast<QRgba64*>(destination)[x] = qRgba64(r, g, b, a);
                else if (output.format() == QImage::Format_ARGB32) reinterpret_cast<QRgb*>(destination)[x] = qRgba((r + 128) / 257, (g + 128) / 257, (b + 128) / 257, (a + 128) / 257);
                else if (output.format() == QImage::Format_Grayscale16) reinterpret_cast<quint16*>(destination)[x] = r;
                else destination[x] = uchar(((alphaOnly ? a : r) + 128) / 257);
            }
        }
    }
    return canceled(cancel) ? Error::Canceled : Error::None;
}
} // namespace

struct ExactImagePyramid::Impl {
    std::shared_ptr<const Backing> backing;
    Options options;
    QList<QSize> sizes;
    QImage overview;
};
ExactImagePyramid::ExactImagePyramid(std::unique_ptr<Impl> impl) : d(std::move(impl)) {}
ExactImagePyramid::~ExactImagePyramid() = default;
QList<QSize> ExactImagePyramid::levelSizes() const { return d->sizes; }
QImage ExactImagePyramid::overview() const { return d->overview; }
std::shared_ptr<const ExactImagePyramid> ExactImagePyramid::create(
        std::shared_ptr<const Backing> backing, const QImage& overview) noexcept {
    return create(std::move(backing), Options{}, overview);
}
std::shared_ptr<const ExactImagePyramid> ExactImagePyramid::create(
        std::shared_ptr<const Backing> backing, const Options& options, const QImage& overview) noexcept {
    try {
        if (!backing || !backing->descriptor().isValid() || options.readerCacheBytes <= 0
            || options.workingByteBudget <= 0) return {};
        auto impl = std::make_unique<Impl>();
        impl->backing = std::move(backing); impl->options = options;
        impl->options.readerCacheBytes = std::clamp(options.readerCacheBytes, ChunkBytes, 4ll * 1024 * 1024);
        if (impl->options.workingByteBudget <= impl->options.readerCacheBytes + SamplingScratchBytes) return {};
        QSize size = impl->backing->descriptor().size;
        while (!size.isEmpty()) {
            impl->sizes.append(size);
            if (size == QSize(1, 1)) break;
            size = {size.width() / 2 + size.width() % 2, size.height() / 2 + size.height() % 2};
        }
        if (!overview.isNull()) {
            const QImage bounded = overview.width() > 1024 || overview.height() > 1024
                ? overview.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation) : overview;
            // A small image can still wrap a huge external stride/buffer.
            // Force independent compact storage even when conversion is a
            // no-op, so retaining a preview cannot pin full source storage.
            impl->overview = bounded.convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
            if (impl->overview.isNull()) return {};
            impl->overview.setDevicePixelRatio(1);
        }
        return std::shared_ptr<const ExactImagePyramid>(new ExactImagePyramid(std::move(impl)));
    } catch (...) { return {}; }
}
QImage ExactImagePyramid::readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const {
    return readRegionDetailed(level, region, cancel).image;
}
ExactImagePyramid::ReadResult ExactImagePyramid::readRegionDetailed(
        int level, const QRect& region, const std::atomic_bool* cancel) const noexcept {
    ReadResult result;
    try {
        if (canceled(cancel)) { result.error = Error::Canceled; return result; }
        if (level < 0 || level >= d->sizes.size() || !validRegion(d->sizes[level], region)) {
            result.error = Error::InvalidInput; return result;
        }
        const auto& descriptor = d->backing->descriptor();
        const auto format = level ? levelFormat(descriptor.format) : descriptor.format;
        const int significantBits = QImage::toPixelFormat(format).bitsPerPixel();
        const int bits = significantBits == 1 ? 1 : (significantBits + 7) / 8 * 8;
        const qint64 outputBytes = ((qint64(region.width()) * bits + 31) / 32) * 4 * region.height();
        result.workingBytesReserved = outputBytes + d->options.readerCacheBytes + SamplingScratchBytes;
        if (result.workingBytesReserved > d->options.workingByteBudget) {
            result.error = Error::LimitExceeded; return result;
        }
        auto opened = d->backing->openReader(cancel, d->options.readerCacheBytes);
        if (!opened.succeeded()) { result.error = opened.error; return result; }
        if (level == 0) {
            auto pixels = opened.reader->readRegion(region, cancel, outputBytes);
            result.error = pixels.error; result.image = std::move(pixels.image);
            if (!result.image.isNull()) result.image.setDevicePixelRatio(1);
        } else {
            QImage output(region.size(), format);
            if (output.isNull()) { result.error = Error::OutOfMemory; return result; }
            std::memset(output.bits(), 0, size_t(output.sizeInBytes()));
            attributes(descriptor, output);
            SourceRow source{*opened.reader, descriptor.size.width(), cancel};
            const auto render = [&]<QImage::Format Format>() {
                return area<Format>(source, descriptor.size, d->sizes[level], region, output, cancel);
            };
#define JANUS_EXACT_ROW(Format) case QImage::Format: result.error = render.template operator()<QImage::Format>(); break
            switch (descriptor.format) {
                JANUS_EXACT_ROW(Format_RGB32); JANUS_EXACT_ROW(Format_ARGB32); JANUS_EXACT_ROW(Format_ARGB32_Premultiplied);
                JANUS_EXACT_ROW(Format_RGB888); JANUS_EXACT_ROW(Format_BGR888);
                JANUS_EXACT_ROW(Format_RGBX8888); JANUS_EXACT_ROW(Format_RGBA8888); JANUS_EXACT_ROW(Format_RGBA8888_Premultiplied);
                JANUS_EXACT_ROW(Format_RGBX64); JANUS_EXACT_ROW(Format_RGBA64); JANUS_EXACT_ROW(Format_RGBA64_Premultiplied);
                JANUS_EXACT_ROW(Format_Grayscale8); JANUS_EXACT_ROW(Format_Grayscale16); JANUS_EXACT_ROW(Format_Alpha8);
                JANUS_EXACT_ROW(Format_RGBX16FPx4); JANUS_EXACT_ROW(Format_RGBA16FPx4); JANUS_EXACT_ROW(Format_RGBA16FPx4_Premultiplied);
                JANUS_EXACT_ROW(Format_RGBX32FPx4); JANUS_EXACT_ROW(Format_RGBA32FPx4); JANUS_EXACT_ROW(Format_RGBA32FPx4_Premultiplied);
            default: result.error = render.template operator()<QImage::Format_Invalid>(); break;
            }
#undef JANUS_EXACT_ROW
            if (result.error == Error::None) result.image = std::move(output);
        }
        result.io = opened.reader->statistics();
        if (canceled(cancel)) { result.error = Error::Canceled; result.image = {}; }
        return result;
    } catch (const std::bad_alloc&) { result.error = Error::OutOfMemory; }
      catch (...) { result.error = Error::Io; }
    result.image = {};
    return result;
}
} // namespace janus::core
