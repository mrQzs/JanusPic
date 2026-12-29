#include "CoreSimd.h"

#if defined(__x86_64__) || defined(_M_X64)

#include <QSysInfo>
#include <immintrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>

static_assert(QSysInfo::ByteOrder == QSysInfo::LittleEndian, "x86_64 SIMD assumes little-endian");

namespace janus::core::simd::avx2 {

namespace {

inline bool isCancelled(const std::atomic_bool* flag) noexcept {
    return flag && flag->load(std::memory_order_relaxed);
}

// NaN-safe [0, 1] clamp: operand 1 is `v`, operand 2 is `0.0f` so MAXPS turns NaN -> 0.0f.
inline __m256 clamp01Ps256(__m256 v) noexcept {
    const __m256 zero = _mm256_setzero_ps();
    const __m256 one  = _mm256_set1_ps(1.0f);
    return _mm256_min_ps(_mm256_max_ps(v, zero), one);
}

inline __m128 clamp01Ps128(__m128 v) noexcept {
    const __m128 zero = _mm_setzero_ps();
    const __m128 one  = _mm_set1_ps(1.0f);
    return _mm_min_ps(_mm_max_ps(v, zero), one);
}

// 4-lane IEEE-754 double round-half-away-from-zero clamped to [0, 65535],
// exact for all non-negative doubles (including nextafter(0.5, 0.0)) via Sterbenz's Lemma.
inline __m128i roundClamp65535Pd4(__m256d v) noexcept {
    const __m256d zero  = _mm256_setzero_pd();
    const __m256d max16 = _mm256_set1_pd(65535.0);
    const __m256d half  = _mm256_set1_pd(0.5);
    const __m256d one   = _mm256_set1_pd(1.0);
    // VMAXPD(v, zero): NaN or <0 -> 0.0
    const __m256d pos   = _mm256_min_pd(_mm256_max_pd(v, zero), max16);
    const __m256d flr   = _mm256_floor_pd(pos);
    const __m256d frac  = _mm256_sub_pd(pos, flr);
    const __m256d ge    = _mm256_cmp_pd(frac, half, _CMP_GE_OQ);
    const __m256d inc   = _mm256_and_pd(ge, one);
    const __m256d rnd   = _mm256_min_pd(_mm256_add_pd(flr, inc), max16);
    return _mm256_cvttpd_epi32(rnd);
}

inline void writeIntegerAreaPixelAvx2(uchar* dst, QImage::Format outFmt, int x,
                                      __m256d sumRgba, double pixelArea) noexcept {
    alignas(32) double s[4];
    _mm256_store_pd(s, sumRgba);
    const double sumAlpha = s[3];
    // Build [r_unrounded, g_unrounded, b_unrounded, a_unrounded] in one __m256d:
    __m256d quot;
    if (sumAlpha > 0.0) {
        const __m256d denom = _mm256_setr_pd(sumAlpha, sumAlpha, sumAlpha, pixelArea);
        quot = _mm256_div_pd(sumRgba, denom);
    } else {
        quot = _mm256_setr_pd(0.0, 0.0, 0.0, sumAlpha / pixelArea);
    }
    const __m128i q32 = roundClamp65535Pd4(quot);
    if (outFmt == QImage::Format_RGBA64) {
        const __m128i q16 = _mm_packus_epi32(q32, q32);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(reinterpret_cast<QRgba64*>(dst) + x), q16);
    } else {
        // (c + 128) / 257 via exact 32-bit reciprocal multiply: ((c + 128) * 65281) >> 24
        const __m128i q8 = _mm_srli_epi32(
            _mm_mullo_epi32(_mm_add_epi32(q32, _mm_set1_epi32(128)), _mm_set1_epi32(65281)), 24);
        const __m128i bgra = _mm_shuffle_epi8(
            q8, _mm_setr_epi8(8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1));
        reinterpret_cast<QRgb*>(dst)[x] = static_cast<QRgb>(_mm_cvtsi128_si32(bgra));
    }
}

template <int Mode>
bool areaRegionLoopAvx2(const QImage& image, QImage& output, QSize target,
                        const QRect& region, const detail::AreaFootprint* columns,
                        const std::atomic_bool* cancel) noexcept {
    // Mode 0: ARGB32, Mode 1: RGB32, Mode 2: RGBA8888, Mode 3: RGBX8888,
    // Mode 4: RGBA64, Mode 5: RGBX64, Mode 6: RGBA32FPx4 / RGBX32FPx4,
    // Mode 7: RGBA32FPx4_Premultiplied
    constexpr bool isFp32 = (Mode == 6 || Mode == 7);
    const QImage::Format outFmt = output.format();
    const double sy = double(image.height()) / target.height();
    const uchar* bits = image.constBits();
    const qsizetype stride = image.bytesPerLine();
    const __m128i bgraToRgba32 = _mm_setr_epi8(2, -1, -1, -1, 1, -1, -1, -1,
                                               0, -1, -1, -1, 3, -1, -1, -1);
    const __m256d v257   = _mm256_set1_pd(257.0);
    const __m256d v65535 = _mm256_set1_pd(65535.0);
    const __m256d lane3One = _mm256_setr_pd(0.0, 0.0, 0.0, 1.0);

    for (int y = 0; y < region.height(); ++y) {
        if (isCancelled(cancel)) return false;
        uchar* destination = output.scanLine(y);
        const double top = (region.y() + y) * sy;
        const double bottom = (region.y() + y + 1.0) * sy;
        const int firstY = int(std::floor(top));
        const int lastY = std::min(image.height(), int(std::ceil(bottom)));

        for (int x = 0; x < region.width(); ++x) {
            const auto& column = columns[x];
            __m256d sumRgba = _mm256_setzero_pd();

            for (int iy = firstY; iy < lastY; ++iy) {
                if (isCancelled(cancel)) return false;
                const uchar* row = bits + qsizetype(iy) * stride;
                const double wy = std::min(bottom, iy + 1.0) - std::max(top, double(iy));

                for (int ix = column.first; ix < column.last; ++ix) {
                    if ((ix & 4095) == 0 && isCancelled(cancel)) return false;
                    const double wx = ix == column.first ? column.firstWeight
                                    : ix == column.last - 1 ? column.lastWeight : 1.0;
                    const double weight = wy * wx;

                    __m256d sampleRgba;
                    double valAlpha = 0.0;

                    if constexpr (Mode == 0 || Mode == 1) {
                        const std::uint32_t px = reinterpret_cast<const std::uint32_t*>(row)[ix];
                        const __m128i i32 = _mm_shuffle_epi8(_mm_cvtsi32_si128(static_cast<int>(px)), bgraToRgba32);
                        sampleRgba = _mm256_mul_pd(_mm256_cvtepi32_pd(i32), v257);
                        valAlpha = (Mode == 1) ? 65535.0 : double((px >> 24) * 257u);
                    } else if constexpr (Mode == 2 || Mode == 3) {
                        std::uint32_t px = 0;
                        std::memcpy(&px, row + qsizetype(ix) * 4, sizeof(px));
                        const __m128i i32 = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(px)));
                        sampleRgba = _mm256_mul_pd(_mm256_cvtepi32_pd(i32), v257);
                        valAlpha = (Mode == 3) ? 65535.0 : double((px >> 24) * 257u);
                    } else if constexpr (Mode == 4 || Mode == 5) {
                        const auto* u16 = reinterpret_cast<const std::uint16_t*>(row + qsizetype(ix) * 8);
                        const __m128i raw = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(u16));
                        sampleRgba = _mm256_cvtepi32_pd(_mm_cvtepu16_epi32(raw));
                        valAlpha = (Mode == 5) ? 65535.0 : double(u16[3]);
                    } else {
                        auto vf = reinterpret_cast<const QRgbaFloat32*>(row)[ix];
                        if constexpr (Mode == 7) vf = vf.unpremultiplied();
                        const __m128 f4 = _mm_loadu_ps(reinterpret_cast<const float*>(&vf));
                        sampleRgba = _mm256_mul_pd(_mm256_cvtps_pd(f4), v65535);
                        // 4-lane double finiteness check: IEEE-754 double exponent mask 0x7FF0000000000000 != all-ones
                        const __m256i expMask = _mm256_set1_epi64x(0x7FF0000000000000LL);
                        const __m256i masked = _mm256_and_si256(_mm256_castpd_si256(sampleRgba), expMask);
                        if (_mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpeq_epi64(masked, expMask))) != 0) {
                            return false;
                        }
                        alignas(32) double tmp[4];
                        _mm256_store_pd(tmp, sampleRgba);
                        valAlpha = tmp[3];
                    }

