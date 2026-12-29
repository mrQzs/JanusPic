#include "ImgKernelSimd.h"

#if defined(__aarch64__) || defined(_M_ARM64)

#include <QSysInfo>
#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstring>

static_assert(QSysInfo::ByteOrder == QSysInfo::LittleEndian, "ARM64 SIMD assumes little-endian");

namespace janus::imgkernel::simd::neon {

namespace {

constexpr std::int64_t kRoundBias = 1LL << 21;
constexpr int kPhases = 32;
constexpr int kTaps = 8;

inline uint32x4_t roundClampPsNeon(float32x4_t v, float maxValF) noexcept {
    const float32x4_t zero = vdupq_n_f32(0.0f);
    const float32x4_t maxV = vdupq_n_f32(maxValF);
    const float32x4_t half = vdupq_n_f32(0.5f);
    const float32x4_t one  = vdupq_n_f32(1.0f);
    const float32x4_t pos  = vbslq_f32(vcgeq_f32(v, zero), vminq_f32(v, maxV), zero);
    const float32x4_t flr  = vrndmq_f32(pos);
    const float32x4_t frac = vsubq_f32(pos, flr);
    const float32x4_t inc  = vbslq_f32(vcgeq_f32(frac, half), one, zero);
    const float32x4_t rnd  = vminq_f32(vaddq_f32(flr, inc), maxV);
    return vcvtq_u32_f32(rnd);
}

inline int fastRoundPhase(double fracTimes32) noexcept {
    const double f = std::floor(fracTimes32);
    return static_cast<int>(f) + ((fracTimes32 - f >= 0.5) ? 1 : 0);
}

inline int32x4_t unpackPixel8ToS32(std::uint32_t px) noexcept {
    const uint8x8_t b8 = vreinterpret_u8_u32(vdup_n_u32(px));
    const uint16x4_t u16 = vget_low_u16(vmovl_u8(b8));
    return vreinterpretq_s32_u32(vmovl_u16(u16));
}

}  // namespace

void resampleHPass8(const std::uint32_t* sline, int srcWidth, int dstWidth, int tapsX,
                    const int* startsX, const int* weightsFixedX, std::int32_t* dstRingRow) noexcept {
    for (int dx = 0; dx < dstWidth; ++dx) {
        const int s0 = startsX[dx];
        const int* wRow = weightsFixedX + std::size_t(dx) * tapsX;
        int32x4_t acc = vdupq_n_s32(0);
        if (s0 >= 0 && s0 + tapsX <= srcWidth) {
            for (int t = 0; t < tapsX; ++t) {
                acc = vmlaq_n_s32(acc, unpackPixel8ToS32(sline[s0 + t]), wRow[t]);
            }
        } else {
            for (int t = 0; t < tapsX; ++t) {
                const int idx = std::clamp(s0 + t, 0, srcWidth - 1);
                acc = vmlaq_n_s32(acc, unpackPixel8ToS32(sline[idx]), wRow[t]);
            }
        }
        vst1q_s32(dstRingRow + std::size_t(dx) * 4, acc);
    }
}

void resampleVPass8(const std::int32_t* const* ringRows, int dstWidth, int tapsY,
                    const int* weightsFixedY, std::uint32_t* dstLine) noexcept {
    const int64x2_t bias64 = vdupq_n_s64(kRoundBias);
    const int64x2_t zero64 = vdupq_n_s64(0);
    const int64x2_t max64  = vdupq_n_s64(255LL << 22);

    for (int dx = 0; dx < dstWidth; ++dx) {
        int64x2_t accLo = bias64;
        int64x2_t accHi = bias64;
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            const int32x4_t r = vld1q_s32(ringRows[t] + off);
            const std::int32_t w = weightsFixedY[t];
            accLo = vmlal_n_s32(accLo, vget_low_s32(r), w);
            accHi = vmlal_n_s32(accHi, vget_high_s32(r), w);
        }
        // Clamp [0, 255 << 22] and shift >> 22:
        accLo = vbslq_s64(vcgeq_s64(accLo, zero64), accLo, zero64);
        accHi = vbslq_s64(vcgeq_s64(accHi, zero64), accHi, zero64);
        accLo = vbslq_s64(vcgtq_s64(accLo, max64), max64, accLo);
        accHi = vbslq_s64(vcgtq_s64(accHi, max64), max64, accHi);
        const uint32x4_t u32 = vcombine_u32(
            vmovn_u64(vreinterpretq_u64_s64(vshrq_n_s64(accLo, 22))),
            vmovn_u64(vreinterpretq_u64_s64(vshrq_n_s64(accHi, 22))));
        const uint16x4_t u16 = vmovn_u32(u32);
        const uint8x8_t  u8  = vmovn_u16(vcombine_u16(u16, u16));
        dstLine[dx] = vget_lane_u32(vreinterpret_u32_u8(u8), 0);
    }
}

