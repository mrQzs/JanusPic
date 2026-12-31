#include "janus/base/SimdDispatch.h"
#include "janus/imgkernel/ScrollStitchMatcher.h"
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/ScrollCaptureController.h"
#include "janus/uikit/ScreenshotSession.h"
#include "ScreenshotCapture.h"

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QPushButton>
#include <QRect>
#include <QSignalSpy>
#include <QToolButton>
#include <QWidget>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

using namespace janus;

namespace {

class TestImgKernelStitcherAdapter final : public uikit::IScrollFrameStitcher {
public:
    explicit TestImgKernelStitcherAdapter(const imgkernel::ScrollStitchConfig& cfg = {})
        : m_matcher(cfg) {}

    void reset() override { m_matcher.reset(); }

    uikit::ScrollCaptureStepInfo feedFrame(const QImage& frame) override {
        const auto r = m_matcher.feedFrame(frame);
        uikit::ScrollCaptureStepInfo out;
        switch (r.status) {
        case imgkernel::ScrollStitchStatus::FirstFrame:    out.status = uikit::ScrollCaptureStepStatus::FirstFrame; break;
        case imgkernel::ScrollStitchStatus::Appended:      out.status = uikit::ScrollCaptureStepStatus::Appended; break;
        case imgkernel::ScrollStitchStatus::NoMovement:    out.status = uikit::ScrollCaptureStepStatus::NoMovement; break;
        case imgkernel::ScrollStitchStatus::ReachedBottom: out.status = uikit::ScrollCaptureStepStatus::ReachedBottom; break;
        case imgkernel::ScrollStitchStatus::LostLock:      out.status = uikit::ScrollCaptureStepStatus::LostLock; break;
        case imgkernel::ScrollStitchStatus::LimitReached:  out.status = uikit::ScrollCaptureStepStatus::LimitReached; break;
        case imgkernel::ScrollStitchStatus::InvalidInput:  out.status = uikit::ScrollCaptureStepStatus::InvalidInput; break;
        }
        out.deltaY         = r.deltaY;
        out.stitchedHeight = r.stitchedHeight;
        out.confidence     = r.confidence;
        out.detail         = r.detail;
        return out;
    }

    QImage resultImage() const override { return m_matcher.resultImage(); }
    QImage previewImage(int maxW, int maxH) const override { return m_matcher.previewImage(maxW, maxH); }
    int frameCount() const noexcept override { return m_matcher.frameCount(); }
    int currentHeight() const noexcept override { return m_matcher.currentHeight(); }
    int frameWidth() const noexcept override { return m_matcher.frameWidth(); }

private:
    imgkernel::ScrollStitchMatcher m_matcher;
};

// Synthesizes a deterministic rich scrolling document canvas with cards, horizontal rules,
// text-like high-frequency bars, and distinct colors per row so every vertical coordinate is unique.
QImage buildSyntheticLongDocument(int width, int totalHeight) {
    QImage doc(width, totalHeight, QImage::Format_RGBA8888);
    doc.fill(QColor(246, 248, 252, 255));

    QPainter p(&doc);
    p.setRenderHint(QPainter::Antialiasing, false);

    for (int y = 0; y < totalHeight; y += 36) {
        const int cardIdx = y / 36;
        const QColor cardBg((cardIdx * 37) % 180 + 50,
                            (cardIdx * 73) % 170 + 60,
                            (cardIdx * 113) % 175 + 55,
                            255);
        p.fillRect(QRect(16, y + 4, width - 48, 12), cardBg);
        // Deterministic pseudo-glyph blocks along the line
        int x = 20;
        int seed = cardIdx * 97 + 13;
        while (x + 18 < width - 40) {
            seed = (seed * 1103515245 + 12345) & 0x7fffffff;
            const int runW = 6 + (seed % 19);
            const QColor ink((seed >> 3) & 127, (seed >> 10) & 127, (seed >> 17) & 127, 255);
            p.fillRect(QRect(x, y + 19, std::min(runW, width - 40 - x), 9), ink);
            x += runW + 4 + ((seed >> 7) % 7);
        }
        p.fillRect(QRect(12, y + 33, width - 36, 1), QColor(210, 216, 226, 255));
    }
    p.end();
    return doc;
}

// Extracts one viewport snapshot at scrollOffsetY, optionally overlaying a fixed sticky top bar,
// fixed sticky bottom bar, and a moving right-edge scrollbar thumb!
QImage renderScrolledViewport(const QImage& fullDoc,
                              int scrollOffsetY,
                              int viewportH,
                              int topStickyH,
                              int bottomStickyH,
                              bool drawMovingScrollbar = true) {
    const int w = fullDoc.width();
    const int contentH = viewportH - topStickyH - bottomStickyH;
    QImage frame(w, viewportH, QImage::Format_RGBA8888);
    frame.fill(Qt::white);

    QPainter p(&frame);
    // 1) Scrolling middle content band [topStickyH, viewportH - bottomStickyH)
    p.drawImage(QPoint(0, topStickyH),
                fullDoc,
                QRect(0, scrollOffsetY, w, contentH));

    // 2) Fixed top sticky navbar [0, topStickyH)
    if (topStickyH > 0) {
        p.fillRect(QRect(0, 0, w, topStickyH), QColor(24, 30, 42, 255));
        for (int x = 14; x + 28 < w - 24; x += 46) {
            p.fillRect(QRect(x, 10, 26, topStickyH - 20), QColor(72, 148, 228, 255));
        }
        p.fillRect(QRect(0, topStickyH - 2, w, 2), QColor(54, 179, 126, 255));
    }

    // 3) Fixed bottom sticky status bar [viewportH - bottomStickyH, viewportH)
    if (bottomStickyH > 0) {
        const int by = viewportH - bottomStickyH;
        p.fillRect(QRect(0, by, w, bottomStickyH), QColor(34, 38, 46, 255));
        p.fillRect(QRect(0, by, w, 2), QColor(232, 72, 60, 255));
        for (int x = 18; x + 20 < w - 24; x += 38) {
            p.fillRect(QRect(x, by + 8, 18, std::max(4, bottomStickyH - 16)), QColor(220, 224, 232, 255));
        }
    }

    // 4) Right-edge scrollbar track + moving thumb (moves downward with scrollOffsetY)
    if (drawMovingScrollbar && w >= 120) {
        const int sbW = 10;
        const int sbX = w - sbW;
        const int trackTop = topStickyH;
        const int trackH = contentH;
        p.fillRect(QRect(sbX, trackTop, sbW, trackH), QColor(228, 231, 236, 255));
        const int maxScroll = std::max(1, fullDoc.height() - contentH);
        const int thumbH = std::max(18, trackH / 5);
        const int thumbY = trackTop + ((trackH - thumbH) * std::clamp(scrollOffsetY, 0, maxScroll)) / maxScroll;
        p.fillRect(QRect(sbX + 2, thumbY, sbW - 4, thumbH), QColor(110, 118, 132, 255));
    }
    p.end();
    return frame;
}

QWidget* findVisibleOverlayWidget() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w && w->isVisible() && w->objectName() == QStringLiteral("screenshotCaptureOverlay"))
            return w;
    }
    return nullptr;
}

}  // namespace

