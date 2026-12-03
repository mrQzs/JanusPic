#pragma once

#include <QColor>
#include <QImage>

#include <atomic>

namespace janus::plugin {

// Background-removal service exposed by the matting plugin.  The contract is
// deliberately model-independent so callers such as batch processing can use
// either the built-in colour/connected-background implementation or a future
// AI backend without depending on plugin-private types.
class IMattingService {
public:
    static constexpr const char* kInterfaceId = "janus.plugin.IMattingService";

    virtual ~IMattingService() = default;

    enum class SampleMode {
        Boundary,  // Estimate the dominant background colour from the image edge.
        Manual,    // Use Options::backgroundSample (for example, an eyedropper pick).
    };

    enum class OutputMode {
        Transparent,
        SolidColor,
    };

    struct Options {
        SampleMode sampleMode = SampleMode::Boundary;
        QColor backgroundSample = Qt::white;

        // RMS RGB distance in the 0..255 domain.  Implementations clamp values
        // outside that range instead of treating them as an error.
        int colorTolerance = 36;

        // Radius, in source-image pixels, of the matte feather.  Implementations
        // may clamp an excessive value to their documented safe maximum.
        int featherRadius = 2;

        // Suppress sampled-background colour in semi-transparent edge pixels.
        bool decontaminateEdges = true;
        bool invert = false;

        OutputMode outputMode = OutputMode::Transparent;
        QColor backgroundColor = Qt::white;
    };

    // Synchronous operation. Non-trivial images must be submitted from a worker
    // thread so callers never block the GUI thread. Implementations must be safe
    // for concurrent calls from independent worker threads (or serialize private
    // mutable backend state internally).
    //
    // cancel is borrowed for this call only: when non-null, the caller must keep
    // the pointed atomic alive and at a stable address until apply() returns.
    // Implementations must not retain it. Cancellation is cooperative, so return
    // may be delayed by a non-interruptible codec/backend operation.
    //
    // Returns a straight-alpha image with the source dimensions. 8-bit integer
    // sources stay 8-bit; 16-bit and floating-point sources use RGBA64 so they
    // are never truncated to 8-bit. The source alpha is multiplied by the
    // generated matte. A null image is returned for null/unsafe input, invalid
    // manual samples, allocation failure, or cooperative cancellation. No
    // partial image is ever returned.
    virtual QImage apply(const QImage& source, const Options& options,
                         const std::atomic_bool* cancel = nullptr) const = 0;
};

}  // namespace janus::plugin
