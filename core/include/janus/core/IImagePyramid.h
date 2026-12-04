#pragma once

#include "janus/core/janus_core_export.h"
#include <QImage>
#include <QList>
#include <QRect>
#include <QSize>
#include <atomic>
#include <memory>

namespace janus::core {
class ExactImageBackingProof;

// Independent capability interfaces: the existing IImageStream and
// IDocumentSession vtables remain unchanged. Providers outlive their stream,
// are immutable and support concurrent worker-thread reads.
class JANUS_CORE_API IImagePyramid {
public:
    virtual ~IImagePyramid();
    // Full, orientation-correct page first, then strictly smaller levels.
    // Levels need not be exact powers of two. Use their actual size ratios.
    virtual QList<QSize> levelSizes() const = 0;
    // Coordinates are in the selected, orientation-correct level. Each side
    // must be <=512 and the entire nonempty region must lie within that level.
    // Return the complete region (original precision/ICC), or null on error,
    // cancellation or changed source. Never return clipped or partial pixels.
    virtual QImage readRegion(int level, const QRect& region,
                              const std::atomic_bool* cancel = nullptr) const = 0;
};

class JANUS_CORE_API ITiledImageStream {
public:
    virtual ~ITiledImageStream();
    virtual std::shared_ptr<const IImagePyramid> pyramid(int page = 0) const = 0;
};

class JANUS_CORE_API IPyramidDocumentSession {
public:
    virtual ~IPyramidDocumentSession();
    virtual std::shared_ptr<const IImagePyramid> currentPyramid() const = 0;
};

// Already decoded images retain their source QImage. This reduces display/GPU
// allocation, not the memory required to decode formats without region access.
JANUS_CORE_API std::shared_ptr<const IImagePyramid> makeMemoryPyramid(const QImage& image);
// Recognizes only our decoded-memory implementation and validates its private
// source owner. Native/arbitrary providers are never trusted by size alone.
// No I/O, source copy, full decode or change to IImagePyramid's plugin ABI.
JANUS_CORE_API bool memoryPyramidMatchesBackingProof(
    const std::shared_ptr<const IImagePyramid>& pyramid, const ExactImageBackingProof& proof);
// Bounded, worker-thread overview assembled through the same region contract.
JANUS_CORE_API QImage pyramidPreview(const std::shared_ptr<const IImagePyramid>& pyramid,
                                     const std::atomic_bool* cancel = nullptr);

} // namespace janus::core
