#include "janus/core/ImageFilterSimd.h"
#include "CoreSimd.h"
#include "janus/base/ParallelStrips.h"
#include "janus/base/SimdDispatch.h"
#include "janus/base/ThreadPoolTuning.h"

#include <QRgb>
#include <QRgba64>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <vector>

namespace janus::core {

namespace {

inline int plannedFilterChunks(int w, int h) noexcept {
    if (w < 1 || h < 1) return 1;
    const int hw = std::clamp(janus::base::nestedWorkerLimit(), 1, 64);
    if (hw <= 1 || qint64(w) * h < (qint64(1) << 15)) return 1;
    return std::clamp(std::min(hw, std::max(w, h) / 16), 1, hw);
}

template <typename Fn>
void runParallelBands(int total, int chunks, Fn&& fn, int minGrain = 16) noexcept {
    janus::base::parallelForStrips(total, chunks, std::forward<Fn>(fn), minGrain);
}

inline std::uint32_t evalExactDiv(std::uint32_t sum, const simd::ExactDivU32& div) noexcept {
    if (div.exactFast) {
        return static_cast<std::uint32_t>((static_cast<std::uint64_t>(sum) * div.mul32) >> (32 + div.shiftExtra));
    }
    return sum / div.win;
}

inline int fastRoundSymmetricF32(float v) noexcept {
    if (v >= 0.0f) {
        const float f = std::floor(v);
        return static_cast<int>(f) + ((v - f >= 0.5f) ? 1 : 0);
    }
    const float nv = -v;
    const float f = std::floor(nv);
    return -(static_cast<int>(f) + ((nv - f >= 0.5f) ? 1 : 0));
}

}  // namespace

namespace simd {

ExactDivU32 makeExactDivU32(std::uint32_t win) noexcept {
    ExactDivU32 d;
    d.win = win > 0 ? win : 1u;
    if (win >= 3u && win <= 32767u && (win & 1u) == 1u) {
        const int s = 31 - std::countl_zero(win);
        const std::uint64_t num = 1ULL << (32 + s);
        const std::uint64_t m = (num / win) + 1ULL;
        if (m <= 0xFFFFFFFFULL) {
            d.mul32 = static_cast<std::uint32_t>(m);
            d.shiftExtra = s;
            d.exactFast = true;
        }
    }
    return d;
}

void boxBlurHRow8(const std::uint32_t* inRow, std::uint32_t* outRow, int width, int radius, const ExactDivU32& div) noexcept {
    std::uint32_t sb = 0, sg = 0, sr = 0;
    for (int x = -radius; x <= radius; ++x) {
        const std::uint32_t p = inRow[std::clamp(x, 0, width - 1)];
        sb += p & 0xFFu;
        sg += (p >> 8) & 0xFFu;
        sr += (p >> 16) & 0xFFu;
    }
    const int leftEdge = std::min(width, radius);
    const int rightStart = std::max(leftEdge, width - radius - 1);

    int x = 0;
    for (; x < leftEdge; ++x) {
        outRow[x] = 0xFF000000u | (evalExactDiv(sr, div) << 16) | (evalExactDiv(sg, div) << 8) | evalExactDiv(sb, div);
        const std::uint32_t add = inRow[std::min(x + radius + 1, width - 1)];
        const std::uint32_t sub = inRow[0];
        sb += (add & 0xFFu) - (sub & 0xFFu);
        sg += ((add >> 8) & 0xFFu) - ((sub >> 8) & 0xFFu);
        sr += ((add >> 16) & 0xFFu) - ((sub >> 16) & 0xFFu);
    }
    if (div.exactFast) {
        const std::uint64_t mul = div.mul32;
        const int shift = 32 + div.shiftExtra;
        for (; x < rightStart; ++x) {
            outRow[x] = 0xFF000000u
                      | (static_cast<std::uint32_t>((sr * mul) >> shift) << 16)
                      | (static_cast<std::uint32_t>((sg * mul) >> shift) << 8)
                      |  static_cast<std::uint32_t>((sb * mul) >> shift);
            const std::uint32_t add = inRow[x + radius + 1];
            const std::uint32_t sub = inRow[x - radius];
            sb += (add & 0xFFu) - (sub & 0xFFu);
            sg += ((add >> 8) & 0xFFu) - ((sub >> 8) & 0xFFu);
            sr += ((add >> 16) & 0xFFu) - ((sub >> 16) & 0xFFu);
        }
    }
    for (; x < width; ++x) {
        outRow[x] = 0xFF000000u | (evalExactDiv(sr, div) << 16) | (evalExactDiv(sg, div) << 8) | evalExactDiv(sb, div);
        const std::uint32_t add = inRow[std::min(x + radius + 1, width - 1)];
        const std::uint32_t sub = inRow[std::max(x - radius, 0)];
        sb += (add & 0xFFu) - (sub & 0xFFu);
        sg += ((add >> 8) & 0xFFu) - ((sub >> 8) & 0xFFu);
        sr += ((add >> 16) & 0xFFu) - ((sub >> 16) & 0xFFu);
    }
}

void boxBlurHRow16(const std::uint16_t* inRgba16, std::uint16_t* outRgba16, int width, int radius, const ExactDivU32& div) noexcept {
    std::uint32_t sr = 0, sg = 0, sb = 0;
    for (int x = -radius; x <= radius; ++x) {
        const auto* p = inRgba16 + std::size_t(std::clamp(x, 0, width - 1)) * 4u;
        sr += p[0]; sg += p[1]; sb += p[2];
    }
    const int leftEdge = std::min(width, radius);
    const int rightStart = std::max(leftEdge, width - radius - 1);

    int x = 0;
    for (; x < leftEdge; ++x) {
        auto* o = outRgba16 + std::size_t(x) * 4u;
        o[0] = static_cast<std::uint16_t>(evalExactDiv(sr, div));
        o[1] = static_cast<std::uint16_t>(evalExactDiv(sg, div));
        o[2] = static_cast<std::uint16_t>(evalExactDiv(sb, div));
        o[3] = 65535u;
        const auto* add = inRgba16 + std::size_t(std::min(x + radius + 1, width - 1)) * 4u;
        const auto* sub = inRgba16;
        sr += add[0] - sub[0]; sg += add[1] - sub[1]; sb += add[2] - sub[2];
    }
    if (div.exactFast) {
        const std::uint64_t mul = div.mul32;
        const int shift = 32 + div.shiftExtra;
        for (; x < rightStart; ++x) {
            auto* o = outRgba16 + std::size_t(x) * 4u;
            o[0] = static_cast<std::uint16_t>((sr * mul) >> shift);
            o[1] = static_cast<std::uint16_t>((sg * mul) >> shift);
            o[2] = static_cast<std::uint16_t>((sb * mul) >> shift);
            o[3] = 65535u;
            const auto* add = inRgba16 + std::size_t(x + radius + 1) * 4u;
            const auto* sub = inRgba16 + std::size_t(x - radius) * 4u;
            sr += add[0] - sub[0]; sg += add[1] - sub[1]; sb += add[2] - sub[2];
        }
    }
    for (; x < width; ++x) {
        auto* o = outRgba16 + std::size_t(x) * 4u;
        o[0] = static_cast<std::uint16_t>(evalExactDiv(sr, div));
        o[1] = static_cast<std::uint16_t>(evalExactDiv(sg, div));
        o[2] = static_cast<std::uint16_t>(evalExactDiv(sb, div));
        o[3] = 65535u;
        const auto* add = inRgba16 + std::size_t(std::min(x + radius + 1, width - 1)) * 4u;
        const auto* sub = inRgba16 + std::size_t(std::max(x - radius, 0)) * 4u;
        sr += add[0] - sub[0]; sg += add[1] - sub[1]; sb += add[2] - sub[2];
    }
}

void boxBlurVStep8(std::uint32_t* colSums4, const std::uint32_t* addRow, const std::uint32_t* subRow,
                   std::uint32_t* outRow, int x0, int x1, const ExactDivU32& div) noexcept {
    if (div.exactFast) {
        switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
        case janus::base::SimdIsa::Avx2Fma:
            avx2::boxBlurVStep8(colSums4, addRow, subRow, outRow, x0, x1, div);
            return;
        case janus::base::SimdIsa::Sse42:
            sse42::boxBlurVStep8(colSums4, addRow, subRow, outRow, x0, x1, div);
            return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        case janus::base::SimdIsa::Neon:
            neon::boxBlurVStep8(colSums4, addRow, subRow, outRow, x0, x1, div);
            return;
#endif
        default:
            break;
        }
    }
    for (int x = x0; x < x1; ++x) {
        std::uint32_t* s = colSums4 + std::size_t(x) * 4u;
        outRow[x] = 0xFF000000u | (evalExactDiv(s[2], div) << 16)
                  | (evalExactDiv(s[1], div) << 8) | evalExactDiv(s[0], div);
        const std::uint32_t add = addRow[x];
        const std::uint32_t sub = subRow[x];
        s[0] += (add & 0xFFu) - (sub & 0xFFu);
        s[1] += ((add >> 8) & 0xFFu) - ((sub >> 8) & 0xFFu);
        s[2] += ((add >> 16) & 0xFFu) - ((sub >> 16) & 0xFFu);
    }
}

void boxBlurVStep16(std::uint32_t* colSums4, const std::uint16_t* addRgba16, const std::uint16_t* subRgba16,
                    std::uint16_t* outRgba16, int x0, int x1, const ExactDivU32& div) noexcept {
    if (div.exactFast) {
        switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
        case janus::base::SimdIsa::Avx2Fma:
            avx2::boxBlurVStep16(colSums4, addRgba16, subRgba16, outRgba16, x0, x1, div);
            return;
        case janus::base::SimdIsa::Sse42:
            sse42::boxBlurVStep16(colSums4, addRgba16, subRgba16, outRgba16, x0, x1, div);
            return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        case janus::base::SimdIsa::Neon:
            neon::boxBlurVStep16(colSums4, addRgba16, subRgba16, outRgba16, x0, x1, div);
            return;
#endif
        default:
            break;
        }
    }
    for (int x = x0; x < x1; ++x) {
        const std::size_t off = std::size_t(x) * 4u;
        std::uint32_t* s = colSums4 + off;
        std::uint16_t* o = outRgba16 + off;
        o[0] = static_cast<std::uint16_t>(evalExactDiv(s[0], div));
        o[1] = static_cast<std::uint16_t>(evalExactDiv(s[1], div));
        o[2] = static_cast<std::uint16_t>(evalExactDiv(s[2], div));
        o[3] = 65535u;
        s[0] += addRgba16[off + 0] - subRgba16[off + 0];
        s[1] += addRgba16[off + 1] - subRgba16[off + 1];
        s[2] += addRgba16[off + 2] - subRgba16[off + 2];
    }
}

void trilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept {
    if (width <= 0 || lutSize < 2) return;
    switch (janus::base::activeSimdIsa()) {
#if defined(__x86_64__) || defined(_M_X64)
    case janus::base::SimdIsa::Avx2Fma:
        avx2::trilinearLut3DRow(nodesRgbaF32, lutSize, strength, rowRgba, width);
        return;
    case janus::base::SimdIsa::Sse42:
        sse42::trilinearLut3DRow(nodesRgbaF32, lutSize, strength, rowRgba, width);
        return;
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
    case janus::base::SimdIsa::Neon:
        neon::trilinearLut3DRow(nodesRgbaF32, lutSize, strength, rowRgba, width);
        return;
#endif
    default:
        break;
    }

    const float scale = float(lutSize - 1);
    const int maxBase = lutSize - 2;
    const std::size_t strideG = std::size_t(lutSize) * 4u;
    const std::size_t strideB = std::size_t(lutSize) * strideG;
    for (int x = 0; x < width; ++x) {
        float* px = rowRgba + std::size_t(x) * 4u;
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
        for (int c = 0; c < 3; ++c) {
            const float c00 = nodesRgbaF32[base + c] + (nodesRgbaF32[base + 4u + c] - nodesRgbaF32[base + c]) * dr;
            const float c01 = nodesRgbaF32[base + strideG + c] + (nodesRgbaF32[base + strideG + 4u + c] - nodesRgbaF32[base + strideG + c]) * dr;
            const float c10 = nodesRgbaF32[base + strideB + c] + (nodesRgbaF32[base + strideB + 4u + c] - nodesRgbaF32[base + strideB + c]) * dr;
            const float c11 = nodesRgbaF32[base + strideB + strideG + c] + (nodesRgbaF32[base + strideB + strideG + 4u + c] - nodesRgbaF32[base + strideB + strideG + c]) * dr;
            const float c0 = c00 + (c01 - c00) * dg;
            const float c1 = c10 + (c11 - c10) * dg;
            const float lutVal = c0 + (c1 - c0) * db;
            px[c] = px[c] + (lutVal - px[c]) * strength;
        }
    }
}

}  // namespace simd

