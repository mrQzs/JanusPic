#include "ImgKernelSimd.h"

#if defined(__x86_64__) || defined(_M_X64)

#include <QSysInfo>
#include <immintrin.h>

#include <algorithm>
#include <cmath>

static_assert(QSysInfo::ByteOrder == QSysInfo::LittleEndian, "x86_64 SIMD assumes little-endian");

namespace janus::imgkernel::simd::avx2 {

namespace {

constexpr std::int64_t kRoundBias = 1LL << 21;
constexpr int kPhases = 32;
constexpr int kTaps = 8;

inline __m128i roundClampPs128(__m128 v, float maxValF) noexcept {
    const __m128 zero = _mm_setzero_ps();
    const __m128 maxV = _mm_set1_ps(maxValF);
    const __m128 half = _mm_set1_ps(0.5f);
    const __m128 one  = _mm_set1_ps(1.0f);
    const __m128 pos  = _mm_min_ps(_mm_max_ps(v, zero), maxV);
    const __m128 flr  = _mm_floor_ps(pos);
    const __m128 frac = _mm_sub_ps(pos, flr);
    const __m128 inc  = _mm_and_ps(_mm_cmpge_ps(frac, half), one);
    const __m128 rnd  = _mm_min_ps(_mm_add_ps(flr, inc), maxV);
    return _mm_cvttps_epi32(rnd);
}

inline __m256i roundClampPs256(__m256 v, float maxValF) noexcept {
    const __m256 zero = _mm256_setzero_ps();
    const __m256 maxV = _mm256_set1_ps(maxValF);
    const __m256 half = _mm256_set1_ps(0.5f);
    const __m256 one  = _mm256_set1_ps(1.0f);
    const __m256 pos  = _mm256_min_ps(_mm256_max_ps(v, zero), maxV);
    const __m256 flr  = _mm256_floor_ps(pos);
    const __m256 frac = _mm256_sub_ps(pos, flr);
    const __m256 inc  = _mm256_and_ps(_mm256_cmp_ps(frac, half, _CMP_GE_OQ), one);
    const __m256 rnd  = _mm256_min_ps(_mm256_add_ps(flr, inc), maxV);
    return _mm256_cvttps_epi32(rnd);
}

inline int fastRoundPhase(double fracTimes32) noexcept {
    const double f = std::floor(fracTimes32);
    return static_cast<int>(f) + ((fracTimes32 - f >= 0.5) ? 1 : 0);
}

}  // namespace

void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept {
    int dx = 0;
    // Process 2 destination pixels (8 channels) per 256-bit AVX2 vector when both windows are interior!
    for (; dx + 1 < dstWidth; dx += 2) {
        const int s0 = startsX[dx];
        const int s1 = startsX[dx + 1];
        if (s0 >= 0 && s0 + tapsX <= srcWidth && s1 >= 0 && s1 + tapsX <= srcWidth) {
            const int* w0 = weightsFixedX + std::size_t(dx) * tapsX;
            const int* w1 = weightsFixedX + std::size_t(dx + 1) * tapsX;
            __m256i acc = _mm256_setzero_si256();
            for (int t = 0; t < tapsX; ++t) {
                const __m128i pair = _mm_setr_epi32(static_cast<int>(sline[s0 + t]),
                                                    static_cast<int>(sline[s1 + t]), 0, 0);
                const __m256i px = _mm256_cvtepu8_epi32(pair);
                const __m256i w  = _mm256_set_m128i(_mm_set1_epi32(w1[t]), _mm_set1_epi32(w0[t]));
                acc = _mm256_add_epi32(acc, _mm256_mullo_epi32(px, w));
            }
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(dstRingRow + std::size_t(dx) * 4), acc);
            continue;
        }
        // Boundary fallback for this pair:
        for (int k = 0; k < 2; ++k) {
            const int d = dx + k;
            const int st = startsX[d];
            const int* wRow = weightsFixedX + std::size_t(d) * tapsX;
            __m128i acc128 = _mm_setzero_si128();
            for (int t = 0; t < tapsX; ++t) {
                const int idx = std::clamp(st + t, 0, srcWidth - 1);
                const __m128i px = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sline[idx])));
                acc128 = _mm_add_epi32(acc128, _mm_mullo_epi32(px, _mm_set1_epi32(wRow[t])));
            }
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRingRow + std::size_t(d) * 4), acc128);
        }
    }
    for (; dx < dstWidth; ++dx) {
        const int st = startsX[dx];
        const int* wRow = weightsFixedX + std::size_t(dx) * tapsX;
        __m128i acc128 = _mm_setzero_si128();
        for (int t = 0; t < tapsX; ++t) {
            const int idx = std::clamp(st + t, 0, srcWidth - 1);
            const __m128i px = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sline[idx])));
            acc128 = _mm_add_epi32(acc128, _mm_mullo_epi32(px, _mm_set1_epi32(wRow[t])));
        }
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRingRow + std::size_t(dx) * 4), acc128);
    }
}

