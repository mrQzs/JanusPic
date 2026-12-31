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
    const double sUy = s * uy;
    const double cUy = c * uy;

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
    const double sUy = s * uy;
    const double cUy = c * uy;

    for (int dx = 0; dx < dstW; ++dx) {
        const double ux = dx - ox;
        const double rx = (c * ux + sUy) + cx;
        const double ry = (-s * ux + cUy) + cy;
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

namespace {

inline float32x4_t fLabPsNeon(float32x4_t t) noexcept {
    const float32x4_t eps  = vdupq_n_f32(216.0f / 24389.0f);
    const float32x4_t kap  = vdupq_n_f32((24389.0f / 27.0f) / 116.0f);
    const float32x4_t bias = vdupq_n_f32(16.0f / 116.0f);
    const float32x4_t two  = vdupq_n_f32(2.0f);
    const float32x4_t tc   = vmaxq_f32(t, eps);

    const float32x4_t uF   = vcvtq_f32_s32(vreinterpretq_s32_f32(tc));
    const int32x4_t seedBits = vaddq_s32(
        vcvtq_s32_f32(vmulq_n_f32(uF, 0.33333334f)),
        vdupq_n_s32(0x2a5137a0));
    float32x4_t y = vreinterpretq_f32_s32(seedBits);
    const float32x4_t twoT = vmulq_f32(two, tc);
    for (int iter = 0; iter < 2; ++iter) {
        const float32x4_t y3  = vmulq_f32(vmulq_f32(y, y), y);
        const float32x4_t num = vaddq_f32(y3, twoT);
        const float32x4_t den = vfmaq_f32(tc, two, y3);
        y = vmulq_f32(y, vdivq_f32(num, den));
    }
    const float32x4_t lin = vfmaq_f32(bias, kap, t);
    return vbslq_f32(vcgtq_f32(t, eps), y, lin);
}

inline float32x4_t fLabInvPsNeon(float32x4_t f) noexcept {
    const float32x4_t eps  = vdupq_n_f32(216.0f / 24389.0f);
    const float32x4_t c116 = vdupq_n_f32(116.0f / (24389.0f / 27.0f));
    const float32x4_t nc16 = vdupq_n_f32(-16.0f / (24389.0f / 27.0f));
    const float32x4_t f3   = vmulq_f32(vmulq_f32(f, f), f);
    const float32x4_t lin  = vfmaq_f32(nc16, c116, f);
    return vbslq_f32(vcgtq_f32(f3, eps), f3, lin);
}

inline std::uint8_t linearToSrgb8ExactNeon(float c,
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
    const float32x4_t sL = vdupq_n_f32(116.0f * (255.0f / 100.0f));
    const float32x4_t bL = vdupq_n_f32(-16.0f * (255.0f / 100.0f));
    for (; x + 3 < width; x += 4) {
        const std::uint32_t p0 = sline[x + 0], p1 = sline[x + 1];
        const std::uint32_t p2 = sline[x + 2], p3 = sline[x + 3];
        const float rArr[4] = {srgbToLin256[(p0 >> 16) & 0xFFu], srgbToLin256[(p1 >> 16) & 0xFFu],
                               srgbToLin256[(p2 >> 16) & 0xFFu], srgbToLin256[(p3 >> 16) & 0xFFu]};
        const float gArr[4] = {srgbToLin256[(p0 >> 8) & 0xFFu],  srgbToLin256[(p1 >> 8) & 0xFFu],
                               srgbToLin256[(p2 >> 8) & 0xFFu],  srgbToLin256[(p3 >> 8) & 0xFFu]};
        const float bArr[4] = {srgbToLin256[p0 & 0xFFu],         srgbToLin256[p1 & 0xFFu],
                               srgbToLin256[p2 & 0xFFu],         srgbToLin256[p3 & 0xFFu]};
        const float32x4_t r = vld1q_f32(rArr);
        const float32x4_t g = vld1q_f32(gArr);
        const float32x4_t b = vld1q_f32(bArr);
        const float32x4_t yLin = vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(b, 0.0721750f), g, 0.7151522f), r, 0.2126729f);
        const float32x4_t fy   = fLabPsNeon(yLin);
        const uint32x4_t q32   = roundClampPsNeon(vfmaq_f32(bL, fy, sL), 255.0f);
        uint32_t qOut[4];
        vst1q_u32(qOut, q32);
        for (int k = 0; k < 4; ++k) dstLq[x + k] = static_cast<std::uint8_t>(qOut[k]);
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
    for (; x + 3 < width; x += 4) {
        const std::uint32_t p0 = sline[x + 0], p1 = sline[x + 1];
        const std::uint32_t p2 = sline[x + 2], p3 = sline[x + 3];
        const float rIn[4] = {srgbToLin256[(p0 >> 16) & 0xFFu], srgbToLin256[(p1 >> 16) & 0xFFu],
                              srgbToLin256[(p2 >> 16) & 0xFFu], srgbToLin256[(p3 >> 16) & 0xFFu]};
        const float gIn[4] = {srgbToLin256[(p0 >> 8) & 0xFFu],  srgbToLin256[(p1 >> 8) & 0xFFu],
                              srgbToLin256[(p2 >> 8) & 0xFFu],  srgbToLin256[(p3 >> 8) & 0xFFu]};
        const float bIn[4] = {srgbToLin256[p0 & 0xFFu],         srgbToLin256[p1 & 0xFFu],
                              srgbToLin256[p2 & 0xFFu],         srgbToLin256[p3 & 0xFFu]};
        const float32x4_t r = vld1q_f32(rIn);
        const float32x4_t g = vld1q_f32(gIn);
        const float32x4_t b = vld1q_f32(bIn);

        const float32x4_t tx = vmulq_n_f32(
            vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(b, 0.1804375f), g, 0.3575761f), r, 0.4124564f),
            1.0f / 0.95047f);
        const float32x4_t ty =
            vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(b, 0.0721750f), g, 0.7151522f), r, 0.2126729f);
        const float32x4_t tz = vmulq_n_f32(
            vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(b, 0.9503041f), g, 0.1191920f), r, 0.0193339f),
            1.0f / 1.08883f);

        const float32x4_t fx = fLabPsNeon(tx);
        const float32x4_t fy = fLabPsNeon(ty);
        const float32x4_t fz = fLabPsNeon(tz);
        const float32x4_t fyNew = vld1q_f32(newFyRow + x);
        const float32x4_t delta = vsubq_f32(fyNew, fy);

        const float32x4_t X = vmulq_n_f32(fLabInvPsNeon(vaddq_f32(fx, delta)), 0.95047f);
        const float32x4_t Y = fLabInvPsNeon(fyNew);
        const float32x4_t Z = vmulq_n_f32(fLabInvPsNeon(vaddq_f32(fz, delta)), 1.08883f);

        const float32x4_t lr = vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(Z, -0.4985314f), Y, -1.5371385f), X, 3.2404542f);
        const float32x4_t lg = vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(Z,  0.0415560f), Y,  1.8760108f), X, -0.9692660f);
        const float32x4_t lb = vfmaq_n_f32(vfmaq_n_f32(vmulq_n_f32(Z,  1.0572252f), Y, -0.2040259f), X,  0.0556434f);

        float rOut[4], gOut[4], bOut[4];
        vst1q_f32(rOut, lr);
        vst1q_f32(gOut, lg);
        vst1q_f32(bOut, lb);
        for (int k = 0; k < 4; ++k) {
            const std::uint32_t ro = linearToSrgb8ExactNeon(rOut[k], srgbThresholds256, fineLut1025, coarseLut4097);
            const std::uint32_t go = linearToSrgb8ExactNeon(gOut[k], srgbThresholds256, fineLut1025, coarseLut4097);
            const std::uint32_t bo = linearToSrgb8ExactNeon(bOut[k], srgbThresholds256, fineLut1025, coarseLut4097);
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
        const std::uint32_t ro = linearToSrgb8ExactNeon(lr, srgbThresholds256, fineLut1025, coarseLut4097);
        const std::uint32_t go = linearToSrgb8ExactNeon(lg, srgbThresholds256, fineLut1025, coarseLut4097);
        const std::uint32_t bo = linearToSrgb8ExactNeon(lb, srgbThresholds256, fineLut1025, coarseLut4097);
        dstLine[x] = (p & 0xFF000000u) | (ro << 16) | (go << 8) | bo;
    }
}