                    // Set lane 3 of sample vector to 1.0 so `sumRgba += weightedAlpha * [R, G, B, 1.0]`
                    // updates all 4 channels in one non-contracted MULPD + ADDPD pair!
                    const __m256d rgb1 = _mm256_blend_pd(sampleRgba, lane3One, 0x8);
                    const __m256d vWa  = _mm256_set1_pd(weight * valAlpha);
                    sumRgba = _mm256_add_pd(sumRgba, _mm256_mul_pd(vWa, rgb1));
                }
            }

            const double pixelArea = (column.right - column.left) * (bottom - top);
            if constexpr (isFp32) {
                alignas(32) double s[4];
                _mm256_store_pd(s, sumRgba);
                const double sumAlpha = s[3];
                const float a = float(sumAlpha / (pixelArea * 65535.0));
                if (sumAlpha > 0.0) {
                    const __m256d q = _mm256_div_pd(_mm256_div_pd(sumRgba, _mm256_set1_pd(sumAlpha)), v65535);
                    alignas(16) float fArr[4];
                    _mm_store_ps(fArr, _mm256_cvtpd_ps(q));
                    reinterpret_cast<QRgbaFloat32*>(destination)[x] = {fArr[0], fArr[1], fArr[2], a};
                } else {
                    reinterpret_cast<QRgbaFloat32*>(destination)[x] = {0.0f, 0.0f, 0.0f, a};
                }
            } else {
                writeIntegerAreaPixelAvx2(destination, outFmt, x, sumRgba, pixelArea);
            }
        }
    }
    return !isCancelled(cancel);
}

}  // namespace