void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept {
    const __m256i bias64 = _mm256_set1_epi64x(kRoundBias);
    const __m256i zero64 = _mm256_setzero_si256();
    const __m256i max64  = _mm256_set1_epi64x(255LL << 22);
    const __m128i pack32To8 = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);

    for (int dx = 0; dx < dstWidth; ++dx) {
        __m256i acc = _mm256_setzero_si256();
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            const __m128i r128 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ringRows[t] + off));
            const __m256i r64  = _mm256_cvtepi32_epi64(r128);
            const __m256i w64  = _mm256_set1_epi64x(static_cast<std::int64_t>(weightsFixedY[t]));
            acc = _mm256_add_epi64(acc, _mm256_mul_epi32(r64, w64));
        }
        acc = _mm256_add_epi64(acc, bias64);
        acc = _mm256_andnot_si256(_mm256_cmpgt_epi64(zero64, acc), acc);
        acc = _mm256_blendv_epi8(acc, max64, _mm256_cmpgt_epi64(acc, max64));
        const __m256i shifted = _mm256_srli_epi64(acc, 22);
        // Extract the 4 low 32-bit integers from 64-bit lanes [0, 1, 2, 3]:
        const __m128i lo = _mm256_castsi256_si128(shifted);
        const __m128i hi = _mm256_extracti128_si256(shifted, 1);
        const __m128i p32 = _mm_castps_si128(_mm_shuffle_ps(_mm_castsi128_ps(lo), _mm_castsi128_ps(hi), _MM_SHUFFLE(2, 0, 2, 0)));
        dstLine[dx] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi8(p32, pack32To8)));
    }
}

void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept {
    int dx = 0;
    for (; dx + 1 < dstWidth; dx += 2) {
        const int s0 = startsX[dx];
        const int s1 = startsX[dx + 1];
        if (s0 >= 0 && s0 + tapsX <= srcWidth && s1 >= 0 && s1 + tapsX <= srcWidth) {
            const float* w0 = weightsFloatX + std::size_t(dx) * tapsX;
            const float* w1 = weightsFloatX + std::size_t(dx + 1) * tapsX;
            __m256 acc = _mm256_setzero_ps();
            for (int t = 0; t < tapsX; ++t) {
                const __m128i p0 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(slineRgba16 + (s0 + t) * 4));
                const __m128i p1 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(slineRgba16 + (s1 + t) * 4));
                const __m256 px  = _mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(_mm_unpacklo_epi64(p0, p1)));
                const __m256 w   = _mm256_set_m128(_mm_set1_ps(w1[t]), _mm_set1_ps(w0[t]));
                acc = _mm256_add_ps(acc, _mm256_mul_ps(w, px));
            }
            _mm256_storeu_ps(dstRingRow + std::size_t(dx) * 4, acc);
            continue;
        }
        for (int k = 0; k < 2; ++k) {
            const int d = dx + k;
            const int st = startsX[d];
            const float* wRow = weightsFloatX + std::size_t(d) * tapsX;
            __m128 acc128 = _mm_setzero_ps();
            for (int t = 0; t < tapsX; ++t) {
                const int idx = std::clamp(st + t, 0, srcWidth - 1);
                const __m128i u16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(slineRgba16 + idx * 4));
                acc128 = _mm_add_ps(acc128, _mm_mul_ps(_mm_set1_ps(wRow[t]), _mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16))));
            }
            _mm_storeu_ps(dstRingRow + std::size_t(d) * 4, acc128);
        }
    }
    for (; dx < dstWidth; ++dx) {
        const int st = startsX[dx];
        const float* wRow = weightsFloatX + std::size_t(dx) * tapsX;
        __m128 acc128 = _mm_setzero_ps();
        for (int t = 0; t < tapsX; ++t) {
            const int idx = std::clamp(st + t, 0, srcWidth - 1);
            const __m128i u16 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(slineRgba16 + idx * 4));
            acc128 = _mm_add_ps(acc128, _mm_mul_ps(_mm_set1_ps(wRow[t]), _mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16))));
        }
        _mm_storeu_ps(dstRingRow + std::size_t(dx) * 4, acc128);
    }
}

