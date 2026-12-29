#include "CoreSimd.h"

#if defined(__aarch64__) || defined(_M_ARM64)

#include <QSysInfo>
#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstring>

static_assert(QSysInfo::ByteOrder == QSysInfo::LittleEndian, "ARM64 SIMD assumes little-endian");

namespace janus::core::simd::neon {

namespace {

inline bool isCancelled(const std::atomic_bool* flag) noexcept {
    return flag && flag->load(std::memory_order_relaxed);
}

// NaN-safe [0, 1] clamp: FCGE(v, 0.0f) evaluates to 0 for all NaNs (quiet or signaling)
// and negative values, selecting 0.0f via BSL.
inline float32x4_t clamp01F32(float32x4_t v) noexcept {
    const float32x4_t zero = vdupq_n_f32(0.0f);
    const float32x4_t one  = vdupq_n_f32(1.0f);
    const uint32x4_t ge0   = vcgeq_f32(v, zero);
    return vbslq_f32(ge0, vminq_f32(v, one), zero);
}

inline std::uint16_t roundClamp65535Scalar(double v) noexcept {
    if (!(v > 0.0)) return 0u;
    if (v >= 65535.0) return 65535u;
    const double f = std::floor(v);
    const long r = static_cast<long>(f) + ((v - f >= 0.5) ? 1L : 0L);
    return static_cast<std::uint16_t>(r > 65535L ? 65535L : r);
}

inline void writeIntegerAreaPixelNeon(uchar* dst, QImage::Format outFmt, int x,
                                      float64x2_t sumRg, float64x2_t sumBa, double pixelArea) noexcept {
    const double sumAlpha = vgetq_lane_f64(sumBa, 1);
    const std::uint16_t a = roundClamp65535Scalar(sumAlpha / pixelArea);
    std::uint16_t r = 0, g = 0, b = 0;
    if (sumAlpha > 0.0) {
        const float64x2_t vAlpha = vdupq_n_f64(sumAlpha);
        const float64x2_t qRg = vdivq_f64(sumRg, vAlpha);
        r = roundClamp65535Scalar(vgetq_lane_f64(qRg, 0));
        g = roundClamp65535Scalar(vgetq_lane_f64(qRg, 1));
        b = roundClamp65535Scalar(vgetq_lane_f64(sumBa, 0) / sumAlpha);
    }
    if (outFmt == QImage::Format_RGBA64) {
        reinterpret_cast<QRgba64*>(dst)[x] = qRgba64(r, g, b, a);
    } else {
        reinterpret_cast<QRgb*>(dst)[x] = qRgba((r + 128) / 257, (g + 128) / 257,
                                                (b + 128) / 257, (a + 128) / 257);
    }
}

template <int Mode>
bool areaRegionLoopNeon(const QImage& image, QImage& output, QSize target,
                        const QRect& region, const detail::AreaFootprint* columns,
                        const std::atomic_bool* cancel) noexcept {
    constexpr bool isFp32 = (Mode == 6 || Mode == 7);
    const QImage::Format outFmt = output.format();
    const double sy = double(image.height()) / target.height();
    const uchar* bits = image.constBits();
    const qsizetype stride = image.bytesPerLine();
    const float64x2_t v257   = vdupq_n_f64(257.0);
    const float64x2_t v65535 = vdupq_n_f64(65535.0);

    for (int y = 0; y < region.height(); ++y) {
        if (isCancelled(cancel)) return false;
        uchar* destination = output.scanLine(y);
        const double top = (region.y() + y) * sy;
        const double bottom = (region.y() + y + 1.0) * sy;
        const int firstY = int(std::floor(top));
        const int lastY = std::min(image.height(), int(std::ceil(bottom)));

        for (int x = 0; x < region.width(); ++x) {
            const auto& column = columns[x];
            float64x2_t sumRg = vdupq_n_f64(0.0);
            float64x2_t sumBa = vdupq_n_f64(0.0);

            for (int iy = firstY; iy < lastY; ++iy) {
                if (isCancelled(cancel)) return false;
                const uchar* row = bits + qsizetype(iy) * stride;
                const double wy = std::min(bottom, iy + 1.0) - std::max(top, double(iy));

                for (int ix = column.first; ix < column.last; ++ix) {
                    if ((ix & 4095) == 0 && isCancelled(cancel)) return false;
                    const double wx = ix == column.first ? column.firstWeight
                                    : ix == column.last - 1 ? column.lastWeight : 1.0;
                    const double weight = wy * wx;

                    float64x2_t valRg;
                    float64x2_t valB1;
                    double valAlpha = 0.0;

                    if constexpr (Mode == 0 || Mode == 1) {
                        const std::uint32_t px = reinterpret_cast<const std::uint32_t*>(row)[ix];
                        const double r = double(((px >> 16) & 0xFFu) * 257u);
                        const double g = double(((px >> 8)  & 0xFFu) * 257u);
                        const double b = double(((px)       & 0xFFu) * 257u);
                        valAlpha = (Mode == 1) ? 65535.0 : double(((px >> 24) & 0xFFu) * 257u);
                        const double rgArr[2] = {r, g};
                        const double b1Arr[2] = {b, 1.0};
                        valRg = vld1q_f64(rgArr);
                        valB1 = vld1q_f64(b1Arr);
                    } else if constexpr (Mode == 2 || Mode == 3) {
                        const uchar* p = row + qsizetype(ix) * 4;
                        const double rgArr[2] = {double(p[0] * 257u), double(p[1] * 257u)};
                        const double b1Arr[2] = {double(p[2] * 257u), 1.0};
                        valAlpha = (Mode == 3) ? 65535.0 : double(p[3] * 257u);
                        valRg = vld1q_f64(rgArr);
                        valB1 = vld1q_f64(b1Arr);
                    } else if constexpr (Mode == 4 || Mode == 5) {
                        const uint16x4_t u16 = vld1_u16(reinterpret_cast<const std::uint16_t*>(row + qsizetype(ix) * 8));
                        const uint32x4_t u32 = vmovl_u16(u16);
                        valRg = vcvtq_f64_u64(vmovl_u32(vget_low_u32(u32)));
                        const float64x2_t ba = vcvtq_f64_u64(vmovl_u32(vget_high_u32(u32)));
                        valAlpha = (Mode == 5) ? 65535.0 : vgetq_lane_f64(ba, 1);
                        valB1 = vsetq_lane_f64(1.0, ba, 1);
                    } else {
                        auto vf = reinterpret_cast<const QRgbaFloat32*>(row)[ix];
                        if constexpr (Mode == 7) vf = vf.unpremultiplied();
                        const float32x4_t f4 = vld1q_f32(reinterpret_cast<const float*>(&vf));
                        valRg = vmulq_f64(vcvt_f64_f32(vget_low_f32(f4)), v65535);
                        const float64x2_t ba = vmulq_f64(vcvt_high_f64_f32(f4), v65535);
                        if (!std::isfinite(vgetq_lane_f64(valRg, 0))
                            || !std::isfinite(vgetq_lane_f64(valRg, 1))
                            || !std::isfinite(vgetq_lane_f64(ba, 0))
                            || !std::isfinite(vgetq_lane_f64(ba, 1))) {
                            return false;
                        }
                        valAlpha = vgetq_lane_f64(ba, 1);
                        valB1 = vsetq_lane_f64(1.0, ba, 1);
                    }

                    const float64x2_t vWa = vdupq_n_f64(weight * valAlpha);
                    sumRg = vaddq_f64(sumRg, vmulq_f64(vWa, valRg));
                    sumBa = vaddq_f64(sumBa, vmulq_f64(vWa, valB1));
                }
            }

            const double pixelArea = (column.right - column.left) * (bottom - top);
            if constexpr (isFp32) {
                const double sumAlpha = vgetq_lane_f64(sumBa, 1);
                const float a = float(sumAlpha / (pixelArea * 65535.0));
                if (sumAlpha > 0.0) {
                    const float64x2_t vA = vdupq_n_f64(sumAlpha);
                    const float32x2_t fRg = vcvt_f32_f64(vdivq_f64(vdivq_f64(sumRg, vA), v65535));
                    const float b = float(vgetq_lane_f64(sumBa, 0) / sumAlpha / 65535.0);
                    reinterpret_cast<QRgbaFloat32*>(destination)[x] = {
                        vget_lane_f32(fRg, 0), vget_lane_f32(fRg, 1), b, a
                    };
                } else {
                    reinterpret_cast<QRgbaFloat32*>(destination)[x] = {0.0f, 0.0f, 0.0f, a};
                }
            } else {
                writeIntegerAreaPixelNeon(destination, outFmt, x, sumRg, sumBa, pixelArea);
            }
        }
    }
    return !isCancelled(cancel);
}

}  // namespace

void readNormalizedRowArgb32(const std::uint32_t* src, int width, float* dstRgba) noexcept {
    const float32x4_t v255 = vdupq_n_f32(255.0f);
    const uint8_t permBytes[16] = {2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15};
    const uint8x16_t perm = vld1q_u8(permBytes);
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const uint8x16_t bgra = vld1q_u8(reinterpret_cast<const std::uint8_t*>(src + x));
        const uint8x16_t rgba = vqtbl1q_u8(bgra, perm);
        const uint16x8_t lo16 = vmovl_u8(vget_low_u8(rgba));
        const uint16x8_t hi16 = vmovl_u8(vget_high_u8(rgba));
        vst1q_f32(dstRgba + x * 4,      vdivq_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(lo16))), v255));
        vst1q_f32(dstRgba + x * 4 + 4,  vdivq_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(lo16))), v255));
        vst1q_f32(dstRgba + x * 4 + 8,  vdivq_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(hi16))), v255));
        vst1q_f32(dstRgba + x * 4 + 12, vdivq_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(hi16))), v255));
    }
    for (; x < width; ++x) {
        const std::uint32_t px = src[x];
        const uint32_t vals[4] = {(px >> 16) & 0xFFu, (px >> 8) & 0xFFu, px & 0xFFu, (px >> 24) & 0xFFu};
        vst1q_f32(dstRgba + x * 4, vdivq_f32(vcvtq_f32_u32(vld1q_u32(vals)), v255));
    }
}

