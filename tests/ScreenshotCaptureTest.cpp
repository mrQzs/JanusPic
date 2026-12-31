#include "ScreenshotCapture.h"
#include "janus/plugin/IOcrService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/ScrollCaptureController.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#ifdef Q_OS_WIN
#include "platform/win/UiElementDetector_win.h"
#include "platform/win/WgcCaptureEngine_win.h"
#include <dwmapi.h>
#include <windows.h>
#endif

#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QLineEdit>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>
#include <QWidget>

using namespace janus::uikit;

namespace {

ScreenshotDesktop twoScreenDesktop() {
    ScreenshotDesktop desktop;
    desktop.geometry = QRect(-100, 0, 200, 50);

    QImage left(QSize(200, 100), QImage::Format_ARGB32);
    left.fill(QColor(220, 20, 30));
    desktop.frames.push_back(
        {QRect(-100, 0, 100, 50), left, 2.0, QStringLiteral("left")});

    QImage right(QSize(100, 50), QImage::Format_ARGB32);
    right.fill(QColor(20, 180, 60));
    desktop.frames.push_back(
        {QRect(0, 0, 100, 50), right, 1.0, QStringLiteral("right")});
    return desktop;
}

ScreenshotDesktop solidDesktop(QSize size = QSize(80, 60)) {
    ScreenshotDesktop desktop;
    desktop.geometry = QRect(QPoint(0, 0), size);
    QImage image(size, QImage::Format_ARGB32);
    image.fill(QColor(23, 71, 149));
    desktop.frames.push_back(
        {desktop.geometry, image, 1.0, QStringLiteral("test")});
    return desktop;
}

QWidget* captureOverlay() {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (widget->isVisible()
            && widget->objectName() == QStringLiteral("screenshotCaptureOverlay"))
            return widget;
    }
    return nullptr;
}

}  // namespace

class ScreenshotCaptureTest final : public QObject {
    Q_OBJECT
private slots:
    void normalizedRectHandlesEveryDragDirection();
    void cropComposesMixedDpiScreens();
    void cropRejectsEmptyAndDesktopGap();
    void fullScreenCaptureHidesAndRestoresOwner();
    void regionDragReturnsOnlySelection();
    void escapeCancelsAndRestoresOwner();
    void captureFailureRestoresOwner();
    void concurrentBeginIsRejectedWithoutCancellingFirst();
    void publicSessionDestructionCancelsPendingCapture();
    void publicSessionOwnerDestructionIsForwarded();
    void cropPreservesFourChannelRgbaTransparency();
    void instantNonHidingCaptureSkipsDelayAndKeepsOwnerVisible();
    void delayedCountdownCancelsCleanlyWithoutGrabbing();
    void cropPhysicalHandlesDisjointQtLogicalScreensAndNegativeStaggeredOffsets();
    void multiMonitorOverlaySnapsDragsPinsAndScrollsAcrossDisjointDpiScreens();
    void unifiedClickSnappedWindowSupportsToggleHandleCaptureAndInvalidatesOnResizeOrMove();
    void occludedAndPartiallyOffScreenSnappedWindowAlignsOcrAndShadowCoordinates();
    void enterAndDoubleClickCopyDoneWhileViewerBtnEmitsOpenInViewer();
    void captureLifecycleReleasesBackendSessionOnGrabFinishCancelAndDestroy();
#ifdef Q_OS_WIN
    void wgcWarmSessionCapturesFreshPostMutationDesktopFrame();
    void wgcCloseActiveSessionsAndPreciseIdleTimerPreventBorderLeak();
    void ownerHideSuppressesDwmWhiteFadeGhostInRealCapture();
    void hungWindowSubprocessHelper();
    void uiElementDetectorAbortsHungForeignWindowWithinBudget();
#endif
#ifdef Q_OS_MACOS
    void nativeScreenCaptureSmokeDoesNotCrash();
    void permissionDeniedEnvBlocksCapture();
#endif
};

void ScreenshotCaptureTest::normalizedRectHandlesEveryDragDirection() {
    const QRect bounds(0, 0, 100, 80);
    QCOMPARE(normalizedScreenshotRect(QPoint(10, 20), QPoint(70, 60), bounds),
             QRect(10, 20, 60, 40));
    QCOMPARE(normalizedScreenshotRect(QPoint(70, 60), QPoint(10, 20), bounds),
             QRect(10, 20, 60, 40));
    QCOMPARE(normalizedScreenshotRect(QPoint(-40, -30), QPoint(30, 20), bounds),
             QRect(0, 0, 30, 20));
    QVERIFY(normalizedScreenshotRect(QPoint(-9, -9), QPoint(-2, -2), bounds).isEmpty());
}

void ScreenshotCaptureTest::cropComposesMixedDpiScreens() {
    const QImage crop = twoScreenDesktop().crop(QRect(-50, 0, 100, 50));
    QVERIFY(!crop.isNull());
    QCOMPARE(crop.size(), QSize(200, 100));
    QCOMPARE(crop.devicePixelRatio(), 2.0);
    QCOMPARE(crop.pixelColor(25, 50), QColor(220, 20, 30));
    QCOMPARE(crop.pixelColor(175, 50), QColor(20, 180, 60));
}

void ScreenshotCaptureTest::cropRejectsEmptyAndDesktopGap() {
    ScreenshotDesktop desktop;
    desktop.geometry = QRect(0, 0, 300, 80);
    QImage left(QSize(80, 80), QImage::Format_ARGB32);
    left.fill(Qt::red);
    QImage right(QSize(80, 80), QImage::Format_ARGB32);
    right.fill(Qt::green);
    desktop.frames = {{QRect(0, 0, 80, 80), left, 1.0, {}},
                      {QRect(220, 0, 80, 80), right, 1.0, {}}};

    QVERIFY(desktop.crop(QRect(100, 0, 50, 50)).isNull());
    QVERIFY(desktop.crop(QRect(0, 0, 1, 40)).isNull());
    QVERIFY(desktop.crop(QRect(500, 500, 20, 20)).isNull());
}

void ScreenshotCaptureTest::fullScreenCaptureHidesAndRestoresOwner() {
    QWidget owner;
    owner.show();
    QTRY_VERIFY(owner.isVisible());

    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    bool hiddenDuringGrab = false;
    capture.setGrabberForTest([&] {
        hiddenDuringGrab = !owner.isVisible();
        return solidDesktop();
    });
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);

    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QTRY_COMPARE(captured.count(), 1);
    QCOMPARE(failed.count(), 0);
    QVERIFY(hiddenDuringGrab);
    QVERIFY(owner.isVisible());
    QVERIFY(!capture.isActive());
    QCOMPARE(captured.at(0).at(0).value<QImage>().size(), QSize(80, 60));
}

void ScreenshotCaptureTest::regionDragReturnsOnlySelection() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] { return solidDesktop(); });
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);

    QVERIFY(capture.begin(ScreenshotMode::Region));
    QTRY_VERIFY(captureOverlay() != nullptr);
    QWidget* overlay = captureOverlay();
    QVERIFY(overlay);
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(60, 45));
    QTest::mouseMove(overlay, QPoint(10, 5));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(10, 5));
    // B4-01:松手后进入调整态(手柄 + 工具条),Enter = 标注。
    QCOMPARE(captured.count(), 0);
    QTest::keyClick(overlay, Qt::Key_Return);

    QTRY_COMPARE(captured.count(), 1);
    QCOMPARE(captured.at(0).at(0).value<QImage>().size(), QSize(50, 40));
    QVERIFY(!capture.isActive());
}

void ScreenshotCaptureTest::escapeCancelsAndRestoresOwner() {
    QWidget owner;
    owner.show();
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] { return solidDesktop(); });
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);

    QVERIFY(capture.begin(ScreenshotMode::Region));
    QTRY_VERIFY(captureOverlay() != nullptr);
    QTest::keyClick(captureOverlay(), Qt::Key_Escape);

    QTRY_COMPARE(cancelled.count(), 1);
    QCOMPARE(captured.count(), 0);
    QVERIFY(owner.isVisible());
    QVERIFY(!capture.isActive());
}

void ScreenshotCaptureTest::captureFailureRestoresOwner() {
    QWidget owner;
    owner.show();
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] { return ScreenshotDesktop{}; });
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);

    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QTRY_COMPARE(failed.count(), 1);
    QVERIFY(owner.isVisible());
    QVERIFY(!capture.isActive());
}

void ScreenshotCaptureTest::concurrentBeginIsRejectedWithoutCancellingFirst() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    capture.setGrabberForTest([] { return solidDesktop(); });
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);

    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QVERIFY(!capture.begin(ScreenshotMode::Region));
    QCOMPARE(failed.count(), 0);
    QTRY_COMPARE(captured.count(), 1);
    QVERIFY(!capture.isActive());
}

void ScreenshotCaptureTest::publicSessionDestructionCancelsPendingCapture() {
    QWidget owner;
    owner.show();
    auto session = std::make_unique<ScreenshotSession>(&owner);
    QCOMPARE(session->owner(), &owner);
    QSignalSpy captured(session.get(), &ScreenshotSession::captured);
    QSignalSpy failed(session.get(), &ScreenshotSession::failed);
    QVERIFY(session->begin(ScreenshotMode::FullScreen));
    QVERIFY(session->isActive());
    QVERIFY(!owner.isVisible());
    QVERIFY(!session->begin(ScreenshotMode::Region));

    session.reset();
    QVERIFY(owner.isVisible());
    // Outlive the capture delay without ever accessing the real desktop.
    QTest::qWait(160);
    QCOMPARE(captured.count(), 0);
    QCOMPARE(failed.count(), 0);
    QVERIFY(!captureOverlay());
}

