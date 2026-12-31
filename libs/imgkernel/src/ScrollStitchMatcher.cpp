#include "janus/imgkernel/ScrollStitchMatcher.h"

#include "ImgKernelSimd.h"
#include "janus/base/SimdDispatch.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <utility>

namespace janus::imgkernel {

namespace {

void scrollRowSignatureScalar(const std::uint8_t* rowRgba, int xStart, int xEnd,
                              std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept {
    if (!rowRgba || xStart >= xEnd) {
        outLumaSum = 0;
        outGradSum = 0;
        return;
    }
    const int x0 = std::max(0, xStart);
    std::uint64_t luma = 0;
    std::uint64_t grad = 0;
    for (int x = x0; x < xEnd; ++x) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        luma += static_cast<std::uint64_t>(rowRgba[off + 0])
              + static_cast<std::uint64_t>(rowRgba[off + 1]) * 2ULL
              + static_cast<std::uint64_t>(rowRgba[off + 2]);
        if (x + 1 < xEnd) {
            grad += static_cast<std::uint64_t>(
                std::abs(int(rowRgba[off + 4]) - int(rowRgba[off + 0]))
              + std::abs(int(rowRgba[off + 5]) - int(rowRgba[off + 1]))
              + std::abs(int(rowRgba[off + 6]) - int(rowRgba[off + 2])));
        }
    }
    outLumaSum = static_cast<std::uint32_t>(luma);
    outGradSum = static_cast<std::uint32_t>(grad);
}

std::uint64_t scrollRowSadScalar(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                 int xStart, int xEnd) noexcept {
    if (!rowA || !rowB || xStart >= xEnd)
        return 0;
    const int x0 = std::max(0, xStart);
    std::uint64_t sum = 0;
    for (int x = x0; x < xEnd; ++x) {
        const std::size_t off = static_cast<std::size_t>(x) * 4u;
        sum += static_cast<std::uint64_t>(
            std::abs(int(rowA[off + 0]) - int(rowB[off + 0]))
          + std::abs(int(rowA[off + 1]) - int(rowB[off + 1]))
          + std::abs(int(rowA[off + 2]) - int(rowB[off + 2])));
    }
    return sum;
}

QImage normalizeToRgba8888(const QImage& frame) {
    if (frame.isNull())
        return {};
    if (frame.format() == QImage::Format_RGBA8888)
        return frame;
    return frame.convertToFormat(QImage::Format_RGBA8888);
}

int computeRightExcludeWidth(int width, int configuredExclude) noexcept {
    if (configuredExclude >= 0)
        return std::clamp(configuredExclude, 0, std::max(0, width / 3));
    if (width < 96)
        return 0;
    return std::clamp(width / 24, 8, 32);
}

}  // namespace

namespace simd {

void scrollRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                             std::uint32_t& outLumaSum, std::uint32_t& outGradSum) noexcept {
    const auto isa = janus::base::activeSimdIsa();
#if defined(__x86_64__) || defined(_M_X64)
    if (isa == janus::base::SimdIsa::Avx2Fma) {
        avx2::scrollRowSignatureRgba8(rowRgba, xStart, xEnd, outLumaSum, outGradSum);
        return;
    }
    if (isa == janus::base::SimdIsa::Sse42) {
        sse42::scrollRowSignatureRgba8(rowRgba, xStart, xEnd, outLumaSum, outGradSum);
        return;
    }
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (isa == janus::base::SimdIsa::Neon) {
        neon::scrollRowSignatureRgba8(rowRgba, xStart, xEnd, outLumaSum, outGradSum);
        return;
    }
#else
    (void)isa;
#endif
    scrollRowSignatureScalar(rowRgba, xStart, xEnd, outLumaSum, outGradSum);
}

std::uint64_t scrollRowSadRgba8(const std::uint8_t* rowA, const std::uint8_t* rowB,
                                int xStart, int xEnd) noexcept {
    const auto isa = janus::base::activeSimdIsa();
#if defined(__x86_64__) || defined(_M_X64)
    if (isa == janus::base::SimdIsa::Avx2Fma)
        return avx2::scrollRowSadRgba8(rowA, rowB, xStart, xEnd);
    if (isa == janus::base::SimdIsa::Sse42)
        return sse42::scrollRowSadRgba8(rowA, rowB, xStart, xEnd);
#elif defined(__aarch64__) || defined(_M_ARM64)
    if (isa == janus::base::SimdIsa::Neon)
        return neon::scrollRowSadRgba8(rowA, rowB, xStart, xEnd);
#else
    (void)isa;
#endif
    return scrollRowSadScalar(rowA, rowB, xStart, xEnd);
}

}  // namespace simd

ScrollStitchMatcher::ScrollStitchMatcher(const ScrollStitchConfig& config)
    : m_config(config) {}

