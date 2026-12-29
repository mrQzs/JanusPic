#pragma once

#include "janus/base/janus_base_export.h"

namespace janus::base {

using StripRangeFn = void(*)(void* context, int beginIndex, int endIndex) noexcept;

// Zero-allocation, pre-warmed work-stealing parallel range dispatcher.
// - Spawns 0 OS threads per call (reuses persistent worker pool parked at 0% CPU when idle).
// - Allocates 0 heap bytes per call (stack-resident QRunnable descriptors + atomic steal counter).
// - Calling thread participates in work-stealing; nested calls run inline without deadlock.
JANUS_BASE_API void parallelForStripsRaw(int totalItems,
                                         int maxChunks,
                                         int minGrainSize,
                                         StripRangeFn fn,
                                         void* context) noexcept;

template <typename Fn>
inline void parallelForStrips(int totalItems, int maxChunks, Fn&& fn, int minGrainSize = 1) noexcept {
    if (totalItems <= 0) return;
    if (maxChunks <= 1 || totalItems <= minGrainSize) {
        fn(0, totalItems);
        return;
    }
    auto* ptr = &fn;
    parallelForStripsRaw(
        totalItems,
        maxChunks,
        minGrainSize,
        [](void* ctx, int b, int e) noexcept {
            (*static_cast<decltype(ptr)>(ctx))(b, e);
        },
        ptr);
}

}  // namespace janus::base