class ScrollStitchMatcherTest final : public QObject {
    Q_OBJECT

private slots:
    void simdTiersProduceBitExactSignaturesSadAndStitch();
    void stitchesStickyHeaderFooterAndMovingScrollbarCleanly();
    void sparseWhitespaceDocumentDoesNotOverestimateStickyBounds();
    void zeroOverlapGracefullyPreservesPartialStitchAndRecovers();
    void stationaryFramesReachBottomWithoutFalseShift();
    void rejectsInvalidAndMismatchedFrameSizesCleanly();
    void enforcesHeightAndMemoryCapsWithoutOverflow();
    void scrollCaptureControllerAutoAndManualLifecycleAndOverlayIntegration();
    void animatedVideoRegionStitchesWithoutFalseLostLockGhostingOrBottomFailure();
    void mixedDpiMultiMonitorGrabAndWheelFailureFallbackToManual();
};

void ScrollStitchMatcherTest::simdTiersProduceBitExactSignaturesSadAndStitch() {
    // Verify odd widths, non-zero xStart, and alpha channel independence across Scalar / SSE4.2 / AVX2 / NEON.
    const int widths[] = {17, 31, 64, 97, 259};
    const base::SimdIsa candidateIsas[] = {
        base::SimdIsa::Sse42,
        base::SimdIsa::Avx2Fma,
        base::SimdIsa::Neon,
    };

    for (const int w : widths) {
        std::vector<std::uint8_t> rowA(static_cast<std::size_t>(w) * 4u);
        std::vector<std::uint8_t> rowB(static_cast<std::size_t>(w) * 4u);
        for (int i = 0; i < w * 4; ++i) {
            rowA[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((i * 73 + 19) & 0xFF);
            rowB[static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((i * 41 + 107) & 0xFF);
        }
        // Perturb alpha bytes differently between rowA and rowB: RGB kernels must ignore alpha!
        for (int x = 0; x < w; ++x) {
            rowA[static_cast<std::size_t>(x) * 4u + 3u] = 0u;
            rowB[static_cast<std::size_t>(x) * 4u + 3u] = 255u;
        }

        const int xStarts[] = {0, 3, 7};
        for (const int xs : xStarts) {
            const int xe = w - (xs / 2);
            if (xs >= xe) continue;

            std::uint32_t refLuma = 0, refGrad = 0;
            std::uint64_t refSad = 0;
            {
                base::ScopedSimdIsaOverride scalarScope(base::SimdIsa::Scalar);
                imgkernel::ScrollStitchMatcher::computeRowSignatureRgba8(
                    rowA.data(), xs, xe, refLuma, refGrad);
                refSad = imgkernel::ScrollStitchMatcher::computeRowSadRgba8(
                    rowA.data(), rowB.data(), xs, xe);
            }

            for (const base::SimdIsa isa : candidateIsas) {
                if (!base::isSimdIsaSupported(isa))
                    continue;
                base::ScopedSimdIsaOverride simdScope(isa);
                QCOMPARE(base::activeSimdIsa(), isa);

                std::uint32_t simdLuma = 0, simdGrad = 0;
                imgkernel::ScrollStitchMatcher::computeRowSignatureRgba8(
                    rowA.data(), xs, xe, simdLuma, simdGrad);
                const std::uint64_t simdSad = imgkernel::ScrollStitchMatcher::computeRowSadRgba8(
                    rowA.data(), rowB.data(), xs, xe);

                QCOMPARE(simdLuma, refLuma);
                QCOMPARE(simdGrad, refGrad);
                QCOMPARE(simdSad, refSad);
            }
        }
    }

    // End-to-end multi-frame stitch output bit-exactness across Scalar and every supported SIMD tier.
    const QImage doc = buildSyntheticLongDocument(223, 900);
    const int shifts[] = {0, 58, 121, 195, 260};

    QImage scalarStitched;
    {
        base::ScopedSimdIsaOverride scalarScope(base::SimdIsa::Scalar);
        imgkernel::ScrollStitchMatcher matcher;
        for (const int off : shifts) {
            const auto step = matcher.feedFrame(renderScrolledViewport(doc, off, 240, 36, 28));
            QVERIFY(step.status == imgkernel::ScrollStitchStatus::FirstFrame
                    || step.status == imgkernel::ScrollStitchStatus::Appended);
        }
        scalarStitched = matcher.resultImage();
        QVERIFY(!scalarStitched.isNull());
    }

    for (const base::SimdIsa isa : candidateIsas) {
        if (!base::isSimdIsaSupported(isa))
            continue;
        base::ScopedSimdIsaOverride simdScope(isa);
        imgkernel::ScrollStitchMatcher matcher;
        for (const int off : shifts) {
            const auto step = matcher.feedFrame(renderScrolledViewport(doc, off, 240, 36, 28));
            QVERIFY(step.status == imgkernel::ScrollStitchStatus::FirstFrame
                    || step.status == imgkernel::ScrollStitchStatus::Appended);
        }
        const QImage simdStitched = matcher.resultImage();
        QCOMPARE(simdStitched.size(), scalarStitched.size());
        for (int y = 0; y < scalarStitched.height(); ++y) {
            QCOMPARE(std::memcmp(simdStitched.constScanLine(y),
                                 scalarStitched.constScanLine(y),
                                 static_cast<std::size_t>(scalarStitched.width()) * 4u),
                     0);
        }
    }
}

void ScrollStitchMatcherTest::stitchesStickyHeaderFooterAndMovingScrollbarCleanly() {
    constexpr int kWidth       = 260;
    constexpr int kViewportH   = 260;
    constexpr int kTopStickyH  = 44;
    constexpr int kBotStickyH  = 32;
    const QImage doc = buildSyntheticLongDocument(kWidth, 1200);

    imgkernel::ScrollStitchMatcher matcher;
    const int offsets[] = {0, 68, 145, 210, 294};
    int prevOff = 0;
    for (std::size_t i = 0; i < std::size(offsets); ++i) {
        const QImage frame = renderScrolledViewport(doc, offsets[i], kViewportH, kTopStickyH, kBotStickyH, true);
        const auto res = matcher.feedFrame(frame);
        if (i == 0) {
            QCOMPARE(res.status, imgkernel::ScrollStitchStatus::FirstFrame);
            QCOMPARE(res.stitchedHeight, kViewportH);
        } else {
            QCOMPARE(res.status, imgkernel::ScrollStitchStatus::Appended);
            QCOMPARE(res.deltaY, offsets[i] - prevOff);
            QCOMPARE(res.topStickyHeight, kTopStickyH);
            QCOMPARE(res.bottomStickyHeight, kBotStickyH);
            QVERIFY(res.meanOverlapSad < 1.0);
        }
        prevOff = offsets[i];
    }

    const int expectedHeight = kViewportH + offsets[std::size(offsets) - 1];
    QCOMPARE(matcher.currentHeight(), expectedHeight);

    const QImage stitched = matcher.resultImage();
    QCOMPARE(stitched.size(), QSize(kWidth, expectedHeight));

    // 1) Top sticky navbar appears at the very top [0, kTopStickyH)
    const QImage firstFrame = renderScrolledViewport(doc, 0, kViewportH, kTopStickyH, kBotStickyH, true);
    for (int y = 0; y < kTopStickyH; ++y) {
        QCOMPARE(stitched.pixelColor(20, y), firstFrame.pixelColor(20, y));
    }

    // 2) Bottom sticky status bar appears at the very bottom [expectedHeight - kBotStickyH, expectedHeight)
    const QImage lastFrame = renderScrolledViewport(doc, 294, kViewportH, kTopStickyH, kBotStickyH, true);
    for (int r = 0; r < kBotStickyH; ++r) {
        QCOMPARE(stitched.pixelColor(24, expectedHeight - kBotStickyH + r),
                 lastFrame.pixelColor(24, kViewportH - kBotStickyH + r));
    }

    // 3) Interior scrolled content [kTopStickyH, expectedHeight - kBotStickyH) matches ground-truth doc
    //    (never polluted by repeated top navbar dark pixels RGB(24,30,42) or bottom bar red border!)
    const int contentSpan = expectedHeight - kTopStickyH - kBotStickyH;
    for (int y = 0; y < contentSpan; y += 7) {
        const QColor actual   = stitched.pixelColor(60, kTopStickyH + y);
        const QColor expected = doc.pixelColor(60, y);
        QVERIFY2(std::abs(actual.red() - expected.red()) <= 2
                     && std::abs(actual.green() - expected.green()) <= 2
                     && std::abs(actual.blue() - expected.blue()) <= 2,
                 qPrintable(QStringLiteral("Mismatch at content y=%1").arg(y)));
    }

    const QImage preview = matcher.previewImage(120, 240);
    QVERIFY(!preview.isNull());
    QVERIFY(preview.width() <= 120 && preview.height() <= 240);
}

void ScrollStitchMatcherTest::sparseWhitespaceDocumentDoesNotOverestimateStickyBounds() {
    // Document with large 70px blank white gaps between sparse text lines and ZERO sticky bars.
    QImage sparseDoc(200, 800, QImage::Format_RGBA8888);
    sparseDoc.fill(Qt::white);
    QPainter p(&sparseDoc);
    for (int y = 50; y < 750; y += 90) {
        p.fillRect(QRect(24, y, 140, 14), QColor(20, 28, 38, 255));
        for (int x = 28; x < 156; x += 17) {
            p.fillRect(QRect(x, y + 3, 9, 8), QColor((y + x) % 200 + 30, 90, 160, 255));
        }
    }
    p.end();

    imgkernel::ScrollStitchMatcher matcher;
    QCOMPARE(matcher.feedFrame(sparseDoc.copy(0, 0, 200, 220)).status,
             imgkernel::ScrollStitchStatus::FirstFrame);

    const auto step1 = matcher.feedFrame(sparseDoc.copy(0, 45, 200, 220));
    QCOMPARE(step1.status, imgkernel::ScrollStitchStatus::Appended);
    QCOMPARE(step1.deltaY, 45);
    QCOMPARE(step1.topStickyHeight, 0);
    QCOMPARE(step1.bottomStickyHeight, 0);

    const auto step2 = matcher.feedFrame(sparseDoc.copy(0, 95, 200, 220));
    QCOMPARE(step2.status, imgkernel::ScrollStitchStatus::Appended);
    QCOMPARE(step2.deltaY, 50);
    QCOMPARE(matcher.currentHeight(), 220 + 95);
}

void ScrollStitchMatcherTest::zeroOverlapGracefullyPreservesPartialStitchAndRecovers() {
    // FM-09 / M3-FM-02: Dynamic video / overscrolled frame loses lock without corrupting partial stitch,
    // and rolling back into overlap resumes stitching seamlessly.
    const QImage doc = buildSyntheticLongDocument(200, 900);
    imgkernel::ScrollStitchMatcher matcher;

    QCOMPARE(matcher.feedFrame(renderScrolledViewport(doc, 0, 200, 24, 20)).status,
             imgkernel::ScrollStitchStatus::FirstFrame);
    QCOMPARE(matcher.feedFrame(renderScrolledViewport(doc, 60, 200, 24, 20)).status,
             imgkernel::ScrollStitchStatus::Appended);
    QCOMPARE(matcher.feedFrame(renderScrolledViewport(doc, 120, 200, 24, 20)).status,
             imgkernel::ScrollStitchStatus::Appended);

    const QImage preservedBeforeLoss = matcher.resultImage();
    QCOMPARE(preservedBeforeLoss.height(), 320);

    // Feed an overscrolled / completely unrelated noise frame (0% content overlap with offset=120)
    QImage chaoticFrame(200, 200, QImage::Format_RGBA8888);
    for (int y = 0; y < 200; ++y) {
        auto* row = chaoticFrame.scanLine(y);
        for (int x = 0; x < 200; ++x) {
            row[x * 4 + 0] = static_cast<uchar>((x * 91 + y * 53) & 0xFF);
            row[x * 4 + 1] = static_cast<uchar>((x * 17 + y * 131) & 0xFF);
            row[x * 4 + 2] = static_cast<uchar>((x * 193 + y * 29) & 0xFF);
            row[x * 4 + 3] = 255u;
        }
    }
    const auto lostRes = matcher.feedFrame(chaoticFrame);
    QCOMPARE(lostRes.status, imgkernel::ScrollStitchStatus::LostLock);
    QCOMPARE(lostRes.deltaY, 0);
    QCOMPARE(matcher.currentHeight(), 320);

    // Verify preserved partial stitch is 100% bit-identical to pre-loss image
    const QImage afterLoss = matcher.resultImage();
    QCOMPARE(afterLoss.size(), preservedBeforeLoss.size());
    for (int y = 0; y < preservedBeforeLoss.height(); ++y) {
        QCOMPARE(std::memcmp(afterLoss.constScanLine(y),
                             preservedBeforeLoss.constScanLine(y),
                             static_cast<std::size_t>(preservedBeforeLoss.width()) * 4u),
                 0);
    }

    // Now simulate user rolling back to offset=175 (which overlaps offset=120 by 101px) -> recovers!
    const auto recovered = matcher.feedFrame(renderScrolledViewport(doc, 175, 200, 24, 20));
    QCOMPARE(recovered.status, imgkernel::ScrollStitchStatus::Appended);
    QCOMPARE(recovered.deltaY, 55);
    QCOMPARE(matcher.currentHeight(), 375);
}

void ScrollStitchMatcherTest::stationaryFramesReachBottomWithoutFalseShift() {
    // M3-FM-03: 4 stationary frames (even with a 2px blinking cursor or pure uniform white) reach bottom.
    const QImage doc = buildSyntheticLongDocument(240, 600);
    imgkernel::ScrollStitchMatcher matcher;

    const QImage f0 = renderScrolledViewport(doc, 0, 200, 30, 20);
    QCOMPARE(matcher.feedFrame(f0).status, imgkernel::ScrollStitchStatus::FirstFrame);

    QImage f1 = renderScrolledViewport(doc, 50, 200, 30, 20);
    QCOMPARE(matcher.feedFrame(f1).status, imgkernel::ScrollStitchStatus::Appended);

    for (int streak = 1; streak <= 4; ++streak) {
        QImage caretBlink = f1;
        if (streak % 2 == 1) {
            QPainter p(&caretBlink);
            p.fillRect(QRect(42, 90, 2, 16), Qt::black);
        }
        const auto st = matcher.feedFrame(caretBlink);
        QCOMPARE(st.deltaY, 0);
        QCOMPARE(st.zeroMoveStreak, streak);
        if (streak < 4)
            QCOMPARE(st.status, imgkernel::ScrollStitchStatus::NoMovement);
        else
            QCOMPARE(st.status, imgkernel::ScrollStitchStatus::ReachedBottom);
    }
    QCOMPARE(matcher.currentHeight(), 250);

    // Pure blank solid-white frames must also be classified stationary (never bogus minShiftPx).
    matcher.reset();
    QImage blankWhite(180, 180, QImage::Format_RGBA8888);
    blankWhite.fill(Qt::white);
    QCOMPARE(matcher.feedFrame(blankWhite).status, imgkernel::ScrollStitchStatus::FirstFrame);
    QCOMPARE(matcher.feedFrame(blankWhite).status, imgkernel::ScrollStitchStatus::NoMovement);
    QCOMPARE(matcher.currentHeight(), 180);
}

void ScrollStitchMatcherTest::rejectsInvalidAndMismatchedFrameSizesCleanly() {
    // M3-FM-01: Boundary & negative inputs.
    imgkernel::ScrollStitchMatcher matcher;
    QCOMPARE(matcher.feedFrame(QImage{}).status, imgkernel::ScrollStitchStatus::InvalidInput);
    QVERIFY(matcher.resultImage().isNull());

    QImage tooNarrow(15, 64, QImage::Format_RGBA8888);
    tooNarrow.fill(Qt::white);
    QCOMPARE(matcher.feedFrame(tooNarrow).status, imgkernel::ScrollStitchStatus::InvalidInput);

    QImage tooShort(64, 31, QImage::Format_RGBA8888);
    tooShort.fill(Qt::white);
    QCOMPARE(matcher.feedFrame(tooShort).status, imgkernel::ScrollStitchStatus::InvalidInput);

    const QImage doc = buildSyntheticLongDocument(160, 500);
    QCOMPARE(matcher.feedFrame(doc.copy(0, 0, 160, 160)).status,
             imgkernel::ScrollStitchStatus::FirstFrame);
    QCOMPARE(matcher.feedFrame(doc.copy(0, 40, 160, 160)).status,
             imgkernel::ScrollStitchStatus::Appended);
    QCOMPARE(matcher.currentHeight(), 200);

    // Mid-session width/height change rejected without corrupting 200px stitched buffer
    QImage resized(162, 160, QImage::Format_RGBA8888);
    resized.fill(Qt::white);
    QCOMPARE(matcher.feedFrame(resized).status, imgkernel::ScrollStitchStatus::InvalidInput);
    QCOMPARE(matcher.currentHeight(), 200);
    QCOMPARE(matcher.resultImage().size(), QSize(160, 200));
}

void ScrollStitchMatcherTest::enforcesHeightAndMemoryCapsWithoutOverflow() {
    // FM-10 / M3-FM-04: Tight height cap & tight memory cap enforcement.
    const QImage doc = buildSyntheticLongDocument(160, 900);

    imgkernel::ScrollStitchConfig heightCfg;
    heightCfg.maxHeightPx = 290;
    imgkernel::ScrollStitchMatcher heightMatcher(heightCfg);

    QCOMPARE(heightMatcher.feedFrame(doc.copy(0, 0, 160, 200)).status,
             imgkernel::ScrollStitchStatus::FirstFrame);
    QCOMPARE(heightMatcher.feedFrame(doc.copy(0, 60, 160, 200)).status,
             imgkernel::ScrollStitchStatus::Appended); // height = 260
    const auto clamped = heightMatcher.feedFrame(doc.copy(0, 120, 160, 200));
    QCOMPARE(clamped.status, imgkernel::ScrollStitchStatus::LimitReached);
    QCOMPARE(heightMatcher.currentHeight(), 290);

    // Further frames once at ceiling immediately return LimitReached
    QCOMPARE(heightMatcher.feedFrame(doc.copy(0, 150, 160, 200)).status,
             imgkernel::ScrollStitchStatus::LimitReached);
    QCOMPARE(heightMatcher.resultImage().size(), QSize(160, 290));

    // Memory cap smaller than 300 rows (160 * 4 = 640 B/row; 250 rows = 160,000 B)
    imgkernel::ScrollStitchConfig memCfg;
    memCfg.maxMemoryBytes = 160LL * 4LL * 250LL;
    imgkernel::ScrollStitchMatcher memMatcher(memCfg);
    QCOMPARE(memMatcher.feedFrame(doc.copy(0, 0, 160, 200)).status,
             imgkernel::ScrollStitchStatus::FirstFrame);
    const auto memCapped = memMatcher.feedFrame(doc.copy(0, 80, 160, 200));
    QCOMPARE(memCapped.status, imgkernel::ScrollStitchStatus::LimitReached);
    QCOMPARE(memMatcher.currentHeight(), 250);
}

void ScrollStitchMatcherTest::scrollCaptureControllerAutoAndManualLifecycleAndOverlayIntegration() {
    uikit::ScrollCaptureController::registerDefaultStitcherFactory([] {
        return std::make_unique<TestImgKernelStitcherAdapter>();
    });

    const QImage doc = buildSyntheticLongDocument(200, 560);
    constexpr int kViewH = 200;
    constexpr int kMaxOffset = 560 - kViewH; // 360

    // 1. AutoWheel full lifecycle -> hits bottom -> 4 zero-move samples -> auto finishes!
    {
        int simScrollY = 0;
        int wheelCalls = 0;

        uikit::ScrollCaptureController ctrl;
        ctrl.setFrameGrabberForTest([&](const QRect&) {
            return renderScrolledViewport(doc, simScrollY, kViewH, 28, 22);
        });
        ctrl.setWheelInjectorForTest([&](const QPoint&, int delta) {
            ++wheelCalls;
            if (delta < 0)
                simScrollY = std::min(kMaxOffset, simScrollY + 90);
            return true;
        });

        QSignalSpy completedSpy(&ctrl, &uikit::ScrollCaptureController::completed);
        uikit::ScrollCaptureOptions opts;
        opts.roiGlobalRect             = QRect(40, 40, 200, kViewH);
        opts.driveMode                 = uikit::ScrollDriveMode::AutoWheel;
        opts.autoIntervalMs            = 15;
        opts.manualSampleIntervalMs    = 15;
        opts.autoFinishOnBottom        = true;
        opts.registerGlobalStopHotkeys = false;
        opts.showPreviewOverlay        = true;

        QVERIFY(ctrl.start(opts));
        QVERIFY(ctrl.isActive());

        QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 1, 5000);
        QVERIFY(!ctrl.isActive());
        QVERIFY(wheelCalls >= 4);

        const QImage finalStitched = qvariant_cast<QImage>(completedSpy.at(0).at(0));
        QCOMPARE(finalStitched.size(), QSize(200, kViewH + kMaxOffset));
    }

    // 2. LostLock pauses AutoWheel, emits lockLost warning, preserves partial stitch, and finishes cleanly.
    {
        int stepIdx = 0;
        uikit::ScrollCaptureController ctrl;
        ctrl.setFrameGrabberForTest([&](const QRect&) {
            ++stepIdx;
            if (stepIdx == 1) return renderScrolledViewport(doc, 0, kViewH, 24, 20);
            if (stepIdx == 2) return renderScrolledViewport(doc, 70, kViewH, 24, 20);
            QImage scramble(200, kViewH, QImage::Format_RGBA8888);
            scramble.fill(QColor((stepIdx * 67) % 255, 20, 190, 255));
            return scramble;
        });
        ctrl.setWheelInjectorForTest([](const QPoint&, int) { return true; });

        QSignalSpy lockLostSpy(&ctrl, &uikit::ScrollCaptureController::lockLost);
        QSignalSpy completedSpy(&ctrl, &uikit::ScrollCaptureController::completed);

        uikit::ScrollCaptureOptions opts;
        opts.roiGlobalRect             = QRect(30, 30, 200, kViewH);
        opts.driveMode                 = uikit::ScrollDriveMode::AutoWheel;
        opts.autoIntervalMs            = 15;
        opts.manualSampleIntervalMs    = 20;
        opts.registerGlobalStopHotkeys = false;
        opts.showPreviewOverlay        = false;

        QVERIFY(ctrl.start(opts));
        QTRY_COMPARE_WITH_TIMEOUT(lockLostSpy.count(), 1, 4000);
        QVERIFY(ctrl.isLostLock());
        QCOMPARE(ctrl.driveMode(), uikit::ScrollDriveMode::Manual);
        QCOMPARE(ctrl.stitchedHeight(), kViewH + 70);

        ctrl.stopAndFinish();
        QCOMPARE(completedSpy.count(), 1);
        const QImage preserved = qvariant_cast<QImage>(completedSpy.at(0).at(0));
        QCOMPARE(preserved.size(), QSize(200, kViewH + 70));
    }

    // 3. Overlay InlineAnnotationBar "inlineScrollBtn" handoff into ScrollCaptureController -> captureCompleted
    {
        int simY = 0;
        QWidget dummyOwner;
        uikit::ScreenshotCapture capture(&dummyOwner);
        capture.setCaptureDelayForTest(0);
        capture.setGrabberForTest([&] {
            uikit::ScreenshotDesktop desktop;
            desktop.geometry = QRect(0, 0, 320, 280);
            QImage bg(320, 280, QImage::Format_RGBA8888);
            bg.fill(QColor(40, 44, 52, 255));
            QPainter p(&bg);
            p.drawImage(QPoint(30, 20), renderScrolledViewport(doc, 0, kViewH, 24, 20));
            p.end();
            desktop.frames.push_back({desktop.geometry, bg, 1.0, QStringLiteral("primary")});
            return desktop;
        });
        capture.setScrollConfigurerForTest([&](uikit::ScrollCaptureController& sc) {
            sc.setFrameGrabberForTest([&](const QRect&) {
                return renderScrolledViewport(doc, simY, kViewH, 24, 20);
            });
            sc.setWheelInjectorForTest([&](const QPoint&, int) {
                simY = std::min(160, simY + 80);
                return true;
            });
        });

        QSignalSpy doneSpy(&capture, &uikit::ScreenshotCapture::captureCompleted);
        uikit::ScreenshotCaptureOptions capOpts;
        capOpts.mode = uikit::ScreenshotMode::Region;
        capOpts.hideOwnerWindow = false;
        QVERIFY(capture.beginWithOptions(capOpts));

        QWidget* overlay = nullptr;
        QTRY_VERIFY((overlay = findVisibleOverlayWidget()) != nullptr);

        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(30, 20));
        QTest::mouseMove(overlay, QPoint(230, 220));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(230, 220));

        auto* bar = overlay->findChild<uikit::InlineAnnotationBar*>(QStringLiteral("inlineAnnotationBar"));
        QVERIFY(bar != nullptr && bar->isVisible());
        auto* scrollBtn = bar->findChild<QToolButton*>(QStringLiteral("inlineScrollBtn"));
        QVERIFY(scrollBtn != nullptr && scrollBtn->isVisible());
        scrollBtn->click();

        QTRY_COMPARE_WITH_TIMEOUT(doneSpy.count(), 1, 8000);
        QCOMPARE(capture.lastOutcome().image.size(), QSize(200, kViewH + 160));
    }
}