QImage boxBlurRgb3Pass(const QImage& src, int radius) {
    if (radius < 1 || src.isNull()) return src;
    const bool deep = (src.format() == QImage::Format_RGBA64);
    QImage img = deep ? src : (src.format() == QImage::Format_ARGB32 ? src : src.convertToFormat(QImage::Format_ARGB32));
    if (img.isNull()) return {};

    const int w = img.width();
    const int h = img.height();
    QImage tmp(w, h, img.format());
    if (tmp.isNull()) return {};

    uchar* imgBase = img.bits();
    uchar* tmpBase = tmp.bits();
    const qsizetype imgBpl = img.bytesPerLine();
    const qsizetype tmpBpl = tmp.bytesPerLine();
    const int chunks = plannedFilterChunks(w, h);
    const simd::ExactDivU32 div = simd::makeExactDivU32(static_cast<std::uint32_t>(2 * radius + 1));
    std::vector<std::uint32_t> colSums(std::size_t(w) * 4u, 0u);
    std::uint32_t* sumsPtr = colSums.data();

    for (int pass = 0; pass < 3; ++pass) {
        if (deep) {
            runParallelBands(h, chunks, [imgBase, tmpBase, imgBpl, tmpBpl, w, radius, div](int y0, int y1) noexcept {
                for (int y = y0; y < y1; ++y) {
                    const auto* inRow = reinterpret_cast<const std::uint16_t*>(imgBase + qsizetype(y) * imgBpl);
                    auto* outRow = reinterpret_cast<std::uint16_t*>(tmpBase + qsizetype(y) * tmpBpl);
                    simd::boxBlurHRow16(inRow, outRow, w, radius, div);
                }
            });
            constexpr int kColAlign16 = 16; // 128-byte aligned column blocks prevent cache-line false sharing
            const int colBlocks16 = (w + kColAlign16 - 1) / kColAlign16;
            runParallelBands(colBlocks16, chunks, [imgBase, tmpBase, imgBpl, tmpBpl, w, h, radius, div, sumsPtr](int b0, int b1) noexcept {
                const int x0 = b0 * kColAlign16;
                const int x1 = std::min(w, b1 * kColAlign16);
                if (x0 >= x1) return;
                std::memset(sumsPtr + std::size_t(x0) * 4u, 0, std::size_t(x1 - x0) * 4u * sizeof(std::uint32_t));
                for (int y = -radius; y <= radius; ++y) {
                    const auto* row = reinterpret_cast<const std::uint16_t*>(tmpBase + qsizetype(std::clamp(y, 0, h - 1)) * tmpBpl);
                    for (int x = x0; x < x1; ++x) {
                        const std::size_t off = std::size_t(x) * 4u;
                        sumsPtr[off + 0] += row[off + 0];
                        sumsPtr[off + 1] += row[off + 1];
                        sumsPtr[off + 2] += row[off + 2];
                        sumsPtr[off + 3] += row[off + 3];
                    }
                }
                for (int y = 0; y < h; ++y) {
                    auto* outRow = reinterpret_cast<std::uint16_t*>(imgBase + qsizetype(y) * imgBpl);
                    const auto* addRow = reinterpret_cast<const std::uint16_t*>(tmpBase + qsizetype(std::clamp(y + radius + 1, 0, h - 1)) * tmpBpl);
                    const auto* subRow = reinterpret_cast<const std::uint16_t*>(tmpBase + qsizetype(std::clamp(y - radius, 0, h - 1)) * tmpBpl);
                    simd::boxBlurVStep16(sumsPtr, addRow, subRow, outRow, x0, x1, div);
                }
            });
        } else {
            runParallelBands(h, chunks, [imgBase, tmpBase, imgBpl, tmpBpl, w, radius, div](int y0, int y1) noexcept {
                for (int y = y0; y < y1; ++y) {
                    const auto* inRow = reinterpret_cast<const std::uint32_t*>(imgBase + qsizetype(y) * imgBpl);
                    auto* outRow = reinterpret_cast<std::uint32_t*>(tmpBase + qsizetype(y) * tmpBpl);
                    simd::boxBlurHRow8(inRow, outRow, w, radius, div);
                }
            });
            constexpr int kColAlign8 = 16; // 64-byte cache-line aligned column blocks
            const int colBlocks8 = (w + kColAlign8 - 1) / kColAlign8;
            runParallelBands(colBlocks8, chunks, [imgBase, tmpBase, imgBpl, tmpBpl, w, h, radius, div, sumsPtr](int b0, int b1) noexcept {
                const int x0 = b0 * kColAlign8;
                const int x1 = std::min(w, b1 * kColAlign8);
                if (x0 >= x1) return;
                std::memset(sumsPtr + std::size_t(x0) * 4u, 0, std::size_t(x1 - x0) * 4u * sizeof(std::uint32_t));
                for (int y = -radius; y <= radius; ++y) {
                    const auto* row = reinterpret_cast<const std::uint32_t*>(tmpBase + qsizetype(std::clamp(y, 0, h - 1)) * tmpBpl);
                    for (int x = x0; x < x1; ++x) {
                        const std::uint32_t p = row[x];
                        std::uint32_t* s = sumsPtr + std::size_t(x) * 4u;
                        s[0] += p & 0xFFu;
                        s[1] += (p >> 8) & 0xFFu;
                        s[2] += (p >> 16) & 0xFFu;
                        s[3] += (p >> 24) & 0xFFu;
                    }
                }
                for (int y = 0; y < h; ++y) {
                    auto* outRow = reinterpret_cast<std::uint32_t*>(imgBase + qsizetype(y) * imgBpl);
                    const auto* addRow = reinterpret_cast<const std::uint32_t*>(tmpBase + qsizetype(std::clamp(y + radius + 1, 0, h - 1)) * tmpBpl);
                    const auto* subRow = reinterpret_cast<const std::uint32_t*>(tmpBase + qsizetype(std::clamp(y - radius, 0, h - 1)) * tmpBpl);
                    simd::boxBlurVStep8(sumsPtr, addRow, subRow, outRow, x0, x1, div);
                }
            });
        }
    }
    return img;
}