void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept {
    int x = 0;
    float32x4_t vMin = vdupq_n_f32(ioMin);
    float32x4_t vMax = vdupq_n_f32(ioMax);
    const float32x4_t one  = vdupq_n_f32(1.0f);
    const float32x4_t ln2  = vdupq_n_f32(0.69314718056f);
    const float32x4_t c0   = vdupq_n_f32(2.0f);
    const float32x4_t c1   = vdupq_n_f32(0.666666687f);
    const float32x4_t c2   = vdupq_n_f32(0.400000006f);
    const float32x4_t c3   = vdupq_n_f32(0.285714298f);
    const int32x4_t bias   = vdupq_n_s32(0x004afb0d);
    const int32x4_t c127   = vdupq_n_s32(127);

    for (; x + 3 < width; x += 4) {
        const float32x4_t f = vld1q_f32(origPlus1 + x);
        const float32x4_t b = vmaxq_f32(vld1q_f32(blurred + x), one);
        const float32x4_t r = vdivq_f32(f, b);
        const int32x4_t   u = vreinterpretq_s32_f32(r);
        const int32x4_t   e = vsubq_s32(vshrq_n_s32(vaddq_s32(u, bias), 23), c127);
        const float32x4_t m = vreinterpretq_f32_s32(vsubq_s32(u, vshlq_n_s32(e, 23)));
        const float32x4_t t = vdivq_f32(vsubq_f32(m, one), vaddq_f32(m, one));
        const float32x4_t u2 = vmulq_f32(t, t);
        float32x4_t poly = vfmaq_f32(c2, u2, c3);
        poly = vfmaq_f32(c1, u2, poly);
        poly = vfmaq_f32(c0, u2, poly);
        const float32x4_t val = vfmaq_f32(vmulq_f32(t, poly), vcvtq_f32_s32(e), ln2);
        vst1q_f32(dst + x, val);
        vMin = vminq_f32(vMin, val);
        vMax = vmaxq_f32(vMax, val);
    }
    float minArr[4], maxArr[4];
    vst1q_f32(minArr, vMin);
    vst1q_f32(maxArr, vMax);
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
    const uint32x4_t maskRgb = vdupq_n_u32(0x00FFFFFFu);
    const uint32x4_t maskG   = vdupq_n_u32(0x000000FFu);
    uint64x2_t lumaAcc = vdupq_n_u64(0);
    uint64x2_t gradAcc = vdupq_n_u64(0);

    for (; x + 4 < xEnd; x += 4) {
        const std::size_t off0 = static_cast<std::size_t>(x) * 4u;
        const std::size_t off1 = static_cast<std::size_t>(x + 1) * 4u;
        const uint32x4_t u0 = vandq_u32(vreinterpretq_u32_u8(vld1q_u8(rowRgba + off0)), maskRgb);
        const uint32x4_t u1 = vandq_u32(vreinterpretq_u32_u8(vld1q_u8(rowRgba + off1)), maskRgb);
        const uint8x16_t v0 = vreinterpretq_u8_u32(u0);
        const uint8x16_t v1 = vreinterpretq_u8_u32(u1);
        const uint8x16_t vG = vreinterpretq_u8_u32(vandq_u32(vshrq_n_u32(u0, 8), maskG));

        lumaAcc = vpadalq_u32(lumaAcc, vpaddlq_u16(vpaddlq_u8(v0)));
        lumaAcc = vpadalq_u32(lumaAcc, vpaddlq_u16(vpaddlq_u8(vG)));
        gradAcc = vpadalq_u32(gradAcc, vpaddlq_u16(vpaddlq_u8(vabdq_u8(v0, v1))));
    }

    std::uint64_t lumaLanes[2];
    std::uint64_t gradLanes[2];
    vst1q_u64(lumaLanes, lumaAcc);
    vst1q_u64(gradLanes, gradAcc);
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
    const uint32x4_t maskRgb = vdupq_n_u32(0x00FFFFFFu);
    uint64x2_t acc = vdupq_n_u64(0);

    for (; x + 3 < xEnd; x += 4) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        const uint8x16_t va = vreinterpretq_u8_u32(
            vandq_u32(vreinterpretq_u32_u8(vld1q_u8(rowA + off)), maskRgb));
        const uint8x16_t vb = vreinterpretq_u8_u32(
            vandq_u32(vreinterpretq_u32_u8(vld1q_u8(rowB + off)), maskRgb));
        acc = vpadalq_u32(acc, vpaddlq_u16(vpaddlq_u8(vabdq_u8(va, vb))));
    }

    std::uint64_t lanes[2];
    vst1q_u64(lanes, acc);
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

}  // namespace janus::imgkernel::simd::neon

#endif