void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept {
    int dx = 0;
    for (; dx + 3 < dstWidth; dx += 4) {
        __m256 acc01 = _mm256_setzero_ps();
        __m256 acc23 = _mm256_setzero_ps();
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            const __m256 w = _mm256_set1_ps(weightsFloatY[t]);
            acc01 = _mm256_add_ps(acc01, _mm256_mul_ps(w, _mm256_loadu_ps(ringRows[t] + off)));
            acc23 = _mm256_add_ps(acc23, _mm256_mul_ps(w, _mm256_loadu_ps(ringRows[t] + off + 8)));
        }
        const __m256i q01 = roundClampPs256(acc01, 65535.0f);
        const __m256i q23 = roundClampPs256(acc23, 65535.0f);
        const __m256i packed = _mm256_permute4x64_epi64(_mm256_packus_epi32(q01, q23), 0xD8);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dstLineRgba16 + off), packed);
    }
    for (; dx < dstWidth; ++dx) {
        __m128 acc = _mm_setzero_ps();
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(weightsFloatY[t]), _mm_loadu_ps(ringRows[t] + off)));
        }
        const __m128i q32 = roundClampPs128(acc, 65535.0f);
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
        const __m256 vWx = _mm256_loadu_ps(phaseTab + std::size_t(px) * kTaps);
        const float* wy  = phaseTab + std::size_t(py) * kTaps;

        __m128 acc = _mm_setzero_ps();
        const int xFirst = sx0 - 3;
        const bool xInBounds = (xFirst >= 0 && xFirst + kTaps <= srcW);

        for (int i = 0; i < kTaps; ++i) {
            const int sy = sy0 - 3 + i;
            if (sy < 0 || sy >= srcH) continue;
            const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + sy * srcBpl);

            if (xInBounds) {
                const __m256 w8 = _mm256_mul_ps(_mm256_set1_ps(wy[i]), vWx);
                alignas(32) float wArr[8];
                _mm256_store_ps(wArr, w8);
                // Load all 8 contiguous ARGB32 pixels (32 bytes) in two 128-bit chunks,
                // converting 2 pixels at a time via _mm256_cvtepu8_epi32 -> float!
                const __m128i raw03 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(sline + xFirst));
                const __m128i raw47 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(sline + xFirst + 4));

                const __m256 p01 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(raw03));
                const __m256 p23 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_srli_si128(raw03, 8)));
                const __m256 p45 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(raw47));
                const __m256 p67 = _mm256_cvtepi32_ps(_mm256_cvtepu8_epi32(_mm_srli_si128(raw47, 8)));

                // Exact left-to-right j=0..7 accumulation order (0 ULP vs scalar):
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[0]), _mm256_castps256_ps128(p01)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[1]), _mm256_extractf128_ps(p01, 1)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[2]), _mm256_castps256_ps128(p23)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[3]), _mm256_extractf128_ps(p23, 1)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[4]), _mm256_castps256_ps128(p45)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[5]), _mm256_extractf128_ps(p45, 1)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[6]), _mm256_castps256_ps128(p67)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[7]), _mm256_extractf128_ps(p67, 1)));
            } else {
                const float* wx = phaseTab + std::size_t(px) * kTaps;
                const float vy = wy[i];
                for (int j = 0; j < kTaps; ++j) {
                    const int sx = xFirst + j;
                    if (sx < 0 || sx >= srcW) continue;
                    const __m128 w = _mm_set1_ps(vy * wx[j]);
                    const __m128 p = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(sline[sx]))));
                    acc = _mm_add_ps(acc, _mm_mul_ps(w, p));
                }
            }
        }
        const __m128i q32 = roundClampPs128(acc, 255.0f);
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
        const __m256 vWx = _mm256_loadu_ps(phaseTab + std::size_t(px) * kTaps);
        const float* wy  = phaseTab + std::size_t(py) * kTaps;

        __m128 acc = _mm_setzero_ps();
        const int xFirst = sx0 - 3;
        const bool xInBounds = (xFirst >= 0 && xFirst + kTaps <= srcW);

        for (int i = 0; i < kTaps; ++i) {
            const int sy = sy0 - 3 + i;
            if (sy < 0 || sy >= srcH) continue;
            const auto* sline = reinterpret_cast<const std::uint16_t*>(srcBase + sy * srcBpl);

            if (xInBounds) {
                const __m256 w8 = _mm256_mul_ps(_mm256_set1_ps(wy[i]), vWx);
                alignas(32) float wArr[8];
                _mm256_store_ps(wArr, w8);
                const auto* sp = sline + std::size_t(xFirst) * 4;

                const __m256 p01 = _mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(sp))));
                const __m256 p23 = _mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(sp + 8))));
                const __m256 p45 = _mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(sp + 16))));
                const __m256 p67 = _mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(sp + 24))));

                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[0]), _mm256_castps256_ps128(p01)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[1]), _mm256_extractf128_ps(p01, 1)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[2]), _mm256_castps256_ps128(p23)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[3]), _mm256_extractf128_ps(p23, 1)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[4]), _mm256_castps256_ps128(p45)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[5]), _mm256_extractf128_ps(p45, 1)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[6]), _mm256_castps256_ps128(p67)));
                acc = _mm_add_ps(acc, _mm_mul_ps(_mm_set1_ps(wArr[7]), _mm256_extractf128_ps(p67, 1)));
            } else {
                const float* wx = phaseTab + std::size_t(px) * kTaps;
                const float vy = wy[i];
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
        const __m128i q32 = roundClampPs128(acc, 65535.0f);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstLineRgba16 + std::size_t(dx) * 4), _mm_packus_epi32(q32, q32));
    }
}

}  // namespace janus::imgkernel::simd::avx2

#endif