void ScreenshotCaptureTest::publicSessionOwnerDestructionIsForwarded() {
    auto owner = std::make_unique<QWidget>();
    ScreenshotSession session(owner.get());
    QSignalSpy cancelled(&session, &ScreenshotSession::cancelled);
    QSignalSpy captured(&session, &ScreenshotSession::captured);
    QSignalSpy failed(&session, &ScreenshotSession::failed);
    QVERIFY(session.begin(ScreenshotMode::FullScreen));
    owner.reset();
    QCOMPARE(session.owner(), nullptr);
    QVERIFY(!session.isActive());
    QCOMPARE(cancelled.count(), 1);
    QTest::qWait(160);
    QCOMPARE(captured.count(), 0);
    QCOMPARE(failed.count(), 0);
}

void ScreenshotCaptureTest::cropPreservesFourChannelRgbaTransparency() {
    ScreenshotDesktop desktop;
    desktop.geometry = QRect(0, 0, 64, 48);
    QImage rgbaFrame(QSize(64, 48), QImage::Format_RGBA8888);
    rgbaFrame.fill(Qt::transparent);
    rgbaFrame.setPixelColor(10, 10, QColor(40, 120, 240, 128));
    rgbaFrame.setPixelColor(20, 20, QColor(240, 80, 40, 255));
    desktop.frames.push_back({desktop.geometry, rgbaFrame, 1.0, QStringLiteral("rgba")});

    const QImage cropped = desktop.crop(QRect(0, 0, 40, 30));
    QVERIFY(!cropped.isNull());
    QVERIFY(cropped.hasAlphaChannel());
    QCOMPARE(cropped.pixelColor(2, 2).alpha(), 0);
    QCOMPARE(cropped.pixelColor(10, 10).alpha(), 128);
    QCOMPARE(cropped.pixelColor(20, 20), QColor(240, 80, 40, 255));
}

void ScreenshotCaptureTest::instantNonHidingCaptureSkipsDelayAndKeepsOwnerVisible() {
    QWidget owner;
    owner.show();
    QTRY_VERIFY(owner.isVisible());

    ScreenshotCapture capture(&owner);
    bool ownerremainedVisibleDuringGrab = false;
    capture.setGrabberForTest([&] {
        ownerremainedVisibleDuringGrab = owner.isVisible();
        return solidDesktop();
    });

    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    ScreenshotCaptureOptions opts;
    opts.mode = ScreenshotMode::FullScreen;
    opts.hideOwnerWindow = false;
    QVERIFY(capture.beginWithOptions(opts));

    QTRY_COMPARE(captured.count(), 1);
    QVERIFY(ownerremainedVisibleDuringGrab);
    QVERIFY(owner.isVisible());
    QVERIFY(capture.lastOutcome().captureLatencyMs >= 0);
    QVERIFY(capture.lastOutcome().captureLatencyMs < 150);
}

void ScreenshotCaptureTest::delayedCountdownCancelsCleanlyWithoutGrabbing() {
    QWidget owner;
    auto capture = std::make_unique<ScreenshotCapture>(&owner);
    int grabCalls = 0;
    capture->setGrabberForTest([&] {
        ++grabCalls;
        return solidDesktop();
    });
    QSignalSpy cancelled(capture.get(), &ScreenshotCapture::cancelled);

    ScreenshotCaptureOptions opts;
    opts.mode = ScreenshotMode::FullScreen;
    opts.hideOwnerWindow = false;
    opts.delaySeconds = 3;
    QVERIFY(capture->beginWithOptions(opts));
    QVERIFY(capture->isActive());

    QWidget* pill = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w->isVisible() && w->objectName() == QStringLiteral("screenshotCountdownPill")) {
            pill = w;
            break;
        }
    }
    QVERIFY(pill != nullptr);
    QTest::keyClick(pill, Qt::Key_Escape);

    QTRY_COMPARE(cancelled.count(), 1);
    QVERIFY(!capture->isActive());
    QCOMPARE(grabCalls, 0);
}

namespace {

janus::spi::PixelBuffer makeRgbaSpiBuffer(const QImage& src) {
    const QImage rgba = src.convertToFormat(QImage::Format_RGBA8888);
    janus::spi::PixelBuffer buf;
    buf.width = static_cast<uint32_t>(rgba.width());
    buf.height = static_cast<uint32_t>(rgba.height());
    buf.strideBytes = static_cast<uint32_t>(rgba.width()) * 4u;
    buf.format = janus::spi::PixelFormat::Rgba8888;
    buf.bytes.resize(static_cast<size_t>(buf.strideBytes) * static_cast<size_t>(buf.height));
    for (int y = 0; y < rgba.height(); ++y) {
        std::memcpy(buf.bytes.data() + static_cast<size_t>(y) * buf.strideBytes,
                    rgba.constScanLine(y),
                    buf.strideBytes);
    }
    return buf;
}

// Models Windows 10/11 Per-Monitor DPI v2 where Win32 physical monitor coordinates are contiguous,
// while Qt 6 QScreen::geometry() places origins at physical coordinates and sizes in logical DIPs
// (creating disjoint logical coordinate voids [-50, 0) and [200, 350)).
ScreenshotDesktop makeThreeMonitorDisjointPhysicalDesktop() {
    ScreenshotDesktop desktop;

    // Monitor 3: Left & staggered up, 250x150 physical @ 125% -> Qt logical (-250, -40, 200, 120)
    QImage monLeft(QSize(250, 150), QImage::Format_RGBA8888);
    monLeft.fill(QColor(0x30, 0x78, 0xE8, 0xFF));
    monLeft.setPixelColor(40, 20, QColor(0xFF, 0x00, 0xAA, 0xFF)); // physical (-210, -20)
    ScreenshotFrame fLeft{
        QRect(-250, -40, 200, 120),
        monLeft,
        1.25,
        QStringLiteral("DISPLAY3"),
        QRect(-250, -40, 250, 150),
    };

    // Monitor 1: Primary, 350x210 physical @ 175% -> Qt logical (0, 0, 200, 120)
    QImage monPrimary(QSize(350, 210), QImage::Format_RGBA8888);
    monPrimary.fill(QColor(0xE0, 0x20, 0x30, 0xFF));
    monPrimary.setPixelColor(349, 50, QColor(0x12, 0xFE, 0xDC, 0xFF)); // right edge x=349
    ScreenshotFrame fPrimary{
        QRect(0, 0, 200, 120),
        monPrimary,
        1.75,
        QStringLiteral("DISPLAY1"),
        QRect(0, 0, 350, 210),
    };

    // Monitor 2: Right secondary, 240x140 physical @ 100% -> Qt logical (350, 0, 240, 140)
    // Notice Qt logical gap [200, 350) between Primary and Right secondary!
    QImage monRight(QSize(240, 140), QImage::Format_RGBA8888);
    monRight.fill(QColor(0x20, 0xB8, 0x50, 0xFF));
    monRight.setPixelColor(50, 30, QColor(0xFF, 0xE0, 0x10, 0xFF)); // physical (400, 30)
    ScreenshotFrame fRight{
        QRect(350, 0, 240, 140),
        monRight,
        1.0,
        QStringLiteral("DISPLAY2"),
        QRect(350, 0, 240, 140),
    };

    desktop.frames = {fLeft, fPrimary, fRight};
    for (const auto& f : desktop.frames) {
        desktop.geometry = desktop.geometry.isNull()
            ? f.geometry
            : desktop.geometry.united(f.geometry);
        desktop.physicalGeometry = desktop.physicalGeometry.isNull()
            ? f.physicalGeometry
            : desktop.physicalGeometry.united(f.physicalGeometry);
    }
    return desktop;
}

class FakeMultiMonitorCaptureBackend final : public janus::spi::IScreenCaptureBackend {
public:
    explicit FakeMultiMonitorCaptureBackend(ScreenshotDesktop desktop)
        : m_desktop(std::move(desktop)) {}

    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle&) const override {
        std::vector<janus::spi::WindowHitRect> out;

        // Maximized window on Monitor 1 whose exclusive right edge touches Monitor 2 (x = 350).
        janus::spi::WindowHitRect w1;
        w1.x = 0; w1.y = 0; w1.w = 200; w1.h = 120; w1.scale = 1.75;
        w1.physX = 0; w1.physY = 0; w1.physW = 350; w1.physH = 210;
        w1.hasPhysicalBounds = true;
        w1.title = "PrimaryBrowser";
        w1.ownerApp = "browser.exe";
        out.push_back(w1);

        // Window on Monitor 2 (100% DPI, inside [350..590)).
        janus::spi::WindowHitRect w2;
        w2.x = 390; w2.y = 20; w2.w = 140; w2.h = 90; w2.scale = 1.0;
        w2.physX = 390; w2.physY = 20; w2.physW = 140; w2.physH = 90;
        w2.hasPhysicalBounds = true;
        w2.title = "SecondaryIDE";
        w2.ownerApp = "ide.exe";
        out.push_back(w2);

        // Window on negative staggered Monitor 3 (125% DPI, physical (-225, -15, 150, 100)).
        janus::spi::WindowHitRect w3;
        w3.x = -230; w3.y = -20; w3.w = 120; w3.h = 80; w3.scale = 1.25;
        w3.physX = -225; w3.physY = -15; w3.physW = 150; w3.physH = 100;
        w3.hasPhysicalBounds = true;
        w3.title = "LeftTerminal";
        w3.ownerApp = "term.exe";
        out.push_back(w3);

        return out;
    }