void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept {
    const __m256 div255 = _mm256_set1_ps(255.0f);
    const __m256i bgraToRgba32 = _mm256_setr_epi8(
        2, -1, -1, -1, 1, -1, -1, -1, 0, -1, -1, -1, 3, -1, -1, -1,
        2, -1, -1, -1, 1, -1, -1, -1, 0, -1, -1, -1, 3, -1, -1, -1);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        // Broadcast 64-bit pair into both 128-bit lanes, then shift upper lane right by 4 bytes
        const __m128i pair = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src + x));
        const __m256i lanes = _mm256_set_m128i(_mm_srli_si128(pair, 4), pair);
        const __m256i rgba32 = _mm256_shuffle_epi8(lanes, bgraToRgba32);
        const __m256 f = _mm256_div_ps(_mm256_cvtepi32_ps(rgba32), div255);
        _mm256_storeu_ps(dstRgba + x * 4, f);
    }
    if (x < width) {
        const __m128i px = _mm_cvtsi32_si128(static_cast<int>(src[x]));
        const __m128i shuf = _mm_setr_epi8(2, -1, -1, -1, 1, -1, -1, -1, 0, -1, -1, -1, 3, -1, -1, -1);
        const __m128 f = _mm_div_ps(_mm_cvtepi32_ps(_mm_shuffle_epi8(px, shuf)), _mm_set1_ps(255.0f));
        _mm_storeu_ps(dstRgba + x * 4, f);
    }
}

void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept {
    const __m256 div65535 = _mm256_set1_ps(65535.0f);
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const __m128i p01 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        const __m128i p23 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4 + 8));
        _mm256_storeu_ps(dstRgba + x * 4,     _mm256_div_ps(_mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(p01)), div65535));
        _mm256_storeu_ps(dstRgba + x * 4 + 8, _mm256_div_ps(_mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(p23)), div65535));
    }
    for (; x < width; ++x) {
        const __m128i u16x4 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        const __m128 f = _mm_div_ps(_mm_cvtepi32_ps(_mm_cvtepu16_epi32(u16x4)), _mm_set1_ps(65535.0f));
        _mm_storeu_ps(dstRgba + x * 4, f);
    }
}

void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept {
    const __m256 scale = _mm256_set1_ps(255.0f);
    const __m256 half  = _mm256_set1_ps(0.5f);
    const __m256i rgba32ToBgra8 = _mm256_setr_epi8(
        8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m256 v = clamp01Ps256(_mm256_loadu_ps(srcRgba + x * 4));
        const __m256i q = _mm256_cvttps_epi32(_mm256_add_ps(_mm256_mul_ps(v, scale), half));
        const __m256i bgra = _mm256_shuffle_epi8(q, rgba32ToBgra8);
        const __m128i lo = _mm256_castsi256_si128(bgra);
        const __m128i hi = _mm256_extracti128_si256(bgra, 1);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dst + x), _mm_unpacklo_epi32(lo, hi));
    }
    if (x < width) {
        const __m128 v = clamp01Ps128(_mm_loadu_ps(srcRgba + x * 4));
        const __m128i q = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(v, _mm_set1_ps(255.0f)), _mm_set1_ps(0.5f)));
        const __m128i shuf = _mm_setr_epi8(8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
        dst[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi8(q, shuf)));
    }
}

