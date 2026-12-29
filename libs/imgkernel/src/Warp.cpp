#include "janus/imgkernel/Warp.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/SimdDispatch.h"

#include "ImgKernelSimd.h"
#include "KernelMath.h"
#include "ParallelFor.h"

#include <QRgba64>

#include <algorithm>
#include <cmath>
#include <vector>

namespace janus::imgkernel {

namespace {

constexpr int kPhases = 32;   // cv INTER_BITS=5 同粒度
constexpr int kTaps = 8;

// [kPhases+1][kTaps] 相位权重表(含相位 1.0 行免进位),每相位归一。
std::vector<float> buildPhaseTable() {
    std::vector<float> tab(size_t(kPhases + 1) * kTaps);
    for (int p = 0; p <= kPhases; ++p) {
        const double f = double(p) / kPhases;
        double raw[kTaps];
        double sum = 0.0;
        for (int i = 0; i < kTaps; ++i) {
            raw[i] = internal::lanczos4Weight(f + 3.0 - i);
            sum += raw[i];
        }
        for (int i = 0; i < kTaps; ++i)
            tab[size_t(p) * kTaps + i] = float(raw[i] / sum);
    }
    return tab;
}

// 逆映射参数:src = Aᵀ·(dst − center − shift) + center,A=[c,−s;s,c]。
struct InverseMap {
    double c, s;     // cos/sin(degrees 弧度)
    double ox, oy;   // center + shift(dst 侧原点)
    double cx, cy;   // center(src 侧回加)
};

// T12:输出行块并行。像素为纯逆映射 gather(行间零依赖),条带切分不改
// 任何像素的累加序 → 与串行逐位一致。QImage 跨线程纪律(设计 §2.5):
// 基址/bytesPerLine 在主线程预取(out 刚构造 ref==1,bits() 不复制),
// worker 内零 QImage 成员调用,只做指针算术。
template <typename Pixel>
QImage warpRotateT(const QImage& src, const QSize& dsize, const InverseMap& m,
                   const std::vector<float>& tab, int workers) {
    QImage out(dsize, src.format());
    if (out.isNull()) return {};
    const int w1 = src.width(), h1 = src.height();
    const int w2 = dsize.width(), h2 = dsize.height();
    const uchar* sbase = src.constBits();
    const qsizetype sbpl = src.bytesPerLine();
    uchar* obase = out.bits();
    const qsizetype obpl = out.bytesPerLine();
    const int chunks = internal::plannedChunks(
        h2, w2, workers, internal::hardwareWorkers(),
        internal::CostClass::Smooth);
    const janus::base::SimdIsa isa = janus::base::activeSimdIsa();
    internal::parallelForRows(h2, chunks, [&, sbase, sbpl, obase, obpl, isa](
                                              int, int yBegin, int yEnd) noexcept {
    for (int dy = yBegin; dy < yEnd; ++dy) {
        auto* oline = reinterpret_cast<Pixel*>(obase + dy * obpl);
        if constexpr (sizeof(Pixel) == 4) {
            if (isa == janus::base::SimdIsa::Avx2Fma) {
#if defined(__x86_64__) || defined(_M_X64)
                simd::avx2::warpRotateRow8(sbase, sbpl, w1, h1, w2, dy, m.c, m.s, m.ox, m.oy, m.cx, m.cy,
                                           tab.data(), reinterpret_cast<std::uint32_t*>(oline));
                continue;
#endif
            } else if (isa == janus::base::SimdIsa::Sse42) {
#if defined(__x86_64__) || defined(_M_X64)
                simd::sse42::warpRotateRow8(sbase, sbpl, w1, h1, w2, dy, m.c, m.s, m.ox, m.oy, m.cx, m.cy,
                                            tab.data(), reinterpret_cast<std::uint32_t*>(oline));
                continue;
#endif
            } else if (isa == janus::base::SimdIsa::Neon) {
#if defined(__aarch64__) || defined(_M_ARM64)
                simd::neon::warpRotateRow8(sbase, sbpl, w1, h1, w2, dy, m.c, m.s, m.ox, m.oy, m.cx, m.cy,
                                           tab.data(), reinterpret_cast<std::uint32_t*>(oline));
                continue;
#endif
            }
        } else {
            if (isa == janus::base::SimdIsa::Avx2Fma) {
#if defined(__x86_64__) || defined(_M_X64)
                simd::avx2::warpRotateRow16(sbase, sbpl, w1, h1, w2, dy, m.c, m.s, m.ox, m.oy, m.cx, m.cy,
                                            tab.data(), reinterpret_cast<std::uint16_t*>(oline));
                continue;
#endif
            } else if (isa == janus::base::SimdIsa::Sse42) {
#if defined(__x86_64__) || defined(_M_X64)
                simd::sse42::warpRotateRow16(sbase, sbpl, w1, h1, w2, dy, m.c, m.s, m.ox, m.oy, m.cx, m.cy,
                                             tab.data(), reinterpret_cast<std::uint16_t*>(oline));
                continue;
#endif
            } else if (isa == janus::base::SimdIsa::Neon) {
#if defined(__aarch64__) || defined(_M_ARM64)
                simd::neon::warpRotateRow16(sbase, sbpl, w1, h1, w2, dy, m.c, m.s, m.ox, m.oy, m.cx, m.cy,
                                            tab.data(), reinterpret_cast<std::uint16_t*>(oline));
                continue;
#endif
            }
        }
        for (int dx = 0; dx < w2; ++dx) {
            const double ux = dx - m.ox, uy = dy - m.oy;
            const double rx = m.c * ux + m.s * uy + m.cx;
            const double ry = -m.s * ux + m.c * uy + m.cy;
            if (!std::isfinite(rx) || !std::isfinite(ry) ||
                rx < -4.0 || rx > w1 + 3.0 || ry < -4.0 || ry > h1 + 3.0) {
                oline[dx] = Pixel(0);
                continue;
            }
            const int sx0 = int(std::floor(rx));
            const int sy0 = int(std::floor(ry));
            // 窗口 [s0-3, s0+4] 与图像无交 → BORDER_CONSTANT 全透明。
            if (sx0 < -4 || sx0 > w1 + 2 || sy0 < -4 || sy0 > h1 + 2) {
                oline[dx] = Pixel(0);
                continue;
            }
            const int px = int(std::lround((rx - sx0) * kPhases));
            const int py = int(std::lround((ry - sy0) * kPhases));
            const float* wx = tab.data() + size_t(px) * kTaps;
            const float* wy = tab.data() + size_t(py) * kTaps;
            float acc0 = 0, acc1 = 0, acc2 = 0, acc3 = 0;
            for (int i = 0; i < kTaps; ++i) {
                const int sy = sy0 - 3 + i;
                if (sy < 0 || sy >= h1) continue;   // 界外行贡献常量 0
                const auto* sline =
                    reinterpret_cast<const Pixel*>(sbase + sy * sbpl);
                const float vy = wy[i];
                for (int j = 0; j < kTaps; ++j) {
                    const int sx = sx0 - 3 + j;
                    if (sx < 0 || sx >= w1) continue;
                    const float w = vy * wx[j];
                    const Pixel p = sline[sx];
                    if constexpr (sizeof(Pixel) == 4) {
                        acc0 += w * float((p >> 24) & 0xFF);
                        acc1 += w * float((p >> 16) & 0xFF);
                        acc2 += w * float((p >> 8) & 0xFF);
                        acc3 += w * float(p & 0xFF);
                    } else {
                        const QRgba64 q = QRgba64::fromRgba64(quint64(p));
                        acc0 += w * q.alpha();
                        acc1 += w * q.red();
                        acc2 += w * q.green();
                        acc3 += w * q.blue();
                    }
                }
            }
            if constexpr (sizeof(Pixel) == 4) {
                const auto fin = [](float v) -> quint32 {
                    return quint32(std::clamp<long>(std::lround(v), 0, 255));
                };
                oline[dx] = (fin(acc0) << 24) | (fin(acc1) << 16)
                            | (fin(acc2) << 8) | fin(acc3);
            } else {
                const auto fin = [](float v) -> quint16 {
                    return quint16(std::clamp<long>(std::lround(v), 0, 65535));
                };
                oline[dx] = Pixel(quint64(
                    qRgba64(fin(acc1), fin(acc2), fin(acc3), fin(acc0))));
            }
        }
    }
    });
    return out;
}

}  // namespace

QImage rotateLanczos(const QImage& straight, double degrees,
                     const QSize& dsize, const QPointF& center,
                     const QPointF& shift, int workers) {
    janus::base::PerfScope trace("kernel.rotate", {}, straight.sizeInBytes());
    trace.outcome("failed");
    janus::base::perfCounter("kernel.requested_workers", workers);
    if (straight.isNull() || dsize.width() < 1 || dsize.height() < 1)
        return {};
    // 片4 复核低1:NaN/Inf 经 floor/lround 是 UB 且可 LUT 越界,公共核入口防御。
    if (!std::isfinite(degrees) || !std::isfinite(center.x()) ||
        !std::isfinite(center.y()) || !std::isfinite(shift.x()) ||
        !std::isfinite(shift.y()))
        return {};
    const auto fmt = straight.format();
    const bool is8 = fmt == QImage::Format_ARGB32;
    const bool is16 = fmt == QImage::Format_RGBA64;
    if (!is8 && !is16) return {};
    static const std::vector<float> tab = buildPhaseTable();   // 只读,线程安全
    const double rad = degrees * internal::kPi / 180.0;
    const InverseMap m{std::cos(rad), std::sin(rad),
                       center.x() + shift.x(), center.y() + shift.y(),
                       center.x(), center.y()};
    QImage result = is8 ? warpRotateT<quint32>(straight, dsize, m, tab, workers)
                       : warpRotateT<quint64>(straight, dsize, m, tab, workers);
    if (!result.isNull()) trace.outcome("ok");
    return result;
}

}  // namespace janus::imgkernel