    bool uiElementAtPhysicalPoint(int32_t physX,
                                  int32_t physY,
                                  const janus::spi::NativeWindowHandle&,
                                  janus::spi::WindowHitRect& outRect) const override {
        if (QRect(410, 35, 80, 40).contains(QPoint(physX, physY))) {
            outRect.x = 410; outRect.y = 35; outRect.w = 80; outRect.h = 40;
            outRect.scale = 1.0;
            outRect.physX = 410; outRect.physY = 35; outRect.physW = 80; outRect.physH = 40;
            outRect.hasPhysicalBounds = true;
            outRect.isSubElement = true;
            outRect.title = "RunButton";
            outRect.ownerApp = "ide.exe";
            return true;
        }
        return false;
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        std::vector<janus::spi::CapturedDisplayFrame> out;
        for (const auto& f : m_desktop.frames) {
            janus::spi::CapturedDisplayFrame cf;
            cf.x = f.geometry.x();
            cf.y = f.geometry.y();
            cf.w = f.geometry.width();
            cf.h = f.geometry.height();
            cf.dpr = f.devicePixelRatio;
            cf.name = f.name.toStdString();
            cf.pixels = makeRgbaSpiBuffer(f.image);
            cf.physX = f.physicalGeometry.x();
            cf.physY = f.physicalGeometry.y();
            cf.physW = f.physicalGeometry.width();
            cf.physH = f.physicalGeometry.height();
            cf.hasPhysicalBounds = true;
            out.push_back(std::move(cf));
        }
        return out;
    }

private:
    ScreenshotDesktop m_desktop;
};

class SingleFramePassThroughStitcher final : public IScrollFrameStitcher {
public:
    void reset() override { m_img = {}; }
    ScrollCaptureStepInfo feedFrame(const QImage& roiFrame) override {
        ScrollCaptureStepInfo info;
        if (roiFrame.isNull()) {
            info.status = ScrollCaptureStepStatus::InvalidInput;
            return info;
        }
        m_img = roiFrame;
        info.status = ScrollCaptureStepStatus::FirstFrame;
        info.stitchedHeight = m_img.height();
        return info;
    }
    int frameCount() const noexcept override { return m_img.isNull() ? 0 : 1; }
    int frameWidth() const noexcept override { return m_img.width(); }
    int currentHeight() const noexcept override { return m_img.height(); }
    QImage resultImage() const override { return m_img; }
    QImage previewImage(int, int) const override { return m_img; }

private:
    QImage m_img;
};

}  // namespace

void ScreenshotCaptureTest::cropPhysicalHandlesDisjointQtLogicalScreensAndNegativeStaggeredOffsets() {
    const ScreenshotDesktop desktop = makeThreeMonitorDisjointPhysicalDesktop();
    QVERIFY(desktop.isValid());
    QVERIFY(desktop.hasPhysicalLayout());
    QCOMPARE(desktop.physicalGeometry, QRect(-250, -40, 840, 250));

    // 1. Single-screen crop on Monitor 2 (100% DPI): must NOT be inflated by Monitor 1's 1.75 DPR!
    const QImage rightCrop = desktop.cropPhysical(QRect(380, 20, 100, 60));
    QVERIFY(!rightCrop.isNull());
    QCOMPARE(rightCrop.size(), QSize(100, 60));
    QCOMPARE(rightCrop.devicePixelRatio(), 1.0);
    QCOMPARE(rightCrop.pixelColor(20, 10), QColor(0xFF, 0xE0, 0x10, 0xFF));
    QCOMPARE(rightCrop.pixelColor(5, 5), QColor(0x20, 0xB8, 0x50, 0xFF));

    // 2. Single-screen crop on negative staggered Monitor 3 (125% DPI).
    const QImage leftCrop = desktop.cropPhysical(QRect(-220, -30, 100, 50));
    QVERIFY(!leftCrop.isNull());
    QCOMPARE(leftCrop.size(), QSize(100, 50));
    QCOMPARE(leftCrop.devicePixelRatio(), 1.25);
    QCOMPARE(leftCrop.pixelColor(10, 10), QColor(0xFF, 0x00, 0xAA, 0xFF));
    QCOMPARE(leftCrop.pixelColor(80, 30), QColor(0x30, 0x78, 0xE8, 0xFF));

    // 3. Cross-monitor crop straddling Monitor 1 (175%) and Monitor 2 (100%) across Qt gap [200, 350).
    const QImage cross12 = desktop.cropPhysical(QRect(300, 10, 120, 80));
    QVERIFY(!cross12.isNull());
    QCOMPARE(cross12.size(), QSize(120, 80));
    QCOMPARE(cross12.pixelColor(49, 40), QColor(0x12, 0xFE, 0xDC, 0xFF)); // Monitor 1 x=349, y=50
    QCOMPARE(cross12.pixelColor(50, 40), QColor(0x20, 0xB8, 0x50, 0xFF)); // Monitor 2 x=350, y=50 (zero gap!)
    QCOMPARE(cross12.pixelColor(100, 20), QColor(0xFF, 0xE0, 0x10, 0xFF)); // Monitor 2 x=400, y=30

    // 4. Cross-monitor crop straddling negative Monitor 3 (125%) and Monitor 1 (175%) across Qt gap [-50, 0).
    const QImage cross31 = desktop.cropPhysical(QRect(-60, 0, 120, 60));
    QVERIFY(!cross31.isNull());
    QCOMPARE(cross31.size(), QSize(120, 60));
    QCOMPARE(cross31.pixelColor(59, 30), QColor(0x30, 0x78, 0xE8, 0xFF)); // Monitor 3 x=-1
    QCOMPARE(cross31.pixelColor(60, 30), QColor(0xE0, 0x20, 0x30, 0xFF)); // Monitor 1 x=0 (zero gap!)

    // 5. Coordinate roundtrips between physical virtual desktop and Qt disjoint logical desktop.
    const QRect logOnMon2 = desktop.physicalToGlobalLogicalRect(QRect(400, 30, 100, 60));
    QCOMPARE(logOnMon2, QRect(400, 30, 100, 60));
    QCOMPARE(desktop.globalLogicalToPhysicalRect(logOnMon2), QRect(400, 30, 100, 60));

    const QRect logOnMon3 = desktop.physicalToGlobalLogicalRect(QRect(-200, -15, 125, 75));
    QCOMPARE(logOnMon3, QRect(-210, -20, 100, 60));
    QVERIFY(desktop.frames[0].geometry.contains(logOnMon3));
    QCOMPARE(desktop.globalLogicalToPhysicalRect(logOnMon3), QRect(-200, -15, 125, 75));

    // 6. Negative boundary tests: staggered dead zone, 1px selection, and completely out-of-bounds.
    QVERIFY(desktop.cropPhysical(QRect(400, 160, 80, 40)).isNull()); // Below Monitor 2 (h=140), dead zone!
    QVERIFY(desktop.cropPhysical(QRect(380, 20, 1, 50)).isNull());
    QVERIFY(desktop.cropPhysical(QRect(2000, 2000, 50, 50)).isNull());
}

