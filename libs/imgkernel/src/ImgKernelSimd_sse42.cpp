#include "ImgKernelSimd.h"

#if defined(__x86_64__) || defined(_M_X64)

#include <QSysInfo>
#include <nmmintrin.h>

#include <algorithm>
#include <cmath>

static_assert(QSysInfo::ByteOrder == QSysInfo::LittleEndian, "x86_64 SIMD assumes little-endian");

namespace janus::imgkernel::simd::sse42 {

namespace {

constexpr std::int64_t kRoundBias = 1LL << 21;
constexpr int kPhases = 32;
constexpr int kTaps = 8;

// Sterbenz-exact non-negative round-half-away-from-zero matching std::lround + clamp [0, maxVal].
inline __m128i roundClampPsSse42(__m128 v, float maxValF) noexcept {
    const __m128 zero = _mm_setzero_ps();
    const __m128 maxV = _mm_set1_ps(maxValF);
    const __m128 half = _mm_set1_ps(0.5f);
    const __m128 one  = _mm_set1_ps(1.0f);
    // Negative values (including Lanczos negative-lobe undershoot) clamp to 0.0f before rounding.
    const __m128 pos  = _mm_min_ps(_mm_max_ps(v, zero), maxV);
    const __m128 flr  = _mm_floor_ps(pos);
    const __m128 frac = _mm_sub_ps(pos, flr);
    const __m128 inc  = _mm_and_ps(_mm_cmpge_ps(frac, half), one);
    const __m128 rnd  = _mm_min_ps(_mm_add_ps(flr, inc), maxV);
    return _mm_cvttps_epi32(rnd);
}

inline int fastRoundPhase(double fracTimes32) noexcept {
    // frac in [0, 1) -> fracTimes32 in [0, 32], non-negative:
    const double f = std::floor(fracTimes32);
    return static_cast<int>(f) + ((fracTimes32 - f >= 0.5) ? 1 : 0);
}

}  // namespace

void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept {
    for (int dx = 0; dx < dstWidth; ++dx) {
        const int s0 = startsX[dx];
        const int* wRow = weightsFixedX + std::size_t(dx) * tapsX;
        __m128i acc = _mm_setzero_si128();
        if (s0 >= 0 && s0 + tapsX <= srcWidth) {
            for (int t = 0; t < tapsX; ++t) {
                const __m128i px = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sline[s0 + t])));
                acc = _mm_add_epi32(acc, _mm_mullo_epi32(px, _mm_set1_epi32(wRow[t])));
            }
        } else {
            for (int t = 0; t < tapsX; ++t) {
                const int idx = std::clamp(s0 + t, 0, srcWidth - 1);
                const __m128i px = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sline[idx])));
                acc = _mm_add_epi32(acc, _mm_mullo_epi32(px, _mm_set1_epi32(wRow[t])));
            }
        }
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRingRow + std::size_t(dx) * 4), acc);
    }
}

