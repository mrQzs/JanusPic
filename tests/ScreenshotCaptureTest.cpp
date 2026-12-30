#include "ScreenshotCapture.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#ifdef Q_OS_WIN
#include "platform/win/UiElementDetector_win.h"
#include "platform/win/WgcCaptureEngine_win.h"
#include <dwmapi.h>
#include <windows.h>
#endif

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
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
#ifdef Q_OS_WIN
    void wgcWarmSessionCapturesFreshPostMutationDesktopFrame();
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

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotCapture, ScreenshotCaptureTest)
#include "ScreenshotCaptureTest.moc"