void ScreenshotCaptureTest::multiMonitorOverlaySnapsDragsPinsAndScrollsAcrossDisjointDpiScreens() {
    const auto prevBackend = UiKitPlatformRegistry::screenCaptureBackend();
    const auto restoreBackend = qScopeGuard([&] {
        UiKitPlatformRegistry::setScreenCaptureBackend(prevBackend);
    });

    const ScreenshotDesktop simDesktop = makeThreeMonitorDisjointPhysicalDesktop();
    auto fakeBackend = std::make_shared<FakeMultiMonitorCaptureBackend>(simDesktop);
    UiKitPlatformRegistry::setScreenCaptureBackend(fakeBackend);

    const QPoint pvOrigin = simDesktop.physicalGeometry.topLeft();
    const auto physToOverlayLocal = [&](QWidget* overlay, const QPoint& physPt) {
        const qreal dpr = std::max<qreal>(1.0, overlay->devicePixelRatioF());
        return QPoint(qRound(qreal(physPt.x() - pvOrigin.x()) / dpr),
                      qRound(qreal(physPt.y() - pvOrigin.y()) / dpr));
    };

    // Case A: FullScreen across 3 mixed-DPI monitors produces contiguous 840x250 physical desktop.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::FullScreen));
        QTRY_COMPARE(captured.count(), 1);
        const QImage fullImg = captured.at(0).at(0).value<QImage>();
        QCOMPARE(fullImg.size(), QSize(840, 250));
        QCOMPARE(fullImg.pixelColor(40, 20), QColor(0xFF, 0x00, 0xAA, 0xFF));       // Monitor 3
        QCOMPARE(fullImg.pixelColor(250 + 349, 40 + 50), QColor(0x12, 0xFE, 0xDC)); // Monitor 1 right seam
        QCOMPARE(fullImg.pixelColor(250 + 350, 40 + 50), QColor(0x20, 0xB8, 0x50)); // Monitor 2 left seam
        QCOMPARE(fullImg.pixelColor(250 + 400, 40 + 30), QColor(0xFF, 0xE0, 0x10)); // Monitor 2 marker
    }

    // Case B: Click-to-snap window on Monitor 2 (100% DPI) + Ctrl+T Pin coordinate handoff.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint localOnMon2Win = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mouseMove(overlay, localOnMon2Win);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, localOnMon2Win);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, localOnMon2Win);
        QTest::keyClick(overlay, Qt::Key_T, Qt::ControlModifier);

        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(1).value<ScreenshotAction>(), ScreenshotAction::Pin);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), QSize(140, 90));
        QCOMPARE(out.image.devicePixelRatio(), 1.0);
        QCOMPARE(out.image.pixelColor(10, 10), QColor(0xFF, 0xE0, 0x10, 0xFF)); // (390+10, 20+10) = (400, 30)
        QCOMPARE(out.windowTitle, QStringLiteral("SecondaryIDE"));
        QCOMPARE(out.selectionGlobalRect, QRect(390, 20, 140, 90));
    }

    // Case C: Wheel-up sub-element detection & snap on Monitor 2.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint localOnBtn = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mouseMove(overlay, localOnBtn);
        QWheelEvent wheelUp(QPointF(localOnBtn), overlay->mapToGlobal(localOnBtn),
                            QPoint(0, 0), QPoint(0, 120),
                            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(overlay, &wheelUp);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, localOnBtn);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, localOnBtn);
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), QSize(80, 40));
        QCOMPARE(out.windowTitle, QStringLiteral("RunButton"));
        QCOMPARE(out.selectionGlobalRect, QRect(410, 35, 80, 40));
    }

    // Case D: Click-to-snap window on negative staggered Monitor 3 (125% DPI).
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint localOnMon3Win = physToOverlayLocal(overlay, QPoint(-160, 25));
        QTest::mouseMove(overlay, localOnMon3Win);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, localOnMon3Win);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, localOnMon3Win);
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), QSize(150, 100));
        QCOMPARE(out.image.devicePixelRatio(), 1.25);
        QCOMPARE(out.windowTitle, QStringLiteral("LeftTerminal"));
        QCOMPARE(out.selectionGlobalRect, QRect(-230, -20, 120, 80));
    }

    // Case E: ScrollCaptureController default ROI grabber captures secondary Monitor 2 cleanly.
    {
        ScrollCaptureController scrollCtrl;
        scrollCtrl.setStitcher(std::make_unique<SingleFramePassThroughStitcher>());
        scrollCtrl.setWheelInjectorForTest([](const QPoint&, int) { return true; });
        ScrollCaptureOptions opts;
        opts.roiGlobalRect = QRect(380, 20, 100, 60);
        opts.driveMode = ScrollDriveMode::Manual;
        opts.showPreviewOverlay = false;
        opts.registerGlobalStopHotkeys = false;
        QSignalSpy completed(&scrollCtrl, &ScrollCaptureController::completed);

        QVERIFY(scrollCtrl.start(opts));
        scrollCtrl.stopAndFinish();
        QCOMPARE(completed.count(), 1);
        const QImage scrollImg = completed.at(0).at(0).value<QImage>();
        QCOMPARE(scrollImg.size(), QSize(100, 60));
        QCOMPARE(scrollImg.pixelColor(20, 10), QColor(0xFF, 0xE0, 0x10, 0xFF));
    }
}

namespace {

class FakeUnifiedWindowHandleBackend final : public janus::spi::IScreenCaptureBackend {
public:
    static constexpr uint64_t kTargetHwnd = 0x5678ABCDULL;
    static constexpr int      kShadowPad  = 16;

    explicit FakeUnifiedWindowHandleBackend(ScreenshotDesktop desktop)
        : m_desktop(std::move(desktop)) {}

    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle&) const override {
        janus::spi::WindowHitRect win;
        win.x = 390; win.y = 20; win.w = 140; win.h = 90; win.scale = 1.0;
        win.physX = 390; win.physY = 20; win.physW = 140; win.physH = 90;
        win.hasPhysicalBounds = true;
        win.nativeWindowId = kTargetHwnd;
        win.title = "UnoccludedIDE";
        win.ownerApp = "ide.exe";
        return {win};
    }

    bool uiElementAtPhysicalPoint(int32_t physX,
                                  int32_t physY,
                                  const janus::spi::NativeWindowHandle&,
                                  janus::spi::WindowHitRect& outRect) const override {
        if (QRect(410, 35, 80, 40).contains(QPoint(physX, physY))) {
            outRect.x = 410; outRect.y = 35; outRect.w = 80; outRect.h = 40;
            outRect.scale = 1.0;
            outRect.physX = 410; outRect.physY = 35; outRect.physW = 80; outRect.physH = 40;
            outRect.hasPhysicalBounds = true;
            outRect.nativeWindowId = kTargetHwnd;
            outRect.isSubElement = true;
            outRect.title = "ToolbarSubElement";
            outRect.ownerApp = "ide.exe";
            return true;
        }
        return false;
    }

    janus::spi::PixelBuffer captureWindow(uint64_t nativeWindowId,
                                          bool includeShadow,
                                          bool roundedCorners) override {
        ++captureWindowCalls;
        lastCapturedWindowId = nativeWindowId;
        lastIncludeShadow = includeShadow;
        lastRoundedCorners = roundedCorners;
        if (failCaptureWindow || nativeWindowId != kTargetHwnd)
            return {};

        const int pad = includeShadow ? kShadowPad : 0;
        QImage out(QSize(140 + pad * 2, 90 + pad * 2), QImage::Format_RGBA8888);
        out.fill(Qt::transparent);
        for (int y = 0; y < 90; ++y) {
            for (int x = 0; x < 140; ++x) {
                // Distinct unoccluded window pixel color (#1464DC) vs desktop snapshot (#20B850)
                out.setPixelColor(pad + x, pad + y, QColor(0x14, 0x64, 0xDC, 0xFF));
            }
        }
        if (roundedCorners) {
            out.setPixelColor(pad, pad, Qt::transparent);
            out.setPixelColor(pad + 139, pad, Qt::transparent);
            out.setPixelColor(pad, pad + 89, Qt::transparent);
            out.setPixelColor(pad + 139, pad + 89, Qt::transparent);
        }
        if (includeShadow && pad >= 4) {
            out.setPixelColor(pad - 3, pad + 45, QColor(0, 0, 0, 84));
        }
        return makeRgbaSpiBuffer(out);
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        std::vector<janus::spi::CapturedDisplayFrame> out;
        for (const auto& f : m_desktop.frames) {
            janus::spi::CapturedDisplayFrame cf;
            cf.x = f.geometry.x();
            cf.y = f.geometry.y();
            cf.w = f.geometry.width();
            cf.h = f.geometry.height();
            cf.dpr = f.devicePixelRatio;
            cf.name = f.name.toStdString();
            cf.pixels = makeRgbaSpiBuffer(f.image);
            cf.physX = f.physicalGeometry.x();
            cf.physY = f.physicalGeometry.y();
            cf.physW = f.physicalGeometry.width();
            cf.physH = f.physicalGeometry.height();
            cf.hasPhysicalBounds = true;
            out.push_back(std::move(cf));
        }
        return out;
    }

    int      captureWindowCalls = 0;
    uint64_t lastCapturedWindowId = 0;
    bool     lastIncludeShadow = false;
    bool     lastRoundedCorners = false;
    bool     failCaptureWindow = false;

private:
    ScreenshotDesktop m_desktop;
};

}  // namespace