void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept {
    const __m128i bias64 = _mm_set1_epi64x(kRoundBias);
    const __m128i zero64 = _mm_setzero_si128();
    const __m128i max64  = _mm_set1_epi64x(255LL << 22);

    for (int dx = 0; dx < dstWidth; ++dx) {
        __m128i accLo = _mm_setzero_si128();
        __m128i accHi = _mm_setzero_si128();
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            const __m128i r = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ringRows[t] + off));
            const __m128i w64 = _mm_set1_epi64x(static_cast<std::int64_t>(weightsFixedY[t]));
            accLo = _mm_add_epi64(accLo, _mm_mul_epi32(_mm_cvtepi32_epi64(r), w64));
            accHi = _mm_add_epi64(accHi, _mm_mul_epi32(_mm_cvtepi32_epi64(_mm_srli_si128(r, 8)), w64));
        }
        accLo = _mm_add_epi64(accLo, bias64);
        accHi = _mm_add_epi64(accHi, bias64);
        // Clamp signed 64-bit to [0, 255 << 22] before logical shift >> 22:
        accLo = _mm_andnot_si128(_mm_cmpgt_epi64(zero64, accLo), accLo);
        accHi = _mm_andnot_si128(_mm_cmpgt_epi64(zero64, accHi), accHi);
        const __m128i gtLo = _mm_cmpgt_epi64(accLo, max64);
        const __m128i gtHi = _mm_cmpgt_epi64(accHi, max64);
        accLo = _mm_blendv_epi8(accLo, max64, gtLo);
        accHi = _mm_blendv_epi8(accHi, max64, gtHi);
        const __m128i sLo = _mm_srli_epi64(accLo, 22);
        const __m128i sHi = _mm_srli_epi64(accHi, 22);
        // Pack 4 low bytes from qwords [sLo0, sLo1, sHi0, sHi1]:
        const __m128i p32 =
            _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(sLo), _mm_castsi128_ps(sHi), _MM_SHUFFLE(2, 0, 2, 0)));
        const __m128i p8 = _mm_shuffle_epi8(p32, _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1));
        dstLine[dx] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(p8));
    }
}

void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept {
    for (int dx = 0; dx < dstWidth; ++dx) {
        const int s0 = startsX[dx];
        const float* wRow = weightsFloatX + std::size_t(dx) * tapsX;
        __m128 acc = _mm_setzero_ps();
        if (s0 >= 0 && s0 + tapsX <= srcWidth) {
            for (int t = 0; t < tapsX; ++t) {
                const __m128i u16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(slineRgba16 + (s0 + t) * 4));
                const __m128 px = _mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wRow[t]), px));
            }
        } else {
            for (int t = 0; t < tapsX; ++t) {
                const int idx = std::clamp(s0 + t, 0, srcWidth - 1);
                const __m128i u16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(slineRgba16 + idx * 4));
                const __m128 px = _mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wRow[t]), px));
            }
        }
        _mm_storeu_ps(dstRingRow + std::size_t(dx) * 4, acc);
    }
}

void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept {
    for (int dx = 0; dx < dstWidth; ++dx) {
        __m128 acc = _mm_setzero_ps();
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(weightsFloatY[t]), _mm_loadu_ps(ringRows[t] + off)));
        }
        const __m128i q32 = roundClampPsSse42(acc, 65535.0f);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstLineRgba16 + off), _mm_packus_epi32(q32, q32));
    }
}

void warpRotateRow8(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                    int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                    const float* phaseTab, std::uint32_t* dstLine) noexcept {
    const double uy = dy - oy;
    const double sUy = s * uy;
    const double cUy = c * uy;
    const __m128i pack32To8 = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);

    for (int dx = 0; dx < dstW; ++dx) {
        const double ux = dx - ox;
        const double rx = (c * ux + sUy) + cx;
        const double ry = (-s * ux + cUy) + cy;
        if (!std::isfinite(rx) || !std::isfinite(ry) ||
            rx < -4.0 || rx > srcW + 3.0 || ry < -4.0 || ry > srcH + 3.0) {
            dstLine[dx] = 0u;
            continue;
        }
        const int sx0 = int(std::floor(rx));
        const int sy0 = int(std::floor(ry));
        if (sx0 < -4 || sx0 > srcW + 2 || sy0 < -4 || sy0 > srcH + 2) {
            dstLine[dx] = 0u;
            continue;
        }
        const int px = fastRoundPhase((rx - sx0) * kPhases);
        const int py = fastRoundPhase((ry - sy0) * kPhases);
        const float* wx = phaseTab + std::size_t(px) * kTaps;
        const float* wy = phaseTab + std::size_t(py) * kTaps;

        __m128 acc = _mm_setzero_ps();
        const int xFirst = sx0 - 3;
        const bool xInBounds = (xFirst >= 0 && xFirst + kTaps <= srcW);

        for (int i = 0; i < kTaps; ++i) {
            const int sy = sy0 - 3 + i;
            if (sy < 0 || sy >= srcH) continue;
            const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + sy * srcBpl);
            const float vy = wy[i];

            if (xInBounds) {
                const auto* sp = sline + xFirst;
                for (int j = 0; j < kTaps; ++j) {
                    const __m128 w = _mm_set1_ps(vy * wx[j]);
                    const __m128 p = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sp[j]))));
                    acc = _mm_add_ps(acc, _mm_mul_ps(w, p));
                }
            } else {
                for (int j = 0; j < kTaps; ++j) {
                    const int sx = xFirst + j;
                    if (sx < 0 || sx >= srcW) continue;
                    const __m128 w = _mm_set1_ps(vy * wx[j]);
                    const __m128 p = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sline[sx]))));
                    acc = _mm_add_ps(acc, _mm_mul_ps(w, p));
                }
            }
        }
        const __m128i q32 = roundClampPsSse42(acc, 255.0f);
        dstLine[dx] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi8(q32, pack32To8)));
    }
}