void readNormalizedRowRgba64(const std::uint16_t* srcRgba16, int width, float* dstRgba) noexcept {
    const float32x4_t v65535 = vdupq_n_f32(65535.0f);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const uint16x8_t u16 = vld1q_u16(srcRgba16 + x * 4);
        vst1q_f32(dstRgba + x * 4,     vdivq_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u16))), v65535));
        vst1q_f32(dstRgba + x * 4 + 4, vdivq_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u16))), v65535));
    }
    if (x < width) {
        const uint16x4_t u16 = vld1_u16(srcRgba16 + x * 4);
        vst1q_f32(dstRgba + x * 4, vdivq_f32(vcvtq_f32_u32(vmovl_u16(u16)), v65535));
    }
}

void writeNormalizedRowArgb32(const float* srcRgba, int width, std::uint32_t* dst) noexcept {
    const float32x4_t scale = vdupq_n_f32(255.0f);
    const float32x4_t half  = vdupq_n_f32(0.5f);
    const uint8_t permBytes[16] = {2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15};
    const uint8x16_t perm = vld1q_u8(permBytes);
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const uint32x4_t q0 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4)),      scale), half));
        const uint32x4_t q1 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4 + 4)),  scale), half));
        const uint32x4_t q2 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4 + 8)),  scale), half));
        const uint32x4_t q3 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4 + 12)), scale), half));
        const uint16x8_t u16_01 = vcombine_u16(vqmovn_u32(q0), vqmovn_u32(q1));
        const uint16x8_t u16_23 = vcombine_u16(vqmovn_u32(q2), vqmovn_u32(q3));
        const uint8x16_t rgba = vcombine_u8(vqmovn_u16(u16_01), vqmovn_u16(u16_23));
        vst1q_u8(reinterpret_cast<std::uint8_t*>(dst + x), vqtbl1q_u8(rgba, perm));
    }
    for (; x < width; ++x) {
        const uint32x4_t q = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4)), scale), half));
        dst[x] = (vgetq_lane_u32(q, 3) << 24) | (vgetq_lane_u32(q, 0) << 16)
               | (vgetq_lane_u32(q, 1) << 8)  |  vgetq_lane_u32(q, 2);
    }
}