void ScreenshotCaptureTest::unifiedClickSnappedWindowSupportsToggleHandleCaptureAndInvalidatesOnResizeOrMove() {
    const auto prevBackend = UiKitPlatformRegistry::screenCaptureBackend();
    const auto restoreBackend = qScopeGuard([&] {
        UiKitPlatformRegistry::setScreenCaptureBackend(prevBackend);
    });

    const ScreenshotDesktop simDesktop = makeThreeMonitorDisjointPhysicalDesktop();
    auto backend = std::make_shared<FakeUnifiedWindowHandleBackend>(simDesktop);
    UiKitPlatformRegistry::setScreenCaptureBackend(backend);

    const QPoint pvOrigin = simDesktop.physicalGeometry.topLeft();
    const auto physToOverlayLocal = [&](QWidget* overlay, const QPoint& physPt) {
        const qreal dpr = std::max<qreal>(1.0, overlay->devicePixelRatioF());
        return QPoint(qRound(qreal(physPt.x() - pvOrigin.x()) / dpr),
                      qRound(qreal(physPt.y() - pvOrigin.y()) / dpr));
    };

    // 1. Single-click snap top-level window + inline vector annotation + Enter:
    //    captures via nativeWindowId with RGBA transparent rounded corners & drop shadow,
    //    and shifts inline vector annotations by shadow padding so coordinates match 1:1.
    {
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        ScreenshotCaptureOptions opts;
        opts.mode = ScreenshotMode::Region;
        opts.windowIncludeShadow = true;
        opts.windowRoundedCorners = true;
        QVERIFY(capture.beginWithOptions(opts));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint winClickPt = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mouseMove(overlay, winClickPt);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);

        auto* winShadowBtn = overlay->findChild<QToolButton*>(QStringLiteral("inlineWindowShadowBtn"));
        QVERIFY(winShadowBtn != nullptr);
        QVERIFY(!winShadowBtn->isHidden());
        QVERIFY(winShadowBtn->isChecked());

        // Draw an inline solid rectangle inside the snapped window at window-local (20, 20)..(60, 50).
        QTest::keyClick(overlay, Qt::Key_R);
        const QPoint annP1 = physToOverlayLocal(overlay, QPoint(390 + 20, 20 + 20));
        const QPoint annP2 = physToOverlayLocal(overlay, QPoint(390 + 60, 20 + 50));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, annP1);
        QTest::mouseMove(overlay, annP2);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, annP2);
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 1);
        QCOMPARE(backend->lastCapturedWindowId, FakeUnifiedWindowHandleBackend::kTargetHwnd);
        QVERIFY(backend->lastIncludeShadow);
        QVERIFY(backend->lastRoundedCorners);

        const auto& out = capture.lastOutcome();
        const int pad = FakeUnifiedWindowHandleBackend::kShadowPad;
        QCOMPARE(out.rawBaseImage.size(), QSize(140 + pad * 2, 90 + pad * 2));
        QVERIFY(out.hasAlpha);
        QCOMPARE(out.rawBaseImage.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(out.rawBaseImage.pixelColor(pad, pad).alpha(), 0); // rounded window corner
        QCOMPARE(out.rawBaseImage.pixelColor(pad + 5, pad + 5), QColor(0x14, 0x64, 0xDC, 0xFF));
        // Annotation vertex (20, 20) inside window must land at (pad + 20, pad + 20) on shadowed image!
        QVERIFY(out.image.pixelColor(pad + 20, pad + 20) != QColor(0x14, 0x64, 0xDC, 0xFF));
        QCOMPARE(VectorAnnotationDoc::compositeBaseWithJson(out.rawBaseImage, out.annotationJson),
                 out.image);
        QCOMPARE(out.selectionGlobalRect, QRect(390 - pad, 20 - pad, 140 + pad * 2, 90 + pad * 2));
    }

    // 2. Pressing 'S' toggles OFF independent window handle + shadow capture (falls back to flat desktop crop);
    //    typing 's' inside inline text editor must NOT toggle the window shadow state.
    {
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint winClickPt = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);

        auto* winShadowBtn = overlay->findChild<QToolButton*>(QStringLiteral("inlineWindowShadowBtn"));
        QVERIFY(winShadowBtn && !winShadowBtn->isHidden() && winShadowBtn->isChecked());

        // Open inline text editor and type 's' — must NOT flip winShadowBtn!
        QTest::keyClick(overlay, Qt::Key_T);
        QTest::mouseClick(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        auto* textEdit = overlay->findChild<QLineEdit*>(QStringLiteral("overlayInlineTextEdit"));
        QVERIFY(textEdit && textEdit->isVisible());
        QTest::keyClicks(textEdit, QStringLiteral("status"));
        QTest::keyClick(textEdit, Qt::Key_Escape);
        QVERIFY(!textEdit->isVisible());
        QVERIFY(winShadowBtn->isChecked());

        // Exit text tool back to pointer ('V'), then press 'S' to toggle OFF window handle capture.
        QTest::keyClick(overlay, Qt::Key_V);
        QTest::keyClick(overlay, Qt::Key_S);
        QVERIFY(!winShadowBtn->isChecked());

        // Toggle back ON via toolbar button, then OFF again via 'S' key.
        winShadowBtn->click();
        QVERIFY(winShadowBtn->isChecked());
        QTest::keyClick(overlay, Qt::Key_S);
        QVERIFY(!winShadowBtn->isChecked());

        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(captured.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 0);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), QSize(140, 90));
        QCOMPARE(out.image.pixelColor(5, 5), QColor(0x20, 0xB8, 0x50, 0xFF)); // flat desktop snapshot
    }

    // 3. Negative path A: Manually resizing (Shift+Right) or moving selection after snapping
    //    immediately invalidates window handle capture and hides inlineWindowShadowBtn.
    {
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint winClickPt = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        auto* winShadowBtn = overlay->findChild<QToolButton*>(QStringLiteral("inlineWindowShadowBtn"));
        QVERIFY(winShadowBtn && !winShadowBtn->isHidden());

        QTest::keyClick(overlay, Qt::Key_Right, Qt::ShiftModifier);
        QVERIFY(winShadowBtn->isHidden());
        QTest::keyClick(overlay, Qt::Key_S); // must be inert once manually resized
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 0);
        QCOMPARE(capture.lastOutcome().image.size(), QSize(141, 90));
    }

    // 4. Negative path B: Manual drag selection & wheel-up UI sub-element snap keep window handle toggle hidden.
    {
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        // Drag region inside the window
        const QPoint p1 = physToOverlayLocal(overlay, QPoint(400, 30));
        const QPoint p2 = physToOverlayLocal(overlay, QPoint(460, 70));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, p1);
        QTest::mouseMove(overlay, p2);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, p2);
        auto* winShadowBtn = overlay->findChild<QToolButton*>(QStringLiteral("inlineWindowShadowBtn"));
        QVERIFY(winShadowBtn && winShadowBtn->isHidden());

        // Right-click resets to Idle; wheel-up selects UI sub-element -> still hidden!
        QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, p1);
        const QPoint subPt = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mouseMove(overlay, subPt);
        QWheelEvent wheelUp(QPointF(subPt), overlay->mapToGlobal(subPt),
                            QPoint(0, 0), QPoint(0, 120),
                            Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(overlay, &wheelUp);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, subPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, subPt);
        QVERIFY(winShadowBtn->isHidden());
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 0);
        QCOMPARE(capture.lastOutcome().image.size(), QSize(80, 40));
    }

    // 5. Negative path C: Window destroyed/minimized before confirm (captureWindow returns empty)
    //    gracefully falls back to frozen desktop crop without mis-shifting inline annotations.
    {
        backend->captureWindowCalls = 0;
        backend->failCaptureWindow = true;
        const auto resetFail = qScopeGuard([&] { backend->failCaptureWindow = false; });

        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);
        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint winClickPt = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 1);
        QCOMPARE(capture.lastOutcome().image.size(), QSize(140, 90));
        QCOMPARE(capture.lastOutcome().selectionGlobalRect, QRect(390, 20, 140, 90));
    }
}

namespace {

class FakeOccludedAndOffscreenWindowBackend final : public janus::spi::IScreenCaptureBackend {
public:
    static constexpr uint64_t kOccludedHwnd  = 0x5678ABCDULL;
    static constexpr uint64_t kOffscreenHwnd = 0x9ABC1234ULL;
    static constexpr int      kShadowPad     = 16;

    explicit FakeOccludedAndOffscreenWindowBackend(ScreenshotDesktop desktop)
        : m_desktop(std::move(desktop)) {}

    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle&) const override {
        // 1. On-screen window on Monitor 2 (occluded by green #20B850 in m_desktop snapshot)
        janus::spi::WindowHitRect w1;
        w1.x = 390; w1.y = 20; w1.w = 140; w1.h = 90; w1.scale = 1.0;
        w1.physX = 390; w1.physY = 20; w1.physW = 140; w1.physH = 90;
        w1.hasPhysicalBounds = true;
        w1.nativeWindowId = kOccludedHwnd;
        w1.title = "OccludedEditor";
        w1.ownerApp = "editor.exe";

        // 2. Partially off-screen window on Monitor 3 (monitor phys [-250..0, -40..110)):
        //    extends 40 px off the left edge of the virtual desktop (-290..-140, width 150, visible 110).
        janus::spi::WindowHitRect w2;
        w2.x = -282; w2.y = -12; w2.w = 120; w2.h = 80; w2.scale = 1.25;
        w2.physX = -290; w2.physY = -15; w2.physW = 150; w2.physH = 100;
        w2.hasPhysicalBounds = true;
        w2.nativeWindowId = kOffscreenHwnd;
        w2.title = "PartiallyOffscreenNotes";
        w2.ownerApp = "notes.exe";
        return {w1, w2};
    }

    janus::spi::PixelBuffer captureWindow(uint64_t nativeWindowId,
                                          bool includeShadow,
                                          bool roundedCorners) override {
        ++captureWindowCalls;
        const int pad = includeShadow ? kShadowPad : 0;
        const QSize bodySize = (nativeWindowId == kOffscreenHwnd)
            ? QSize(150, 100)
            : ((nativeWindowId == kOccludedHwnd) ? QSize(140, 90) : QSize());
        if (bodySize.isEmpty())
            return {};

        QImage out(QSize(bodySize.width() + pad * 2, bodySize.height() + pad * 2),
                   QImage::Format_RGBA8888);
        out.fill(Qt::transparent);
        const QColor bodyColor = (nativeWindowId == kOffscreenHwnd)
            ? QColor(0x58, 0x3C, 0xB4, 0xFF)
            : QColor(0x14, 0x64, 0xDC, 0xFF);
        for (int y = 0; y < bodySize.height(); ++y) {
            for (int x = 0; x < bodySize.width(); ++x) {
                out.setPixelColor(pad + x, pad + y, bodyColor);
            }
        }
        if (roundedCorners) {
            out.setPixelColor(pad, pad, Qt::transparent);
            out.setPixelColor(pad + bodySize.width() - 1, pad, Qt::transparent);
        }
        return makeRgbaSpiBuffer(out);
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }

    int captureWindowCalls = 0;

private:
    ScreenshotDesktop m_desktop;
};