void warpRotateRow16(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                     int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                     const float* phaseTab, std::uint16_t* dstLineRgba16) noexcept {
    const double uy = dy - oy;
    const double sUy = s * uy;
    const double cUy = c * uy;

    for (int dx = 0; dx < dstW; ++dx) {
        const double ux = dx - ox;
        const double rx = (c * ux + sUy) + cx;
        const double ry = (-s * ux + cUy) + cy;
        if (!std::isfinite(rx) || !std::isfinite(ry) ||
            rx < -4.0 || rx > srcW + 3.0 || ry < -4.0 || ry > srcH + 3.0) {
            reinterpret_cast<std::uint64_t*>(dstLineRgba16)[dx] = 0ULL;
            continue;
        }
        const int sx0 = int(std::floor(rx));
        const int sy0 = int(std::floor(ry));
        if (sx0 < -4 || sx0 > srcW + 2 || sy0 < -4 || sy0 > srcH + 2) {
            reinterpret_cast<std::uint64_t*>(dstLineRgba16)[dx] = 0ULL;
            continue;
        }
        const int px = fastRoundPhase((rx - sx0) * kPhases);
        const int py = fastRoundPhase((ry - sy0) * kPhases);
        const float* wx = phaseTab + std::size_t(px) * kTaps;
        const float* wy = phaseTab + std::size_t(py) * kTaps;

        __m128 acc = _mm_setzero_ps();
        const int xFirst = sx0 - 3;
        const bool xInBounds = (xFirst >= 0 && xFirst + kTaps <= srcW);

        for (int i = 0; i < kTaps; ++i) {
            const int sy = sy0 - 3 + i;
            if (sy < 0 || sy >= srcH) continue;
            const auto* sline = reinterpret_cast<const std::uint16_t*>(srcBase + sy * srcBpl);
            const float vy = wy[i];

            if (xInBounds) {
                const auto* sp = sline + std::size_t(xFirst) * 4;
                for (int j = 0; j < kTaps; ++j) {
                    const __m128 w = _mm_set1_ps(vy * wx[j]);
                    const __m128i u16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(sp + j * 4));
                    const __m128 p = _mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16));
                    acc = _mm_add_ps(acc, _mm_mul_ps(w, p));
                }
            } else {
                for (int j = 0; j < kTaps; ++j) {
                    const int sx = xFirst + j;
                    if (sx < 0 || sx >= srcW) continue;
                    const __m128 w = _mm_set1_ps(vy * wx[j]);
                    const __m128i u16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(sline + std::size_t(sx) * 4));
                    const __m128 p = _mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16));
                    acc = _mm_add_ps(acc, _mm_mul_ps(w, p));
                }
            }
        }
        const __m128i q32 = roundClampPsSse42(acc, 65535.0f);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstLineRgba16 + std::size_t(dx) * 4), _mm_packus_epi32(q32, q32));
    }
}

