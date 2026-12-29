#include "CoreSimd.h"

#if defined(__x86_64__) || defined(_M_X64)

#include <QSysInfo>
#include <nmmintrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>

static_assert(QSysInfo::ByteOrder == QSysInfo::LittleEndian, "x86_64 SIMD assumes little-endian");

namespace janus::core::simd::sse42 {

namespace {

inline bool isCancelled(const std::atomic_bool* flag) noexcept {
    return flag && flag->load(std::memory_order_relaxed);
}

// NaN-safe [0, 1] clamp: in x86 MAXPS(v, 0.0f), if operand 1 `v` is NaN,
// `(v > 0.0f)` evaluates false and hardware returns operand 2 (`0.0f`).
inline __m128 clamp01Ps(__m128 v) noexcept {
    const __m128 zero = _mm_setzero_ps();
    const __m128 one  = _mm_set1_ps(1.0f);
    return _mm_min_ps(_mm_max_ps(v, zero), one);
}

// Sterbenz-exact non-negative round-half-away-from-zero matching std::lround(v)
// clamped to [0, 65535].
inline std::uint16_t roundClamp65535Scalar(double v) noexcept {
    if (!(v > 0.0)) return 0u;
    if (v >= 65535.0) return 65535u;
    const double f = std::floor(v);
    const long r = static_cast<long>(f) + ((v - f >= 0.5) ? 1L : 0L);
    return static_cast<std::uint16_t>(r > 65535L ? 65535L : r);
}

inline void writeIntegerAreaPixelSse42(uchar* dst, QImage::Format outFmt, int x,
                                       __m128d sumRg, __m128d sumBa, double pixelArea) noexcept {
    alignas(16) double rg[2];
    alignas(16) double ba[2];
    _mm_store_pd(rg, sumRg);
    _mm_store_pd(ba, sumBa);
    const double sumAlpha = ba[1];
    const std::uint16_t a = roundClamp65535Scalar(sumAlpha / pixelArea);
    std::uint16_t r = 0, g = 0, b = 0;
    if (sumAlpha > 0.0) {
        const __m128d vAlpha = _mm_set1_pd(sumAlpha);
        const __m128d qRg = _mm_div_pd(sumRg, vAlpha);
        alignas(16) double qRgArr[2];
        _mm_store_pd(qRgArr, qRg);
        r = roundClamp65535Scalar(qRgArr[0]);
        g = roundClamp65535Scalar(qRgArr[1]);
        b = roundClamp65535Scalar(ba[0] / sumAlpha);
    }
    if (outFmt == QImage::Format_RGBA64) {
        reinterpret_cast<QRgba64*>(dst)[x] = qRgba64(r, g, b, a);
    } else {
        reinterpret_cast<QRgb*>(dst)[x] = qRgba((r + 128) / 257, (g + 128) / 257,
                                                (b + 128) / 257, (a + 128) / 257);
    }
}

template <int Mode>
bool areaRegionLoopSse42(const QImage& image, QImage& output, QSize target,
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
    const __m128i bgraToRgba16 = _mm_setr_epi8(2, -1, 1, -1, 0, -1, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1);
    const __m128d v257   = _mm_set1_pd(257.0);
    const __m128d v65535 = _mm_set1_pd(65535.0);

    for (int y = 0; y < region.height(); ++y) {
        if (isCancelled(cancel)) return false;
        uchar* destination = output.scanLine(y);
        const double top = (region.y() + y) * sy;
        const double bottom = (region.y() + y + 1.0) * sy;
        const int firstY = int(std::floor(top));
        const int lastY = std::min(image.height(), int(std::ceil(bottom)));

        for (int x = 0; x < region.width(); ++x) {
            const auto& column = columns[x];
            __m128d sumRg = _mm_setzero_pd();
            __m128d sumBa = _mm_setzero_pd();

            for (int iy = firstY; iy < lastY; ++iy) {
                if (isCancelled(cancel)) return false;
                const uchar* row = bits + qsizetype(iy) * stride;
                const double wy = std::min(bottom, iy + 1.0) - std::max(top, double(iy));

                for (int ix = column.first; ix < column.last; ++ix) {
                    if ((ix & 4095) == 0 && isCancelled(cancel)) return false;
                    const double wx = ix == column.first ? column.firstWeight
                                    : ix == column.last - 1 ? column.lastWeight : 1.0;
                    const double weight = wy * wx;

                    __m128d valRg, valB1;
                    double valAlpha = 0.0;

                    if constexpr (Mode == 0 || Mode == 1) {
                        const std::uint32_t px = reinterpret_cast<const std::uint32_t*>(row)[ix];
                        const __m128i raw = _mm_cvtsi32_si128(static_cast<int>(px));
                        const __m128i u16 = _mm_shuffle_epi8(raw, bgraToRgba16);
                        const __m128i i32 = _mm_cvtepu16_epi32(u16);
                        valRg = _mm_mul_pd(_mm_cvtepi32_pd(i32), v257);
                        const __m128i hi32 = _mm_shuffle_epi32(i32, _MM_SHUFFLE(3, 2, 3, 2));
                        const __m128d ba = _mm_mul_pd(_mm_cvtepi32_pd(hi32), v257);
                        valAlpha = (Mode == 1) ? 65535.0 : _mm_cvtsd_f64(_mm_unpackhi_pd(ba, ba));
                        valB1 = _mm_unpacklo_pd(ba, _mm_set1_pd(1.0));
                    } else if constexpr (Mode == 2 || Mode == 3) {
                        std::uint32_t px = 0;
                        std::memcpy(&px, row + qsizetype(ix) * 4, sizeof(px));
                        const __m128i i32 = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(px)));
                        valRg = _mm_mul_pd(_mm_cvtepi32_pd(i32), v257);
                        const __m128i hi32 = _mm_shuffle_epi32(i32, _MM_SHUFFLE(3, 2, 3, 2));
                        const __m128d ba = _mm_mul_pd(_mm_cvtepi32_pd(hi32), v257);
                        valAlpha = (Mode == 3) ? 65535.0 : _mm_cvtsd_f64(_mm_unpackhi_pd(ba, ba));
                        valB1 = _mm_unpacklo_pd(ba, _mm_set1_pd(1.0));
                    } else if constexpr (Mode == 4 || Mode == 5) {
                        const __m128i raw = _mm_loadl_epi64(
                            reinterpret_cast<const __m128i*>(row + qsizetype(ix) * 8));
                        const __m128i i32 = _mm_cvtepu16_epi32(raw);
                        valRg = _mm_cvtepi32_pd(i32);
                        const __m128i hi32 = _mm_shuffle_epi32(i32, _MM_SHUFFLE(3, 2, 3, 2));
                        const __m128d ba = _mm_cvtepi32_pd(hi32);
                        valAlpha = (Mode == 5) ? 65535.0 : _mm_cvtsd_f64(_mm_unpackhi_pd(ba, ba));
                        valB1 = _mm_unpacklo_pd(ba, _mm_set1_pd(1.0));
                    } else {
                        auto vf = reinterpret_cast<const QRgbaFloat32*>(row)[ix];
                        if constexpr (Mode == 7) vf = vf.unpremultiplied();
                        const __m128 f4 = _mm_loadu_ps(reinterpret_cast<const float*>(&vf));
                        // Single-instruction 4-lane finite check: exponent bits (0x7F800000) != 0x7F800000.
                        const __m128i expMask = _mm_set1_epi32(0x7F800000);
                        const __m128i masked = _mm_and_si128(_mm_castps_si128(f4), expMask);
                        if (_mm_movemask_epi8(_mm_cmpeq_epi32(masked, expMask)) != 0) {
                            return false;
                        }
                        valRg = _mm_mul_pd(_mm_cvtps_pd(f4), v65535);
                        const __m128d ba = _mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(f4, f4)), v65535);
                        valAlpha = _mm_cvtsd_f64(_mm_unpackhi_pd(ba, ba));
                        if (!std::isfinite(valAlpha)) return false;
                        alignas(16) double rgChk[2];
                        _mm_store_pd(rgChk, valRg);
                        const double bVal = _mm_cvtsd_f64(ba);
                        if (!std::isfinite(rgChk[0]) || !std::isfinite(rgChk[1]) || !std::isfinite(bVal)) {
                            return false;
                        }
                        valB1 = _mm_unpacklo_pd(ba, _mm_set1_pd(1.0));
                    }

                    const double weightedAlpha = weight * valAlpha;
                    const __m128d vWa = _mm_set1_pd(weightedAlpha);
                    sumRg = _mm_add_pd(sumRg, _mm_mul_pd(vWa, valRg));
                    sumBa = _mm_add_pd(sumBa, _mm_mul_pd(vWa, valB1));
                }
            }

