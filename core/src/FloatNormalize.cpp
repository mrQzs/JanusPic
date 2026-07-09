#include "FloatNormalize.h"

#include <algorithm>
#include <cmath>

namespace janus::core::floatnorm {

namespace {

inline void addOne(Accumulator& acc, float v) {
    ++acc.totalCount;
    if (!std::isfinite(v)) return;
    const double d = double(v);
    if (acc.finiteCount == 0) {
        acc.minVal = d;
        acc.maxVal = d;
    } else {
        acc.minVal = std::min(acc.minVal, d);
        acc.maxVal = std::max(acc.maxVal, d);
    }
    ++acc.finiteCount;
}

}  // namespace

void Accumulator::addSamples(const float* samples, size_t count) {
    for (size_t i = 0; i < count; ++i) addOne(*this, samples[i]);
}

void Accumulator::addRgbaPixels(const float* rgba, size_t pixelCount) {
    addStridedPixels(rgba, pixelCount, 4, 3);
}

void Accumulator::addStridedPixels(const float* base, size_t pixelCount,
                                   int samplesPerPixel, int colorSamples) {
    for (size_t px = 0; px < pixelCount; ++px) {
        const float* p = base + px * size_t(samplesPerPixel);
        for (int c = 0; c < colorSamples; ++c) addOne(*this, p[c]);
    }
}

NormParams paramsFor(const Accumulator& acc) {
    NormParams p;
    p.minVal = acc.minVal;
    p.maxVal = acc.maxVal;
    if (acc.finiteCount == 0) {
        p.allBlack = true;
        return p;
    }
    if (acc.minVal >= 0.0 && acc.maxVal <= 1.0) {
        // [0,1] 值域:绝对亮度映射(不拉伸——0.2 就是暗,0.8 就是亮)。
        p.scale  = 255.0;
        p.offset = 0.0;
    } else if (acc.maxVal > acc.minVal) {
        p.scale  = 255.0 / (acc.maxVal - acc.minVal);
        p.offset = -acc.minVal * p.scale;
    } else {
        // 常数图:正值置白、非正置黑。
        p.scale  = 0.0;
        p.offset = acc.minVal > 0.0 ? 255.0 : 0.0;
    }
    return p;
}

quint8 mapColor(float v, const NormParams& p) {
    if (p.allBlack) return 0;
    // 非有限显式夹端点(NaN/−Inf→min,+Inf→max)——不依赖浮点转换的
    // 饱和方向(G 批次:x86 向量转换可把 +Inf 产出 INT_MIN 变黑)。
    double d;
    if (std::isfinite(v)) {
        d = std::clamp(double(v), p.minVal, p.maxVal);
    } else {
        d = (v > 0.0f) ? p.maxVal : p.minVal;   // NaN 比较恒 false → minVal
    }
    const double mapped = d * p.scale + p.offset;
    return quint8(std::lround(std::clamp(mapped, 0.0, 255.0)));
}

quint8 mapAlpha(float a) {
    if (!std::isfinite(a)) return 255;
    return quint8(std::lround(std::clamp(double(a), 0.0, 1.0) * 255.0));
}

}  // namespace janus::core::floatnorm