namespace {

inline __m128 fLabPs128(__m128 t) noexcept {
    const __m128 eps  = _mm_set1_ps(216.0f / 24389.0f);
    const __m128 kap  = _mm_set1_ps((24389.0f / 27.0f) / 116.0f);
    const __m128 bias = _mm_set1_ps(16.0f / 116.0f);
    const __m128 two  = _mm_set1_ps(2.0f);
    const __m128 tc   = _mm_max_ps(t, eps);

    // Kahan cube-root bit-seed + 2 cubic-convergent Halley steps (24-bit float exact).
    const __m128 uF   = _mm_cvtepi32_ps(_mm_castps_si128(tc));
    const __m128i seedBits = _mm_add_epi32(
        _mm_cvttps_epi32(_mm_mul_ps(uF, _mm_set1_ps(0.33333334f))),
        _mm_set1_epi32(0x2a5137a0));
    __m128 y = _mm_castsi128_ps(seedBits);
    const __m128 twoT = _mm_mul_ps(two, tc);
    for (int iter = 0; iter < 2; ++iter) {
        const __m128 y3  = _mm_mul_ps(_mm_mul_ps(y, y), y);
        const __m128 num = _mm_add_ps(y3, twoT);
        const __m128 den = _mm_add_ps(_mm_mul_ps(two, y3), tc);
        y = _mm_mul_ps(y, _mm_div_ps(num, den));
    }
    const __m128 lin = _mm_add_ps(_mm_mul_ps(kap, t), bias);
    const __m128 mask = _mm_cmpgt_ps(t, eps);
    return _mm_blendv_ps(lin, y, mask);
}

inline __m128 fLabInvPs128(__m128 f) noexcept {
    const __m128 eps  = _mm_set1_ps(216.0f / 24389.0f);
    const __m128 c116 = _mm_set1_ps(116.0f / (24389.0f / 27.0f));
    const __m128 c16  = _mm_set1_ps(16.0f / (24389.0f / 27.0f));
    const __m128 f3   = _mm_mul_ps(_mm_mul_ps(f, f), f);
    const __m128 lin  = _mm_sub_ps(_mm_mul_ps(c116, f), c16);
    return _mm_blendv_ps(lin, f3, _mm_cmpgt_ps(f3, eps));
}

inline std::uint8_t linearToSrgb8Exact(float c,
                                       const float* thresholds256,
                                       const std::uint8_t* fine1025,
                                       const std::uint8_t* coarse4097) noexcept {
    if (!(c > 0.0f)) return 0;
    if (c >= 1.0f) return 255;
    int est = (c < 0.03125f)
        ? int(fine1025[int(c * 32768.0f)])
        : int(coarse4097[int(c * 4096.0f)]);
    if (est < 255 && c >= thresholds256[est]) ++est;
    else if (est > 0 && c < thresholds256[est - 1]) --est;
    return static_cast<std::uint8_t>(est);
}

}  // namespace