void ScrollStitchMatcherTest::animatedVideoRegionStitchesWithoutFalseLostLockGhostingOrBottomFailure() {
    constexpr int kWidth      = 240;
    constexpr int kViewportH  = 240;
    constexpr int kTopStickyH = 32;
    constexpr int kBotStickyH = 24;
    const QImage doc = buildSyntheticLongDocument(kWidth, 1000);

    // 1) Scrolling page with an embedded 40px-tall animated video region (22% of 184px contentH)
    //    whose pixels change completely on every frame: must lock onto exact deltaY without false LostLock,
    //    remain bit-exact across Scalar/SIMD, and avoid ghost double-exposure in seam feathering.
    auto renderAnimatedScrollStep = [&](int scrollOffsetY, int animPhase) {
        QImage frame = renderScrolledViewport(doc, scrollOffsetY, kViewportH, kTopStickyH, kBotStickyH, true);
        // Embedded animated video lives at document y = [120, 160) -> viewport y = kTopStickyH + 120 - scrollOffsetY
        const int animDocTop = 120;
        const int animH = 40;
        const int vpTop = kTopStickyH + (animDocTop - scrollOffsetY);
        const QRect contentClip(16, kTopStickyH, kWidth - 48, kViewportH - kTopStickyH - kBotStickyH);
        const QRect animRect = QRect(20, vpTop, kWidth - 56, animH).intersected(contentClip);
        if (!animRect.isEmpty()) {
            const QColor animColor = (animPhase % 2 == 0)
                ? QColor(240, 20, 30, 255)
                : QColor(10, 220, 235, 255);
            QPainter p(&frame);
            p.fillRect(animRect, animColor);
            for (int x = animRect.left() + (animPhase * 7) % 19; x + 8 < animRect.right(); x += 19) {
                p.fillRect(QRect(x, animRect.top() + 4, 6, std::max(4, animRect.height() - 8)),
                           QColor(250, 240, 40, 255));
            }
            p.end();
        }
        return frame;
    };

    const int offsets[] = {0, 52, 108, 160};
    QImage scalarOut;
    {
        base::ScopedSimdIsaOverride scalarScope(base::SimdIsa::Scalar);
        imgkernel::ScrollStitchMatcher matcher;
        for (int i = 0; i < int(std::size(offsets)); ++i) {
            const auto res = matcher.feedFrame(renderAnimatedScrollStep(offsets[i], i));
            if (i == 0) {
                QCOMPARE(res.status, imgkernel::ScrollStitchStatus::FirstFrame);
            } else {
                QCOMPARE(res.status, imgkernel::ScrollStitchStatus::Appended);
                QCOMPARE(res.deltaY, offsets[i] - offsets[i - 1]);
            }
        }
        scalarOut = matcher.resultImage();
        QCOMPARE(scalarOut.size(), QSize(kWidth, kViewportH + 160));
    }

    // Cross-ISA bit-exactness with animated video + ghost-free seam check
    {
        imgkernel::ScrollStitchMatcher matcher;
        for (int i = 0; i < int(std::size(offsets)); ++i) {
            const auto res = matcher.feedFrame(renderAnimatedScrollStep(offsets[i], i));
            QVERIFY(res.status == imgkernel::ScrollStitchStatus::FirstFrame
                    || res.status == imgkernel::ScrollStitchStatus::Appended);
        }
        const QImage simdOut = matcher.resultImage();
        QCOMPARE(simdOut.size(), scalarOut.size());
        for (int y = 0; y < scalarOut.height(); ++y) {
            QCOMPARE(std::memcmp(simdOut.constScanLine(y),
                                 scalarOut.constScanLine(y),
                                 static_cast<std::size_t>(kWidth) * 4u),
                     0);
        }

        // Verify stationary bottom detection when a 26px animated spinner keeps changing at bottom!
        for (int streak = 1; streak <= 4; ++streak) {
            QImage bottomSpin = renderScrolledViewport(doc, 160, kViewportH, kTopStickyH, kBotStickyH, true);
            QPainter p(&bottomSpin);
            p.fillRect(QRect(36, kTopStickyH + 60, 120, 26),
                       (streak % 2 == 0) ? QColor(245, 40, 60, 255) : QColor(20, 210, 140, 255));
            p.end();
            const auto st = matcher.feedFrame(bottomSpin);
            QCOMPARE(st.deltaY, 0);
            if (streak < 4)
                QCOMPARE(st.status, imgkernel::ScrollStitchStatus::NoMovement);
            else
                QCOMPARE(st.status, imgkernel::ScrollStitchStatus::ReachedBottom);
        }
        QCOMPARE(matcher.currentHeight(), kViewportH + 160);
    }
}