void ScrollStitchMatcher::reset() {
    m_width          = 0;
    m_frameHeight    = 0;
    m_frameDpr       = 1.0;
    m_stitchedHeight = 0;
    m_frameCount     = 0;
    m_appendedSteps  = 0;
    m_zeroMoveStreak = 0;
    m_lastDeltaY     = 0;
    m_topStickyH     = 0;
    m_bottomStickyH  = 0;
    m_rightExcludeW  = 0;
    m_stickyLocked   = false;
    m_prev           = {};
    m_chunks.clear();
}

void ScrollStitchMatcher::setConfig(const ScrollStitchConfig& config) {
    m_config = config;
}

void ScrollStitchMatcher::computeRowSignatureRgba8(const std::uint8_t* rowRgba,
                                                   int xStart, int xEnd,
                                                   std::uint32_t& outLumaSum,
                                                   std::uint32_t& outGradSum) noexcept {
    simd::scrollRowSignatureRgba8(rowRgba, xStart, xEnd, outLumaSum, outGradSum);
}

std::uint64_t ScrollStitchMatcher::computeRowSadRgba8(const std::uint8_t* rowA,
                                                      const std::uint8_t* rowB,
                                                      int xStart, int xEnd) noexcept {
    return simd::scrollRowSadRgba8(rowA, rowB, xStart, xEnd);
}

ScrollStitchMatcher::FrameSignature ScrollStitchMatcher::buildSignature(
    const QImage& rgbaFrame) const {
    FrameSignature sig;
    sig.rgba = rgbaFrame;
    const int h = rgbaFrame.height();
    const int xEnd = std::max(1, m_width - m_rightExcludeW);
    sig.lumaSums.resize(static_cast<std::size_t>(h), 0u);
    sig.gradSums.resize(static_cast<std::size_t>(h), 0u);

    for (int y = 0; y < h; ++y) {
        const auto* row = reinterpret_cast<const std::uint8_t*>(rgbaFrame.constScanLine(y));
        simd::scrollRowSignatureRgba8(row, 0, xEnd,
                                      sig.lumaSums[static_cast<std::size_t>(y)],
                                      sig.gradSums[static_cast<std::size_t>(y)]);
    }
    return sig;
}

bool ScrollStitchMatcher::ensureCapacityForHeight(int targetHeight) {
    if (targetHeight <= 0 || m_width <= 0)
        return false;
    const std::size_t rowBytes = static_cast<std::size_t>(m_width) * 4u;
    const std::size_t neededChunks =
        static_cast<std::size_t>((targetHeight + kChunkRows - 1) / kChunkRows);
    try {
        while (m_chunks.size() < neededChunks) {
            m_chunks.emplace_back(static_cast<std::size_t>(kChunkRows) * rowBytes, 0u);
        }
    } catch (...) {
        return false;
    }
    return true;
}

std::uint8_t* ScrollStitchMatcher::mutableStitchedRow(int y) noexcept {
    const std::size_t chunkIdx = static_cast<std::size_t>(y / kChunkRows);
    const std::size_t inChunk  = static_cast<std::size_t>(y % kChunkRows);
    const std::size_t rowBytes = static_cast<std::size_t>(m_width) * 4u;
    return m_chunks[chunkIdx].data() + inChunk * rowBytes;
}

const std::uint8_t* ScrollStitchMatcher::constStitchedRow(int y) const noexcept {
    const std::size_t chunkIdx = static_cast<std::size_t>(y / kChunkRows);
    const std::size_t inChunk  = static_cast<std::size_t>(y % kChunkRows);
    const std::size_t rowBytes = static_cast<std::size_t>(m_width) * 4u;
    return m_chunks[chunkIdx].data() + inChunk * rowBytes;
}