class ColorProbeOcrService final : public janus::plugin::IOcrService {
public:
    QVector<janus::plugin::OcrLanguageInfo> availableLanguages() const override {
        return {{QStringLiteral("en-US"), QStringLiteral("English")}};
    }

    janus::plugin::OcrServiceResult recognize(const QImage& image,
                                              const QString&,
                                              const std::atomic_bool*) const override {
        janus::plugin::OcrServiceResult res;
        if (image.isNull() || image.width() <= 30 || image.height() <= 30) {
            res.error = QStringLiteral("image too small");
            return res;
        }
        const QColor px = image.pixelColor(30, 30);
        const QString detected = (px == QColor(0x14, 0x64, 0xDC, 0xFF))
            ? QStringLiteral("UNOCCLUDED_WINDOW_TEXT")
            : QStringLiteral("OCCLUDING_DESKTOP_TEXT");
        res.text = detected;
        res.lines.push_back({detected, QRectF(8, 8, 80, 20), {}});
        return res;
    }
};

}  // namespace

void ScreenshotCaptureTest::occludedAndPartiallyOffScreenSnappedWindowAlignsOcrAndShadowCoordinates() {
    const auto prevBackend = UiKitPlatformRegistry::screenCaptureBackend();
    const auto restoreBackend = qScopeGuard([&] {
        UiKitPlatformRegistry::setScreenCaptureBackend(prevBackend);
    });

    const ScreenshotDesktop simDesktop = makeThreeMonitorDisjointPhysicalDesktop();
    auto backend = std::make_shared<FakeOccludedAndOffscreenWindowBackend>(simDesktop);
    UiKitPlatformRegistry::setScreenCaptureBackend(backend);

    const QPoint pvOrigin = simDesktop.physicalGeometry.topLeft();
    const auto physToOverlayLocal = [&](QWidget* overlay, const QPoint& physPt) {
        const qreal dpr = std::max<qreal>(1.0, overlay->devicePixelRatioF());
        return QPoint(qRound(qreal(physPt.x() - pvOrigin.x()) / dpr),
                      qRound(qreal(physPt.y() - pvOrigin.y()) / dpr));
    };

    // 1. Snapping an occluded top-level window with 'S' ON + inline OCR (Ctrl+O) reads the
    //    UNOCCLUDED window pixels (not the occluding desktop!), updates live when toggling 'S'
    //    OFF/ON, and reuses the prefetched window capture on Enter without double-capturing.
    {
        backend->captureWindowCalls = 0;
        janus::plugin::ServiceLocator services;
        ColorProbeOcrService ocrProbe;
        services.registerService<janus::plugin::IOcrService>(&ocrProbe);

        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        capture.setGrabberForTest([&] { return simDesktop; });
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);

        ScreenshotCaptureOptions opts;
        opts.mode = ScreenshotMode::Region;
        opts.windowIncludeShadow = true;
        opts.windowRoundedCorners = true;
        opts.services = &services;
        QVERIFY(capture.beginWithOptions(opts));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        const QPoint winClickPt = physToOverlayLocal(overlay, QPoint(430, 50));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, winClickPt);

        // Trigger inline OCR (Ctrl+O) while 'S' is ON -> must recognize unoccluded window text!
        QTest::keyClick(overlay, Qt::Key_O, Qt::ControlModifier);
        QGuiApplication::clipboard()->clear();
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                QTest::keyClick(overlay, Qt::Key_A, Qt::ControlModifier);
                return QGuiApplication::clipboard()->text() == QStringLiteral("UNOCCLUDED_WINDOW_TEXT");
            }(),
            3000);
        QCOMPARE(backend->captureWindowCalls, 1);

        // Toggling 'S' OFF switches OCR to flat desktop WYSIWYG crop; toggling 'S' ON restores unoccluded text.
        QTest::keyClick(overlay, Qt::Key_S);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                QTest::keyClick(overlay, Qt::Key_A, Qt::ControlModifier);
                return QGuiApplication::clipboard()->text() == QStringLiteral("OCCLUDING_DESKTOP_TEXT");
            }(),
            3000);
        QTest::keyClick(overlay, Qt::Key_S);
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                QTest::keyClick(overlay, Qt::Key_A, Qt::ControlModifier);
                return QGuiApplication::clipboard()->text() == QStringLiteral("UNOCCLUDED_WINDOW_TEXT");
            }(),
            3000);

        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(captured.count(), 1);
        // Prefetched window capture is reused on confirm (still only 1 native captureWindow call!).
        QCOMPARE(backend->captureWindowCalls, 1);
        QCOMPARE(capture.lastOutcome().ocrText, QStringLiteral("UNOCCLUDED_WINDOW_TEXT"));
        QCOMPARE(capture.lastOutcome().rawBaseImage.size(), QSize(140 + 32, 90 + 32));
    }

    // 2. Partially off-screen snapped window (40 px pushed off left edge of virtual desktop):
    //    inline annotation drawn at visible selection-local (20, 20) MUST shift by
    //    clipOffset (40, 0) + shadowPad (16, 16) = (56, 16) to land at (76, 36) on full window!
    {
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        capture.setGrabberForTest([&] { return simDesktop; });
        QSignalSpy captured(&capture, &ScreenshotCapture::captured);

        ScreenshotCaptureOptions opts;
        opts.mode = ScreenshotMode::Region;
        opts.windowIncludeShadow = true;
        opts.windowRoundedCorners = true;
        QVERIFY(capture.beginWithOptions(opts));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QVERIFY(overlay);

        // Visible portion of kOffscreenHwnd on Monitor 3 is physical [-250..-140, -15..85) (110 x 100).
        const QPoint offWinClickPt = physToOverlayLocal(overlay, QPoint(-200, 25));
        QTest::mouseMove(overlay, offWinClickPt);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, offWinClickPt);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, offWinClickPt);

        // Draw inline rectangle starting at visible selection-local (20, 20) -> physical (-230, 5)
        QTest::keyClick(overlay, Qt::Key_R);
        const QPoint annP1 = physToOverlayLocal(overlay, QPoint(-250 + 20, -15 + 20));
        const QPoint annP2 = physToOverlayLocal(overlay, QPoint(-250 + 60, -15 + 60));
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, annP1);
        QTest::mouseMove(overlay, annP2);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, annP2);
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(captured.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 1);
        const auto& out = capture.lastOutcome();
        const int pad = FakeOccludedAndOffscreenWindowBackend::kShadowPad;
        QCOMPARE(out.rawBaseImage.size(), QSize(150 + pad * 2, 100 + pad * 2));

        // True vertex inside full shadowed window = (pad + 40 + 20, pad + 20) = (76, 36);
        // pixel (56, 36) (the buggy symmetric-center offset without clipOffset) must remain untouched body color!
        const QColor bodyColor(0x58, 0x3C, 0xB4, 0xFF);
        QCOMPARE(out.image.pixelColor(pad + 20 + 20 - 8, pad + 20), bodyColor);
        QVERIFY(out.image.pixelColor(pad + 40 + 20, pad + 20) != bodyColor);
        QCOMPARE(VectorAnnotationDoc::compositeBaseWithJson(out.rawBaseImage, out.annotationJson),
                 out.image);
    }
}

#ifdef Q_OS_WIN
namespace {

LRESULT CALLBACK solidMagentaWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        HBRUSH br = CreateSolidBrush(RGB(255, 0, 255));
        FillRect(hdc, &rc, br);
        DeleteObject(br);
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        HBRUSH br = CreateSolidBrush(RGB(255, 0, 255));
        FillRect(hdc, &ps.rcPaint, br);
        DeleteObject(br);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

HWND createTopmostMagentaProbeWindow(int x, int y, int w, int h) {
    static bool registered = false;
    static const wchar_t* kCls = L"JanusWgcFreshFrameProbeWnd";
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = solidMagentaWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kCls;
        RegisterClassExW(&wc);
        registered = true;
    }
    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kCls, L"JanusWgcProbe",
        WS_POPUP,
        x, y, w, h,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (hwnd) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        DwmFlush();
    }
    return hwnd;
}

}  // namespace