void unsharpMaskRgbInPlace(QImage& base, const QImage& blurred, double amount) {
    if (base.isNull() || blurred.isNull() || base.size() != blurred.size()
        || base.format() != blurred.format() || qFuzzyIsNull(amount)) {
        return;
    }
    const int w = base.width();
    const int h = base.height();
    const bool deep = (base.format() == QImage::Format_RGBA64);
    uchar* dstBase = base.bits();
    const uchar* blrBase = blurred.constBits();
    const qsizetype dstBpl = base.bytesPerLine();
    const qsizetype blrBpl = blurred.bytesPerLine();
    const float amt = static_cast<float>(amount);
    const int chunks = plannedFilterChunks(w, h);

    runParallelBands(h, chunks, [dstBase, blrBase, dstBpl, blrBpl, w, deep, amt](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            if (deep) {
                auto* row = reinterpret_cast<QRgba64*>(dstBase + qsizetype(y) * dstBpl);
                const auto* blr = reinterpret_cast<const QRgba64*>(blrBase + qsizetype(y) * blrBpl);
                for (int x = 0; x < w; ++x) {
                    const QRgba64 p = row[x];
                    const QRgba64 q = blr[x];
                    const int r = int(p.red())   + fastRoundSymmetricF32(float(int(p.red())   - int(q.red()))   * amt);
                    const int g = int(p.green()) + fastRoundSymmetricF32(float(int(p.green()) - int(q.green())) * amt);
                    const int b = int(p.blue())  + fastRoundSymmetricF32(float(int(p.blue())  - int(q.blue()))  * amt);
                    row[x] = qRgba64(quint16(std::clamp(r, 0, 65535)),
                                     quint16(std::clamp(g, 0, 65535)),
                                     quint16(std::clamp(b, 0, 65535)),
                                     p.alpha());
                }
            } else {
                auto* row = reinterpret_cast<QRgb*>(dstBase + qsizetype(y) * dstBpl);
                const auto* blr = reinterpret_cast<const QRgb*>(blrBase + qsizetype(y) * blrBpl);
                for (int x = 0; x < w; ++x) {
                    const QRgb p = row[x];
                    const QRgb q = blr[x];
                    const int r = qRed(p)   + fastRoundSymmetricF32(float(qRed(p)   - qRed(q))   * amt);
                    const int g = qGreen(p) + fastRoundSymmetricF32(float(qGreen(p) - qGreen(q)) * amt);
                    const int b = qBlue(p)  + fastRoundSymmetricF32(float(qBlue(p)  - qBlue(q))  * amt);
                    row[x] = qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255),
                                   std::clamp(b, 0, 255), qAlpha(p));
                }
            }
        }
    });
}