void writeNormalizedRowRgba64(const float* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    const float32x4_t scale = vdupq_n_f32(65535.0f);
    const float32x4_t half  = vdupq_n_f32(0.5f);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const uint32x4_t q0 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4)),     scale), half));
        const uint32x4_t q1 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4 + 4)), scale), half));
        vst1q_u16(dstRgba16 + x * 4, vcombine_u16(vqmovn_u32(q0), vqmovn_u32(q1)));
    }
    if (x < width) {
        const uint32x4_t q0 = vcvtq_u32_f32(vaddq_f32(vmulq_f32(clamp01F32(vld1q_f32(srcRgba + x * 4)), scale), half));
        vst1_u16(dstRgba16 + x * 4, vqmovn_u32(q0));
    }
}

void readCodeValueRowArgb32(const std::uint32_t* src, int width, int* dstRgba) noexcept {
    const uint8_t permBytes[16] = {2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15};
    const uint8x16_t perm = vld1q_u8(permBytes);
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const uint8x16_t bgra = vld1q_u8(reinterpret_cast<const std::uint8_t*>(src + x));
        const uint8x16_t rgba = vqtbl1q_u8(bgra, perm);
        const uint16x8_t lo16 = vmulq_n_u16(vmovl_u8(vget_low_u8(rgba)), 257);
        const uint16x8_t hi16 = vmulq_n_u16(vmovl_u8(vget_high_u8(rgba)), 257);
        vst1q_s32(dstRgba + x * 4,      vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(lo16))));
        vst1q_s32(dstRgba + x * 4 + 4,  vreinterpretq_s32_u32(vmovl_u16(vget_high_u16(lo16))));
        vst1q_s32(dstRgba + x * 4 + 8,  vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(hi16))));
        vst1q_s32(dstRgba + x * 4 + 12, vreinterpretq_s32_u32(vmovl_u16(vget_high_u16(hi16))));
    }
    for (; x < width; ++x) {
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
        const uint16x8_t u16 = vld1q_u16(srcRgba16 + x * 4);
        vst1q_s32(dstRgba + x * 4,     vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(u16))));
        vst1q_s32(dstRgba + x * 4 + 4, vreinterpretq_s32_u32(vmovl_u16(vget_high_u16(u16))));
    }
    if (x < width) {
        const uint16x4_t u16 = vld1_u16(srcRgba16 + x * 4);
        vst1q_s32(dstRgba + x * 4, vreinterpretq_s32_u32(vmovl_u16(u16)));
    }
}