// Probe P4 (F-C1 empirical verification): After Shot #1 warms the cached WGC monitor session,
// popping up a bright #FF00FF topmost window and immediately capturing Shot #2 MUST return
// the fresh post-mutation frame (not a stale pre-mutation frame from an unreset frameEvent).
void ScreenshotCaptureTest::wgcWarmSessionCapturesFreshPostMutationDesktopFrame() {
    janus::uikit::platform::WgcCaptureEngineWin engine;
    const HMONITOR hmon = MonitorFromPoint(POINT{100, 100}, MONITOR_DEFAULTTOPRIMARY);
    if (!hmon)
        QSKIP("No primary HMONITOR available.");

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hmon, &mi))
        QSKIP("GetMonitorInfoW failed.");

    QElapsedTimer timer;
    timer.start();
    const auto first = engine.captureMonitor(reinterpret_cast<uintptr_t>(hmon));
    const double coldMs = timer.nsecsElapsed() / 1.0e6;
    if (first.empty())
        QSKIP("WGC/DXGI desktop capture unavailable in headless/non-interactive session.");

    // Wait 120 ms so at least several VSync FrameArrived signals hit the warm pool while idle.
    QTest::qSleep(120);

    const int probeX = mi.rcMonitor.left + 140;
    const int probeY = mi.rcMonitor.top + 140;
    const int probeW = 220;
    const int probeH = 220;
    HWND probeHwnd = createTopmostMagentaProbeWindow(probeX, probeY, probeW, probeH);
    QVERIFY(probeHwnd != nullptr);
    const auto destroyProbe = qScopeGuard([&] {
        if (probeHwnd)
            DestroyWindow(probeHwnd);
    });

    // Ensure DWM has composited the bright #FF00FF window onto the desktop surface.
    DwmFlush();
    QTest::qSleep(55);
    DwmFlush();

    timer.restart();
    const auto second = engine.captureMonitor(reinterpret_cast<uintptr_t>(hmon));
    const double warmMs = timer.nsecsElapsed() / 1.0e6;
    QVERIFY(!second.empty());
    QCOMPARE(second.width, first.width);
    QCOMPARE(second.height, first.height);

    const int sampleX = 140 + probeW / 2;
    const int sampleY = 140 + probeH / 2;
    QVERIFY(sampleX >= 0 && sampleX < int(second.width));
    QVERIFY(sampleY >= 0 && sampleY < int(second.height));
    const uint8_t* px = second.bytes.data()
                      + static_cast<size_t>(sampleY) * second.strideBytes
                      + static_cast<size_t>(sampleX) * 4u;
    const int r = px[0];
    const int g = px[1];
    const int b = px[2];

    qInfo().noquote()
        << QStringLiteral("[WgcFreshFrameProbe P4] cold=%1 ms | warm=%2 ms | sampled RGB=(%3,%4,%5)")
               .arg(coldMs, 0, 'f', 2)
               .arg(warmMs, 0, 'f', 2)
               .arg(r).arg(g).arg(b);

    QVERIFY2(r >= 220 && g <= 35 && b >= 220,
             qPrintable(QStringLiteral("Stale WGC frame detected! Expected #FF00FF magenta, got RGB=(%1,%2,%3)")
                            .arg(r).arg(g).arg(b)));

    engine.releaseIdleResources();
    QCOMPARE(engine.idleElapsedMs(), UINT64_MAX);
}

void ScreenshotCaptureTest::wgcCloseActiveSessionsAndPreciseIdleTimerPreventBorderLeak() {
    janus::uikit::platform::WgcCaptureEngineWin engine;
    const HMONITOR hmon = MonitorFromPoint(POINT{100, 100}, MONITOR_DEFAULTTOPRIMARY);
    if (!hmon)
        QSKIP("No primary HMONITOR available.");

    const auto shot = engine.captureMonitor(reinterpret_cast<uintptr_t>(hmon));
    if (shot.empty())
        QSKIP("WGC/DXGI desktop capture unavailable in headless/non-interactive session.");

    QVERIFY(engine.hasCachedDevice());
    // closeActiveSessions() must immediately drop all live GraphicsCaptureSession instances to 0
    // (guaranteeing zero DWM yellow recording border) while keeping ID3D11Device warm for fast re-entry.
    engine.closeActiveSessions();
    QCOMPARE(engine.activeMonitorSessionCount(), size_t(0));
    QVERIFY(engine.hasCachedDevice());

    engine.releaseIdleResources();
    QCOMPARE(engine.activeMonitorSessionCount(), size_t(0));
    QVERIFY(!engine.hasCachedDevice());
    QCOMPARE(engine.idleElapsedMs(), UINT64_MAX);

    // Negative / regression test for Qt::CoarseTimer early-fire leak:
    // Force a short 90 ms idle window, touch Win32ScreenCaptureBackend again at t=55 ms so the first
    // scheduled timer fires early relative to the second touch (elapsed < 90 ms), and verify that the
    // backend reschedules cleanly and releases idle resources instead of leaking forever.
    const bool hadIdleEnv = qEnvironmentVariableIsSet("JANUS_TEST_WGC_IDLE_RELEASE_MS");
    const QByteArray prevIdleEnv = qgetenv("JANUS_TEST_WGC_IDLE_RELEASE_MS");
    const auto restoreIdleEnv = qScopeGuard([&] {
        if (hadIdleEnv) qputenv("JANUS_TEST_WGC_IDLE_RELEASE_MS", prevIdleEnv);
        else qunsetenv("JANUS_TEST_WGC_IDLE_RELEASE_MS");
    });
    qputenv("JANUS_TEST_WGC_IDLE_RELEASE_MS", "90");

    UiKitPlatformRegistry::initializeDefaults();
    auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    QVERIFY(backend != nullptr);
    QVERIFY(!backend->captureAllDisplays().empty());
    backend->releaseCaptureSession();
    QTest::qWait(55);
    // Second capture resets lastTouchTickMs while the first 140 ms timer is already armed in flight.
    QVERIFY(!backend->captureAllDisplays().empty());
    backend->releaseCaptureSession();
    // Wait past the rescheduled precise idle timeout and verify subsequent capture still succeeds cleanly.
    QTest::qWait(220);
    QVERIFY(!backend->captureAllDisplays().empty());
    backend->releaseCaptureSession();
}

void ScreenshotCaptureTest::hungWindowSubprocessHelper() {
    const QString readyFile = qEnvironmentVariable("JANUS_HUNG_HELPER_READY_FILE");
    if (readyFile.isEmpty())
        return;

    HWND hwnd = createTopmostMagentaProbeWindow(180, 180, 200, 200);
    if (!hwnd)
        return;

    {
        QFile f(readyFile);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(QByteArray::number(static_cast<qulonglong>(reinterpret_cast<uintptr_t>(hwnd))));
            f.flush();
        }
    }
    // Intentionally freeze without pumping the Win32 message queue to simulate a hung target app.
    Sleep(1400);
    DestroyWindow(hwnd);
}

// Probe P3: A genuinely hung foreign-PID topmost window MUST trip the 40 ms SendMessageTimeoutW
// responsiveness fuse + 2000 ms blacklist without stalling hover queries or ~UiElementDetectorWin().
void ScreenshotCaptureTest::uiElementDetectorAbortsHungForeignWindowWithinBudget() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString readyPath = tmp.filePath(QStringLiteral("hung_ready.txt"));

    QProcess helper;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("JANUS_HUNG_HELPER_READY_FILE"), readyPath);
    helper.setProcessEnvironment(env);
    helper.start(QCoreApplication::applicationFilePath(),
                 {QStringLiteral("--suite"), QStringLiteral("ScreenshotCapture"),
                  QStringLiteral("hungWindowSubprocessHelper")});
    QVERIFY(helper.waitForStarted(3000));
    const auto reapHelper = qScopeGuard([&] {
        if (helper.state() != QProcess::NotRunning) {
            helper.kill();
            helper.waitForFinished(2000);
        }
    });

    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(readyPath) && QFile(readyPath).size() > 0, 3000);
    QTest::qSleep(50); // Ensure helper has entered Sleep(1400) message-queue freeze.

    QElapsedTimer timer;
    timer.start();
    {
        janus::uikit::platform::UiElementDetectorWin detector;
        for (int i = 0; i < 5; ++i) {
            janus::uikit::platform::NativeElementRectWin out{};
            const bool hit = detector.queryElementAtPhysicalPoint(260, 260, 0, 35, out);
            QVERIFY(!hit);
        }
    } // ~UiElementDetectorWin() joins COM worker thread here while foreign window is still hung!
    const double totalMs = timer.nsecsElapsed() / 1.0e6;
    qInfo().noquote() << QStringLiteral("[UiElementHungProbe P3] 5 probes + destructor join = %1 ms")
                             .arg(totalMs, 0, 'f', 2);
    QVERIFY2(totalMs < 260.0,
             qPrintable(QStringLiteral("Hung window probe stalled for %1 ms (budget < 260 ms)").arg(totalMs)));
}