void lerpRgbInPlace(QImage& base, const QImage& target, double mix) {
    if (base.isNull() || target.isNull() || base.size() != target.size()
        || base.format() != target.format() || qFuzzyIsNull(mix)) {
        return;
    }
    const int w = base.width();
    const int h = base.height();
    const bool deep = (base.format() == QImage::Format_RGBA64);
    uchar* dstBase = base.bits();
    const uchar* tgtBase = target.constBits();
    const qsizetype dstBpl = base.bytesPerLine();
    const qsizetype tgtBpl = target.bytesPerLine();
    const float m = static_cast<float>(mix);
    const int chunks = plannedFilterChunks(w, h);

    runParallelBands(h, chunks, [dstBase, tgtBase, dstBpl, tgtBpl, w, deep, m](int y0, int y1) noexcept {
        for (int y = y0; y < y1; ++y) {
            if (deep) {
                auto* row = reinterpret_cast<QRgba64*>(dstBase + qsizetype(y) * dstBpl);
                const auto* sr = reinterpret_cast<const QRgba64*>(tgtBase + qsizetype(y) * tgtBpl);
                for (int x = 0; x < w; ++x) {
                    const QRgba64 p = row[x];
                    const QRgba64 q = sr[x];
                    const int r = fastRoundSymmetricF32(float(p.red())   + float(int(q.red())   - int(p.red()))   * m);
                    const int g = fastRoundSymmetricF32(float(p.green()) + float(int(q.green()) - int(p.green())) * m);
                    const int b = fastRoundSymmetricF32(float(p.blue())  + float(int(q.blue())  - int(p.blue()))  * m);
                    row[x] = qRgba64(quint16(std::clamp(r, 0, 65535)),
                                     quint16(std::clamp(g, 0, 65535)),
                                     quint16(std::clamp(b, 0, 65535)),
                                     p.alpha());
                }
            } else {
                auto* row = reinterpret_cast<QRgb*>(dstBase + qsizetype(y) * dstBpl);
                const auto* sr = reinterpret_cast<const QRgb*>(tgtBase + qsizetype(y) * tgtBpl);
                for (int x = 0; x < w; ++x) {
                    const QRgb p = row[x];
                    const QRgb q = sr[x];
                    const int r = fastRoundSymmetricF32(float(qRed(p))   + float(qRed(q)   - qRed(p))   * m);
                    const int g = fastRoundSymmetricF32(float(qGreen(p)) + float(qGreen(q) - qGreen(p)) * m);
                    const int b = fastRoundSymmetricF32(float(qBlue(p))  + float(qBlue(q)  - qBlue(p))  * m);
                    row[x] = qRgba(std::clamp(r, 0, 255), std::clamp(g, 0, 255),
                                   std::clamp(b, 0, 255), qAlpha(p));
                }
            }
        }
    });
}