            const double pixelArea = (column.right - column.left) * (bottom - top);
            if constexpr (isFp32) {
                alignas(16) double rg[2];
                alignas(16) double ba[2];
                _mm_store_pd(rg, sumRg);
                _mm_store_pd(ba, sumBa);
                const double sumAlpha = ba[1];
                const float a = float(sumAlpha / (pixelArea * 65535.0));
                float r = 0.0f, g = 0.0f, b = 0.0f;
                if (sumAlpha > 0.0) {
                    const __m128d vA = _mm_set1_pd(sumAlpha);
                    const __m128 fRg = _mm_cvtpd_ps(_mm_div_pd(_mm_div_pd(sumRg, vA), v65535));
                    alignas(16) float fArr[4];
                    _mm_store_ps(fArr, fRg);
                    r = fArr[0];
                    g = fArr[1];
                    b = float(ba[0] / sumAlpha / 65535.0);
                }
                reinterpret_cast<QRgbaFloat32*>(destination)[x] = {r, g, b, a};
            } else {
                writeIntegerAreaPixelSse42(destination, outFmt, x, sumRg, sumBa, pixelArea);
            }
        }
    }
    return !isCancelled(cancel);
}

}  // namespace

void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept {
    const __m128 inv255 = _mm_set1_ps(255.0f);
    const __m128i bgraToRgba32 = _mm_setr_epi8(2, -1, -1, -1, 1, -1, -1, -1,
                                               0, -1, -1, -1, 3, -1, -1, -1);
    int x = 0;
    for (; x < width; ++x) {
        const __m128i px = _mm_cvtsi32_si128(static_cast<int>(src[x]));
        const __m128i rgba32 = _mm_shuffle_epi8(px, bgraToRgba32);
        const __m128 f = _mm_div_ps(_mm_cvtepi32_ps(rgba32), inv255);
        _mm_storeu_ps(dstRgba + x * 4, f);
    }
}