void ScreenshotCaptureTest::ownerHideSuppressesDwmWhiteFadeGhostInRealCapture() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        QSKIP("Requires interactive Windows DWM session.");

    UiKitPlatformRegistry::initializeDefaults();
    auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend || backend->captureAllDisplays().empty())
        QSKIP("WGC/DXGI desktop capture unavailable in headless session.");

    QScreen* primary = QGuiApplication::primaryScreen();
    QVERIFY(primary != nullptr);
    const QRect scrLog = primary->geometry();
    const QRect boxLog(scrLog.left() + 140, scrLog.top() + 140, 340, 260);

    // Bottom reference window: solid dark navy (20, 35, 60), topmost so no IDE/terminal covers it.
    QWidget darkBackdrop;
    darkBackdrop.setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    darkBackdrop.setAutoFillBackground(true);
    {
        QPalette pal = darkBackdrop.palette();
        pal.setColor(QPalette::Window, QColor(20, 35, 60));
        darkBackdrop.setPalette(pal);
    }
    darkBackdrop.setGeometry(boxLog);
    darkBackdrop.show();
    QVERIFY(QTest::qWaitForWindowExposed(&darkBackdrop));

    // Top owner window: standard decorated Win32 top-level window (subject to Win10/11 DWM ~200 ms
    // fade-out transition unless DWMWA_TRANSITIONS_FORCEDISABLED is applied) filled with pure white.
    QWidget whiteOwner;
    whiteOwner.setWindowFlags(Qt::Window | Qt::WindowStaysOnTopHint);
    whiteOwner.setAutoFillBackground(true);
    {
        QPalette pal = whiteOwner.palette();
        pal.setColor(QPalette::Window, QColor(255, 255, 255));
        whiteOwner.setPalette(pal);
    }
    whiteOwner.setGeometry(boxLog);
    whiteOwner.show();
    whiteOwner.raise();
    QVERIFY(QTest::qWaitForWindowExposed(&whiteOwner));

    DwmFlush();
    QTest::qWait(60);
    DwmFlush();

    // Warm the real capture backend while whiteOwner is visible on screen (reproducing clicking "截图"
    // inside a visible JanusPic MainWindow with a warm WGC frame pool).
    QVERIFY(!backend->captureAllDisplays().empty());

    ScreenshotCapture capture(&whiteOwner);
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);
    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QTRY_COMPARE_WITH_TIMEOUT(captured.count(), 1, 3000);
    QCOMPARE(failed.count(), 0);
    QVERIFY(whiteOwner.isVisible()); // Owner restored cleanly after capture!

    // Sample the captured full-screen image at the center of boxLog: must be dark navy (20, 35, 60),
    // NOT washed out by a semi-transparent white DWM fade ghost of whiteOwner!
    const QImage shot = captured.at(0).at(0).value<QImage>();
    QVERIFY(!shot.isNull());
    const qreal dpr = std::max<qreal>(1.0, primary->devicePixelRatio());
    const QPoint centerLog = boxLog.center() - scrLog.topLeft();
    const QPoint samplePx(std::clamp(qRound(centerLog.x() * dpr), 0, shot.width() - 1),
                          std::clamp(qRound(centerLog.y() * dpr), 0, shot.height() - 1));
    const QColor c = shot.pixelColor(samplePx);
    qInfo().noquote() << QStringLiteral("[DwmOwnerHideGhostProbe] sampled RGB=(%1,%2,%3) at (%4,%5)")
                             .arg(c.red()).arg(c.green()).arg(c.blue())
                             .arg(samplePx.x()).arg(samplePx.y());
    QVERIFY2(c.red() < 55 && c.green() < 75 && c.blue() < 105,
             qPrintable(QStringLiteral("White owner window leaked DWM fade ghost RGB=(%1,%2,%3)")
                            .arg(c.red()).arg(c.green()).arg(c.blue())));

    // Negative / cancel recovery path: starting Region capture and cancelling with Esc also restores
    // whiteOwner visibility and leaves DWM transitions re-enabled.
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QVERIFY(capture.begin(ScreenshotMode::Region));
    QTRY_VERIFY_WITH_TIMEOUT(captureOverlay() != nullptr, 3000);
    QTest::keyClick(captureOverlay(), Qt::Key_Escape);
    QTRY_COMPARE(cancelled.count(), 1);
    QVERIFY(whiteOwner.isVisible());
}
#endif

#ifdef Q_OS_MACOS
void ScreenshotCaptureTest::nativeScreenCaptureSmokeDoesNotCrash() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);

    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QTRY_VERIFY_WITH_TIMEOUT(
        captured.count() + failed.count() + cancelled.count() >= 1, 3000);
    QVERIFY(!capture.isActive());
}

void ScreenshotCaptureTest::permissionDeniedEnvBlocksCapture() {
    const bool hadEnv = qEnvironmentVariableIsSet("JANUS_TEST_SCREEN_CAPTURE_DENIED");
    const QByteArray prevEnv = qgetenv("JANUS_TEST_SCREEN_CAPTURE_DENIED");
    const auto restoreEnv = qScopeGuard([&] {
        if (hadEnv) qputenv("JANUS_TEST_SCREEN_CAPTURE_DENIED", prevEnv);
        else qunsetenv("JANUS_TEST_SCREEN_CAPTURE_DENIED");
    });

    qputenv("JANUS_TEST_SCREEN_CAPTURE_DENIED", "1");
    UiKitPlatformRegistry::initializeDefaults();
    auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    QVERIFY(backend);
    QVERIFY(backend->requiresUserPermissionGrant());
    QVERIFY(!backend->hasCapturePermission());
    QVERIFY(backend->captureAllDisplays().empty());
    QVERIFY(backend->captureDisplayOrPortal(true).empty());

    QWidget owner;
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QTRY_COMPARE(failed.count(), 1);
    QCOMPARE(captured.count(), 0);
}
#endif

void ScreenshotCaptureTest::enterAndDoubleClickCopyDoneWhileViewerBtnEmitsOpenInViewer() {
    // 1. Enter on adjusted selection -> ScreenshotAction::Copy
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        capture.setGrabberForTest([] { return solidDesktop(QSize(120, 90)); });
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);

        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        QTest::mouseMove(overlay, QPoint(70, 55));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(70, 55));
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(1).value<ScreenshotAction>(), ScreenshotAction::Copy);
        QCOMPARE(capture.lastOutcome().action, ScreenshotAction::Copy);
    }

    // 2. Double-click inside adjusted selection -> ScreenshotAction::Copy
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        capture.setGrabberForTest([] { return solidDesktop(QSize(120, 90)); });
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);

        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        QTest::mouseMove(overlay, QPoint(70, 55));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(70, 55));
        QTest::mouseDClick(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(40, 32));

        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(1).value<ScreenshotAction>(), ScreenshotAction::Copy);
        QCOMPARE(capture.lastOutcome().action, ScreenshotAction::Copy);
    }

    // 3. Clicking "在看图器中打开" (inlineViewerBtn) -> ScreenshotAction::OpenInViewer
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        capture.setGrabberForTest([] { return solidDesktop(QSize(160, 120)); });
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);

        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QWidget* overlay = captureOverlay();
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(15, 15));
        QTest::mouseMove(overlay, QPoint(115, 90));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(115, 90));

        auto* viewerBtn = overlay->findChild<QToolButton*>(QStringLiteral("inlineViewerBtn"));
        QVERIFY(viewerBtn != nullptr && viewerBtn->isVisible());
        viewerBtn->click();

        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(1).value<ScreenshotAction>(), ScreenshotAction::OpenInViewer);
        QCOMPARE(capture.lastOutcome().action, ScreenshotAction::OpenInViewer);
    }
}

namespace {

class SessionTrackingCaptureBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }
    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle&) const override {
        return {};
    }
    janus::spi::PixelBuffer captureDisplayOrPortal(bool) override {
        ++liveSessions;
        QImage img(QSize(120, 90), QImage::Format_RGBA8888);
        img.fill(QColor(32, 88, 168, 255));
        return makeRgbaSpiBuffer(img);
    }
    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        ++liveSessions;
        QImage img(QSize(120, 90), QImage::Format_RGBA8888);
        img.fill(QColor(32, 88, 168, 255));
        janus::spi::CapturedDisplayFrame f;
        f.x = 0;
        f.y = 0;
        f.w = 120;
        f.h = 90;
        f.dpr = 1.0;
        f.name = "TrackedDisplay";
        f.pixels = makeRgbaSpiBuffer(img);
        return {std::move(f)};
    }
    void releaseCaptureSession() noexcept override {
        liveSessions = 0;
        ++releaseCalls;
    }

    int liveSessions = 0;
    int releaseCalls = 0;
};

}  // namespace

void ScreenshotCaptureTest::captureLifecycleReleasesBackendSessionOnGrabFinishCancelAndDestroy() {
    const auto prevBackend = UiKitPlatformRegistry::screenCaptureBackend();
    const auto restoreBackend = qScopeGuard([&] {
        UiKitPlatformRegistry::setScreenCaptureBackend(prevBackend);
    });

    auto tracked = std::make_shared<SessionTrackingCaptureBackend>();
    UiKitPlatformRegistry::setScreenCaptureBackend(tracked);

    // 1. Default grabDesktop() must release the live OS capture session BEFORE the overlay even waits
    //    for user selection, and finishCapture (Enter) releases again on completion.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);

        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QCOMPARE(tracked->liveSessions, 0);
        QVERIFY(tracked->releaseCalls >= 1);

        const int beforeFinishReleases = tracked->releaseCalls;
        QWidget* overlay = captureOverlay();
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(10, 10));
        QTest::mouseMove(overlay, QPoint(70, 55));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(70, 55));
        QTest::keyClick(overlay, Qt::Key_Return);

        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(tracked->liveSessions, 0);
        QVERIFY(tracked->releaseCalls > beforeFinishReleases);
    }

    // 2. Negative path: cancelling via Esc must also guarantee liveSessions == 0.
    {
        tracked->liveSessions = 1;
        const int beforeCancelReleases = tracked->releaseCalls;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setCaptureDelayForTest(0);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);

        QVERIFY(capture.begin(ScreenshotMode::Region));
        QTRY_VERIFY(captureOverlay() != nullptr);
        QCOMPARE(tracked->liveSessions, 0);

        tracked->liveSessions = 1;
        QTest::keyClick(captureOverlay(), Qt::Key_Escape);
        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(tracked->liveSessions, 0);
        QVERIFY(tracked->releaseCalls >= beforeCancelReleases + 2);
    }

    // 3. Negative path: destroying an active ScreenshotCapture mid-selection releases any live session.
    {
        const int beforeDestroyReleases = tracked->releaseCalls;
        QWidget owner;
        {
            ScreenshotCapture capture(&owner);
            capture.setCaptureDelayForTest(0);
            QVERIFY(capture.begin(ScreenshotMode::Region));
            QTRY_VERIFY(captureOverlay() != nullptr);
            tracked->liveSessions = 1;
        }
        QCOMPARE(tracked->liveSessions, 0);
        QVERIFY(tracked->releaseCalls > beforeDestroyReleases);
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotCapture, ScreenshotCaptureTest)
#include "ScreenshotCaptureTest.moc"