void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    const __m256 scale = _mm256_set1_ps(65535.0f);
    const __m256 half  = _mm256_set1_ps(0.5f);
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const __m256 v01 = clamp01Ps256(_mm256_loadu_ps(srcRgba + x * 4));
        const __m256 v23 = clamp01Ps256(_mm256_loadu_ps(srcRgba + x * 4 + 8));
        const __m256i q01 = _mm256_cvttps_epi32(_mm256_add_ps(_mm256_mul_ps(v01, scale), half));
        const __m256i q23 = _mm256_cvttps_epi32(_mm256_add_ps(_mm256_mul_ps(v23, scale), half));
        // _mm256_packus_epi32 packs in-lane [P0, P2, P1, P3]; permute 0xD8 restores [P0, P1, P2, P3].
        const __m256i packed = _mm256_permute4x64_epi64(_mm256_packus_epi32(q01, q23), 0xD8);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dstRgba16 + x * 4), packed);
    }
    for (; x < width; ++x) {
        const __m128 v0 = clamp01Ps128(_mm_loadu_ps(srcRgba + x * 4));
        const __m128i q0 = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(v0, _mm_set1_ps(65535.0f)), _mm_set1_ps(0.5f)));
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstRgba16 + x * 4), _mm_packus_epi32(q0, q0));
    }
}

void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept {
    const __m256i bgraToRgba257 = _mm256_setr_epi8(
        2, 2, 1, 1, 0, 0, 3, 3, -1, -1, -1, -1, -1, -1, -1, -1,
        2, 2, 1, 1, 0, 0, 3, 3, -1, -1, -1, -1, -1, -1, -1, -1);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m128i pair = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src + x));
        const __m256i lanes = _mm256_set_m128i(_mm_srli_si128(pair, 4), pair);
        //Wait: after byte-duplicating into low 64 bits of each 128-bit lane, unpacklo with zero gives 32-bit ints!
        const __m256i u16 = _mm256_shuffle_epi8(lanes, bgraToRgba257);
        const __m256i i32 = _mm256_unpacklo_epi16(u16, _mm256_setzero_si256());
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dstRgba + x * 4), i32);
    }
    if (x < width) {
        const std::uint32_t px = src[x];
        dstRgba[x * 4 + 0] = int((px >> 16) & 0xFFu) * 257;
        dstRgba[x * 4 + 1] = int((px >> 8)  & 0xFFu) * 257;
        dstRgba[x * 4 + 2] = int((px)       & 0xFFu) * 257;
        dstRgba[x * 4 + 3] = int((px >> 24) & 0xFFu) * 257;
    }
}

void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept {
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m128i u16x8 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dstRgba + x * 4), _mm256_cvtepu16_epi32(u16x8));
    }
    if (x < width) {
        const __m128i u16x4 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba + x * 4), _mm_cvtepu16_epi32(u16x4));
    }
}

void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept {
    const __m256i zero  = _mm256_setzero_si256();
    const __m256i max16 = _mm256_set1_epi32(65535);
    const __m256i bias  = _mm256_set1_epi32(128);
    const __m256i mul   = _mm256_set1_epi32(65281);
    const __m256i rgba32ToBgra8 = _mm256_setr_epi8(
        8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m256i c = _mm256_min_epi32(_mm256_max_epi32(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(srcRgba + x * 4)), zero), max16);
        const __m256i q = _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_add_epi32(c, bias), mul), 24);
        const __m256i bgra = _mm256_shuffle_epi8(q, rgba32ToBgra8);
        const __m128i lo = _mm256_castsi256_si128(bgra);
        const __m128i hi = _mm256_extracti128_si256(bgra, 1);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dst + x), _mm_unpacklo_epi32(lo, hi));
    }
    if (x < width) {
        const __m128i c = _mm_min_epi32(_mm_max_epi32(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba + x * 4)), _mm_setzero_si128()), _mm_set1_epi32(65535));
        const __m128i q = _mm_srli_epi32(_mm_mullo_epi32(_mm_add_epi32(c, _mm_set1_epi32(128)), _mm_set1_epi32(65281)), 24);
        const __m128i shuf = _mm_setr_epi8(8, 4, 0, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);
        dst[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi8(q, shuf)));
    }
}