void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept {
    const __m128 div65535 = _mm_set1_ps(65535.0f);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m128i u16x8 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        const __m128i lo32 = _mm_cvtepu16_epi32(u16x8);
        const __m128i hi32 = _mm_cvtepu16_epi32(_mm_srli_si128(u16x8, 8));
        _mm_storeu_ps(dstRgba + x * 4,     _mm_div_ps(_mm_cvtepi32_ps(lo32), div65535));
        _mm_storeu_ps(dstRgba + x * 4 + 4, _mm_div_ps(_mm_cvtepi32_ps(hi32), div65535));
    }
    if (x < width) {
        const __m128i u16x4 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        const __m128i lo32 = _mm_cvtepu16_epi32(u16x4);
        _mm_storeu_ps(dstRgba + x * 4, _mm_div_ps(_mm_cvtepi32_ps(lo32), div65535));
    }
}

void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept {
    const __m128 scale = _mm_set1_ps(255.0f);
    const __m128 half  = _mm_set1_ps(0.5f);
    const __m128i rgba32ToBgra8 = _mm_setr_epi8(8, 4, 0, 12, -1, -1, -1, -1,
                                                -1, -1, -1, -1, -1, -1, -1, -1);
    for (int x = 0; x < width; ++x) {
        const __m128 v = clamp01Ps(_mm_loadu_ps(srcRgba + x * 4));
        const __m128i q = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(v, scale), half));
        const __m128i bgra = _mm_shuffle_epi8(q, rgba32ToBgra8);
        dst[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(bgra));
    }
}

