#include "janus/imgkernel/Clahe.h"

#include "ImgKernelSimd.h"
#include "ParallelFor.h"
#include "janus/base/ParallelStrips.h"
#include "janus/base/SimdDispatch.h"

#include <QThread>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace janus::imgkernel {

namespace {

double srgbToLinearExact(double c) noexcept {
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double linearToSrgbExact(double c) noexcept {
    return c <= 0.0031308 ? c * 12.92
                          : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

double srgbMidpointToLinearExact(double s) noexcept {
    return s <= 0.04045 ? (s / 12.92) : std::pow((s + 0.055) / 1.055, 2.4);
}

struct SrgbCodecTables {
    std::array<float, 256> srgb8ToLinear{};
    std::array<float, 256> srgbThresholds{};   // T[k] = linear light midpoint (k + 0.5) / 255
    std::array<std::uint8_t, 1025> fineLut{};  // [0 .. 0.03125]
    std::array<std::uint8_t, 4097> coarseLut{};// [0 .. 1.0]
};

const SrgbCodecTables& codecTables() {
    static const SrgbCodecTables kTables = []() {
        SrgbCodecTables t{};
        for (int i = 0; i < 256; ++i) {
            t.srgb8ToLinear[size_t(i)] = float(srgbToLinearExact(double(i) / 255.0));
        }
        for (int k = 0; k < 255; ++k) {
            t.srgbThresholds[size_t(k)] = float(srgbMidpointToLinearExact((double(k) + 0.5) / 255.0));
        }
        t.srgbThresholds[255] = 2.0f;
        for (int i = 0; i <= 1024; ++i) {
            const double c = double(i) / 32768.0;
            t.fineLut[size_t(i)] = static_cast<std::uint8_t>(
                std::clamp(int(std::lround(linearToSrgbExact(c) * 255.0)), 0, 255));
        }
        for (int i = 0; i <= 4096; ++i) {
            const double c = double(i) / 4096.0;
            t.coarseLut[size_t(i)] = static_cast<std::uint8_t>(
                std::clamp(int(std::lround(linearToSrgbExact(c) * 255.0)), 0, 255));
        }
        return t;
    }();
    return kTables;
}

inline std::uint8_t linearToSrgb8Scalar(float c, const SrgbCodecTables& tab) noexcept {
    if (!(c > 0.0f)) return 0;
    if (c >= 1.0f) return 255;
    int est = (c < 0.03125f)
        ? int(tab.fineLut[size_t(int(c * 32768.0f))])
        : int(tab.coarseLut[size_t(int(c * 4096.0f))]);
    if (est < 255 && c >= tab.srgbThresholds[size_t(est)]) ++est;
    else if (est > 0 && c < tab.srgbThresholds[size_t(est - 1)]) --est;
    return static_cast<std::uint8_t>(est);
}

void claheQuantizeLRowScalar(const std::uint32_t* sline, const float* srgbToLin256,
                             std::uint8_t* dstLq, int width) noexcept {
    constexpr float eps = 216.0f / 24389.0f;
    constexpr float kap = (24389.0f / 27.0f) / 116.0f;
    for (int x = 0; x < width; ++x) {
        const std::uint32_t p = sline[x];
        const float r = srgbToLin256[(p >> 16) & 0xFFu];
        const float g = srgbToLin256[(p >> 8) & 0xFFu];
        const float b = srgbToLin256[p & 0xFFu];
        const float t = 0.2126729f * r + 0.7151522f * g + 0.0721750f * b;
        const float fy = t > eps ? std::cbrt(t) : (kap * t + 16.0f / 116.0f);
        dstLq[x] = static_cast<std::uint8_t>(
            std::clamp(int(std::lround((116.0f * fy - 16.0f) * (255.0f / 100.0f))), 0, 255));
    }
}

void claheApplyLabRowScalar(const std::uint32_t* sline, const SrgbCodecTables& tab,
                            const float* newFyRow, std::uint32_t* dstLine, int width) noexcept {
    constexpr float eps = 216.0f / 24389.0f;
    constexpr float kap = 24389.0f / 27.0f;
    auto fLabS = [](float t) noexcept { return t > eps ? std::cbrt(t) : (kap * t + 16.0f) / 116.0f; };
    auto fInvS = [](float f) noexcept { const float f3 = f * f * f; return f3 > eps ? f3 : (116.0f * f - 16.0f) / kap; };
    const float* lut = tab.srgb8ToLinear.data();
    for (int x = 0; x < width; ++x) {
        const std::uint32_t p = sline[x];
        const float r = lut[(p >> 16) & 0xFFu];
        const float g = lut[(p >> 8) & 0xFFu];
        const float b = lut[p & 0xFFu];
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
        const std::uint32_t ro = linearToSrgb8Scalar(lr, tab);
        const std::uint32_t go = linearToSrgb8Scalar(lg, tab);
        const std::uint32_t bo = linearToSrgb8Scalar(lb, tab);
        dstLine[x] = (p & 0xFF000000u) | (ro << 16) | (go << 8) | bo;
    }
}

// REFLECT_101 索引(cv copyMakeBorder 同语义):-1→1,size→size-2。
int reflect101(int i, int size) noexcept {
    if (size == 1) return 0;
    while (i < 0 || i >= size) {
        if (i < 0) i = -i;
        if (i >= size) i = 2 * size - 2 - i;
    }
    return i;
}

}  // namespace

namespace simd {

void claheQuantizeLRow(const std::uint32_t* sline, const float* srgbToLin256,
                       std::uint8_t* dstLq, int width) noexcept {
    const auto isa = janus::base::activeSimdIsa();
#if defined(__x86_64__) || defined(_M_X64)
    if (isa == janus::base::SimdIsa::Avx2Fma) {
        avx2::claheQuantizeLRow(sline, srgbToLin256, dstLq, width);
        return;
    }
    if (isa == janus::base::SimdIsa::Sse42) {
        sse42::claheQuantizeLRow(sline, srgbToLin256, dstLq, width);
        return;
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (isa == janus::base::SimdIsa::Neon) {
        neon::claheQuantizeLRow(sline, srgbToLin256, dstLq, width);
        return;
    }
#else
    (void)isa;
#endif
    claheQuantizeLRowScalar(sline, srgbToLin256, dstLq, width);
}

void claheApplyLabRow(const std::uint32_t* sline, const float* srgbToLin256,
                      const float* newFyRow, const float* srgbThresholds256,
                      const std::uint8_t* fineLut1025, const std::uint8_t* coarseLut4097,
                      std::uint32_t* dstLine, int width) noexcept {
    const auto isa = janus::base::activeSimdIsa();
#if defined(__x86_64__) || defined(_M_X64)
    if (isa == janus::base::SimdIsa::Avx2Fma) {
        avx2::claheApplyLabRow(sline, srgbToLin256, newFyRow, srgbThresholds256, fineLut1025, coarseLut4097, dstLine, width);
        return;
    }
    if (isa == janus::base::SimdIsa::Sse42) {
        sse42::claheApplyLabRow(sline, srgbToLin256, newFyRow, srgbThresholds256, fineLut1025, coarseLut4097, dstLine, width);
        return;
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (isa == janus::base::SimdIsa::Neon) {
        neon::claheApplyLabRow(sline, srgbToLin256, newFyRow, srgbThresholds256, fineLut1025, coarseLut4097, dstLine, width);
        return;
    }
#else
    (void)isa;
#endif
    (void)srgbToLin256;
    (void)srgbThresholds256;
    (void)fineLut1025;
    (void)coarseLut4097;
    claheApplyLabRowScalar(sline, codecTables(), newFyRow, dstLine, width);
}

}  // namespace simd

QImage claheLab(const QImage& argb32, double clipLimit, const QSize& tiles) {
    if (argb32.isNull() || argb32.format() != QImage::Format_ARGB32 ||
        !std::isfinite(clipLimit) || clipLimit <= 0.0 ||
        tiles.width() < 1 || tiles.height() < 1)
        return {};
    const int w = argb32.width(), h = argb32.height();
    const int tx = tiles.width(), ty = tiles.height();
    const SrgbCodecTables& tab = codecTables();

    const uchar* srcBase = argb32.constBits();
    const qsizetype srcBpl = argb32.bytesPerLine();
    const unsigned effectiveHw = janus::base::currentThreadOwnsHeavyWorkPermit()
        ? internal::hardwareWorkers()
        : unsigned(std::clamp(QThread::idealThreadCount() - 1, 1, 16));
    const int rowWorkers = internal::plannedChunks(
        h, w, 0, effectiveHw, internal::CostClass::Smooth);

    // 1) Compact 1 B/px quantized luminance plane lq (eliminating the 24 B/px
    //    double Lab buffer -> 96% RAM reduction: 302 MiB -> 12 MiB on 12.6 MP).
    std::vector<std::uint8_t> lq(size_t(w) * h);
    janus::base::parallelForStrips(h, rowWorkers, [&](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            const auto* line = reinterpret_cast<const std::uint32_t*>(srcBase + size_t(y) * size_t(srcBpl));
            simd::claheQuantizeLRow(line, tab.srgb8ToLinear.data(), lq.data() + size_t(y) * w, w);
        }
    });

    // 2) Precompute REFLECT_101 sample tables for the padded tile grid.
    const int tileW = (w + tx - 1) / tx;
    const int tileH = (h + ty - 1) / ty;
    const int tileArea = tileW * tileH;
    const double rawClip = clipLimit * tileArea / 256.0;
    const int clip = rawClip >= tileArea ? tileArea : std::max(1, int(rawClip));

    const int padW = tileW * tx;
    const int padH = tileH * ty;
    std::vector<int> reflX(static_cast<size_t>(padW));
    std::vector<int> reflY(static_cast<size_t>(padH));
    for (int i = 0; i < padW; ++i) reflX[static_cast<size_t>(i)] = reflect101(i, w);
    for (int i = 0; i < padH; ++i) reflY[static_cast<size_t>(i)] = reflect101(i, h);

    // 3) Per-tile histogram -> clip + redistribution -> CDF LUT (parallelized across tiles).
    const int totalTiles = tx * ty;
    std::vector<std::uint8_t> lut(size_t(totalTiles) * 256);
    const int tileWorkers = (qint64(padW) * padH >= (1 << 18))
        ? std::min(totalTiles, int(std::max(1u, internal::hardwareWorkers())))
        : 1;
    janus::base::parallelForStrips(totalTiles, tileWorkers, [&](int t0, int t1) noexcept {
        const double scale = 255.0 / tileArea;
        for (int ti = t0; ti < t1; ++ti) {
            const int tyi = ti / tx;
            const int txi = ti % tx;
            int hist[256] = {};
            const int yBase = tyi * tileH;
            const int xBase = txi * tileW;
            for (int yy = 0; yy < tileH; ++yy) {
                const std::uint8_t* lqRow = lq.data() + size_t(reflY[size_t(yBase + yy)]) * w;
                for (int xx = 0; xx < tileW; ++xx) {
                    hist[lqRow[reflX[size_t(xBase + xx)]]]++;
                }
            }
            int excess = 0;
            for (int i = 0; i < 256; ++i) {
                if (hist[i] > clip) {
                    excess += hist[i] - clip;
                    hist[i] = clip;
                }
            }
            const int batch = excess / 256;
            int rem = excess % 256;
            for (int i = 0; i < 256; ++i) hist[i] += batch;
            for (int i = 0; i < 256 && rem > 0; ++i, --rem) hist[i]++;

            std::uint8_t* tlut = lut.data() + size_t(ti) * 256;
            int cdf = 0;
            for (int i = 0; i < 256; ++i) {
                cdf += hist[i];
                tlut[i] = static_cast<std::uint8_t>(std::clamp(int(std::lround(cdf * scale)), 0, 255));
            }
        }
    });

    // 4) Precompute horizontal tile interpolation weights once per image, then
    //    reconstruct Lab -> sRGB8 in parallel SIMD strips.
    struct XInterp {
        int tx0Off;   // tx0 * 256
        int tx1Off;   // tx1 * 256
        float wx0;    // 1 - wx1
        float wx1;
    };
    std::vector<XInterp> xInterp(static_cast<size_t>(w));
    for (int x = 0; x < w; ++x) {
        const double fx = double(x) / tileW - 0.5;
        const int tx0 = std::clamp(int(std::floor(fx)), 0, tx - 1);
        const int tx1 = std::clamp(tx0 + 1, 0, tx - 1);
        const float wx1 = float(std::clamp(fx - tx0, 0.0, 1.0));
        xInterp[static_cast<size_t>(x)] = {tx0 * 256, tx1 * 256, 1.0f - wx1, wx1};
    }

    QImage out(w, h, QImage::Format_ARGB32);
    if (out.isNull()) return {};
    uchar* outBase = out.bits();
    const qsizetype outBpl = out.bytesPerLine();

    janus::base::parallelForStrips(h, rowWorkers, [&](int y0, int y1) noexcept {
        std::vector<float> newFyRow(static_cast<size_t>(w));
        constexpr float kLScale = 100.0f / (255.0f * 116.0f);
        constexpr float kLBias  = 16.0f / 116.0f;
        for (int y = y0; y < y1; ++y) {
            const double fyCoord = double(y) / tileH - 0.5;
            const int ty0 = std::clamp(int(std::floor(fyCoord)), 0, ty - 1);
            const int ty1 = std::clamp(ty0 + 1, 0, ty - 1);
            const float wy1 = float(std::clamp(fyCoord - ty0, 0.0, 1.0));
            const float wy0 = 1.0f - wy1;

            const std::uint8_t* lutRow0 = lut.data() + size_t(ty0) * tx * 256;
            const std::uint8_t* lutRow1 = lut.data() + size_t(ty1) * tx * 256;
            const std::uint8_t* lqRow   = lq.data() + size_t(y) * w;

            for (int x = 0; x < w; ++x) {
                const XInterp& xi = xInterp[size_t(x)];
                const int q = lqRow[x];
                const float top = float(lutRow0[xi.tx0Off + q]) * xi.wx0
                                + float(lutRow0[xi.tx1Off + q]) * xi.wx1;
                const float bot = float(lutRow1[xi.tx0Off + q]) * xi.wx0
                                + float(lutRow1[xi.tx1Off + q]) * xi.wx1;
                newFyRow[size_t(x)] = (top * wy0 + bot * wy1) * kLScale + kLBias;
            }

            const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + size_t(y) * size_t(srcBpl));
            auto* oline = reinterpret_cast<std::uint32_t*>(outBase + size_t(y) * size_t(outBpl));
            simd::claheApplyLabRow(
                sline, tab.srgb8ToLinear.data(), newFyRow.data(),
                tab.srgbThresholds.data(), tab.fineLut.data(), tab.coarseLut.data(),
                oline, w);
        }
    });
    return out;
}

}  // namespace janus::imgkernel
