#include "janus/imgkernel/Retinex.h"

#include "ImgKernelSimd.h"
#include "ParallelFor.h"
#include "janus/base/ParallelStrips.h"
#include "janus/base/SimdDispatch.h"

#include <QThread>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#if defined(_MSC_VER)
#define JANUS_RESTRICT __restrict
#elif defined(__GNUC__) || defined(__clang__)
#define JANUS_RESTRICT __restrict__
#else
#define JANUS_RESTRICT
#endif

namespace janus::imgkernel {

namespace {

int reflect101(int i, int size) noexcept {
    if (size == 1) return 0;
    while (i < 0 || i >= size) {
        if (i < 0) i = -i;
        if (i >= size) i = 2 * size - 2 - i;
    }
    return i;
}

void boxSizesForGauss(double sigma, int sizes[3]) noexcept {
    constexpr int n = 3;
    const double wIdeal = std::sqrt(12.0 * sigma * sigma / n + 1.0);
    int wl = int(std::floor(wIdeal));
    if (wl % 2 == 0) --wl;
    wl = std::max(1, wl);
    const int wu = wl + 2;
    const double mIdeal =
        (12.0 * sigma * sigma - n * wl * wl - 4.0 * n * wl - 3.0 * n) /
        (-4.0 * wl - 4.0);
    const int m = std::clamp(int(std::lround(mIdeal)), 0, n);
    for (int i = 0; i < n; ++i) sizes[i] = i < m ? wl : wu;
}

void boxBlurRow(const float* src, float* dst, int w, int r) noexcept {
    if (r <= 0) {
        std::copy(src, src + w, dst);
        return;
    }
    // float32 has 24-bit mantissa (exact integer sums up to 16,777,216, while
    // max sum for r <= 4096 of [1..256] is 8193 * 256 = 2,097,408 << 2^24).
    const float norm = 1.0f / float(2 * r + 1);
    float acc = 0.0f;
    for (int i = -r; i <= r; ++i) acc += src[reflect101(i, w)];
    dst[0] = acc * norm;

    if (w > 2 * r + 1) {
        int i = 1;
        for (; i <= r; ++i) {
            acc += src[i + r] - src[reflect101(i - r - 1, w)];
            dst[i] = acc * norm;
        }
        const int interiorEnd = w - r;
        for (; i < interiorEnd; ++i) {
            acc += src[i + r] - src[i - r - 1];
            dst[i] = acc * norm;
        }
        for (; i < w; ++i) {
            acc += src[reflect101(i + r, w)] - src[i - r - 1];
            dst[i] = acc * norm;
        }
    } else {
        for (int i = 1; i < w; ++i) {
            acc += src[reflect101(i + r, w)] - src[reflect101(i - r - 1, w)];
            dst[i] = acc * norm;
        }
    }
}

// Cache-blocked row-major vertical box blur (64 float columns = 256 B per tile):
// auto-vectorizes across 8-wide AVX2 / 4-wide NEON float lanes with zero precision loss.
void boxBlurPlaneParallel(std::vector<float>& plane, std::vector<float>& tmp,
                          int w, int h, int r, int rowWorkers) noexcept {
    if (r <= 0) return;

    janus::base::parallelForStrips(h, rowWorkers, [&](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            boxBlurRow(plane.data() + size_t(y) * w, tmp.data() + size_t(y) * w, w, r);
        }
    });

    constexpr int kColTile = 64;
    const int numColTiles = (w + kColTile - 1) / kColTile;
    const int colWorkers = std::min(numColTiles, rowWorkers);
    const float norm = 1.0f / float(2 * r + 1);

