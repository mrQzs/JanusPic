#include "janus/core/ExactImagePyramid.h"

#include "PyramidSampling.h"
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
bool floating32(QImage::Format format) { return detail::isFloat32Format(format); }
bool floating16(QImage::Format format) { return detail::isFloat16Format(format); }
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
    constexpr bool fp32 = detail::isFloat32Format(SourceFormat);
    constexpr bool fp16 = detail::isFloat16Format(SourceFormat);
    constexpr bool alphaOnly = SourceFormat == QImage::Format_Alpha8;
    const auto columns = detail::computeHorizontalFootprints(region.x(), region.width(), full.width(), target.width());
    QList<detail::AreaSample> sums(region.width());
    const double sy = double(full.height()) / target.height();
    for (int y = 0; y < region.height(); ++y) {
        std::fill(sums.begin(), sums.end(), detail::AreaSample{});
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
                    const auto value = detail::samplePixel<SourceFormat>(
                        source.pixels, source.pixels.constScanLine(0), ix - source.left, 0);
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
            detail::writeAreaPixel<fp32, fp16, alphaOnly>(
                destination, output.format(), x,
                sum.red, sum.green, sum.blue, sum.alpha,
                (column.right - column.left) * (bottom - top));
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
            result.error = detail::dispatchPyramidFormat(descriptor.format, [&]<QImage::Format Format>() {
                return area<Format>(source, descriptor.size, d->sizes[level], region, output, cancel);
            });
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