void writeCodeValueRowArgb32(const int* srcRgba, int width, std::uint32_t* dst) noexcept {
    const int32x4_t zero  = vdupq_n_s32(0);
    const int32x4_t max16 = vdupq_n_s32(65535);
    const uint32x4_t bias = vdupq_n_u32(128u);
    const uint8_t permBytes[16] = {2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15};
    const uint8x16_t perm = vld1q_u8(permBytes);
    auto to8 = [&](const int* p) -> uint32x4_t {
        const uint32x4_t c = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(vld1q_s32(p), zero), max16));
        return vshrq_n_u32(vmulq_n_u32(vaddq_u32(c, bias), 65281u), 24);
    };
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const uint16x8_t u16_01 = vcombine_u16(vqmovn_u32(to8(srcRgba + x * 4)),     vqmovn_u32(to8(srcRgba + x * 4 + 4)));
        const uint16x8_t u16_23 = vcombine_u16(vqmovn_u32(to8(srcRgba + x * 4 + 8)), vqmovn_u32(to8(srcRgba + x * 4 + 12)));
        const uint8x16_t rgba = vcombine_u8(vqmovn_u16(u16_01), vqmovn_u16(u16_23));
        vst1q_u8(reinterpret_cast<std::uint8_t*>(dst + x), vqtbl1q_u8(rgba, perm));
    }
    for (; x < width; ++x) {
        const uint32x4_t q = to8(srcRgba + x * 4);
        dst[x] = (vgetq_lane_u32(q, 3) << 24) | (vgetq_lane_u32(q, 0) << 16)
               | (vgetq_lane_u32(q, 1) << 8)  |  vgetq_lane_u32(q, 2);
    }
}