void resampleHPass16(const std::uint16_t* slineRgba16, int srcWidth, int dstWidth, int tapsX,
                     const int* startsX, const float* weightsFloatX, float* dstRingRow) noexcept {
    for (int dx = 0; dx < dstWidth; ++dx) {
        const int s0 = startsX[dx];
        const float* wRow = weightsFloatX + std::size_t(dx) * tapsX;
        float32x4_t acc = vdupq_n_f32(0.0f);
        if (s0 >= 0 && s0 + tapsX <= srcWidth) {
            for (int t = 0; t < tapsX; ++t) {
                const float32x4_t px = vcvtq_f32_u32(vmovl_u16(vld1_u16(slineRgba16 + (s0 + t) * 4)));
                acc = vaddq_f32(acc, vmulq_n_f32(px, wRow[t]));
            }
        } else {
            for (int t = 0; t < tapsX; ++t) {
                const int idx = std::clamp(s0 + t, 0, srcWidth - 1);
                const float32x4_t px = vcvtq_f32_u32(vmovl_u16(vld1_u16(slineRgba16 + idx * 4)));
                acc = vaddq_f32(acc, vmulq_n_f32(px, wRow[t]));
            }
        }
        vst1q_f32(dstRingRow + std::size_t(dx) * 4, acc);
    }
}

void resampleVPass16(const float* const* ringRows, int dstWidth, int tapsY,
                     const float* weightsFloatY, std::uint16_t* dstLineRgba16) noexcept {
    int dx = 0;
    for (; dx + 1 < dstWidth; dx += 2) {
        float32x4_t acc0 = vdupq_n_f32(0.0f);
        float32x4_t acc1 = vdupq_n_f32(0.0f);
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            const float w = weightsFloatY[t];
            acc0 = vaddq_f32(acc0, vmulq_n_f32(vld1q_f32(ringRows[t] + off), w));
            acc1 = vaddq_f32(acc1, vmulq_n_f32(vld1q_f32(ringRows[t] + off + 4), w));
        }
        const uint16x4_t q0 = vqmovn_u32(roundClampPsNeon(acc0, 65535.0f));
        const uint16x4_t q1 = vqmovn_u32(roundClampPsNeon(acc1, 65535.0f));
        vst1q_u16(dstLineRgba16 + off, vcombine_u16(q0, q1));
    }
    if (dx < dstWidth) {
        float32x4_t acc0 = vdupq_n_f32(0.0f);
        const std::size_t off = std::size_t(dx) * 4;
        for (int t = 0; t < tapsY; ++t) {
            acc0 = vaddq_f32(acc0, vmulq_n_f32(vld1q_f32(ringRows[t] + off), weightsFloatY[t]));
        }
        vst1_u16(dstLineRgba16 + off, vqmovn_u32(roundClampPsNeon(acc0, 65535.0f)));
    }
}