void claheQuantizeLRow(const std::uint32_t* sline, const float* srgbToLin256,
                       std::uint8_t* dstLq, int width) noexcept {
    int x = 0;
    const __m128 wyR = _mm_set1_ps(0.2126729f);
    const __m128 wyG = _mm_set1_ps(0.7151522f);
    const __m128 wyB = _mm_set1_ps(0.0721750f);
    const __m128 sL  = _mm_set1_ps(116.0f * (255.0f / 100.0f));
    const __m128 bL  = _mm_set1_ps(-16.0f * (255.0f / 100.0f));
    for (; x + 3 < width; x += 4) {
        const std::uint32_t p0 = sline[x + 0], p1 = sline[x + 1];
        const std::uint32_t p2 = sline[x + 2], p3 = sline[x + 3];
        const __m128 r = _mm_setr_ps(srgbToLin256[(p0 >> 16) & 0xFFu], srgbToLin256[(p1 >> 16) & 0xFFu],
                                     srgbToLin256[(p2 >> 16) & 0xFFu], srgbToLin256[(p3 >> 16) & 0xFFu]);
        const __m128 g = _mm_setr_ps(srgbToLin256[(p0 >> 8) & 0xFFu],  srgbToLin256[(p1 >> 8) & 0xFFu],
                                     srgbToLin256[(p2 >> 8) & 0xFFu],  srgbToLin256[(p3 >> 8) & 0xFFu]);
        const __m128 b = _mm_setr_ps(srgbToLin256[p0 & 0xFFu],         srgbToLin256[p1 & 0xFFu],
                                     srgbToLin256[p2 & 0xFFu],         srgbToLin256[p3 & 0xFFu]);
        const __m128 yLin = _mm_add_ps(_mm_add_ps(_mm_mul_ps(wyR, r), _mm_mul_ps(wyG, g)), _mm_mul_ps(wyB, b));
        const __m128 fy   = fLabPs128(yLin);
        const __m128i q32 = roundClampPsSse42(_mm_add_ps(_mm_mul_ps(fy, sL), bL), 255.0f);
        alignas(16) int qArr[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(qArr), q32);
        dstLq[x + 0] = static_cast<std::uint8_t>(qArr[0]);
        dstLq[x + 1] = static_cast<std::uint8_t>(qArr[1]);
        dstLq[x + 2] = static_cast<std::uint8_t>(qArr[2]);
        dstLq[x + 3] = static_cast<std::uint8_t>(qArr[3]);
    }
    for (; x < width; ++x) {
        const std::uint32_t p = sline[x];
        const float r = srgbToLin256[(p >> 16) & 0xFFu];
        const float g = srgbToLin256[(p >> 8) & 0xFFu];
        const float b = srgbToLin256[p & 0xFFu];
        const float t = 0.2126729f * r + 0.7151522f * g + 0.0721750f * b;
        constexpr float eps = 216.0f / 24389.0f;
        constexpr float kap = (24389.0f / 27.0f) / 116.0f;
        const float fy = t > eps ? std::cbrt(t) : (kap * t + 16.0f / 116.0f);
        dstLq[x] = static_cast<std::uint8_t>(
            std::clamp(int(std::lround((116.0f * fy - 16.0f) * (255.0f / 100.0f))), 0, 255));
    }
}