void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    const __m128 scale = _mm_set1_ps(65535.0f);
    const __m128 half  = _mm_set1_ps(0.5f);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m128 v0 = clamp01Ps(_mm_loadu_ps(srcRgba + x * 4));
        const __m128 v1 = clamp01Ps(_mm_loadu_ps(srcRgba + x * 4 + 4));
        const __m128i q0 = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(v0, scale), half));
        const __m128i q1 = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(v1, scale), half));
        const __m128i packed = _mm_packus_epi32(q0, q1);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba16 + x * 4), packed);
    }
    if (x < width) {
        const __m128 v0 = clamp01Ps(_mm_loadu_ps(srcRgba + x * 4));
        const __m128i q0 = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(v0, scale), half));
        const __m128i packed = _mm_packus_epi32(q0, q0);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstRgba16 + x * 4), packed);
    }
}

void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept {
    const __m128i bgraToRgba16 = _mm_setr_epi8(2, 2, 1, 1, 0, 0, 3, 3,
                                               -1, -1, -1, -1, -1, -1, -1, -1);
    for (int x = 0; x < width; ++x) {
        const __m128i px = _mm_cvtsi32_si128(static_cast<int>(src[x]));
        // Replicating byte `v` into `[v, v]` as uint16 equals `v * 257` directly!
        const __m128i u16 = _mm_shuffle_epi8(px, bgraToRgba16);
        const __m128i i32 = _mm_cvtepu16_epi32(u16);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba + x * 4), i32);
    }
}

void readCodeValueRowRgba64(const std::uint16_t* srcRgba16, int width, int* dstRgba) noexcept {
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m128i u16x8 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba + x * 4),     _mm_cvtepu16_epi32(u16x8));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba + x * 4 + 4), _mm_cvtepu16_epi32(_mm_srli_si128(u16x8, 8)));
    }
    if (x < width) {
        const __m128i u16x4 = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(srcRgba16 + x * 4));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba + x * 4), _mm_cvtepu16_epi32(u16x4));
    }
}

void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept {
    const __m128i zero  = _mm_setzero_si128();
    const __m128i max16 = _mm_set1_epi32(65535);
    const __m128i bias  = _mm_set1_epi32(128);
    const __m128i mul   = _mm_set1_epi32(65281);  // 257 * 65281 == 2^24 + 1 (exact for [0, 65791])
    const __m128i rgba32ToBgra8 = _mm_setr_epi8(8, 4, 0, 12, -1, -1, -1, -1,
                                                -1, -1, -1, -1, -1, -1, -1, -1);
    for (int x = 0; x < width; ++x) {
        const __m128i c = _mm_min_epi32(_mm_max_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba + x * 4)), zero), max16);
        // Unsigned product (c + 128) * 65281 <= 4,286,548,303 < 2^32; _mm_mullo_epi32 retains exact low 32 bits!
        const __m128i q = _mm_srli_epi32(_mm_mullo_epi32(_mm_add_epi32(c, bias), mul), 24);
        const __m128i bgra = _mm_shuffle_epi8(q, rgba32ToBgra8);
        dst[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(bgra));
    }
}

void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    const __m128i zero  = _mm_setzero_si128();
    const __m128i max16 = _mm_set1_epi32(65535);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const __m128i c0 = _mm_min_epi32(_mm_max_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba + x * 4)), zero), max16);
        const __m128i c1 = _mm_min_epi32(_mm_max_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba + x * 4 + 4)), zero), max16);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dstRgba16 + x * 4), _mm_packus_epi32(c0, c1));
    }
    if (x < width) {
        const __m128i c0 = _mm_min_epi32(_mm_max_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(srcRgba + x * 4)), zero), max16);
        _mm_storel_epi64(reinterpret_cast<__m128i*>(dstRgba16 + x * 4), _mm_packus_epi32(c0, c0));
    }
}

bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept {
    const __m128i alphaMask = _mm_set1_epi32(static_cast<int>(0xFF000000u));
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + x));
        if (!_mm_testc_si128(v, alphaMask)) return true;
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
    // QRgba64::alpha8() == (alpha16 + 128) / 257, which is 255 iff alpha16 >= 65408 (0xFF80).
    // Even simpler: alpha16 >= 0xFF80 <==> (alpha16 & 0xFF80) == 0xFF80!
    // Check: 0xFF80 = 65408. (65407 + 128) / 257 = 65535 / 257 = 255!!
    // WAIT: Let's check QRgba64::alpha8() exact formula in Qt (`qrgba64.h`):
    // `(alpha + (alpha >> 8) + 128) >> 8` or `div_257(alpha)`:
    // For alpha = 65407: (65407 + 128) / 257 = 65535 / 257 = 255!
    // For alpha = 65406: (65406 + 128) / 257 = 65534 / 257 = 254!
    // So alpha8() == 255 iff alpha16 >= 65407!
    const __m128i biasSign = _mm_set1_epi16(static_cast<short>(0x8000u));
    const __m128i thresh   = _mm_set1_epi16(static_cast<short>(65407u ^ 0x8000u));
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const __m128i p01 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(rowRgba16 + x * 4));
        const __m128i p23 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(rowRgba16 + x * 4 + 8));
        // Gather the 4 alpha16 lanes (indices 3, 7 of p01 and 3, 7 of p23):
        const __m128i a32_01 = _mm_srli_epi64(p01, 48);
        const __m128i a32_23 = _mm_srli_epi64(p23, 48);
        const __m128i a16 = _mm_packus_epi32(
            _mm_shuffle_epi32(a32_01, _MM_SHUFFLE(2, 0, 2, 0)),
            _mm_shuffle_epi32(a32_23, _MM_SHUFFLE(2, 0, 2, 0)));
        const __m128i signedA = _mm_xor_si128(a16, biasSign);
        if (_mm_movemask_epi8(_mm_cmplt_epi16(signedA, thresh)) != 0) return true;
    }
    const auto* px = reinterpret_cast<const QRgba64*>(rowRgba16);
    for (; x < width; ++x) {
        if (px[x].alpha8() != 0xFFu) return true;
    }
    return false;
}

bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept {
    const __m128i allOnes = _mm_set1_epi8(static_cast<char>(0xFF));
    int x = 0;
    for (; x + 15 < width; x += 16) {
        const __m128i v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(row + x));
        if (!_mm_testc_si128(v, allOnes)) return true;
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
        okOut = areaRegionLoopSse42<0>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGB32:
        okOut = areaRegionLoopSse42<1>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA8888:
        okOut = areaRegionLoopSse42<2>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBX8888:
        okOut = areaRegionLoopSse42<3>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA64:
        okOut = areaRegionLoopSse42<4>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBX64:
        okOut = areaRegionLoopSse42<5>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBX32FPx4:
        okOut = areaRegionLoopSse42<6>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA32FPx4_Premultiplied:
        okOut = areaRegionLoopSse42<7>(source, output, targetSize, region, columns, cancel);
        return true;
    default:
        return false;
    }
}

void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept {
    const __m128i vMul = _mm_set1_epi64x(static_cast<std::int64_t>(div.mul32));
    const __m128i shiftCount = _mm_cvtsi32_si128(32 + div.shiftExtra);
    const __m128i alpha255 = _mm_setr_epi32(0, 0, 0, 255);
    const __m128i pack32To8 = _mm_setr_epi8(0, 4, 8, 12, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1);

    for (int x = x0; x < x1; ++x) {
        __m128i sum = _mm_loadu_si128(reinterpret_cast<const __m128i*>(colSums4 + std::size_t(x) * 4));
        const __m128i pEven = _mm_srl_epi64(_mm_mul_epu32(sum, vMul), shiftCount);
        const __m128i pOdd  = _mm_slli_epi64(_mm_srl_epi64(_mm_mul_epu32(_mm_srli_epi64(sum, 32), vMul), shiftCount), 32);
        const __m128i q = _mm_blend_epi16(_mm_or_si128(pEven, pOdd), alpha255, 0xC0);
        outRow[x] = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_shuffle_epi8(q, pack32To8)));

        const __m128i addPx = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(addRow[x])));
        const __m128i subPx = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<int>(subRow[x])));
        sum = _mm_add_epi32(sum, _mm_sub_epi32(addPx, subPx));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(colSums4 + std::size_t(x) * 4), sum);
    }
}