void warpRotateRow8(const std::uint8_t* srcBase, std::ptrdiff_t srcBpl, int srcW, int srcH,
                    int dstW, int dy, double c, double s, double ox, double oy, double cx, double cy,
                    const float* phaseTab, std::uint32_t* dstLine) noexcept {
    const double uy = dy - oy;
    const double rxBase = s * uy + cx;
    const double ryBase = c * uy + cy;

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
        const float32x4_t wxLo = vld1q_f32(phaseTab + std::size_t(px) * kTaps);
        const float32x4_t wxHi = vld1q_f32(phaseTab + std::size_t(px) * kTaps + 4);
        const float* wy = phaseTab + std::size_t(py) * kTaps;

        float32x4_t acc = vdupq_n_f32(0.0f);
        const int xFirst = sx0 - 3;
        const bool xInBounds = (xFirst >= 0 && xFirst + kTaps <= srcW);

        for (int i = 0; i < kTaps; ++i) {
            const int sy = sy0 - 3 + i;
            if (sy < 0 || sy >= srcH) continue;
            const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + sy * srcBpl);
            const float vy = wy[i];

            if (xInBounds) {
                float wArr[8];
                vst1q_f32(wArr,     vmulq_n_f32(wxLo, vy));
                vst1q_f32(wArr + 4, vmulq_n_f32(wxHi, vy));
                const auto* sp = reinterpret_cast<const std::uint8_t*>(sline + xFirst);
                const uint8x16_t b03 = vld1q_u8(sp);
                const uint8x16_t b47 = vld1q_u8(sp + 16);
                const uint16x8_t u01 = vmovl_u8(vget_low_u8(b03));
                const uint16x8_t u23 = vmovl_u8(vget_high_u8(b03));
                const uint16x8_t u45 = vmovl_u8(vget_low_u8(b47));
                const uint16x8_t u67 = vmovl_u8(vget_high_u8(b47));

                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u01))),  wArr[0]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u01))), wArr[1]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u23))),  wArr[2]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u23))), wArr[3]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u45))),  wArr[4]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u45))), wArr[5]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u67))),  wArr[6]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u67))), wArr[7]));
            } else {
                const float* wx = phaseTab + std::size_t(px) * kTaps;
                for (int j = 0; j < kTaps; ++j) {
                    const int sx = xFirst + j;
                    if (sx < 0 || sx >= srcW) continue;
                    const float32x4_t p = vcvtq_f32_s32(unpackPixel8ToS32(sline[sx]));
                    acc = vaddq_f32(acc, vmulq_n_f32(p, vy * wx[j]));
                }
            }
        }
        const uint16x4_t q16 = vqmovn_u32(roundClampPsNeon(acc, 255.0f));
        const uint8x8_t  q8  = vqmovn_u16(vcombine_u16(q16, q16));
        dstLine[dx] = vget_lane_u32(vreinterpret_u32_u8(q8), 0);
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
            std::memset(dstLineRgba16 + std::size_t(dx) * 4, 0, 8);
            continue;
        }
        const int sx0 = int(std::floor(rx));
        const int sy0 = int(std::floor(ry));
        if (sx0 < -4 || sx0 > srcW + 2 || sy0 < -4 || sy0 > srcH + 2) {
            std::memset(dstLineRgba16 + std::size_t(dx) * 4, 0, 8);
            continue;
        }
        const int px = fastRoundPhase((rx - sx0) * kPhases);
        const int py = fastRoundPhase((ry - sy0) * kPhases);
        const float32x4_t wxLo = vld1q_f32(phaseTab + std::size_t(px) * kTaps);
        const float32x4_t wxHi = vld1q_f32(phaseTab + std::size_t(px) * kTaps + 4);
        const float* wy = phaseTab + std::size_t(py) * kTaps;

        float32x4_t acc = vdupq_n_f32(0.0f);
        const int xFirst = sx0 - 3;
        const bool xInBounds = (xFirst >= 0 && xFirst + kTaps <= srcW);

        for (int i = 0; i < kTaps; ++i) {
            const int sy = sy0 - 3 + i;
            if (sy < 0 || sy >= srcH) continue;
            const auto* sline = reinterpret_cast<const std::uint16_t*>(srcBase + sy * srcBpl);
            const float vy = wy[i];

            if (xInBounds) {
                float wArr[8];
                vst1q_f32(wArr,     vmulq_n_f32(wxLo, vy));
                vst1q_f32(wArr + 4, vmulq_n_f32(wxHi, vy));
                const auto* sp = sline + std::size_t(xFirst) * 4;
                const uint16x8_t u01 = vld1q_u16(sp);
                const uint16x8_t u23 = vld1q_u16(sp + 8);
                const uint16x8_t u45 = vld1q_u16(sp + 16);
                const uint16x8_t u67 = vld1q_u16(sp + 24);

                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u01))),  wArr[0]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u01))), wArr[1]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u23))),  wArr[2]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u23))), wArr[3]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u45))),  wArr[4]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u45))), wArr[5]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_low_u16(u67))),  wArr[6]));
                acc = vaddq_f32(acc, vmulq_n_f32(vcvtq_f32_u32(vmovl_u16(vget_high_u16(u67))), wArr[7]));
            } else {
                const float* wx = phaseTab + std::size_t(px) * kTaps;
                for (int j = 0; j < kTaps; ++j) {
                    const int sx = xFirst + j;
                    if (sx < 0 || sx >= srcW) continue;
                    const float32x4_t p = vcvtq_f32_u32(vmovl_u16(vld1_u16(sline + std::size_t(sx) * 4)));
                    acc = vaddq_f32(acc, vmulq_n_f32(p, vy * wx[j]));
                }
            }
        }
        vst1_u16(dstLineRgba16 + std::size_t(dx) * 4, vqmovn_u32(roundClampPsNeon(acc, 65535.0f)));
    }
}

}  // namespace janus::imgkernel::simd::neon

#endif