    janus::base::parallelForStrips(numColTiles, colWorkers, [&](int b0, int b1) noexcept {
        alignas(32) float acc[kColTile];
        for (int b = b0; b < b1; ++b) {
            const int x0 = b * kColTile;
            const int bw = std::min(kColTile, w - x0);
            for (int k = 0; k < bw; ++k) acc[k] = 0.0f;

            for (int iy = -r; iy <= r; ++iy) {
                const float* row = tmp.data() + size_t(reflect101(iy, h)) * w + x0;
                for (int k = 0; k < bw; ++k) acc[k] += row[k];
            }
            {
                float* dst0 = plane.data() + x0;
                for (int k = 0; k < bw; ++k) dst0[k] = acc[k] * norm;
            }
            for (int y = 1; y < h; ++y) {
                const float* JANUS_RESTRICT addRow = tmp.data() + size_t(reflect101(y + r, h)) * w + x0;
                const float* JANUS_RESTRICT subRow = tmp.data() + size_t(reflect101(y - r - 1, h)) * w + x0;
                float* JANUS_RESTRICT dstRow = plane.data() + size_t(y) * w + x0;
                if (bw == kColTile) {
                    for (int k = 0; k < kColTile; ++k) {
                        acc[k] += addRow[k] - subRow[k];
                        dstRow[k] = acc[k] * norm;
                    }
                } else {
                    for (int k = 0; k < bw; ++k) {
                        acc[k] += addRow[k] - subRow[k];
                        dstRow[k] = acc[k] * norm;
                    }
                }
            }
        }
    });
}

void retinexLogRatioRowScalar(const float* origPlus1, const float* blurred, float* dst,
                              int width, float& ioMin, float& ioMax) noexcept {
    for (int x = 0; x < width; ++x) {
        const float v = std::log(origPlus1[x] / std::max(blurred[x], 1.0f));
        dst[x] = v;
        ioMin = std::min(ioMin, v);
        ioMax = std::max(ioMax, v);
    }
}

}  // namespace

namespace simd {

void retinexLogRatioRow(const float* origPlus1, const float* blurred, float* dst,
                        int width, float& ioMin, float& ioMax) noexcept {
    const auto isa = janus::base::activeSimdIsa();
#if defined(__x86_64__) || defined(_M_X64)
    if (isa == janus::base::SimdIsa::Avx2Fma) {
        avx2::retinexLogRatioRow(origPlus1, blurred, dst, width, ioMin, ioMax);
        return;
    }
    if (isa == janus::base::SimdIsa::Sse42) {
        sse42::retinexLogRatioRow(origPlus1, blurred, dst, width, ioMin, ioMax);
        return;
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (isa == janus::base::SimdIsa::Neon) {
        neon::retinexLogRatioRow(origPlus1, blurred, dst, width, ioMin, ioMax);
        return;
    }
#else
    (void)isa;
#endif
    retinexLogRatioRowScalar(origPlus1, blurred, dst, width, ioMin, ioMax);
}

}  // namespace simd

QImage ssr(const QImage& argb32, double sigma) {
    if (argb32.isNull() || argb32.format() != QImage::Format_ARGB32 ||
        !std::isfinite(sigma) || sigma <= 0.0)
        return {};
    const int w = argb32.width(), h = argb32.height();
    sigma = std::min(sigma, double(std::max(w, h)));

    int sizes[3];
    boxSizesForGauss(sigma, sizes);

    const uchar* srcBase = argb32.constBits();
    const qsizetype srcBpl = argb32.bytesPerLine();
    const unsigned effectiveHw = janus::base::currentThreadOwnsHeavyWorkPermit()
        ? internal::hardwareWorkers()
        : unsigned(std::clamp(QThread::idealThreadCount() - 1, 1, 16));
    const int rowWorkers = internal::plannedChunks(
        h, w, 0, effectiveHw, internal::CostClass::Smooth);
    const size_t pixels = size_t(w) * size_t(h);

    // Planar SSR response buffer [3][h*w] + reusable single-channel blur scratch
    // (eliminates the redundant 3*N float orig buffer -> 144 MiB saved on 12.6 MP).
    std::vector<float> ssrv(pixels * 3);
    std::vector<float> plane(pixels);
    std::vector<float> tmp(pixels);

    float globalMin = std::numeric_limits<float>::max();
    float globalMax = std::numeric_limits<float>::lowest();

    // Channel shifts in Format_ARGB32 (0xAARRGGBB): R=16, G=8, B=0.
    constexpr int kShifts[3] = {16, 8, 0};

    for (int c = 0; c < 3; ++c) {
        const int shift = kShifts[c];
        janus::base::parallelForStrips(h, rowWorkers, [&](int y0, int y1) noexcept {
            for (int y = y0; y < y1; ++y) {
                const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + size_t(y) * size_t(srcBpl));
                float* dst = plane.data() + size_t(y) * w;
                for (int x = 0; x < w; ++x) {
                    dst[x] = float((sline[x] >> shift) & 0xFFu) + 1.0f;
                }
            }
        });

        for (const int s : sizes) {
            boxBlurPlaneParallel(plane, tmp, w, h, (s - 1) / 2, rowWorkers);
        }

        const int stripSlots = std::max(1, rowWorkers);
        std::vector<float> stripMin(size_t(stripSlots), std::numeric_limits<float>::max());
        std::vector<float> stripMax(size_t(stripSlots), std::numeric_limits<float>::lowest());
        float* ssrPlane = ssrv.data() + size_t(c) * pixels;

        internal::parallelForRows(h, stripSlots, [&](int chunk, int y0, int y1) noexcept {
            std::vector<float> origRow(static_cast<size_t>(w));
            float lMin = std::numeric_limits<float>::max();
            float lMax = std::numeric_limits<float>::lowest();
            for (int y = y0; y < y1; ++y) {
                const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + size_t(y) * size_t(srcBpl));
                for (int x = 0; x < w; ++x) {
                    origRow[size_t(x)] = float((sline[x] >> shift) & 0xFFu) + 1.0f;
                }
                simd::retinexLogRatioRow(
                    origRow.data(),
                    plane.data() + size_t(y) * w,
                    ssrPlane + size_t(y) * w,
                    w, lMin, lMax);
            }
            stripMin[size_t(chunk)] = lMin;
            stripMax[size_t(chunk)] = lMax;
        });

