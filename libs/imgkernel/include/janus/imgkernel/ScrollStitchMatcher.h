#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <cstdint>
#include <vector>

namespace janus::imgkernel {

enum class ScrollStitchStatus {
    FirstFrame = 0,
    Appended,
    NoMovement,
    ReachedBottom,
    LostLock,
    LimitReached,
    InvalidInput,
};

struct ScrollStitchConfig {
    int         maxHeightPx               = 32768;
    std::int64_t maxMemoryBytes           = 256LL * 1024LL * 1024LL; // 256 MiB safety ceiling
    int         minShiftPx                = 4;
    double      maxShiftRatio             = 0.85;
    int         overlapVerifyRows         = 32;
    int         seamFeatherRows           = 6;
    int         maxZeroMoveStreak         = 4;
    double      stationaryRowSadThreshold = 1.6;
    double      stickyRowSadThreshold     = 2.6;
    double      maxMeanSadThreshold       = 18.0;
    int         rightScrollbarExcludePx   = -1; // < 0 = auto exclude right scrollbar margin
};

struct ScrollStitchStepResult {
    ScrollStitchStatus status             = ScrollStitchStatus::InvalidInput;
    int                deltaY             = 0;
    double             meanOverlapSad     = 0.0;
    double             confidence         = 0.0; // [0.0, 1.0]
    int                stitchedHeight     = 0;
    int                topStickyHeight    = 0;
    int                bottomStickyHeight = 0;
    int                rightExcludeWidth  = 0;
    int                zeroMoveStreak     = 0;
    QString            detail;
};

// Clean-room C++20 + SIMD (AVX2 / SSE4.2 / NEON / Scalar) incremental vertical scroll stitcher.
// Automatically strips sticky top headers, sticky bottom footers, and right-edge scrollbars
// from overlap correlation while keeping top/bottom bars once at the extremities of the output.
class ScrollStitchMatcher final {
public:
    explicit ScrollStitchMatcher(const ScrollStitchConfig& config = {});

    void reset();
    void setConfig(const ScrollStitchConfig& config);
    const ScrollStitchConfig& config() const noexcept { return m_config; }

    ScrollStitchStepResult feedFrame(const QImage& frame);

    bool   hasFrames() const noexcept { return m_frameCount > 0; }
    int    frameCount() const noexcept { return m_frameCount; }
    int    appendedStepCount() const noexcept { return m_appendedSteps; }
    int    frameWidth() const noexcept { return m_width; }
    int    frameHeight() const noexcept { return m_frameHeight; }
    int    currentHeight() const noexcept { return m_stitchedHeight; }
    int    topStickyHeight() const noexcept { return m_topStickyH; }
    int    bottomStickyHeight() const noexcept { return m_bottomStickyH; }
    int    rightExcludeWidth() const noexcept { return m_rightExcludeW; }
    int    zeroMoveStreak() const noexcept { return m_zeroMoveStreak; }

    // Materializes the full lossless Format_RGBA8888 stitched image (preserving partial
    // stitch intact even after LostLock or LimitReached).
    QImage resultImage() const;

    // Fast downsampled thumbnail strip for live floating progress preview.
    QImage previewImage(int maxWidth, int maxHeight) const;

    // Exposed deterministic SIMD row primitives for direct cross-ISA bit-exact verification.
    static void computeRowSignatureRgba8(const std::uint8_t* rowRgba, int xStart, int xEnd,
                                         std::uint32_t& outLumaSum,
                                         std::uint32_t& outGradSum) noexcept;
    static std::uint64_t computeRowSadRgba8(const std::uint8_t* rowA,
                                            const std::uint8_t* rowB,
                                            int xStart, int xEnd) noexcept;

private:
    struct FrameSignature {
        QImage                     rgba;
        std::vector<std::uint32_t> lumaSums;
        std::vector<std::uint32_t> gradSums;
    };

    static constexpr int kChunkRows = 512;

    FrameSignature buildSignature(const QImage& rgbaFrame) const;
    bool           ensureCapacityForHeight(int targetHeight);
    std::uint8_t*  mutableStitchedRow(int y) noexcept;
    const std::uint8_t* constStitchedRow(int y) const noexcept;

    ScrollStitchConfig            m_config;
    int                           m_width          = 0;
    int                           m_frameHeight    = 0;
    qreal                         m_frameDpr       = 1.0;
    int                           m_stitchedHeight = 0;
    int                           m_frameCount     = 0;
    int                           m_appendedSteps  = 0;
    int                           m_zeroMoveStreak = 0;
    int                           m_lastDeltaY     = 0;
    int                           m_topStickyH     = 0;
    int                           m_bottomStickyH  = 0;
    int                           m_rightExcludeW  = 0;
    bool                          m_stickyLocked   = false;
    FrameSignature                m_prev;
    std::vector<std::vector<std::uint8_t>> m_chunks;
};

}  // namespace janus::imgkernel
