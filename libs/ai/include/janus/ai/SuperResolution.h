#pragma once

#include "ModelStore.h"

#include <functional>

namespace janus::ai {

struct UpscaleProgress {
    int completedTiles = 0;
    int totalTiles = 0;
};
using UpscaleProgressCallback = std::function<void(UpscaleProgress)>;
struct UpscaleResult : Result { QImage image; };

// Background-thread API. Input must be straight ARGB32 or RGBA64; output has
// the same format, with geometrically resampled alpha. Scale is exactly 2 or 4.
// Progress executes synchronously on the calling thread and is never retained;
// callers must marshal UI updates themselves. Cancellation/failure returns no
// image. The backend is responsible for copying document metadata.
UpscaleResult upscaleImage(const QImage& workingSource, int scale,
                          const std::atomic_bool* cancel = nullptr,
                          UpscaleProgressCallback progress = {},
                          const QString& root = {});

} // namespace janus::ai