        for (int k = 0; k < stripSlots; ++k) {
            globalMin = std::min(globalMin, stripMin[size_t(k)]);
            globalMax = std::max(globalMax, stripMax[size_t(k)]);
        }
    }

    const float scale = (globalMax > globalMin)
        ? float(255.0 / (double(globalMax) - double(globalMin)))
        : 0.0f;

    QImage out(w, h, QImage::Format_ARGB32);
    if (out.isNull()) return {};
    uchar* outBase = out.bits();
    const qsizetype outBpl = out.bytesPerLine();
    const float* ssrR = ssrv.data();
    const float* ssrG = ssrv.data() + pixels;
    const float* ssrB = ssrv.data() + pixels * 2;

    janus::base::parallelForStrips(h, rowWorkers, [&](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            const auto* sline = reinterpret_cast<const std::uint32_t*>(srcBase + size_t(y) * size_t(srcBpl));
            auto* oline = reinterpret_cast<std::uint32_t*>(outBase + size_t(y) * size_t(outBpl));
            const size_t rowOff = size_t(y) * w;
            for (int x = 0; x < w; ++x) {
                const auto to8 = [globalMin, scale](float v) noexcept -> std::uint32_t {
                    const float f = std::min(std::max((v - globalMin) * scale, 0.0f), 255.0f);
                    return static_cast<std::uint32_t>(f + 0.5f);
                };
                const std::uint32_t r8 = to8(ssrR[rowOff + x]);
                const std::uint32_t g8 = to8(ssrG[rowOff + x]);
                const std::uint32_t b8 = to8(ssrB[rowOff + x]);
                oline[x] = (sline[x] & 0xFF000000u) | (r8 << 16) | (g8 << 8) | b8;
            }
        }
    });
    return out;
}

}  // namespace janus::imgkernel