void claheApplyLabRow(const std::uint32_t* sline, const float* srgbToLin256,
                      const float* newFyRow, const float* srgbThresholds256,
                      const std::uint8_t* fineLut1025, const std::uint8_t* coarseLut4097,
                      std::uint32_t* dstLine, int width) noexcept {
    int x = 0;
    const __m128 invXn = _mm_set1_ps(1.0f / 0.95047f);
    const __m128 invZn = _mm_set1_ps(1.0f / 1.08883f);
    const __m128 xn    = _mm_set1_ps(0.95047f);
    const __m128 zn    = _mm_set1_ps(1.08883f);
    for (; x + 3 < width; x += 4) {
        const std::uint32_t p0 = sline[x + 0], p1 = sline[x + 1];
        const std::uint32_t p2 = sline[x + 2], p3 = sline[x + 3];
        const __m128 r = _mm_setr_ps(srgbToLin256[(p0 >> 16) & 0xFFu], srgbToLin256[(p1 >> 16) & 0xFFu],
                                     srgbToLin256[(p2 >> 16) & 0xFFu], srgbToLin256[(p3 >> 16) & 0xFFu]);
        const __m128 g = _mm_setr_ps(srgbToLin256[(p0 >> 8) & 0xFFu],  srgbToLin256[(p1 >> 8) & 0xFFu],
                                     srgbToLin256[(p2 >> 8) & 0xFFu],  srgbToLin256[(p3 >> 8) & 0xFFu]);
        const __m128 b = _mm_setr_ps(srgbToLin256[p0 & 0xFFu],         srgbToLin256[p1 & 0xFFu],
                                     srgbToLin256[p2 & 0xFFu],         srgbToLin256[p3 & 0xFFu]);

        const __m128 tx = _mm_mul_ps(invXn, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(0.4124564f), r),
                                                                  _mm_mul_ps(_mm_set1_ps(0.3575761f), g)),
                                                       _mm_mul_ps(_mm_set1_ps(0.1804375f), b)));
        const __m128 ty = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(0.2126729f), r),
                                                _mm_mul_ps(_mm_set1_ps(0.7151522f), g)),
                                     _mm_mul_ps(_mm_set1_ps(0.0721750f), b));
        const __m128 tz = _mm_mul_ps(invZn, _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(0.0193339f), r),
                                                                  _mm_mul_ps(_mm_set1_ps(0.1191920f), g)),
                                                       _mm_mul_ps(_mm_set1_ps(0.9503041f), b)));

        const __m128 fx = fLabPs128(tx);
        const __m128 fy = fLabPs128(ty);
        const __m128 fz = fLabPs128(tz);
        const __m128 fyNew = _mm_loadu_ps(newFyRow + x);
        const __m128 delta = _mm_sub_ps(fyNew, fy);

        const __m128 X = _mm_mul_ps(fLabInvPs128(_mm_add_ps(fx, delta)), xn);
        const __m128 Y = fLabInvPs128(fyNew);
        const __m128 Z = _mm_mul_ps(fLabInvPs128(_mm_add_ps(fz, delta)), zn);

        const __m128 lr = _mm_add_ps(_mm_sub_ps(_mm_mul_ps(_mm_set1_ps(3.2404542f), X),
                                                _mm_mul_ps(_mm_set1_ps(1.5371385f), Y)),
                                     _mm_mul_ps(_mm_set1_ps(-0.4985314f), Z));
        const __m128 lg = _mm_add_ps(_mm_add_ps(_mm_mul_ps(_mm_set1_ps(-0.9692660f), X),
                                                _mm_mul_ps(_mm_set1_ps(1.8760108f), Y)),
                                     _mm_mul_ps(_mm_set1_ps(0.0415560f), Z));
        const __m128 lb = _mm_add_ps(_mm_sub_ps(_mm_mul_ps(_mm_set1_ps(0.0556434f), X),
                                                _mm_mul_ps(_mm_set1_ps(0.2040259f), Y)),
                                     _mm_mul_ps(_mm_set1_ps(1.0572252f), Z));

        alignas(16) float rArr[4], gArr[4], bArr[4];
        _mm_store_ps(rArr, lr);
        _mm_store_ps(gArr, lg);
        _mm_store_ps(bArr, lb);
        for (int k = 0; k < 4; ++k) {
            const std::uint32_t ro = linearToSrgb8Exact(rArr[k], srgbThresholds256, fineLut1025, coarseLut4097);
            const std::uint32_t go = linearToSrgb8Exact(gArr[k], srgbThresholds256, fineLut1025, coarseLut4097);
            const std::uint32_t bo = linearToSrgb8Exact(bArr[k], srgbThresholds256, fineLut1025, coarseLut4097);
            dstLine[x + k] = (sline[x + k] & 0xFF000000u) | (ro << 16) | (go << 8) | bo;
        }
    }
    for (; x < width; ++x) {
        const std::uint32_t p = sline[x];
        const float r = srgbToLin256[(p >> 16) & 0xFFu];
        const float g = srgbToLin256[(p >> 8) & 0xFFu];
        const float b = srgbToLin256[p & 0xFFu];
        constexpr float eps = 216.0f / 24389.0f;
        constexpr float kap = 24389.0f / 27.0f;
        auto fLabS = [](float t) noexcept { return t > eps ? std::cbrt(t) : (kap * t + 16.0f) / 116.0f; };
        auto fInvS = [](float f) noexcept { const float f3 = f * f * f; return f3 > eps ? f3 : (116.0f * f - 16.0f) / kap; };
        const float fx = fLabS((0.4124564f * r + 0.3575761f * g + 0.1804375f * b) / 0.95047f);
        const float fy = fLabS(0.2126729f * r + 0.7151522f * g + 0.0721750f * b);
        const float fz = fLabS((0.0193339f * r + 0.1191920f * g + 0.9503041f * b) / 1.08883f);
        const float fyNew = newFyRow[x];
        const float delta = fyNew - fy;
        const float X = fInvS(fx + delta) * 0.95047f;
        const float Y = fInvS(fyNew);
        const float Z = fInvS(fz + delta) * 1.08883f;
        const float lr =  3.2404542f * X - 1.5371385f * Y - 0.4985314f * Z;
        const float lg = -0.9692660f * X + 1.8760108f * Y + 0.0415560f * Z;
        const float lb =  0.0556434f * X - 0.2040259f * Y + 1.0572252f * Z;
        const std::uint32_t ro = linearToSrgb8Exact(lr, srgbThresholds256, fineLut1025, coarseLut4097);
        const std::uint32_t go = linearToSrgb8Exact(lg, srgbThresholds256, fineLut1025, coarseLut4097);
        const std::uint32_t bo = linearToSrgb8Exact(lb, srgbThresholds256, fineLut1025, coarseLut4097);
        dstLine[x] = (p & 0xFF000000u) | (ro << 16) | (go << 8) | bo;
    }
}

