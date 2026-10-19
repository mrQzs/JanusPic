#pragma once

#include "janus/core/ExactImageBacking.h"
#include "janus/core/IImagePyramid.h"

namespace janus::core {

// A read-only pyramid over committed exact pixels. No full-image QImage or
// mapping is retained. Each request owns its Reader and bounded working data;
// scheduling/concurrency and display-tile caching remain the caller's job.
class JANUS_CORE_API ExactImagePyramid final : public IImagePyramid {
public:
    struct Options {
        // Admission budget for output pixels + sampling/reader buffers. This
        // is not an allocator hard limit: Qt metadata/container overhead and
        // the shared immutable descriptor/captured overview are excluded.
        qint64 workingByteBudget = 8ll * 1024 * 1024;
        qint64 readerCacheBytes = 64 * 1024; // [64KiB, 4MiB], within workingByteBudget
    };
    struct ReadResult {
        QImage image;
        ExactImageBacking::Error error = ExactImageBacking::Error::None;
        ExactImageBacking::Reader::Statistics io;
        qint64 workingBytesReserved = 0; // estimated pixel/sampling buffer reservation, see Options
        bool succeeded() const noexcept { return error == ExactImageBacking::Error::None && !image.isNull(); }
    };
    static std::shared_ptr<const ExactImagePyramid> create(
        std::shared_ptr<const ExactImageBacking> backing, const QImage& overview = {}) noexcept;
    static std::shared_ptr<const ExactImagePyramid> create(
        std::shared_ptr<const ExactImageBacking> backing, const Options& options,
        const QImage& overview = {}) noexcept;
    ~ExactImagePyramid() override;
    QList<QSize> levelSizes() const override;
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel = nullptr) const override;
    ReadResult readRegionDetailed(int level, const QRect& region,
                                 const std::atomic_bool* cancel = nullptr) const noexcept;
    // Optional captured preview, at most 1024x1024 / 4MiB. Factory never reads
    // the backing to generate it. Calling existing pyramidPreview explicitly
    // still samples the required source footprint and can scan the full file.
    QImage overview() const;
private:
    struct Impl;
    explicit ExactImagePyramid(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> d;
};

} // namespace janus::core