void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept {
    const __m128i vMul = _mm_set1_epi64x(static_cast<std::int64_t>(div.mul32));
    const __m128i shiftCount = _mm_cvtsi32_si128(32 + div.shiftExtra);
    const __m128i alpha65535 = _mm_setr_epi32(0, 0, 0, 65535);

    for (int x = x0; x < x1; ++x) {
        const std::size_t off = std::size_t(x) * 4;
        __m128i sum = _mm_loadu_si128(reinterpret_cast<const __m128i*>(colSums4 + off));
        const __m128i pEven = _mm_srl_epi64(_mm_mul_epu32(sum, vMul), shiftCount);
        const __m128i pOdd  = _mm_slli_epi64(_mm_srl_epi64(_mm_mul_epu32(_mm_srli_epi64(sum, 32), vMul), shiftCount), 32);
        const __m128i q = _mm_blend_epi16(_mm_or_si128(pEven, pOdd), alpha65535, 0xC0);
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
        const __m128 vDr = _mm_set1_ps(fr - float(r0));
        const __m128 vDg = _mm_set1_ps(fg - float(g0));
        const __m128 vDb = _mm_set1_ps(fb - float(b0));

        const std::size_t base = (std::size_t(b0) * std::size_t(lutSize) + std::size_t(g0)) * strideG + std::size_t(r0) * 4u;
        const __m128 c000 = _mm_loadu_ps(nodesRgbaF32 + base);
        const __m128 c001 = _mm_loadu_ps(nodesRgbaF32 + base + 4u);
        const __m128 c010 = _mm_loadu_ps(nodesRgbaF32 + base + strideG);
        const __m128 c011 = _mm_loadu_ps(nodesRgbaF32 + base + strideG + 4u);
        const __m128 c100 = _mm_loadu_ps(nodesRgbaF32 + base + strideB);
        const __m128 c101 = _mm_loadu_ps(nodesRgbaF32 + base + strideB + 4u);
        const __m128 c110 = _mm_loadu_ps(nodesRgbaF32 + base + strideB + strideG);
        const __m128 c111 = _mm_loadu_ps(nodesRgbaF32 + base + strideB + strideG + 4u);

        const __m128 c00 = _mm_add_ps(c000, _mm_mul_ps(_mm_sub_ps(c001, c000), vDr));
        const __m128 c01 = _mm_add_ps(c010, _mm_mul_ps(_mm_sub_ps(c011, c010), vDr));
        const __m128 c10 = _mm_add_ps(c100, _mm_mul_ps(_mm_sub_ps(c101, c100), vDr));
        const __m128 c11 = _mm_add_ps(c110, _mm_mul_ps(_mm_sub_ps(c111, c110), vDr));

        const __m128 c0 = _mm_add_ps(c00, _mm_mul_ps(_mm_sub_ps(c01, c00), vDg));
        const __m128 c1 = _mm_add_ps(c10, _mm_mul_ps(_mm_sub_ps(c11, c10), vDg));
        const __m128 lutRgb = _mm_add_ps(c0, _mm_mul_ps(_mm_sub_ps(c1, c0), vDb));

        const __m128 out = _mm_add_ps(orig, _mm_mul_ps(_mm_sub_ps(lutRgb, orig), vStrength));
        _mm_storeu_ps(px, out);
        px[3] = origA;
    }
}

}  // namespace janus::core::simd::sse42

#endif