void ScrollStitchMatcherTest::mixedDpiMultiMonitorGrabAndWheelFailureFallbackToManual() {
    // 1) Mixed-DPI multi-monitor ROI straddling a 1.0x left monitor and 1.5x right monitor
    const QImage leftDoc  = buildSyntheticLongDocument(160, 600);
    const QImage rightDoc = buildSyntheticLongDocument(240, 900); // 160 logical * 1.5x = 240 physical

    auto grabMixedDpiRoi = [&](int logicalScrollY) {
        uikit::ScreenshotDesktop desktop;
        desktop.geometry = QRect(0, 0, 320, 200);
        uikit::ScreenshotFrame leftScreen;
        leftScreen.geometry         = QRect(0, 0, 160, 200);
        leftScreen.devicePixelRatio = 1.0;
        leftScreen.image            = leftDoc.copy(0, logicalScrollY, 160, 200);

        uikit::ScreenshotFrame rightScreen;
        rightScreen.geometry         = QRect(160, 0, 160, 200);
        rightScreen.devicePixelRatio = 1.5;
        rightScreen.image            = rightDoc.copy(0, qRound(logicalScrollY * 1.5), 240, 300);

        desktop.frames.push_back(leftScreen);
        desktop.frames.push_back(rightScreen);
        // ROI straddles x = [80, 240) across the 1.0x / 1.5x monitor boundary -> promoted to 1.5x (240x240 px)
        return desktop.crop(QRect(80, 10, 160, 160));
    };

    imgkernel::ScrollStitchMatcher mixedMatcher;
    const QImage f0 = grabMixedDpiRoi(0);
    QCOMPARE(f0.size(), QSize(240, 240));
    QCOMPARE(f0.devicePixelRatio(), 1.5);
    QCOMPARE(mixedMatcher.feedFrame(f0).status, imgkernel::ScrollStitchStatus::FirstFrame);

    const auto s1 = mixedMatcher.feedFrame(grabMixedDpiRoi(40)); // 40 logical * 1.5 = 60 physical px
    QCOMPARE(s1.status, imgkernel::ScrollStitchStatus::Appended);
    QCOMPARE(s1.deltaY, 60);
    QCOMPARE(mixedMatcher.resultImage().devicePixelRatio(), 1.5);

    // 2) Adaptive wheel delta scaling for short ROIs & graceful AutoWheel -> Manual degradation
    //    when wheelInjector returns false (never falsely auto-finishing after 4 failed wheel calls).
    int observedDelta = 0;
    int failedWheelAttempts = 0;
    int manualScrollOffset = 0;

    uikit::ScrollCaptureController ctrl;
    ctrl.setStitcher(std::make_unique<TestImgKernelStitcherAdapter>());
    ctrl.setFrameGrabberForTest([&](const QRect&) {
        return leftDoc.copy(0, manualScrollOffset, 160, 160);
    });
    ctrl.setWheelInjectorForTest([&](const QPoint&, int delta) {
        observedDelta = delta;
        ++failedWheelAttempts;
        return false; // Simulate blocked / unsupported wheel injection
    });

    QSignalSpy completedSpy(&ctrl, &uikit::ScrollCaptureController::completed);
    uikit::ScrollCaptureOptions opts;
    opts.roiGlobalRect             = QRect(10, 10, 160, 160); // height < 200 -> adaptive |delta| <= 60
    opts.driveMode                 = uikit::ScrollDriveMode::AutoWheel;
    opts.wheelDeltaPerStep         = -240;
    opts.autoIntervalMs            = 15;
    opts.manualSampleIntervalMs    = 15;
    opts.autoFinishOnBottom        = true;
    opts.registerGlobalStopHotkeys = false;
    opts.showPreviewOverlay        = false;

    QVERIFY(ctrl.start(opts));
    QTRY_COMPARE_WITH_TIMEOUT(ctrl.driveMode(), uikit::ScrollDriveMode::Manual, 2000);
    QVERIFY(failedWheelAttempts >= 2);
    QCOMPARE(observedDelta, -60);
    // Session must remain active in Manual mode so user can scroll manually!
    QVERIFY(ctrl.isActive());
    QCOMPARE(completedSpy.count(), 0);

    manualScrollOffset = 50;
    QTRY_COMPARE_WITH_TIMEOUT(ctrl.stitchedHeight(), 160 + 50, 2000);
    ctrl.stopAndFinish();
    QCOMPARE(completedSpy.count(), 1);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScrollStitchMatcher, ScrollStitchMatcherTest)
#include "ScrollStitchMatcherTest.moc"
