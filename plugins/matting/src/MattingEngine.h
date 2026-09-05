#pragma once

#include "janus/plugin/IMattingService.h"

#include <QColor>
#include <QImage>

#include <atomic>

namespace matting {

using Options = janus::plugin::IMattingService::Options;
using OutputMode = janus::plugin::IMattingService::OutputMode;
using SampleMode = janus::plugin::IMattingService::SampleMode;

// The classic backend intentionally keeps a stricter ceiling than the decoder:
// it needs a source working copy, an output, flood queue and several byte masks.
inline constexpr qint64 kMaxPixels = 64LL * 1024 * 1024;
inline constexpr qint64 kMaxWorkingBytes = 768LL * 1024 * 1024;
inline constexpr int kMaxFeatherRadius = 128;

// Conservative process-peak estimate used by canProcess/apply. It includes the
// caller-owned source storage because that image remains alive throughout the
// operation. A negative result means dimensions/storage overflow the supported
// accounting domain.
qint64 estimatedWorkingBytes(const QImage& source) noexcept;
bool canProcess(const QImage& source) noexcept;

// Dominant, opaque edge colour.  Fully transparent edge pixels are ignored;
// an all-transparent edge yields a valid transparent sample (alpha-only flood).
// Returns an invalid colour for an empty image or cooperative cancellation.
QColor estimateBoundaryColor(const QImage& source,
                             const std::atomic_bool* cancel = nullptr);

// Remove the colour-keyed background component connected to the image edge.
// See IMattingService::apply for failure and output semantics.
QImage apply(const QImage& source, const Options& options,
             const std::atomic_bool* cancel = nullptr);

}  // namespace matting
