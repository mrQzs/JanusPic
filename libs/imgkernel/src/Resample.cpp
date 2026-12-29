#include "janus/imgkernel/Resample.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/SimdDispatch.h"

#include "ImgKernelSimd.h"
#include "KernelMath.h"
#include "ParallelFor.h"

#include <QRgba64>

#include <algorithm>
#include <climits>
#include <cmath>
#include <vector>

namespace janus::imgkernel {

namespace {

constexpr int kCoefBits = 11;                      // cv INTER_RESIZE_COEF_BITS
constexpr int kCoefOne = 1 << kCoefBits;           // 2048
constexpr int kRoundBits = 2 * kCoefBits;          // 水平+垂直两级定点
constexpr qint64 kRoundBias = qint64(1) << (kRoundBits - 1);

// 连续核权重。Bicubic 系数 A=-0.75 与 cv interpolateCubic 一致(非
// Catmull-Rom 的 -0.5);Lanczos4 见 KernelMath.h(与 Warp 共用真值),
// 整数相位解析归零(同尺寸恒等契约)。
double kernelWeight(Kernel k, double x) {
    const double ax = std::abs(x);
    switch (k) {
    case Kernel::Bilinear:
        return ax < 1.0 ? 1.0 - ax : 0.0;
    case Kernel::Bicubic: {
        constexpr double A = -0.75;
        if (ax <= 1.0) return ((A + 2.0) * ax - (A + 3.0)) * ax * ax + 1.0;
        if (ax < 2.0) return (((ax - 5.0) * ax + 8.0) * ax - 4.0) * A;
        return 0.0;
    }
    case Kernel::Lanczos4:
        return internal::lanczos4Weight(x);
    default:
        return 0.0;
    }
}

// 单轴采样计划:每个目标坐标的窗口起始逻辑索引(可越界,采样时 clamp
// 等效边缘复制)与 taps 个权重。定点权重末 tap 补差保和恒 kCoefOne——
// 纯色逐位不变(DC=1)靠这里,不靠舍入运气。
struct AxisPlan {
    int taps = 0;
    std::vector<int> start;
    std::vector<int> wFixed;
    std::vector<float> wFloat;
};

AxisPlan buildAxisPlan(int srcSize, int dstSize, Kernel k) {
    const int radius = supportRadius(k);
    AxisPlan plan;
    plan.taps = 2 * radius;
    plan.start.resize(size_t(dstSize));
    plan.wFixed.resize(size_t(dstSize) * plan.taps);
    plan.wFloat.resize(size_t(dstSize) * plan.taps);
    const double scale = double(srcSize) / dstSize;
    std::vector<double> raw(size_t(plan.taps));
    for (int d = 0; d < dstSize; ++d) {
        const double center = (d + 0.5) * scale - 0.5;
        const int s0 = int(std::floor(center)) - radius + 1;
        plan.start[size_t(d)] = s0;
        // 浮点权重先归一(Lanczos 截断窗相位和≠1,cv interpolateLanczos4
        // 同款归一;三角/立方核相位和解析为 1,归一是 no-op),再定点量化
        // ——否则 Lanczos 未归一直接 round,补差 tap 要吞 ±3% 级误差,
        // 造成不对称伪影且 DC≠1。
        double sum = 0.0;
        for (int i = 0; i < plan.taps; ++i) {
            raw[size_t(i)] = kernelWeight(k, center - (s0 + i));
            sum += raw[size_t(i)];
        }
        const double inv = 1.0 / sum;   // 主瓣覆盖中心,sum 恒正
        int fixedSum = 0;
        for (int i = 0; i < plan.taps; ++i) {
            const double w = raw[size_t(i)] * inv;
            plan.wFloat[size_t(d) * plan.taps + i] = float(w);
            int wf = int(std::lround(w * kCoefOne));
            if (i == plan.taps - 1) wf = kCoefOne - fixedSum;
            fixedSum += wf;
            plan.wFixed[size_t(d) * plan.taps + i] = wf;
        }
    }
    return plan;
}

// T12:行独立(xmap 只读共享),条带并行;基址主线程预取,worker 零
// QImage 成员调用(设计 §2.5)。
template <typename Pixel>
QImage resampleNearestT(const QImage& src, const QSize& target, int workers) {
    QImage out(target, src.format());
    if (out.isNull()) return {};
    const int w1 = src.width(), h1 = src.height();
    const int w2 = target.width(), h2 = target.height();
    const double ix = double(w1) / w2;
    const double iy = double(h1) / h2;
    std::vector<int> xmap(static_cast<size_t>(w2));
    for (int x = 0; x < w2; ++x)
        xmap[size_t(x)] = nearestSourceIndex(x, ix, w1);
    const uchar* sbase = src.constBits();
    const qsizetype sbpl = src.bytesPerLine();
    uchar* obase = out.bits();
    const qsizetype obpl = out.bytesPerLine();
    const int chunks = internal::plannedChunks(
        h2, w2, workers, internal::hardwareWorkers(),
        internal::CostClass::Nearest);
    internal::parallelForRows(h2, chunks, [&](int, int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            const int sy = nearestSourceIndex(y, iy, h1);
            const auto* s = reinterpret_cast<const Pixel*>(sbase + sy * sbpl);
            auto* d = reinterpret_cast<Pixel*>(obase + y * obpl);
            for (int x = 0; x < w2; ++x) d[x] = s[xmap[size_t(x)]];
        }
    });
    return out;
}

// 8U 定点分离两趟。行环缓冲:槽=逻辑源行号的欧几里得模(窗口内 taps 行
// 连续故槽互斥;dy 递增时窗口起点单调不减,滑出即覆盖),行内容为该源行
// 水平重采样后的定点行(int32,值域 ≤ 255·2048·taps,int32 安全);垂直
// 趟 int64 累加(255·2048·2048·taps 超 int32),+bias >>22 饱和收口。
// 不落全尺寸中间图(设计 §2.2①:24MP float4 全图中间缓冲 384MB 禁止)。
// T12:输出行域切条带并行,每条带私有 ring(环缓冲是逐 dy 滑动窗口的
// 调度结构,非数值依赖——像素值只由 AxisPlan 权重与源行窗口决定,与
// 槽位/线程无关 → 并行逐位一致);条带边界最多重复水平重采样 tapsY−1
// 行。ring 全部主线程预分配(bad_alloc 不入 noexcept worker,设计 §2.3)。
QImage resampleSmooth8(const QImage& src, const QSize& target, Kernel k,
                       int workers) {
    const AxisPlan px = buildAxisPlan(src.width(), target.width(), k);
    const AxisPlan py = buildAxisPlan(src.height(), target.height(), k);
    QImage out(target, src.format());
    if (out.isNull()) return {};
    const int w1 = src.width(), h1 = src.height();
    const int w2 = target.width(), h2 = target.height();
    const int tapsX = px.taps, tapsY = py.taps;
    const uchar* sbase = src.constBits();
    const qsizetype sbpl = src.bytesPerLine();
    uchar* obase = out.bits();
    const qsizetype obpl = out.bytesPerLine();
    const auto slotOf = [tapsY](int row) { return ((row % tapsY) + tapsY) % tapsY; };

    const int chunks = internal::plannedChunks(
        h2, w2, workers, internal::hardwareWorkers(),
        internal::CostClass::Smooth);
    const janus::base::SimdIsa isa = janus::base::activeSimdIsa();
    std::vector<std::vector<qint32>> rings(static_cast<size_t>(chunks));
    std::vector<std::vector<int>> ringRows(static_cast<size_t>(chunks));
    for (int c = 0; c < chunks; ++c) {
        rings[size_t(c)].resize(size_t(tapsY) * w2 * 4);
        ringRows[size_t(c)].assign(size_t(tapsY), INT_MIN);
    }

    internal::parallelForRows(h2, chunks, [&, isa](int chunk, int dyBegin,
                                                   int dyEnd) noexcept {
    qint32* const ring = rings[size_t(chunk)].data();
    int* const ringRow = ringRows[size_t(chunk)].data();
    for (int dy = dyBegin; dy < dyEnd; ++dy) {
        const int syStart = py.start[size_t(dy)];
        const qint32* rowPtrs[8] = {};
        for (int i = 0; i < tapsY; ++i) {
            const int row = syStart + i;
            const int slot = slotOf(row);
            qint32* dstRow = ring + size_t(slot) * w2 * 4;
            rowPtrs[i] = dstRow;
            if (ringRow[slot] == row) continue;
            const int phys = std::clamp(row, 0, h1 - 1);
            const auto* sline =
                reinterpret_cast<const quint32*>(sbase + phys * sbpl);
            switch (isa) {
#if defined(__x86_64__) || defined(_M_X64)
            case janus::base::SimdIsa::Avx2Fma:
                simd::avx2::resampleHPass8(sline, w1, w2, tapsX, px.start.data(), px.wFixed.data(), dstRow);
                break;
            case janus::base::SimdIsa::Sse42:
                simd::sse42::resampleHPass8(sline, w1, w2, tapsX, px.start.data(), px.wFixed.data(), dstRow);
                break;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
            case janus::base::SimdIsa::Neon:
                simd::neon::resampleHPass8(sline, w1, w2, tapsX, px.start.data(), px.wFixed.data(), dstRow);
                break;
#endif
            default:
                for (int dx = 0; dx < w2; ++dx) {
                    qint32 acc0 = 0, acc1 = 0, acc2 = 0, acc3 = 0;
                    const int s0 = px.start[size_t(dx)];
                    const int* wRow = px.wFixed.data() + size_t(dx) * tapsX;
                    for (int t = 0; t < tapsX; ++t) {
                        const quint32 p = sline[std::clamp(s0 + t, 0, w1 - 1)];
                        const int w = wRow[t];
                        acc0 += w * int(p & 0xFF);
                        acc1 += w * int((p >> 8) & 0xFF);
                        acc2 += w * int((p >> 16) & 0xFF);
                        acc3 += w * int(p >> 24);
                    }
                    qint32* o = dstRow + size_t(dx) * 4;
                    o[0] = acc0; o[1] = acc1; o[2] = acc2; o[3] = acc3;
                }
                break;
            }
            ringRow[slot] = row;
        }
        auto* oline = reinterpret_cast<quint32*>(obase + dy * obpl);
        const int* wCol = py.wFixed.data() + size_t(dy) * tapsY;
        switch (isa) {
#if defined(__x86_64__) || defined(_M_X64)
        case janus::base::SimdIsa::Avx2Fma:
            simd::avx2::resampleVPass8(rowPtrs, w2, tapsY, wCol, oline);
            break;
        case janus::base::SimdIsa::Sse42:
            simd::sse42::resampleVPass8(rowPtrs, w2, tapsY, wCol, oline);
            break;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        case janus::base::SimdIsa::Neon:
            simd::neon::resampleVPass8(rowPtrs, w2, tapsY, wCol, oline);
            break;
#endif
        default:
            for (int dx = 0; dx < w2; ++dx) {
                qint64 acc0 = 0, acc1 = 0, acc2 = 0, acc3 = 0;
                const size_t off = size_t(dx) * 4;
                for (int t = 0; t < tapsY; ++t) {
                    const qint32* r = rowPtrs[t] + off;
                    const qint64 w = wCol[t];
                    acc0 += w * r[0]; acc1 += w * r[1];
                    acc2 += w * r[2]; acc3 += w * r[3];
                }
                const auto fin = [](qint64 v) -> quint32 {
                    return quint32(std::clamp<qint64>((v + kRoundBias) >> kRoundBits, 0, 255));
                };
                oline[dx] = (fin(acc3) << 24) | (fin(acc2) << 16) | (fin(acc1) << 8) | fin(acc0);
            }
            break;
        }
    }
    });
    return out;
}

// 16U float 分离两趟,结构与 8U 同构(通道经 QRgba64 访问不猜位序),
// 末端 lround 后饱和到 [0,65535]。T12 并行结构同 resampleSmooth8。
QImage resampleSmooth16(const QImage& src, const QSize& target, Kernel k,
                        int workers) {
    const AxisPlan px = buildAxisPlan(src.width(), target.width(), k);
    const AxisPlan py = buildAxisPlan(src.height(), target.height(), k);
    QImage out(target, src.format());
    if (out.isNull()) return {};
    const int w1 = src.width(), h1 = src.height();
    const int w2 = target.width(), h2 = target.height();
    const int tapsX = px.taps, tapsY = py.taps;
    const uchar* sbase = src.constBits();
    const qsizetype sbpl = src.bytesPerLine();
    uchar* obase = out.bits();
    const qsizetype obpl = out.bytesPerLine();
    const auto slotOf = [tapsY](int row) { return ((row % tapsY) + tapsY) % tapsY; };

    const int chunks = internal::plannedChunks(
        h2, w2, workers, internal::hardwareWorkers(),
        internal::CostClass::Smooth);
    const janus::base::SimdIsa isa = janus::base::activeSimdIsa();
    std::vector<std::vector<float>> rings(static_cast<size_t>(chunks));
    std::vector<std::vector<int>> ringRows(static_cast<size_t>(chunks));
    for (int c = 0; c < chunks; ++c) {
        rings[size_t(c)].resize(size_t(tapsY) * w2 * 4);
        ringRows[size_t(c)].assign(size_t(tapsY), INT_MIN);
    }

    internal::parallelForRows(h2, chunks, [&, isa](int chunk, int dyBegin,
                                                   int dyEnd) noexcept {
    float* const ring = rings[size_t(chunk)].data();
    int* const ringRow = ringRows[size_t(chunk)].data();
    for (int dy = dyBegin; dy < dyEnd; ++dy) {
        const int syStart = py.start[size_t(dy)];
        const float* rowPtrs[8] = {};
        for (int i = 0; i < tapsY; ++i) {
            const int row = syStart + i;
            const int slot = slotOf(row);
            float* dstRow = ring + size_t(slot) * w2 * 4;
            rowPtrs[i] = dstRow;
            if (ringRow[slot] == row) continue;
            const int phys = std::clamp(row, 0, h1 - 1);
            const auto* sline =
                reinterpret_cast<const QRgba64*>(sbase + phys * sbpl);
            switch (isa) {
#if defined(__x86_64__) || defined(_M_X64)
            case janus::base::SimdIsa::Avx2Fma:
                simd::avx2::resampleHPass16(reinterpret_cast<const std::uint16_t*>(sline), w1, w2, tapsX, px.start.data(), px.wFloat.data(), dstRow);
                break;
            case janus::base::SimdIsa::Sse42:
                simd::sse42::resampleHPass16(reinterpret_cast<const std::uint16_t*>(sline), w1, w2, tapsX, px.start.data(), px.wFloat.data(), dstRow);
                break;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
            case janus::base::SimdIsa::Neon:
                simd::neon::resampleHPass16(reinterpret_cast<const std::uint16_t*>(sline), w1, w2, tapsX, px.start.data(), px.wFloat.data(), dstRow);
                break;
#endif
            default:
                for (int dx = 0; dx < w2; ++dx) {
                    float acc0 = 0, acc1 = 0, acc2 = 0, acc3 = 0;
                    const int s0 = px.start[size_t(dx)];
                    const float* wRow = px.wFloat.data() + size_t(dx) * tapsX;
                    for (int t = 0; t < tapsX; ++t) {
                        const QRgba64 p = sline[std::clamp(s0 + t, 0, w1 - 1)];
                        const float w = wRow[t];
                        acc0 += w * p.red();
                        acc1 += w * p.green();
                        acc2 += w * p.blue();
                        acc3 += w * p.alpha();
                    }
                    float* o = dstRow + size_t(dx) * 4;
                    o[0] = acc0; o[1] = acc1; o[2] = acc2; o[3] = acc3;
                }
                break;
            }
            ringRow[slot] = row;
        }
        auto* oline = reinterpret_cast<QRgba64*>(obase + dy * obpl);
        const float* wCol = py.wFloat.data() + size_t(dy) * tapsY;
        switch (isa) {
#if defined(__x86_64__) || defined(_M_X64)
        case janus::base::SimdIsa::Avx2Fma:
            simd::avx2::resampleVPass16(rowPtrs, w2, tapsY, wCol, reinterpret_cast<std::uint16_t*>(oline));
            break;
        case janus::base::SimdIsa::Sse42:
            simd::sse42::resampleVPass16(rowPtrs, w2, tapsY, wCol, reinterpret_cast<std::uint16_t*>(oline));
            break;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        case janus::base::SimdIsa::Neon:
            simd::neon::resampleVPass16(rowPtrs, w2, tapsY, wCol, reinterpret_cast<std::uint16_t*>(oline));
            break;
#endif
        default:
            for (int dx = 0; dx < w2; ++dx) {
                float acc0 = 0, acc1 = 0, acc2 = 0, acc3 = 0;
                const size_t off = size_t(dx) * 4;
                for (int t = 0; t < tapsY; ++t) {
                    const float* r = rowPtrs[t] + off;
                    const float w = wCol[t];
                    acc0 += w * r[0]; acc1 += w * r[1];
                    acc2 += w * r[2]; acc3 += w * r[3];
                }
                const auto fin = [](float v) -> quint16 {
                    return quint16(std::clamp<long>(std::lround(v), 0, 65535));
                };
                oline[dx] = qRgba64(fin(acc0), fin(acc1), fin(acc2), fin(acc3));
            }
            break;
        }
    }
    });
    return out;
}

}  // namespace

