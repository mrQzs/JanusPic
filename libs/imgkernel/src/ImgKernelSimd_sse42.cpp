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
    const double rxBase = s * uy + cx;
    const double ryBase = c * uy + cy;
    const __m128i pack32To8 = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);

    for (int dx = 0; dx < dstW; ++dx) {
        const double ux = dx - ox;
        const double rx = c * ux + rxBase;
        const double ry = -s * ux + ryBase;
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
    const double rxBase = s * uy + cx;
    const double ryBase = c * uy + cy;

    for (int dx = 0; dx < dstW; ++dx) {
        const double ux = dx - ox;
        const double rx = c * ux + rxBase;
        const double ry = -s * ux + ryBase;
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

}  // namespace janus::imgkernel::simd::sse42

#endif
