#include "janus/core/IImagePyramid.h"
#include "CoreSimd.h"
#include "PyramidSampling.h"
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

template<QImage::Format SourceFormat>
QImage areaRegion(const QImage& image, QImage output, QSize target, const QRect& region,
                  const QList<detail::AreaFootprint>& columns, const std::atomic_bool* cancel) {
    const auto format = output.format();
    constexpr bool float32 = detail::isFloat32Format(SourceFormat);
    constexpr bool float16 = detail::isFloat16Format(SourceFormat);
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
                    const auto value = detail::samplePixel<SourceFormat>(image, row, ix, iy);
                    if constexpr (float32 || float16) {
                        if (!std::isfinite(value.red) || !std::isfinite(value.green) || !std::isfinite(value.blue) || !std::isfinite(value.alpha)) return {};
                    }
                    const double weightedAlpha = weight * value.alpha;
                    alpha += weightedAlpha;
                    red += weightedAlpha * value.red; green += weightedAlpha * value.green; blue += weightedAlpha * value.blue;
                }
            }
            detail::writeAreaPixel<float32, float16, alphaOnly>(
                destination, format, x, red, green, blue, alpha,
                (column.right - column.left) * (bottom - top));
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
            const bool float32 = detail::isFloat32Format(sourceFormat);
            const bool float16 = detail::isFloat16Format(sourceFormat);
            const auto format = float32 ? QImage::Format_RGBA32FPx4 : float16 ? QImage::Format_RGBA16FPx4 : gray || alphaOnly ? sourceFormat
                : isDeepColor(m_image) ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
            QImage output(region.size(), format);
            if (output.isNull()) return {};
            copyMetadata(m_image, output);
            // Keep the global footprint and accumulation order identical across
            // whole images and independent tile requests, including odd sizes.
            const auto columns = detail::computeHorizontalFootprints(region.x(), region.width(), m_image.width(), m_sizes[level].width());
            bool simdOk = false;
            if (simd::tryAreaRegionSimd(m_image, output, m_sizes[level], region, columns.constData(), cancel, simdOk)) {
                QImage result = (!cancelled(cancel) && simdOk) ? std::move(output) : QImage{};
                trace.outcome(cancelled(cancel) ? "cancelled" : result.isNull() ? "failed" : "ok");
                return result;
            }
            QImage result = detail::dispatchPyramidFormat(sourceFormat, [&]<QImage::Format Format>() {
                return areaRegion<Format>(m_image, std::move(output), m_sizes[level], region, columns, cancel);
            });
            trace.outcome(cancelled(cancel) ? "cancelled" : result.isNull() ? "failed" : "ok");
            return result;
        } catch (...) { return {}; }
    }
private:
    QImage m_image;
    QList<QSize> m_sizes;
};
} // namespace

IImagePyramid::~IImagePyramid() = default;
ITiledImageStream::~ITiledImageStream() = default;
IPyramidDocumentSession::~IPyramidDocumentSession() = default;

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
