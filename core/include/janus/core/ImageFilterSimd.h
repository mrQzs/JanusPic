#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>

#include <cstdint>

namespace janus::core {

// 3-pass separable sliding-window box blur (approximating Gaussian) for
// Format_ARGB32 and Format_RGBA64. Row-major strip-parallel with 100% bit-exact
// integer reciprocal division across Scalar / SSE4.2 / AVX2 / ARM64 NEON.
// Output preserves RGB blurred channels with opaque alpha (255 / 65535).
JANUS_CORE_API QImage boxBlurRgb3Pass(const QImage& src, int radius);

// Vectorized unsharp mask in-place: out.rgb = clamp(base.rgb + round((base.rgb - blur.rgb) * amount)),
// preserving base.alpha unchanged. Supports Format_ARGB32 and Format_RGBA64.
JANUS_CORE_API void unsharpMaskRgbInPlace(QImage& base, const QImage& blurred, double amount);

// Vectorized linear RGB blend in-place: out.rgb = round(base.rgb + (target.rgb - base.rgb) * mix),
// preserving base.alpha unchanged. Supports Format_ARGB32 and Format_RGBA64.
JANUS_CORE_API void lerpRgbInPlace(QImage& base, const QImage& target, double mix);

// Vectorized 3D LUT trilinear interpolation + strength blend over a normalized
// RGBA float32 row (`width * 4` floats; alpha in lane 3 is preserved unchanged).
// `nodesRgbaF32` has layout `((b * lutSize + g) * lutSize + r) * 4` ([R, G, B, 0]).
// Note: AVX2 and NEON tiers use hardware FMA (`_mm256_fmadd_ps` / `vfmaq_n_f32`),
// guaranteeing cross-ISA tolerance <= 1e-6f (< 0.002 code units at 16-bit) rather than bit-exactness.
JANUS_CORE_API void applyTrilinearLut3DRow(const float* nodesRgbaF32,
                                           int lutSize,
                                           float strength,
                                           float* rowRgba,
                                           int width) noexcept;

// L2/L3-cache-resident single-thread 3-pass separable box blur over a horizontal strip
// buffer (`totalStripRows` rows of `width` tightly packed pixels, where strip row `r`
// maps to global image row `globalY0 + r` inside `[0, imageHeight)`).
// Shrinks the active valid strip window `[ioValidTop, ioValidBottom)` by `3 * radius`
// on non-boundary edges while clamping exact boundary edges (`y == 0` and `y == imageHeight - 1`)
// identically to full-frame `boxBlurRgb3Pass` (0-ULP bit-exact).
JANUS_CORE_API void boxBlurStrip3Pass16(std::uint16_t* ioStrip,
                                        std::uint16_t* tmpStrip,
                                        std::uint32_t* colSumsScratch,
                                        int width,
                                        int imageHeight,
                                        int globalY0,
                                        int& ioValidTop,
                                        int& ioValidBottom,
                                        int radius) noexcept;

JANUS_CORE_API void boxBlurStrip3Pass8(std::uint32_t* ioStrip,
                                       std::uint32_t* tmpStrip,
                                       std::uint32_t* colSumsScratch,
                                       int width,
                                       int imageHeight,
                                       int globalY0,
                                       int& ioValidTop,
                                       int& ioValidBottom,
                                       int radius) noexcept;

}  // namespace janus::core
