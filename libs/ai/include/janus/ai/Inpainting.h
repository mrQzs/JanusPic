#pragma once

#include "ModelStore.h"

namespace janus::ai {

struct InpaintResult : Result { QImage image; };

// Background-thread API for one model patch, exactly 512 x 512 pixels.
// Source must be straight ARGB32 or RGBA64. Mask must be Grayscale8 containing
// only 0 (keep) and 255 (repair), with at least one pixel of each. The returned
// prediction has the source format and unchanged alpha. The caller owns ROI
// selection, padding, masked compositing, and document metadata. Failure or
// cancellation returns no image, and never falls back to another algorithm.
InpaintResult inpaintImage(const QImage& source512, const QImage& mask512,
                          const std::atomic_bool* cancel = nullptr,
                          const QString& root = {});

} // namespace janus::ai