void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    const __m256i zero  = _mm256_setzero_si256();
    const __m256i max16 = _mm256_set1_epi32(65535);
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const __m256i c01 = _mm256_min_epi32(_mm256_max_epi32(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(srcRgba + x * 4)), zero), max16);
        const __m256i c23 = _mm256_min_epi32(_mm256_max_epi32(
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(srcRgba + x * 4 + 8)), zero), max16);
        const __m256i packed = _mm256_permute4x64_epi64(_mm256_packus_epi32(c01, c23), 0xD8);
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dstRgba16 + x * 4), packed);
    }
    for (; x < width; ++x) {
        const __m128i c0 = _mm_min_epi32(_mm_max_epi32(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba + x * 4)), _mm_setzero_si128()), _mm_set1_epi32(65535));
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstRgba16 + x * 4), _mm_packus_epi32(c0, c0));
    }
}

bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept {
    const __m256i alphaMask = _mm256_set1_epi32(static_cast<int>(0xFF000000u));
    int x = 0;
    for (; x + 7 < width; x += 8) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row + x));
        if (!_mm256_testc_si256(v, alphaMask)) return true;
    }
    for (; x < width; ++x) {
        if ((row[x] >> 24) != 0xFFu) return true;
    }
    return false;
}

bool hasNonOpaqueAlphaRgba8888(const std::uint8_t* row, int width) noexcept {
    return hasNonOpaqueAlphaArgb32(reinterpret_cast<const std::uint32_t*>(row), width);
}

bool hasNonOpaqueAlphaRgba64(const std::uint16_t* rowRgba16, int width) noexcept {
    // alpha8() == 255 iff alpha16 >= 65407.
    const __m256i biasSign = _mm256_set1_epi16(static_cast<short>(0x8000u));
    const __m256i thresh   = _mm256_set1_epi16(static_cast<short>(65407u ^ 0x8000u));
    int x = 0;
    for (; x + 7 < width; x += 8) {
        const __m256i p03 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rowRgba16 + x * 4));
        const __m256i p47 = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rowRgba16 + x * 4 + 16));
        const __m256i a64_03 = _mm256_srli_epi64(p03, 48);
        const __m256i a64_47 = _mm256_srli_epi64(p47, 48);
        // Replicate alpha16 across each 64-bit element or compare low 16 bits via packus:
        const __m256i a32_03 = _mm256_shuffle_epi32(a64_03, _MM_SHUFFLE(2, 0, 2, 0));
        const __m256i a32_47 = _mm256_shuffle_epi32(a64_47, _MM_SHUFFLE(2, 0, 2, 0));
        const __m256i a16    = _mm256_packus_epi32(a32_03, a32_47);
        const __m256i signedA = _mm256_xor_si256(a16, biasSign);
        if (_mm256_movemask_epi8(_mm256_cmpgt_epi16(thresh, signedA)) != 0) return true;
    }
    const auto* px = reinterpret_cast<const QRgba64*>(rowRgba16);
    for (; x < width; ++x) {
        if (px[x].alpha8() != 0xFFu) return true;
    }
    return false;
}

bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept {
    const __m256i allOnes = _mm256_set1_epi8(static_cast<char>(0xFF));
    int x = 0;
    for (; x + 31 < width; x += 32) {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(row + x));
        if (!_mm256_testc_si256(v, allOnes)) return true;
    }
    for (; x < width; ++x) {
        if (row[x] != 0xFFu) return true;
    }
    return false;
}

bool tryAreaRegion(const QImage& source, QImage& output, QSize targetSize, const QRect& region,
                   const detail::AreaFootprint* columns, const std::atomic_bool* cancel, bool& okOut) noexcept {
    switch (source.format()) {
    case QImage::Format_ARGB32:
        okOut = areaRegionLoopAvx2<0>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGB32:
        okOut = areaRegionLoopAvx2<1>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA8888:
        okOut = areaRegionLoopAvx2<2>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBX8888:
        okOut = areaRegionLoopAvx2<3>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA64:
        okOut = areaRegionLoopAvx2<4>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBX64:
        okOut = areaRegionLoopAvx2<5>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBX32FPx4:
        okOut = areaRegionLoopAvx2<6>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA32FPx4_Premultiplied:
        okOut = areaRegionLoopAvx2<7>(source, output, targetSize, region, columns, cancel);
        return true;
    default:
        return false;
    }
}