void applyTrilinearLut3DRow(const float* nodesRgbaF32, int lutSize, float strength, float* rowRgba, int width) noexcept {
    simd::trilinearLut3DRow(nodesRgbaF32, lutSize, strength, rowRgba, width);
}

void boxBlurStrip3Pass16(std::uint16_t* ioStrip,
                         std::uint16_t* tmpStrip,
                         std::uint32_t* colSumsScratch,
                         int width,
                         int imageHeight,
                         int globalY0,
                         int& ioValidTop,
                         int& ioValidBottom,
                         int radius) noexcept {
    if (radius < 1 || width < 1 || imageHeight < 1 || ioValidTop >= ioValidBottom) return;
    const simd::ExactDivU32 div = simd::makeExactDivU32(static_cast<std::uint32_t>(2 * radius + 1));
    const std::size_t rowElems = std::size_t(width) * 4u;
    const int rImgTop = -globalY0;
    const int rImgLast = imageHeight - 1 - globalY0;

    for (int pass = 0; pass < 3; ++pass) {
        const int lo = std::max(ioValidTop, rImgTop);
        const int hi = std::min(ioValidBottom - 1, rImgLast);
        if (lo > hi) return;

        for (int r = lo; r <= hi; ++r) {
            simd::boxBlurHRow16(ioStrip + std::size_t(r) * rowElems,
                                tmpStrip + std::size_t(r) * rowElems,
                                width, radius, div);
        }

        const int rawNextTop = ioValidTop + radius;
        const int rawNextBottom = ioValidBottom - radius;
        const int nextTop = std::max(rawNextTop, rImgTop);
        const int nextLast = std::min(rawNextBottom - 1, rImgLast);
        if (nextTop > nextLast) {
            ioValidTop = rawNextTop;
            ioValidBottom = rawNextBottom;
            return;
        }

        std::memset(colSumsScratch, 0, rowElems * sizeof(std::uint32_t));
        for (int dy = -radius; dy <= radius; ++dy) {
            const int sr = std::clamp(nextTop + dy, lo, hi);
            const std::uint16_t* row = tmpStrip + std::size_t(sr) * rowElems;
            for (std::size_t i = 0; i < rowElems; ++i) {
                colSumsScratch[i] += row[i];
            }
        }
        for (int r = nextTop; r <= nextLast; ++r) {
            std::uint16_t* outRow = ioStrip + std::size_t(r) * rowElems;
            const std::uint16_t* addRow = tmpStrip + std::size_t(std::clamp(r + radius + 1, lo, hi)) * rowElems;
            const std::uint16_t* subRow = tmpStrip + std::size_t(std::clamp(r - radius, lo, hi)) * rowElems;
            simd::boxBlurVStep16(colSumsScratch, addRow, subRow, outRow, 0, width, div);
        }
        ioValidTop = rawNextTop;
        ioValidBottom = rawNextBottom;
    }
}

