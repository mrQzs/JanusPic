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

namespace {

inline __m256 fLabPs256(__m256 t) noexcept {
    const __m256 eps  = _mm256_set1_ps(216.0f / 24389.0f);
    const __m256 kap  = _mm256_set1_ps((24389.0f / 27.0f) / 116.0f);
    const __m256 bias = _mm256_set1_ps(16.0f / 116.0f);
    const __m256 two  = _mm256_set1_ps(2.0f);
    const __m256 tc   = _mm256_max_ps(t, eps);

    const __m256 uF   = _mm256_cvtepi32_ps(_mm256_castps_si256(tc));
    const __m256i seedBits = _mm256_add_epi32(
        _mm256_cvttps_epi32(_mm256_mul_ps(uF, _mm256_set1_ps(0.33333334f))),
        _mm256_set1_epi32(0x2a5137a0));
    __m256 y = _mm256_castsi256_ps(seedBits);
    const __m256 twoT = _mm256_mul_ps(two, tc);
    for (int iter = 0; iter < 2; ++iter) {
        const __m256 y3  = _mm256_mul_ps(_mm256_mul_ps(y, y), y);
        const __m256 num = _mm256_add_ps(y3, twoT);
        const __m256 den = _mm256_fmadd_ps(two, y3, tc);
        y = _mm256_mul_ps(y, _mm256_div_ps(num, den));
    }
    const __m256 lin = _mm256_fmadd_ps(kap, t, bias);
    const __m256 mask = _mm256_cmp_ps(t, eps, _CMP_GT_OQ);
    return _mm256_blendv_ps(lin, y, mask);
}

inline __m256 fLabInvPs256(__m256 f) noexcept {
    const __m256 eps  = _mm256_set1_ps(216.0f / 24389.0f);
    const __m256 c116 = _mm256_set1_ps(116.0f / (24389.0f / 27.0f));
    const __m256 nc16 = _mm256_set1_ps(-16.0f / (24389.0f / 27.0f));
    const __m256 f3   = _mm256_mul_ps(_mm256_mul_ps(f, f), f);
    const __m256 lin  = _mm256_fmadd_ps(c116, f, nc16);
    return _mm256_blendv_ps(lin, f3, _mm256_cmp_ps(f3, eps, _CMP_GT_OQ));
}

inline std::uint8_t linearToSrgb8ExactAvx(float c,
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
    const __m256 wyR   = _mm256_set1_ps(0.2126729f);
    const __m256 wyG   = _mm256_set1_ps(0.7151522f);
    const __m256 wyB   = _mm256_set1_ps(0.0721750f);
    const __m256 sL    = _mm256_set1_ps(116.0f * (255.0f / 100.0f));
    const __m256 bL    = _mm256_set1_ps(-16.0f * (255.0f / 100.0f));
    const __m256i mask8 = _mm256_set1_epi32(0xFF);
    for (; x + 7 < width; x += 8) {
        const __m256i px = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(sline + x));
        const __m256i ri = _mm256_and_si256(_mm256_srli_epi32(px, 16), mask8);
        const __m256i gi = _mm256_and_si256(_mm256_srli_epi32(px, 8),  mask8);
        const __m256i bi = _mm256_and_si256(px, mask8);
        const __m256 r = _mm256_i32gather_ps(srgbToLin256, ri, 4);
        const __m256 g = _mm256_i32gather_ps(srgbToLin256, gi, 4);
        const __m256 b = _mm256_i32gather_ps(srgbToLin256, bi, 4);
        const __m256 yLin = _mm256_fmadd_ps(wyR, r, _mm256_fmadd_ps(wyG, g, _mm256_mul_ps(wyB, b)));
        const __m256 fy   = fLabPs256(yLin);
        const __m256i q32 = roundClampPs256(_mm256_fmadd_ps(fy, sL, bL), 255.0f);
        alignas(32) int qArr[8];
        _mm256_store_si256(reinterpret_cast<__m256i*>(qArr), q32);
        for (int k = 0; k < 8; ++k)
            dstLq[x + k] = static_cast<std::uint8_t>(qArr[k]);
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
    const __m256 invXn = _mm256_set1_ps(1.0f / 0.95047f);
    const __m256 invZn = _mm256_set1_ps(1.0f / 1.08883f);
    const __m256 xn    = _mm256_set1_ps(0.95047f);
    const __m256 zn    = _mm256_set1_ps(1.08883f);
    const __m256i mask8 = _mm256_set1_epi32(0xFF);

    for (; x + 7 < width; x += 8) {
        const __m256i px = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(sline + x));
        const __m256i ri = _mm256_and_si256(_mm256_srli_epi32(px, 16), mask8);
        const __m256i gi = _mm256_and_si256(_mm256_srli_epi32(px, 8),  mask8);
        const __m256i bi = _mm256_and_si256(px, mask8);
        const __m256 r = _mm256_i32gather_ps(srgbToLin256, ri, 4);
        const __m256 g = _mm256_i32gather_ps(srgbToLin256, gi, 4);
        const __m256 b = _mm256_i32gather_ps(srgbToLin256, bi, 4);

        const __m256 tx = _mm256_mul_ps(invXn,
            _mm256_fmadd_ps(_mm256_set1_ps(0.4124564f), r,
                _mm256_fmadd_ps(_mm256_set1_ps(0.3575761f), g, _mm256_mul_ps(_mm256_set1_ps(0.1804375f), b))));
        const __m256 ty = _mm256_fmadd_ps(_mm256_set1_ps(0.2126729f), r,
            _mm256_fmadd_ps(_mm256_set1_ps(0.7151522f), g, _mm256_mul_ps(_mm256_set1_ps(0.0721750f), b)));
        const __m256 tz = _mm256_mul_ps(invZn,
            _mm256_fmadd_ps(_mm256_set1_ps(0.0193339f), r,
                _mm256_fmadd_ps(_mm256_set1_ps(0.1191920f), g, _mm256_mul_ps(_mm256_set1_ps(0.9503041f), b))));

        const __m256 fx = fLabPs256(tx);
        const __m256 fy = fLabPs256(ty);
        const __m256 fz = fLabPs256(tz);
        const __m256 fyNew = _mm256_loadu_ps(newFyRow + x);
        const __m256 delta = _mm256_sub_ps(fyNew, fy);

        const __m256 X = _mm256_mul_ps(fLabInvPs256(_mm256_add_ps(fx, delta)), xn);
        const __m256 Y = fLabInvPs256(fyNew);
        const __m256 Z = _mm256_mul_ps(fLabInvPs256(_mm256_add_ps(fz, delta)), zn);

        const __m256 lr = _mm256_fmadd_ps(_mm256_set1_ps(3.2404542f), X,
            _mm256_fmadd_ps(_mm256_set1_ps(-1.5371385f), Y, _mm256_mul_ps(_mm256_set1_ps(-0.4985314f), Z)));
        const __m256 lg = _mm256_fmadd_ps(_mm256_set1_ps(-0.9692660f), X,
            _mm256_fmadd_ps(_mm256_set1_ps(1.8760108f), Y, _mm256_mul_ps(_mm256_set1_ps(0.0415560f), Z)));
        const __m256 lb = _mm256_fmadd_ps(_mm256_set1_ps(0.0556434f), X,
            _mm256_fmadd_ps(_mm256_set1_ps(-0.2040259f), Y, _mm256_mul_ps(_mm256_set1_ps(1.0572252f), Z)));

        alignas(32) float rArr[8], gArr[8], bArr[8];
        _mm256_store_ps(rArr, lr);
        _mm256_store_ps(gArr, lg);
        _mm256_store_ps(bArr, lb);
        for (int k = 0; k < 8; ++k) {
            const std::uint32_t ro = linearToSrgb8ExactAvx(rArr[k], srgbThresholds256, fineLut1025, coarseLut4097);
            const std::uint32_t go = linearToSrgb8ExactAvx(gArr[k], srgbThresholds256, fineLut1025, coarseLut4097);
            const std::uint32_t bo = linearToSrgb8ExactAvx(bArr[k], srgbThresholds256, fineLut1025, coarseLut4097);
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
        const std::uint32_t ro = linearToSrgb8ExactAvx(lr, srgbThresholds256, fineLut1025, coarseLut4097);
        const std::uint32_t go = linearToSrgb8ExactAvx(lg, srgbThresholds256, fineLut1025, coarseLut4097);
        const std::uint32_t bo = linearToSrgb8ExactAvx(lb, srgbThresholds256, fineLut1025, coarseLut4097);
        dstLine[x] = (p & 0xFF000000u) | (ro << 16) | (go << 8) | bo;
    }
}

void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept {
    int x = 0;
    __m256 vMin = _mm256_set1_ps(ioMin);
    __m256 vMax = _mm256_set1_ps(ioMax);
    const __m256 one   = _mm256_set1_ps(1.0f);
    const __m256 ln2   = _mm256_set1_ps(0.69314718056f);
    const __m256 c0    = _mm256_set1_ps(2.0f);
    const __m256 c1    = _mm256_set1_ps(0.666666687f);
    const __m256 c2    = _mm256_set1_ps(0.400000006f);
    const __m256 c3    = _mm256_set1_ps(0.285714298f);
    const __m256i bias = _mm256_set1_epi32(0x004afb0d);
    const __m256i c127 = _mm256_set1_epi32(127);

    for (; x + 7 < width; x += 8) {
        const __m256 f = _mm256_loadu_ps(origPlus1 + x);
        const __m256 b = _mm256_max_ps(_mm256_loadu_ps(blurred + x), one);
        const __m256 r = _mm256_div_ps(f, b);
        const __m256i u = _mm256_castps_si256(r);
        const __m256i e = _mm256_sub_epi32(_mm256_srai_epi32(_mm256_add_epi32(u, bias), 23), c127);
        const __m256  m = _mm256_castsi256_ps(_mm256_sub_epi32(u, _mm256_slli_epi32(e, 23)));
        const __m256  t = _mm256_div_ps(_mm256_sub_ps(m, one), _mm256_add_ps(m, one));
        const __m256 u2 = _mm256_mul_ps(t, t);
        __m256 poly = _mm256_fmadd_ps(u2, c3, c2);
        poly = _mm256_fmadd_ps(u2, poly, c1);
        poly = _mm256_fmadd_ps(u2, poly, c0);
        const __m256 val = _mm256_fmadd_ps(_mm256_cvtepi32_ps(e), ln2, _mm256_mul_ps(t, poly));
        _mm256_storeu_ps(dst + x, val);
        vMin = _mm256_min_ps(vMin, val);
        vMax = _mm256_max_ps(vMax, val);
    }
    alignas(32) float minArr[8], maxArr[8];
    _mm256_store_ps(minArr, vMin);
    _mm256_store_ps(maxArr, vMax);
    for (int k = 0; k < 8; ++k) {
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
    const __m256i zero    = _mm256_setzero_si256();
    const __m256i maskRgb = _mm256_set1_epi32(0x00FFFFFF);
    const __m256i maskG   = _mm256_set1_epi32(0x000000FF);
    __m256i lumaAcc = _mm256_setzero_si256();
    __m256i gradAcc = _mm256_setzero_si256();

    for (; x + 8 < xEnd; x += 8) {
        const std::size_t off0 = static_cast<std::size_t>(x) * 4u;
        const std::size_t off1 = static_cast<std::size_t>(x + 1) * 4u;
        const __m256i v0 = _mm256_and_si256(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rowRgba + off0)), maskRgb);
        const __m256i v1 = _mm256_and_si256(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rowRgba + off1)), maskRgb);
        const __m256i vG = _mm256_and_si256(_mm256_srli_epi32(v0, 8), maskG);

        lumaAcc = _mm256_add_epi64(lumaAcc, _mm256_sad_epu8(v0, zero));
        lumaAcc = _mm256_add_epi64(lumaAcc, _mm256_sad_epu8(vG, zero));
        gradAcc = _mm256_add_epi64(gradAcc, _mm256_sad_epu8(v0, v1));
    }

    alignas(32) std::uint64_t lumaLanes[4];
    alignas(32) std::uint64_t gradLanes[4];
    _mm256_store_si256(reinterpret_cast<__m256i*>(lumaLanes), lumaAcc);
    _mm256_store_si256(reinterpret_cast<__m256i*>(gradLanes), gradAcc);
    std::uint64_t lumaSum = lumaLanes[0] + lumaLanes[1] + lumaLanes[2] + lumaLanes[3];
    std::uint64_t gradSum = gradLanes[0] + gradLanes[1] + gradLanes[2] + gradLanes[3];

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
    const __m256i maskRgb = _mm256_set1_epi32(0x00FFFFFF);
    __m256i acc = _mm256_setzero_si256();

    for (; x + 7 < xEnd; x += 8) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        const __m256i va = _mm256_and_si256(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rowA + off)), maskRgb);
        const __m256i vb = _mm256_and_si256(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rowB + off)), maskRgb);
        acc = _mm256_add_epi64(acc, _mm256_sad_epu8(va, vb));
    }

    alignas(32) std::uint64_t lanes[4];
    _mm256_store_si256(reinterpret_cast<__m256i*>(lanes), acc);
    std::uint64_t sum = lanes[0] + lanes[1] + lanes[2] + lanes[3];

    for (; x < xEnd; ++x) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        sum += static_cast<std::uint64_t>(
            std::abs(int(rowA[off + 0]) - int(rowB[off + 0]))
          + std::abs(int(rowA[off + 1]) - int(rowB[off + 1]))
          + std::abs(int(rowA[off + 2]) - int(rowB[off + 2])));
    }
    return sum;
}

}  // namespace janus::imgkernel::simd::avx2

#endif