int nearestSourceIndex(int dst, double invScale, int srcSize) noexcept {
    const int sx = static_cast<int>(std::floor(dst * invScale));
    return std::clamp(sx, 0, srcSize - 1);
}

QImage resample(const QImage& premultiplied, const QSize& target, Kernel k,
                int workers) {
    janus::base::PerfScope trace("kernel.resample", {}, premultiplied.sizeInBytes());
    trace.outcome("failed");
    janus::base::perfCounter("kernel.requested_workers", workers);
    if (premultiplied.isNull() || target.width() < 1 || target.height() < 1)
        return {};
    switch (k) {   // 非法枚举防御:default 权重全 0 会在归一处除零(片2 审核盲区)
    case Kernel::Nearest:
    case Kernel::Bilinear:
    case Kernel::Bicubic:
    case Kernel::Lanczos4:
        break;
    default:
        return {};
    }
    const auto fmt = premultiplied.format();
    const bool is8 = fmt == QImage::Format_ARGB32_Premultiplied;
    const bool is16 = fmt == QImage::Format_RGBA64_Premultiplied;
    if (!is8 && !is16) return {};
    QImage result;
    if (k == Kernel::Nearest)
        result = is8 ? resampleNearestT<quint32>(premultiplied, target, workers)
                     : resampleNearestT<quint64>(premultiplied, target, workers);
    else result = is8 ? resampleSmooth8(premultiplied, target, k, workers)
                      : resampleSmooth16(premultiplied, target, k, workers);
    if (!result.isNull()) trace.outcome("ok");
    return result;
}

}  // namespace janus::imgkernel