ScrollStitchStepResult ScrollStitchMatcher::feedFrame(const QImage& frame) {
    ScrollStitchStepResult out;
    if (frame.isNull()) {
        out.status = ScrollStitchStatus::InvalidInput;
        out.stitchedHeight = m_stitchedHeight;
        out.detail = QStringLiteral("Input scroll frame is null.");
        return out;
    }

    const int w = frame.width();
    const int h = frame.height();
    if (w < 16 || h < 32) {
        out.status = ScrollStitchStatus::InvalidInput;
        out.stitchedHeight = m_stitchedHeight;
        out.detail = QStringLiteral("Scroll region is smaller than minimum 16x32 pixels.");
        return out;
    }

    const std::int64_t rowBytes64 = static_cast<std::int64_t>(w) * 4LL;
    if (m_config.maxHeightPx < h || m_config.maxMemoryBytes < rowBytes64
        || h > static_cast<int>(m_config.maxMemoryBytes / rowBytes64)) {
        out.status = ScrollStitchStatus::LimitReached;
        out.stitchedHeight = m_stitchedHeight;
        out.detail = QStringLiteral("Initial frame exceeds configured stitch height or memory budget.");
        return out;
    }

    if (m_frameCount > 0 && (w != m_width || h != m_frameHeight)) {
        out.status         = ScrollStitchStatus::InvalidInput;
        out.stitchedHeight = m_stitchedHeight;
        out.topStickyHeight    = m_topStickyH;
        out.bottomStickyHeight = m_bottomStickyH;
        out.rightExcludeWidth  = m_rightExcludeW;
        out.detail = QStringLiteral("Frame dimensions changed during scroll capture.");
        return out;
    }

    const QImage rgba = normalizeToRgba8888(frame);
    if (rgba.isNull()) {
        out.status = ScrollStitchStatus::InvalidInput;
        out.stitchedHeight = m_stitchedHeight;
        out.detail = QStringLiteral("Failed to convert frame to RGBA8888.");
        return out;
    }

    if (m_frameCount == 0) {
        m_width         = w;
        m_frameHeight   = h;
        m_frameDpr      = (std::isfinite(frame.devicePixelRatio()) && frame.devicePixelRatio() > 0.0)
            ? frame.devicePixelRatio()
            : 1.0;
        m_rightExcludeW = computeRightExcludeWidth(w, m_config.rightScrollbarExcludePx);

        if (!ensureCapacityForHeight(h)) {
            reset();
            out.status = ScrollStitchStatus::LimitReached;
            out.detail = QStringLiteral("Out of memory allocating initial scroll buffer.");
            return out;
        }

        const std::size_t copyBytes = static_cast<std::size_t>(w) * 4u;
        for (int y = 0; y < h; ++y) {
            std::memcpy(mutableStitchedRow(y), rgba.constScanLine(y), copyBytes);
        }
        m_stitchedHeight = h;
        m_frameCount     = 1;
        m_prev           = buildSignature(rgba);

        out.status            = ScrollStitchStatus::FirstFrame;
        out.confidence        = 1.0;
        out.stitchedHeight    = m_stitchedHeight;
        out.rightExcludeWidth = m_rightExcludeW;
        return out;
    }

    FrameSignature curr = buildSignature(rgba);
    const int xEnd    = std::max(1, m_width - m_rightExcludeW);
    const int activeW = xEnd;
    const double invPixelChannels = 1.0 / (static_cast<double>(activeW) * 3.0);
    const double invGradChannels  = 1.0 / (static_cast<double>( std::max(1, activeW - 1) ) * 3.0);
    const double invLumaScale     = 1.0 / (static_cast<double>(activeW) * 4.0);

    // 1) Row-by-row zero-shift SAD for stationary frame detection & sticky header/footer bounds.
    std::vector<double> directRowSad(static_cast<std::size_t>(h), 0.0);
    double totalDirectSad = 0.0;
    double maxDirectSad   = 0.0;
    for (int y = 0; y < h; ++y) {
        const auto* rPrev = reinterpret_cast<const std::uint8_t*>(m_prev.rgba.constScanLine(y));
        const auto* rCurr = reinterpret_cast<const std::uint8_t*>(curr.rgba.constScanLine(y));
        const double meanSad =
            static_cast<double>(simd::scrollRowSadRgba8(rPrev, rCurr, 0, xEnd)) * invPixelChannels;
        directRowSad[static_cast<std::size_t>(y)] = meanSad;
        totalDirectSad += meanSad;
        maxDirectSad = std::max(maxDirectSad, meanSad);
    }
    const double overallMeanDirectSad = totalDirectSad / static_cast<double>(h);

    auto makeStationaryResult = [&](double meanSad) {
        ++m_frameCount;
        ++m_zeroMoveStreak;
        out.deltaY             = 0;
        out.meanOverlapSad     = meanSad;
        out.confidence         = 1.0;
        out.stitchedHeight     = m_stitchedHeight;
        out.topStickyHeight    = m_topStickyH;
        out.bottomStickyHeight = m_bottomStickyH;
        out.rightExcludeWidth  = m_rightExcludeW;
        out.zeroMoveStreak     = m_zeroMoveStreak;
        out.status = (m_config.maxZeroMoveStreak > 0 && m_zeroMoveStreak >= m_config.maxZeroMoveStreak)
            ? ScrollStitchStatus::ReachedBottom
            : ScrollStitchStatus::NoMovement;
        return out;
    };

    if (overallMeanDirectSad <= m_config.stationaryRowSadThreshold
        && maxDirectSad <= m_config.stationaryRowSadThreshold * 2.75) {
        return makeStationaryResult(overallMeanDirectSad);
    }

    auto isStationaryWithLocalizedAnimation = [&]() -> bool {
        const int bodyTop = m_stickyLocked ? m_topStickyH : 0;
        const int bodyEnd = std::max(bodyTop + 1, h - (m_stickyLocked ? m_bottomStickyH : 0));
        const int bodyH   = bodyEnd - bodyTop;
        if (bodyH < 16)
            return false;

        int unchangedBodyRows = 0;
        std::vector<double> zeroBodyStructSads;
        zeroBodyStructSads.reserve(static_cast<std::size_t>(bodyH));
        for (int y = bodyTop; y < bodyEnd; ++y) {
            const double sad = directRowSad[static_cast<std::size_t>(y)];
            if (sad <= m_config.stationaryRowSadThreshold)
                ++unchangedBodyRows;
            const double gPrev = static_cast<double>(m_prev.gradSums[static_cast<std::size_t>(y)]) * invGradChannels;
            const double gCurr = static_cast<double>(curr.gradSums[static_cast<std::size_t>(y)]) * invGradChannels;
            if (std::max(gPrev, gCurr) >= 1.2)
                zeroBodyStructSads.push_back(sad);
        }
        if (unchangedBodyRows * 100 < bodyH * 72 || zeroBodyStructSads.size() < 8)
            return false;

        std::sort(zeroBodyStructSads.begin(), zeroBodyStructSads.end());
        const std::size_t keep = std::max<std::size_t>(4, (zeroBodyStructSads.size() * 68) / 100);
        double trimmedZeroSad = 0.0;
        for (std::size_t i = 0; i < keep; ++i)
            trimmedZeroSad += zeroBodyStructSads[i];
        trimmedZeroSad /= static_cast<double>(keep);
        return trimmedZeroSad <= m_config.stationaryRowSadThreshold;
    };

    // 2) Sticky header (topStickyH) & sticky footer (bottomStickyH) detection.
    // Blank uniform margins are trimmed so uniform background gaps are never mistaken for sticky chrome.
    const int maxStickySpan = (h * 35) / 100;
    auto rowHasStickyStructure = [&](int y, int neighborY) noexcept -> bool {
        const double gradMean = static_cast<double>(m_prev.gradSums[static_cast<std::size_t>(y)]) * invGradChannels;
        if (gradMean >= 1.8)
            return true;
        if (neighborY >= 0 && neighborY < h) {
            const double l0 = static_cast<double>(m_prev.lumaSums[static_cast<std::size_t>(y)]) * invLumaScale;
            const double l1 = static_cast<double>(m_prev.lumaSums[static_cast<std::size_t>(neighborY)]) * invLumaScale;
            if (std::abs(l0 - l1) >= 3.5)
                return true;
        }
        return false;
    };

    int rawTop = 0;
    while (rawTop < maxStickySpan
           && directRowSad[static_cast<std::size_t>(rawTop)] <= m_config.stickyRowSadThreshold) {
        ++rawTop;
    }
    int candTop = rawTop;
    while (candTop > 0 && !rowHasStickyStructure(candTop - 1, candTop)) {
        --candTop;
    }

    int rawBottom = 0;
    while (rawBottom < maxStickySpan
           && directRowSad[static_cast<std::size_t>(h - 1 - rawBottom)] <= m_config.stickyRowSadThreshold) {
        ++rawBottom;
    }
    int candBottom = rawBottom;
    while (candBottom > 0 && !rowHasStickyStructure(h - candBottom, h - candBottom - 1)) {
        --candBottom;
    }

    int effTop = m_stickyLocked ? std::min(m_topStickyH, candTop) : candTop;
    int effBottom = m_stickyLocked ? std::min(m_bottomStickyH, candBottom) : candBottom;
    if (h - effTop - effBottom < 24) {
        effTop = 0;
        effBottom = 0;
    }

    const int contentH = h - effTop - effBottom;
    const int minDy = std::max(1, m_config.minShiftPx);
    const int maxDy = std::min(contentH - 16,
                               static_cast<int>(std::floor(contentH * std::clamp(m_config.maxShiftRatio, 0.15, 0.95))));
    if (maxDy < minDy) {
        if (isStationaryWithLocalizedAnimation())
            return makeStationaryResult(overallMeanDirectSad);
        out.status             = ScrollStitchStatus::LostLock;
        out.stitchedHeight     = m_stitchedHeight;
        out.topStickyHeight    = effTop;
        out.bottomStickyHeight = effBottom;
        out.rightExcludeWidth  = m_rightExcludeW;
        out.detail             = QStringLiteral("Insufficient scrollable content height after sticky chrome stripping.");
        return out;
    }

    // 3) 1D Row-Signature Coarse Search across all dy in [minDy, maxDy].
    // Per-row 1D residuals are Huber-capped so localized animated GIF/video blocks (< 30% of rows)
    // cannot drown out zero-error static document alignments.
    const int numDy = maxDy - minDy + 1;
    const std::uint64_t row1dOutlierCap = static_cast<std::uint64_t>(activeW) * 160ULL;
    std::vector<double> score1d(static_cast<std::size_t>(numDy), std::numeric_limits<double>::infinity());
    int globalBest1dDy = minDy;
    double globalBest1dScore = std::numeric_limits<double>::infinity();

    for (int dy = minDy; dy <= maxDy; ++dy) {
        const int overlapLen = contentH - dy;
        std::uint64_t diffAcc = 0;
        for (int r = 0; r < overlapLen; ++r) {
            const std::size_t pIdx = static_cast<std::size_t>(effTop + dy + r);
            const std::size_t cIdx = static_cast<std::size_t>(effTop + r);
            const std::uint64_t dl = static_cast<std::uint64_t>(std::llabs(
                static_cast<long long>(m_prev.lumaSums[pIdx]) - static_cast<long long>(curr.lumaSums[cIdx])));
            const std::uint64_t dg = static_cast<std::uint64_t>(std::llabs(
                static_cast<long long>(m_prev.gradSums[pIdx]) - static_cast<long long>(curr.gradSums[cIdx])));
            diffAcc += std::min<std::uint64_t>(dl + dg * 2ULL, row1dOutlierCap);
        }
        const double normScore = static_cast<double>(diffAcc)
                               / (static_cast<double>(overlapLen) * static_cast<double>(activeW));
        score1d[static_cast<std::size_t>(dy - minDy)] = normScore;
        if (normScore < globalBest1dScore) {
            globalBest1dScore = normScore;
            globalBest1dDy = dy;
        }
    }

    // Gather Top-6 local minima + global 1D best + previous frame velocity prior.
    std::vector<int> candidates;
    candidates.reserve(10);
    candidates.push_back(globalBest1dDy);
    if (m_lastDeltaY >= minDy && m_lastDeltaY <= maxDy && m_lastDeltaY != globalBest1dDy) {
        candidates.push_back(m_lastDeltaY);
    }

    struct LocalMin {
        int    dy = 0;
        double score = 0.0;
    };
    std::vector<LocalMin> minima;
    for (int dy = minDy; dy <= maxDy; ++dy) {
        const double s = score1d[static_cast<std::size_t>(dy - minDy)];
        const double leftS  = (dy > minDy) ? score1d[static_cast<std::size_t>(dy - 1 - minDy)] : s + 1.0;
        const double rightS = (dy < maxDy) ? score1d[static_cast<std::size_t>(dy + 1 - minDy)] : s + 1.0;
        if (s <= leftS && s <= rightS)
            minima.push_back({dy, s});
    }
    std::sort(minima.begin(), minima.end(), [](const LocalMin& a, const LocalMin& b) {
        if (a.score != b.score) return a.score < b.score;
        return a.dy < b.dy;
    });
    for (const LocalMin& lm : minima) {
        if (candidates.size() >= 8)
            break;
        bool nearExisting = false;
        for (const int existing : candidates) {
            if (std::abs(existing - lm.dy) <= 1) {
                nearExisting = true;
                break;
            }
        }
        if (!nearExisting)
            candidates.push_back(lm.dy);
    }

    // Expand +-1 pixel around each seed for sub-step exactness, deduplicated.
    std::vector<int> verifyDys;
    verifyDys.reserve(candidates.size() * 3);
    for (const int seed : candidates) {
        for (int d = -1; d <= 1; ++d) {
            const int dy = seed + d;
            if (dy >= minDy && dy <= maxDy
                && std::find(verifyDys.begin(), verifyDys.end(), dy) == verifyDys.end()) {
                verifyDys.push_back(dy);
            }
        }
    }

    // 4) 2D Multi-Row Strip SAD Verification (evenly spaced + bucket-stratified gradient rows,
    //    scored via upper-trimmed structured SAD so localized animated GIFs/videos do not break lock
    //    while sparse-text mismatches are never masked by blank background rows).
    const int targetVerifyRows = std::clamp(m_config.overlapVerifyRows, 12, 96);
    int    bestDy      = -1;
    double bestMeanSad = std::numeric_limits<double>::infinity();

    std::vector<int> sampleOffsets;
    sampleOffsets.reserve(static_cast<std::size_t>(targetVerifyRows * 2));
    std::vector<double> allRowSads;
    std::vector<double> structRowSads;
    allRowSads.reserve(static_cast<std::size_t>(targetVerifyRows * 2));
    structRowSads.reserve(static_cast<std::size_t>(targetVerifyRows * 2));

    for (const int dy : verifyDys) {
        const int overlapLen = contentH - dy;
        sampleOffsets.clear();

        if (overlapLen <= targetVerifyRows) {
            for (int r = 0; r < overlapLen; ++r)
                sampleOffsets.push_back(r);
        } else {
            const int evenCount = targetVerifyRows / 2 + 4;
            for (int i = 0; i < evenCount; ++i) {
                const int r = (i * (overlapLen - 1)) / std::max(1, evenCount - 1);
                sampleOffsets.push_back(r);
            }
            // Combine per-band stratified high-energy rows (so an animated video cannot starve
            // other regions) with global top horizontal+vertical edge rows (so sparse text lines
            // always include their top/bottom transition edges for 1-pixel shift exactness).
            auto rowFeatureEnergy = [&](int r) noexcept -> std::uint64_t {
                const std::size_t pIdx = static_cast<std::size_t>(effTop + dy + r);
                const std::size_t cIdx = static_cast<std::size_t>(effTop + r);
                std::uint64_t e = static_cast<std::uint64_t>(m_prev.gradSums[pIdx])
                                + static_cast<std::uint64_t>(curr.gradSums[cIdx]);
                if (pIdx > 0 && cIdx > 0) {
                    e += static_cast<std::uint64_t>(std::llabs(
                        static_cast<long long>(m_prev.lumaSums[pIdx])
                        - static_cast<long long>(m_prev.lumaSums[pIdx - 1])));
                    e += static_cast<std::uint64_t>(std::llabs(
                        static_cast<long long>(curr.lumaSums[cIdx])
                        - static_cast<long long>(curr.lumaSums[cIdx - 1])));
                }
                return e;
            };

            struct GradRow {
                int           r = 0;
                std::uint64_t energy = 0;
            };
            constexpr int kBands = 8;
            std::vector<GradRow> bandRows;
            for (int b = 0; b < kBands; ++b) {
                const int r0 = (b * overlapLen) / kBands;
                const int r1 = ((b + 1) * overlapLen) / kBands;
                if (r1 <= r0)
                    continue;
                bandRows.clear();
                for (int r = r0; r < r1; ++r) {
                    const std::uint64_t e = rowFeatureEnergy(r);
                    if (e > 0)
                        bandRows.push_back({r, e});
                }
                const int take = std::min<int>(2, static_cast<int>(bandRows.size()));
                if (take > 0) {
                    std::partial_sort(bandRows.begin(), bandRows.begin() + take, bandRows.end(),
                                      [](const GradRow& a, const GradRow& b) {
                                          if (a.energy != b.energy) return a.energy > b.energy;
                                          return a.r < b.r;
                                      });
                    for (int i = 0; i < take; ++i)
                        sampleOffsets.push_back(bandRows[static_cast<std::size_t>(i)].r);
                }
            }

            bandRows.clear();
            bandRows.reserve(static_cast<std::size_t>(overlapLen));
            for (int r = 0; r < overlapLen; ++r) {
                const std::uint64_t e = rowFeatureEnergy(r);
                if (e > 0)
                    bandRows.push_back({r, e});
            }
            const int globalQuota = std::min<int>(16, static_cast<int>(bandRows.size()));
            if (globalQuota > 0) {
                std::partial_sort(bandRows.begin(), bandRows.begin() + globalQuota, bandRows.end(),
                                  [](const GradRow& a, const GradRow& b) {
                                      if (a.energy != b.energy) return a.energy > b.energy;
                                      return a.r < b.r;
                                  });
                for (int i = 0; i < globalQuota; ++i)
                    sampleOffsets.push_back(bandRows[static_cast<std::size_t>(i)].r);
            }
            std::sort(sampleOffsets.begin(), sampleOffsets.end());
            sampleOffsets.erase(std::unique(sampleOffsets.begin(), sampleOffsets.end()),
                                sampleOffsets.end());
        }

        allRowSads.clear();
        structRowSads.clear();
        for (const int r : sampleOffsets) {
            const std::size_t pIdx = static_cast<std::size_t>(effTop + dy + r);
            const std::size_t cIdx = static_cast<std::size_t>(effTop + r);
            const auto* rPrev = reinterpret_cast<const std::uint8_t*>(
                m_prev.rgba.constScanLine(static_cast<int>(pIdx)));
            const auto* rCurr = reinterpret_cast<const std::uint8_t*>(
                curr.rgba.constScanLine(static_cast<int>(cIdx)));
            const double rowSad =
                static_cast<double>(simd::scrollRowSadRgba8(rPrev, rCurr, 0, xEnd)) * invPixelChannels;
            allRowSads.push_back(rowSad);
            const double maxGrad = static_cast<double>(
                std::max(m_prev.gradSums[pIdx], curr.gradSums[cIdx])) * invGradChannels;
            if (maxGrad >= 1.2)
                structRowSads.push_back(rowSad);
        }

        const double huberCap = std::max(24.0, m_config.maxMeanSadThreshold * 1.8);
        auto huberMean = [huberCap](const std::vector<double>& vals) noexcept -> double {
            if (vals.empty())
                return 0.0;
            double sum = 0.0;
            for (const double v : vals)
                sum += std::min(v, huberCap);
            return sum / static_cast<double>(vals.size());
        };

        const double cappedAllSad = huberMean(allRowSads);
        const double meanSad = structRowSads.empty()
            ? cappedAllSad
            : std::max(huberMean(structRowSads), cappedAllSad);
        if (meanSad + 1e-9 < bestMeanSad
            || (std::abs(meanSad - bestMeanSad) <= 1e-9 && bestDy > 0
                && m_lastDeltaY > 0 && std::abs(dy - m_lastDeltaY) < std::abs(bestDy - m_lastDeltaY))) {
            bestMeanSad = meanSad;
            bestDy = dy;
        }
    }

    if ((bestDy < minDy || bestMeanSad > m_config.stationaryRowSadThreshold * 2.5)
        && isStationaryWithLocalizedAnimation()) {
        return makeStationaryResult(overallMeanDirectSad);
    }

    if (bestDy < minDy || bestMeanSad > m_config.maxMeanSadThreshold) {
        // FM-09: Preserve already-stitched clean buffer and m_prev anchor for smooth recovery!
        ++m_frameCount;
        out.status             = ScrollStitchStatus::LostLock;
        out.deltaY             = 0;
        out.meanOverlapSad     = bestMeanSad;
        out.confidence         = std::clamp(1.0 - bestMeanSad / std::max(1.0, m_config.maxMeanSadThreshold * 2.0),
                                            0.0, 1.0);
        out.stitchedHeight     = m_stitchedHeight;
        out.topStickyHeight    = m_topStickyH;
        out.bottomStickyHeight = m_bottomStickyH;
        out.rightExcludeWidth  = m_rightExcludeW;
        out.zeroMoveStreak     = m_zeroMoveStreak;
        out.detail             = QStringLiteral("Overlap SAD exceeded lock threshold (scrolled too fast or dynamic content).");
        return out;
    }

    // Lock sticky chrome heights once verified against a high-confidence scroll displacement.
    m_topStickyH     = effTop;
    m_bottomStickyH  = effBottom;
    m_stickyLocked   = true;
    m_zeroMoveStreak = 0;
    m_lastDeltaY     = bestDy;

    // 5) Enforce maxHeightPx & maxMemoryBytes safety ceilings (FM-10).
    const int maxByMem = static_cast<int>(
        std::min<std::int64_t>(m_config.maxHeightPx, m_config.maxMemoryBytes / rowBytes64));
    const int remainingRows = maxByMem - m_stitchedHeight;
    if (remainingRows <= 0) {
        ++m_frameCount;
        out.status             = ScrollStitchStatus::LimitReached;
        out.deltaY             = 0;
        out.meanOverlapSad     = bestMeanSad;
        out.confidence         = std::clamp(1.0 - bestMeanSad / std::max(1.0, m_config.maxMeanSadThreshold), 0.0, 1.0);
        out.stitchedHeight     = m_stitchedHeight;
        out.topStickyHeight    = m_topStickyH;
        out.bottomStickyHeight = m_bottomStickyH;
        out.rightExcludeWidth  = m_rightExcludeW;
        out.detail             = QStringLiteral("Maximum scroll stitch height or memory budget reached.");
        return out;
    }

    const bool hitCeiling = (bestDy > remainingRows);
    const int appendDy = std::min(bestDy, remainingRows);
    const int nextHeight = m_stitchedHeight + appendDy;
    if (!ensureCapacityForHeight(nextHeight)) {
        ++m_frameCount;
        out.status         = ScrollStitchStatus::LimitReached;
        out.stitchedHeight = m_stitchedHeight;
        out.detail         = QStringLiteral("Out of memory expanding scroll stitch buffer.");
        return out;
    }

    // 6) Deterministic integer linear seam feathering + appending newly exposed content & sticky footer.
    const int writeBaseY  = m_stitchedHeight - m_bottomStickyH;
    const int currNewTopY = h - m_bottomStickyH - bestDy;
    const int overlapH    = contentH - bestDy;
    const int maxFeather  = std::min({m_config.seamFeatherRows,
                                      overlapH / 2,
                                      writeBaseY - m_topStickyH,
                                      currNewTopY - m_topStickyH});
    const int featherRows = std::max(0, maxFeather);
    const std::size_t rowCopyBytes = static_cast<std::size_t>(m_width) * 4u;

    for (int f = 0; f < featherRows; ++f) {
        const int dstY  = writeBaseY - featherRows + f;
        const int currY = currNewTopY - featherRows + f;
        std::uint8_t* dstRow = mutableStitchedRow(dstY);
        const auto* srcRow = reinterpret_cast<const std::uint8_t*>(curr.rgba.constScanLine(currY));
        const int wNew = ((f + 1) * 256) / (featherRows + 1);
        const int wOld = 256 - wNew;
        for (int x = 0; x < m_width; ++x) {
            const std::size_t off = static_cast<std::size_t>(x) * 4u;
            const int diffRgb = std::abs(int(dstRow[off + 0]) - int(srcRow[off + 0]))
                              + std::abs(int(dstRow[off + 1]) - int(srcRow[off + 1]))
                              + std::abs(int(dstRow[off + 2]) - int(srcRow[off + 2]));
            if (diffRgb > 48 || x >= xEnd) {
                if (wNew >= 128)
                    std::memcpy(dstRow + off, srcRow + off, 4u);
            } else {
                for (std::size_t c = 0; c < 4u; ++c) {
                    dstRow[off + c] = static_cast<std::uint8_t>(
                        (wOld * int(dstRow[off + c]) + wNew * int(srcRow[off + c]) + 128) >> 8);
                }
            }
        }
    }

    // Write `appendDy` new content rows from curr[currNewTopY .. currNewTopY + appendDy),
    // followed by curr's bottom sticky footer [h - m_bottomStickyH .. h).
    for (int r = 0; r < appendDy; ++r) {
        std::memcpy(mutableStitchedRow(writeBaseY + r),
                    curr.rgba.constScanLine(currNewTopY + r),
                    rowCopyBytes);
    }
    for (int r = 0; r < m_bottomStickyH; ++r) {
        std::memcpy(mutableStitchedRow(writeBaseY + appendDy + r),
                    curr.rgba.constScanLine(h - m_bottomStickyH + r),
                    rowCopyBytes);
    }

    m_stitchedHeight = nextHeight;
    ++m_frameCount;
    ++m_appendedSteps;
    m_prev = std::move(curr);

    out.status             = hitCeiling ? ScrollStitchStatus::LimitReached : ScrollStitchStatus::Appended;
    out.deltaY             = appendDy;
    out.meanOverlapSad     = bestMeanSad;
    out.confidence         = std::clamp(1.0 - bestMeanSad / std::max(1.0, m_config.maxMeanSadThreshold), 0.0, 1.0);
    out.stitchedHeight     = m_stitchedHeight;
    out.topStickyHeight    = m_topStickyH;
    out.bottomStickyHeight = m_bottomStickyH;
    out.rightExcludeWidth  = m_rightExcludeW;
    return out;
}