void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept {
    const __m256i vMul256 = _mm256_set1_epi64x(static_cast<std::int64_t>(div.mul32));
    const __m128i shiftCount = _mm_cvtsi32_si128(32 + div.shiftExtra);
    const __m256i alpha255 = _mm256_setr_epi32(0, 0, 0, 255, 0, 0, 0, 255);
    const __m256i pack32To8 = _mm256_setr_epi8(
        0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1,
        0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);

    int x = x0;
    for (; x + 1 < x1; x += 2) {
        const std::size_t off = std::size_t(x) * 4u;
        __m256i sum = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(colSums4 + off));
        const __m256i pEven = _mm256_srl_epi64(_mm256_mul_epu32(sum, vMul256), shiftCount);
        const __m256i pOdd  = _mm256_slli_epi64(
            _mm256_srl_epi64(_mm256_mul_epu32(_mm256_srli_epi64(sum, 32), vMul256), shiftCount), 32);
        const __m256i q = _mm256_blend_epi32(_mm256_or_si256(pEven, pOdd), alpha255, 0x88);
        const __m256i shuf = _mm256_shuffle_epi8(q, pack32To8);
        const __m128i pair = _mm_unpacklo_epi32(_mm256_castsi256_si128(shuf),
                                                _mm256_extracti128_si256(shuf, 1));
        _mm_storel_epi64(reinterpret_cast<__m128i*>(outRow + x), pair);

        const __m256i addPx = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(addRow + x)));
        const __m256i subPx = _mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(subRow + x)));
        sum = _mm256_add_epi32(sum, _mm256_sub_epi32(addPx, subPx));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(colSums4 + off), sum);
    }
    if (x < x1) {
        const std::size_t off = std::size_t(x) * 4u;
        const __m128i vMul128 = _mm_set1_epi64x(static_cast<std::int64_t>(div.mul32));
        __m128i sum = _mm_loadu_si128(reinterpret_cast<const __m128i*>(colSums4 + off));
        const __m128i pEven = _mm_srl_epi64(_mm_mul_epu32(sum, vMul128), shiftCount);
        const __m128i pOdd  = _mm_slli_epi64(_mm_srl_epi64(_mm_mul_epu32(_mm_srli_epi64(sum, 32), vMul128), shiftCount), 32);
        const __m128i q = _mm_blend_epi16(_mm_or_si128(pEven, pOdd), _mm_setr_epi32(0, 0, 0, 255), 0xC0);
        const __m128i shuf = _mm_shuffle_epi8(q, _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1));
        outRow[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(shuf));

        const __m128i addPx = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(addRow[x])));
        const __m128i subPx = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(subRow[x])));
        sum = _mm_add_epi32(sum, _mm_sub_epi32(addPx, subPx));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(colSums4 + off), sum);
    }
}