void writeCodeValueRowRgba64(const int* srcRgba, int width, std::uint16_t* dstRgba16) noexcept {
    const int32x4_t zero  = vdupq_n_s32(0);
    const int32x4_t max16 = vdupq_n_s32(65535);
    int x = 0;
    for (; x + 1 < width; x += 2) {
        const uint32x4_t c0 = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(vld1q_s32(srcRgba + x * 4), zero), max16));
        const uint32x4_t c1 = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(vld1q_s32(srcRgba + x * 4 + 4), zero), max16));
        vst1q_u16(dstRgba16 + x * 4, vcombine_u16(vqmovn_u32(c0), vqmovn_u32(c1)));
    }
    if (x < width) {
        const uint32x4_t c0 = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(vld1q_s32(srcRgba + x * 4), zero), max16));
        vst1_u16(dstRgba16 + x * 4, vqmovn_u32(c0));
    }
}

bool hasNonOpaqueAlphaArgb32(const std::uint32_t* row, int width) noexcept {
    int x = 0;
    for (; x + 3 < width; x += 4) {
        const uint32x4_t v = vld1q_u32(row + x);
        if (vminvq_u32(vshrq_n_u32(v, 24)) < 0xFFu) return true;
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
    int x = 0;
    for (; x + 7 < width; x += 8) {
        const uint16x8x4_t ch = vld4q_u16(rowRgba16 + x * 4);
        if (vminvq_u16(ch.val[3]) < 65407u) return true;
    }
    const auto* px = reinterpret_cast<const QRgba64*>(rowRgba16);
    for (; x < width; ++x) {
        if (px[x].alpha8() != 0xFFu) return true;
    }
    return false;
}

bool hasNonOpaqueAlpha8(const std::uint8_t* row, int width) noexcept {
    int x = 0;
    for (; x + 15 < width; x += 16) {
        if (vminvq_u8(vld1q_u8(row + x)) < 0xFFu) return true;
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
        okOut = areaRegionLoopNeon<0>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGB32:
        okOut = areaRegionLoopNeon<1>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA8888:
        okOut = areaRegionLoopNeon<2>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBX8888:
        okOut = areaRegionLoopNeon<3>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA64:
        okOut = areaRegionLoopNeon<4>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBX64:
        okOut = areaRegionLoopNeon<5>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA32FPx4:
    case QImage::Format_RGBX32FPx4:
        okOut = areaRegionLoopNeon<6>(source, output, targetSize, region, columns, cancel);
        return true;
    case QImage::Format_RGBA32FPx4_Premultiplied:
        okOut = areaRegionLoopNeon<7>(source, output, targetSize, region, columns, cancel);
        return true;
    default:
        return false;
    }
}

void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept {
    const int64x2_t vShift = vdupq_n_s64(-(32 + div.shiftExtra));
    const std::uint32_t mul = div.mul32;

    for (int x = x0; x < x1; ++x) {
        const std::size_t off = std::size_t(x) * 4u;
        uint32x4_t sum = vld1q_u32(colSums4 + off);
        const uint64x2_t qLo = vshlq_u64(vmull_n_u32(vget_low_u32(sum), mul), vShift);
        const uint64x2_t qHi = vshlq_u64(vmull_n_u32(vget_high_u32(sum), mul), vShift);
        uint32x4_t q32 = vcombine_u32(vmovn_u64(qLo), vmovn_u64(qHi));
        q32 = vsetq_lane_u32(255u, q32, 3);
        const uint16x4_t q16 = vmovn_u32(q32);
        const uint8x8_t  q8  = vmovn_u16(vcombine_u16(q16, q16));
        outRow[x] = vget_lane_u32(vreinterpret_u32_u8(q8), 0);

        const uint8x8_t addB = vreinterpret_u8_u32(vdup_n_u32(addRow[x]));
        const uint8x8_t subB = vreinterpret_u8_u32(vdup_n_u32(subRow[x]));
        const uint32x4_t add32 = vmovl_u16(vget_low_u16(vmovl_u8(addB)));
        const uint32x4_t sub32 = vmovl_u16(vget_low_u16(vmovl_u8(subB)));
        sum = vaddq_u32(sum, vsubq_u32(add32, sub32));
        vst1q_u32(colSums4 + off, sum);
    }
}

void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept {
    const int64x2_t vShift = vdupq_n_s64(-(32 + div.shiftExtra));
    const std::uint32_t mul = div.mul32;

    for (int x = x0; x < x1; ++x) {
        const std::size_t off = std::size_t(x) * 4u;
        uint32x4_t sum = vld1q_u32(colSums4 + off);
        const uint64x2_t qLo = vshlq_u64(vmull_n_u32(vget_low_u32(sum), mul), vShift);
        const uint64x2_t qHi = vshlq_u64(vmull_n_u32(vget_high_u32(sum), mul), vShift);
        uint32x4_t q32 = vcombine_u32(vmovn_u64(qLo), vmovn_u64(qHi));
        q32 = vsetq_lane_u32(65535u, q32, 3);
        vst1_u16(outRgba16 + off, vqmovn_u32(q32));

        const uint32x4_t add32 = vmovl_u16(vld1_u16(addRgba16 + off));
        const uint32x4_t sub32 = vmovl_u16(vld1_u16(subRgba16 + off));
        sum = vaddq_u32(sum, vsubq_u32(add32, sub32));
        vst1q_u32(colSums4 + off, sum);
    }
}

void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept {
    const float scale = float(lutSize - 1);
    const int maxBase = lutSize - 2;
    const std::size_t strideG = std::size_t(lutSize) * 4u;
    const std::size_t strideB = std::size_t(lutSize) * strideG;

    for (int x = 0; x < width; ++x) {
        float* px = rowRgba + std::size_t(x) * 4u;
        const float origA = px[3];
        const float32x4_t orig = vld1q_f32(px);

        const float fr = std::clamp(px[0], 0.0f, 1.0f) * scale;
        const float fg = std::clamp(px[1], 0.0f, 1.0f) * scale;
        const float fb = std::clamp(px[2], 0.0f, 1.0f) * scale;
        const int r0 = std::min(int(fr), maxBase);
        const int g0 = std::min(int(fg), maxBase);
        const int b0 = std::min(int(fb), maxBase);
        const float dr = fr - float(r0);
        const float dg = fg - float(g0);
        const float db = fb - float(b0);

        const std::size_t base = (std::size_t(b0) * std::size_t(lutSize) + std::size_t(g0)) * strideG + std::size_t(r0) * 4u;
        const float32x4_t c000 = vld1q_f32(nodesRgbaF32 + base);
        const float32x4_t c001 = vld1q_f32(nodesRgbaF32 + base + 4u);
        const float32x4_t c010 = vld1q_f32(nodesRgbaF32 + base + strideG);
        const float32x4_t c011 = vld1q_f32(nodesRgbaF32 + base + strideG + 4u);
        const float32x4_t c100 = vld1q_f32(nodesRgbaF32 + base + strideB);
        const float32x4_t c101 = vld1q_f32(nodesRgbaF32 + base + strideB + 4u);
        const float32x4_t c110 = vld1q_f32(nodesRgbaF32 + base + strideB + strideG);
        const float32x4_t c111 = vld1q_f32(nodesRgbaF32 + base + strideB + strideG + 4u);

        const float32x4_t c00 = vfmaq_n_f32(c000, vsubq_f32(c001, c000), dr);
        const float32x4_t c01 = vfmaq_n_f32(c010, vsubq_f32(c011, c010), dr);
        const float32x4_t c10 = vfmaq_n_f32(c100, vsubq_f32(c101, c100), dr);
        const float32x4_t c11 = vfmaq_n_f32(c110, vsubq_f32(c111, c110), dr);

        const float32x4_t c0 = vfmaq_n_f32(c00, vsubq_f32(c01, c00), dg);
        const float32x4_t c1 = vfmaq_n_f32(c10, vsubq_f32(c11, c10), dg);
        const float32x4_t lutRgb = vfmaq_n_f32(c0, vsubq_f32(c1, c0), db);

        const float32x4_t out = vfmaq_n_f32(orig, vsubq_f32(lutRgb, orig), strength);
        vst1q_f32(px, out);
        px[3] = origA;
    }
}

}  // namespace janus::core::simd::neon

#endif