void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept {
    int x = 0;
    __m128 vMin = _mm_set1_ps(ioMin);
    __m128 vMax = _mm_set1_ps(ioMax);
    const __m128 one  = _mm_set1_ps(1.0f);
    const __m128 ln2  = _mm_set1_ps(0.69314718056f);
    const __m128 c0   = _mm_set1_ps(2.0f);
    const __m128 c1   = _mm_set1_ps(0.666666687f);
    const __m128 c2   = _mm_set1_ps(0.400000006f);
    const __m128 c3   = _mm_set1_ps(0.285714298f);
    const __m128i bias = _mm_set1_epi32(0x004afb0d);
    const __m128i c127 = _mm_set1_epi32(127);

    for (; x + 3 < width; x += 4) {
        const __m128 f = _mm_loadu_ps(origPlus1 + x);
        const __m128 b = _mm_max_ps(_mm_loadu_ps(blurred + x), one);
        const __m128 r = _mm_div_ps(f, b);
        const __m128i u = _mm_castps_si128(r);
        const __m128i e = _mm_sub_epi32(_mm_srai_epi32(_mm_add_epi32(u, bias), 23), c127);
        const __m128  m = _mm_castsi128_ps(_mm_sub_epi32(u, _mm_slli_epi32(e, 23)));
        const __m128  t = _mm_div_ps(_mm_sub_ps(m, one), _mm_add_ps(m, one));
        const __m128 u2 = _mm_mul_ps(t, t);
        __m128 poly = _mm_add_ps(c2, _mm_mul_ps(u2, c3));
        poly = _mm_add_ps(c1, _mm_mul_ps(u2, poly));
        poly = _mm_add_ps(c0, _mm_mul_ps(u2, poly));
        const __m128 val = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(e), ln2), _mm_mul_ps(t, poly));
        _mm_storeu_ps(dst + x, val);
        vMin = _mm_min_ps(vMin, val);
        vMax = _mm_max_ps(vMax, val);
    }
    alignas(16) float minArr[4], maxArr[4];
    _mm_store_ps(minArr, vMin);
    _mm_store_ps(maxArr, vMax);
    for (int k = 0; k < 4; ++k) {
        ioMin = std::min(ioMin, minArr[k]);
        ioMax = std::max(ioMax, maxArr[k]);
    }
    for (; x < width; ++x) {
        const float v = std::log(origPlus1[x] / std::max(blurred[x], 1.0f));
        dst[x] = v;
        ioMin = std::min(ioMin, v);
        ioMax = std::max(ioMax, v);
    }
}

void scrollRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                             std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept {
    if (!rowRgba || xStart >= xEnd) {
        outLumaSum = 0;
        outGradSum = 0;
        return;
    }
    int x = std::max(0, xStart);
    const __m128i zero    = _mm_setzero_si128();
    const __m128i maskRgb = _mm_set1_epi32(0x00FFFFFF);
    const __m128i maskG   = _mm_set1_epi32(0x000000FF);
    __m128i lumaAcc = _mm_setzero_si128();
    __m128i gradAcc = _mm_setzero_si128();

    for (; x + 4 < xEnd; x += 4) {
        const std::size_t off0 = static_cast<std::size_t>(x) * 4u;
        const std::size_t off1 = static_cast<std::size_t>(x + 1) * 4u;
        const __m128i v0 = _mm_and_si128(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(rowRgba + off0)), maskRgb);
        const __m128i v1 = _mm_and_si128(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(rowRgba + off1)), maskRgb);
        const __m128i vG = _mm_and_si128(_mm_srli_epi32(v0, 8), maskG);

        lumaAcc = _mm_add_epi64(lumaAcc, _mm_sad_epu8(v0, zero));
        lumaAcc = _mm_add_epi64(lumaAcc, _mm_sad_epu8(vG, zero));
        gradAcc = _mm_add_epi64(gradAcc, _mm_sad_epu8(v0, v1));
    }

    alignas(16) std::uint64_t lumaLanes[2];
    alignas(16) std::uint64_t gradLanes[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(lumaLanes), lumaAcc);
    _mm_store_si128(reinterpret_cast<__m128i*>(gradLanes), gradAcc);
    std::uint64_t lumaSum = lumaLanes[0] + lumaLanes[1];
    std::uint64_t gradSum = gradLanes[0] + gradLanes[1];

    for (; x < xEnd; ++x) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        lumaSum += static_cast<std::uint64_t>(rowRgba[off + 0])
                 + static_cast<std::uint64_t>(rowRgba[off + 1]) * 2ULL
                 + static_cast<std::uint64_t>(rowRgba[off + 2]);
        if (x + 1 < xEnd) {
            gradSum += static_cast<std::uint64_t>(
                std::abs(int(rowRgba[off + 4]) - int(rowRgba[off + 0]))
              + std::abs(int(rowRgba[off + 5]) - int(rowRgba[off + 1]))
              + std::abs(int(rowRgba[off + 6]) - int(rowRgba[off + 2])));
        }
    }
    outLumaSum = static_cast<std::uint32_t>(lumaSum);
    outGradSum = static_cast<std::uint32_t>(gradSum);
}

std::uint64_t scrollRowSadRgba8(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                int xStart, int xEnd) noexcept {
    if (!rowA || !rowB || xStart >= xEnd)
        return 0;
    int x = std::max(0, xStart);
    const __m128i maskRgb = _mm_set1_epi32(0x00FFFFFF);
    __m128i acc = _mm_setzero_si128();

    for (; x + 3 < xEnd; x += 4) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        const __m128i va = _mm_and_si128(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(rowA + off)), maskRgb);
        const __m128i vb = _mm_and_si128(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(rowB + off)), maskRgb);
        acc = _mm_add_epi64(acc, _mm_sad_epu8(va, vb));
    }

    alignas(16) std::uint64_t lanes[2];
    _mm_store_si128(reinterpret_cast<__m128i*>(lanes), acc);
    std::uint64_t sum = lanes[0] + lanes[1];

    for (; x < xEnd; ++x) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        sum += static_cast<std::uint64_t>(
            std::abs(int(rowA[off + 0]) - int(rowB[off + 0]))
          + std::abs(int(rowA[off + 1]) - int(rowB[off + 1]))
          + std::abs(int(rowA[off + 2]) - int(rowB[off + 2])));
    }
    return sum;
}

}  // namespace janus::imgkernel::simd::sse42

#endif