void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept {
    const __m256i vMul256 = _mm256_set1_epi64x(static_cast<std::int64_t>(div.mul32));
    const __m128i shiftCount = _mm_cvtsi32_si128(32 + div.shiftExtra);
    const __m256i alpha65535 = _mm256_setr_epi32(0, 0, 0, 65535, 0, 0, 0, 65535);

    int x = x0;
    for (; x + 1 < x1; x += 2) {
        const std::size_t off = std::size_t(x) * 4u;
        __m256i sum = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(colSums4 + off));
        const __m256i pEven = _mm256_srl_epi64(_mm256_mul_epu32(sum, vMul256), shiftCount);
        const __m256i pOdd  = _mm256_slli_epi64(
            _mm256_srl_epi64(_mm256_mul_epu32(_mm256_srli_epi64(sum, 32), vMul256), shiftCount), 32);
        const __m256i q = _mm256_blend_epi32(_mm256_or_si256(pEven, pOdd), alpha65535, 0x88);
        const __m128i qLo = _mm256_castsi256_si128(q);
        const __m128i qHi = _mm256_extracti128_si256(q, 1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(outRgba16 + off), _mm_packus_epi32(qLo, qHi));

        const __m256i addPx = _mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(addRgba16 + off)));
        const __m256i subPx = _mm256_cvtepu16_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(subRgba16 + off)));
        sum = _mm256_add_epi32(sum, _mm256_sub_epi32(addPx, subPx));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(colSums4 + off), sum);
    }
    if (x < x1) {
        const std::size_t off = std::size_t(x) * 4u;
        const __m128i vMul128 = _mm_set1_epi64x(static_cast<std::int64_t>(div.mul32));
        __m128i sum = _mm_loadu_si128(reinterpret_cast<const __m128i*>(colSums4 + off));
        const __m128i pEven = _mm_srl_epi64(_mm_mul_epu32(sum, vMul128), shiftCount);
        const __m128i pOdd  = _mm_slli_epi64(_mm_srl_epi64(_mm_mul_epu32(_mm_srli_epi64(sum, 32), vMul128), shiftCount), 32);
        const __m128i q = _mm_blend_epi16(_mm_or_si128(pEven, pOdd), _mm_setr_epi32(0, 0, 0, 65535), 0xC0);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(outRgba16 + off), _mm_packus_epi32(q, q));

        const __m128i addPx = _mm_cvtepu16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(addRgba16 + off)));
        const __m128i subPx = _mm_cvtepu16_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(subRgba16 + off)));
        sum = _mm_add_epi32(sum, _mm_sub_epi32(addPx, subPx));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(colSums4 + off), sum);
    }
}

void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept {
    const float scale = float(lutSize - 1);
    const int maxBase = lutSize - 2;
    const std::size_t strideG = std::size_t(lutSize) * 4u;
    const std::size_t strideB = std::size_t(lutSize) * strideG;
    const __m128 vStrength = _mm_set1_ps(strength);

    for (int x = 0; x < width; ++x) {
        float* px = rowRgba + std::size_t(x) * 4u;
        const float origA = px[3];
        const __m128 orig = _mm_loadu_ps(px);

        const float fr = std::clamp(px[0], 0.0f, 1.0f) * scale;
        const float fg = std::clamp(px[1], 0.0f, 1.0f) * scale;
        const float fb = std::clamp(px[2], 0.0f, 1.0f) * scale;
        const int r0 = std::min(int(fr), maxBase);
        const int g0 = std::min(int(fg), maxBase);
        const int b0 = std::min(int(fb), maxBase);
        const __m128  vDr = _mm_set1_ps(fr - float(r0));
        const __m256 vDg256 = _mm256_set1_ps(fg - float(g0));
        const __m256 vDb256 = _mm256_set1_ps(fb - float(b0));

        // Each 256-bit load fetches BOTH (r0) and (r0+1) RGBA nodes simultaneously!
        const std::size_t base = (std::size_t(b0) * std::size_t(lutSize) + std::size_t(g0)) * strideG + std::size_t(r0) * 4u;
        const __m256 b0g0 = _mm256_loadu_ps(nodesRgbaF32 + base);
        const __m256 b0g1 = _mm256_loadu_ps(nodesRgbaF32 + base + strideG);
        const __m256 b1g0 = _mm256_loadu_ps(nodesRgbaF32 + base + strideB);
        const __m256 b1g1 = _mm256_loadu_ps(nodesRgbaF32 + base + strideB + strideG);

        // Interpolate B (256-bit FMA) -> G (256-bit FMA) -> R (128-bit FMA):
        const __m256 g0Pair = _mm256_fmadd_ps(_mm256_sub_ps(b1g0, b0g0), vDb256, b0g0);
        const __m256 g1Pair = _mm256_fmadd_ps(_mm256_sub_ps(b1g1, b0g1), vDb256, b0g1);
        const __m256 rPair  = _mm256_fmadd_ps(_mm256_sub_ps(g1Pair, g0Pair), vDg256, g0Pair);

        const __m128 rLo = _mm256_castps256_ps128(rPair);
        const __m128 rHi = _mm256_extractf128_ps(rPair, 1);
        const __m128 lutRgb = _mm_fmadd_ps(_mm_sub_ps(rHi, rLo), vDr, rLo);
        const __m128 out = _mm_fmadd_ps(_mm_sub_ps(lutRgb, orig), vStrength, orig);
        _mm_storeu_ps(px, out);
        px[3] = origA;
    }
}

}  // namespace janus::core::simd::avx2

#endif
