#include "janus/imgkernel/Resample.h"

#include <algorithm>
#include <cmath>

namespace janus::imgkernel {

int nearestSourceIndex(int dst, double invScale, int srcSize) noexcept {
    const int sx = static_cast<int>(std::floor(dst * invScale));
    return std::clamp(sx, 0, srcSize - 1);
}

}  // namespace janus::imgkernel