QImage ScrollStitchMatcher::resultImage() const {
    if (m_stitchedHeight <= 0 || m_width <= 0)
        return {};
    QImage out(m_width, m_stitchedHeight, QImage::Format_RGBA8888);
    if (out.isNull())
        return {};
    const std::size_t rowBytes = static_cast<std::size_t>(m_width) * 4u;
    for (int y = 0; y < m_stitchedHeight; ++y) {
        std::memcpy(out.scanLine(y), constStitchedRow(y), rowBytes);
    }
    out.setDevicePixelRatio(m_frameDpr);
    return out;
}

QImage ScrollStitchMatcher::previewImage(int maxWidth, int maxHeight) const {
    if (m_stitchedHeight <= 0 || m_width <= 0 || maxWidth <= 0 || maxHeight <= 0)
        return {};

    const double sx = static_cast<double>(maxWidth) / static_cast<double>(m_width);
    const double sy = static_cast<double>(maxHeight) / static_cast<double>(m_stitchedHeight);
    const double scale = std::min({1.0, sx, sy});
    const int dstW = std::max(1, static_cast<int>(std::lround(m_width * scale)));
    const int dstH = std::max(1, static_cast<int>(std::lround(m_stitchedHeight * scale)));

    QImage preview(dstW, dstH, QImage::Format_RGBA8888);
    if (preview.isNull())
        return {};

    for (int dy = 0; dy < dstH; ++dy) {
        const int sy0 = std::clamp((dy * m_stitchedHeight) / dstH, 0, m_stitchedHeight - 1);
        const std::uint8_t* srow = constStitchedRow(sy0);
        auto* drow = reinterpret_cast<std::uint8_t*>(preview.scanLine(dy));
        for (int dx = 0; dx < dstW; ++dx) {
            const int sx0 = std::clamp((dx * m_width) / dstW, 0, m_width - 1);
            std::memcpy(drow + static_cast<std::size_t>(dx) * 4u,
                        srow + static_cast<std::size_t>(sx0) * 4u,
                        4u);
        }
    }
    return preview;
}

}  // namespace janus::imgkernel