void boxBlurStrip3Pass8(std::uint32_t* ioStrip,
                        std::uint32_t* tmpStrip,
                        std::uint32_t* colSumsScratch,
                        int width,
                        int imageHeight,
                        int globalY0,
                        int& ioValidTop,
                        int& ioValidBottom,
                        int radius) noexcept {
    if (radius < 1 || width < 1 || imageHeight < 1 || ioValidTop >= ioValidBottom) return;
    const simd::ExactDivU32 div = simd::makeExactDivU32(static_cast<std::uint32_t>(2 * radius + 1));
    const int rImgTop = -globalY0;
    const int rImgLast = imageHeight - 1 - globalY0;

    for (int pass = 0; pass < 3; ++pass) {
        const int lo = std::max(ioValidTop, rImgTop);
        const int hi = std::min(ioValidBottom - 1, rImgLast);
        if (lo > hi) return;

        for (int r = lo; r <= hi; ++r) {
            simd::boxBlurHRow8(ioStrip + std::size_t(r) * std::size_t(width),
                               tmpStrip + std::size_t(r) * std::size_t(width),
                               width, radius, div);
        }

        const int rawNextTop = ioValidTop + radius;
        const int rawNextBottom = ioValidBottom - radius;
        const int nextTop = std::max(rawNextTop, rImgTop);
        const int nextLast = std::min(rawNextBottom - 1, rImgLast);
        if (nextTop > nextLast) {
            ioValidTop = rawNextTop;
            ioValidBottom = rawNextBottom;
            return;
        }

        std::memset(colSumsScratch, 0, std::size_t(width) * 4u * sizeof(std::uint32_t));
        for (int dy = -radius; dy <= radius; ++dy) {
            const int sr = std::clamp(nextTop + dy, lo, hi);
            const std::uint32_t* row = tmpStrip + std::size_t(sr) * std::size_t(width);
            for (int x = 0; x < width; ++x) {
                const std::uint32_t p = row[x];
                std::uint32_t* s = colSumsScratch + std::size_t(x) * 4u;
                s[0] += p & 0xFFu;
                s[1] += (p >> 8) & 0xFFu;
                s[2] += (p >> 16) & 0xFFu;
                s[3] += (p >> 24) & 0xFFu;
            }
        }
        for (int r = nextTop; r <= nextLast; ++r) {
            std::uint32_t* outRow = ioStrip + std::size_t(r) * std::size_t(width);
            const std::uint32_t* addRow = tmpStrip + std::size_t(std::clamp(r + radius + 1, lo, hi)) * std::size_t(width);
            const std::uint32_t* subRow = tmpStrip + std::size_t(std::clamp(r - radius, lo, hi)) * std::size_t(width);
            simd::boxBlurVStep8(colSumsScratch, addRow, subRow, outRow, 0, width, div);
        }
        ioValidTop = rawNextTop;
        ioValidBottom = rawNextBottom;
    }
}

}  // namespace janus::core
