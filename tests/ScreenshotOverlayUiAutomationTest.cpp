// UI automation suite for the screenshot overlay (ScreenshotCapture + ScreenshotOverlay +
// InlineAnnotationBar). Every scenario drives the real widgets through the real event
// handlers with QTest mouse/keyboard events against a deterministic fake screen-capture
// backend, then asserts on the externally observable outcome: emitted signals,
// ScreenshotCaptureOutcome, clipboard content, owner visibility and widget cleanup.
//
// HiDPI / multi-monitor strategy
// ------------------------------
// The same suite is registered twice: once at the offscreen default (DPR 1.0) and once with
// QT_SCALE_FACTOR=1.75 so the overlay's own devicePixelRatio is fractional — the situation
// on a Per-Monitor-V2 mixed-DPI desktop. Every pointer position in this file is written in
// PHYSICAL desktop pixels and converted with helpers that mirror the overlay's rounding
// (localToPhysicalPoint / physicalToLocalRect). Expected values are therefore expressed as
// "what the overlay sees" (the round trip of the requested point) plus an invariant that the
// round trip never drifts more than 1 physical px from the pointer. A dual-monitor backend
// models the Windows PMv2 layout where Qt logical screen rects are disjoint (a void between
// the 175% primary and the 100% secondary) while the physical canvas is contiguous.
//
// What this guards (gaps left by ScreenshotCaptureTest, modelled on the user journeys
// Snipaste / PixPin / snow-shot exercise in their own automation suites):
//   * repeated hotkey → drag → copy rounds never leak overlay state between captures
//   * keyboard-only selection editing (Shift+Arrow resize, Arrow nudge, Enter/Ctrl+C copy)
//   * all eight resize handles, inside-drag move, desktop-bound clamping, tiny drags
//   * Snipaste/PixPin right-click peel-back ergonomics (tool → selection → exit)
//   * every annotation tool hotkey, undo/redo, select/move/delete, inline text commit/cancel
//   * toolbar buttons emitting the right ScreenshotAction, toolbar flipping at screen edges
//   * magnifier colour copy in HEX / RGB / OKLCH
//   * wheel-up sub-element snapping vs top-level window snapping, Z-order hit
//   * window-handle capture with shadow toggle ('S' key and toolbar button)
//   * inline OCR recognition → Ctrl+A copy → Enter carries ocrText
//   * owner hide/restore and overlay destruction on every exit path (Enter, Esc, toolbar)
//   * chrome (toolbar, magnifier, hint, chips, handles) keeps its apparent size on each
//     monitor of a mixed-DPI desktop; handle hit tolerance and magnifier sampling follow it
//   * environment changes mid-session (display hot-plug / rearrange / scale, Win+L) end the
//     session as a cancel with a reason, never by cropping a stale desktop snapshot
//   * mixed-DPI dual monitor: 100% secondary never resampled by the 175% primary, no seam
//     gap across monitors, overlay covers the whole physical virtual desktop, logical mapping
//
// NOTE: the suite overwrites the system clipboard and shows real overlay windows; it is
// meant for QT_QPA_PLATFORM=offscreen (as registered), not for a developer's live desktop.

#include "ScreenshotCapture.h"
#include "janus/plugin/IOcrService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/spi/UiShellPlatformSpi.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/UiKitPlatformRegistry.h"
#include "janus/uikit/VectorAnnotationDoc.h"

#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QClipboard>
#include <QImage>
#include <QLineEdit>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>
#include <QWidget>

#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace janus::uikit;

namespace {

// 1600x900: the inline toolbar is ~700 LOGICAL px wide. With QT_SCALE_FACTOR up to 2x the overlay
// offers only phys/2 logical columns, so a smaller fake screen would push the toolbar outside the
// overlay and fail the containment assertions for the wrong reason (the mixed-DPI chrome-scale
// limitation has its own scenario below).
constexpr int kDesktopW = 1600;
constexpr int kDesktopH = 900;
constexpr uint64_t kBrowserHwnd = 0x1001ULL;
constexpr int kShadowPad = 16;

int g_lastToolbarWidth = 0;   // recorded by verifyToolbarContained for diagnostics

// Desktop is split into four vertical colour bands so any crop can be verified pixel-exactly.
QColor bandColor(int desktopX) {
    if (desktopX < 100) return QColor(26, 43, 60);
    if (desktopX < 200) return QColor(46, 139, 87);
    if (desktopX < 300) return QColor(199, 21, 133);
    return QColor(255, 140, 0);
}

QImage makeDesktopImage(QSize size = QSize(kDesktopW, kDesktopH)) {
    QImage img(size, QImage::Format_RGBA8888);
    for (int x = 0; x < size.width(); ++x) {
        const QColor c = bandColor(x);
        const QRgb rgba = qRgba(c.red(), c.green(), c.blue(), 255);
        for (int y = 0; y < size.height(); ++y)
            img.setPixel(x, y, rgba);
    }
    return img;
}

janus::spi::PixelBuffer makeSpiBuffer(const QImage& src) {
    const QImage rgba = src.convertToFormat(QImage::Format_RGBA8888);
    janus::spi::PixelBuffer buf;
    buf.width = static_cast<uint32_t>(rgba.width());
    buf.height = static_cast<uint32_t>(rgba.height());
    buf.strideBytes = static_cast<uint32_t>(rgba.width()) * 4u;
    buf.format = janus::spi::PixelFormat::Rgba8888;
    buf.bytes.resize(static_cast<size_t>(buf.strideBytes) * static_cast<size_t>(buf.height));
    for (int y = 0; y < rgba.height(); ++y)
        std::memcpy(buf.bytes.data() + static_cast<size_t>(y) * buf.strideBytes,
                    rgba.constScanLine(y), buf.strideBytes);
    return buf;
}

janus::spi::WindowHitRect makeWindow(int x, int y, int w, int h, const char* title,
                                     const char* app, uint64_t hwnd = 0,
                                     bool subElement = false, QRect phys = QRect()) {
    janus::spi::WindowHitRect r;
    r.x = x; r.y = y; r.w = w; r.h = h; r.scale = 1.0;
    if (phys.isEmpty()) phys = QRect(x, y, w, h);
    r.physX = phys.x(); r.physY = phys.y(); r.physW = phys.width(); r.physH = phys.height();
    r.scale = double(phys.width()) / std::max(1, w);
    r.hasPhysicalBounds = true;
    r.nativeWindowId = hwnd;
    r.isSubElement = subElement;
    r.title = title;
    r.ownerApp = app;
    return r;
}

// Mirrors ScreenshotOverlay's local<->physical rounding (localToPhysicalPoint /
// physicalToLocalRect / sampleMagnifier). The overlay owns ONE devicePixelRatio (the screen it
// was bound to) and maps every pointer event through it; these helpers reproduce that exactly
// so expectations hold at any QT_SCALE_FACTOR.
struct View {
    QWidget* w;
    QPoint pvTl;
    qreal d;
    explicit View(const QWidget* w_, const QPoint& pvTl_ = QPoint(0, 0))
        : w(const_cast<QWidget*>(w_)), pvTl(pvTl_),
          d(std::max<qreal>(1.0, w_->devicePixelRatioF())) {}

    QPoint toPhys(const QPoint& local) const {
        // Order matters: the product rounds (pvTl + local*d), not pvTl + round(local*d).
        return QPoint(qRound(qreal(pvTl.x()) + local.x() * d),
                      qRound(qreal(pvTl.y()) + local.y() * d));
    }
    QPoint toLocal(const QPoint& phys) const {
        const QPoint p = phys - pvTl;
        return QPoint(qRound(p.x() / d), qRound(p.y() / d));
    }
    QPoint floorPhys(const QPoint& local) const {          // sampleMagnifier uses floor()
        return pvTl + QPoint(int(std::floor(local.x() * d)), int(std::floor(local.y() * d)));
    }
    QPoint rt(const QPoint& phys) const { return toPhys(toLocal(phys)); }   // what the overlay sees
    // phys.topLeft() is the press point and phys.bottomRight() the release point; the product's
    // normalizedScreenshotRect(press, release) is half-open (width = release - press), which is
    // NOT QRect(p1, p2)'s inclusive convention.
    QRect rt(const QRect& phys) const {
        const QPoint a = rt(phys.topLeft());
        const QPoint b = rt(phys.bottomRight());
        return QRect(a, QSize(b.x() - a.x(), b.y() - a.y())).normalized();
    }
    QRect localOf(const QRect& phys) const {                 // mirrors physicalToLocalRect
        if (phys.isEmpty()) return {};
        const qreal fl = qreal(phys.left() - pvTl.x()) / d;
        const qreal ft = qreal(phys.top() - pvTl.y()) / d;
        const int l = qRound(fl), t = qRound(ft);
        const int r = qRound(fl + qreal(phys.width()) / d);
        const int b = qRound(ft + qreal(phys.height()) / d);
        return QRect(l, t, std::max(1, r - l), std::max(1, b - t));
    }
    QSize localSize(const QSize& phys) const {
        return QSize(qCeil(qreal(phys.width()) / d), qCeil(qreal(phys.height()) / d));
    }
    QPoint localCenter(const QRect& local) const {
        return QPoint(local.left() + local.width() / 2, local.top() + local.height() / 2);
    }
};

QString qs(const QRect& r) {
    return QStringLiteral("QRect(%1,%2 %3x%4)").arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height());
}

void drag(const View& v, const QRect& phys) {
    QTest::mousePress(v.w, Qt::LeftButton, Qt::NoModifier, v.toLocal(phys.topLeft()));
    QTest::mouseMove(v.w, v.toLocal(phys.bottomRight()));
    QTest::mouseRelease(v.w, Qt::LeftButton, Qt::NoModifier, v.toLocal(phys.bottomRight()));
}
void click(const View& v, const QPoint& phys) {
    QTest::mouseClick(v.w, Qt::LeftButton, Qt::NoModifier, v.toLocal(phys));
}
// QTest::mouseMove(QWidget*) with no button held only calls QCursor::setPos() and relies on the
// platform to synthesise the move; offscreen drops points outside its small screen. Deliver the
// QMouseEvent directly, exactly as QTest does while a button is held.
void moveDirect(const View& v, const QPoint& phys) {
    const QPoint local = v.toLocal(phys);
    QMouseEvent me(QEvent::MouseMove, QPointF(local), QPointF(v.w->mapToGlobal(local)),
                   Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QSpontaneKeyEvent::setSpontaneous(&me);
    QApplication::sendEvent(v.w, &me);
}
void move(const View& v, const QPoint& phys) {
    QTest::mouseMove(v.w, v.toLocal(phys));
}

// The round trip the overlay applies to a pointer position must stay within 1 physical px.
void verifyNoDrift(const View& v, const QPoint& phys) {
    const QPoint seen = v.rt(phys);
    const QPoint drift = seen - phys;
    QVERIFY2(qAbs(drift.x()) <= 1 && qAbs(drift.y()) <= 1,
             qPrintable(QStringLiteral("pointer (%1,%2) seen as (%3,%4) dpr %5")
                            .arg(phys.x()).arg(phys.y()).arg(seen.x()).arg(seen.y()).arg(v.d)));
}

// Deterministic single-monitor desktop (kDesktopW x kDesktopH) with three top-level windows
// in the left 400x300, listed in Z-order (top first), and one UI sub-element inside the
// browser. The frame reports 100% so under
// QT_SCALE_FACTOR=1.75 this models "overlay bound to a 175% screen, capturing a 100% monitor".
class UiAutomationDesktopBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle&) const override {
        return {
            makeWindow(220, 180, 120, 80, "Dialog", "browser.exe"),
            makeWindow(40, 30, 280, 200, "Browser", "browser.exe", kBrowserHwnd),
            makeWindow(20, 240, 200, 50, "Terminal", "term.exe"),
        };
    }

    bool uiElementAtPhysicalPoint(int32_t physX, int32_t physY,
                                  const janus::spi::NativeWindowHandle&,
                                  janus::spi::WindowHitRect& outRect) const override {
        if (QRect(60, 40, 200, 24).contains(QPoint(physX, physY))) {
            outRect = makeWindow(60, 40, 200, 24, "AddressBar", "browser.exe", 0, true);
            return true;
        }
        return false;
    }

    janus::spi::PixelBuffer captureWindow(uint64_t nativeWindowId, bool includeShadow,
                                          bool roundedCorners) override {
        ++captureWindowCalls;
        lastIncludeShadow = includeShadow;
        lastRoundedCorners = roundedCorners;
        if (!captureWindowEnabled || nativeWindowId != kBrowserHwnd)
            return {};
        const int pad = includeShadow ? kShadowPad : 0;
        QImage out(QSize(280 + pad * 2, 200 + pad * 2), QImage::Format_RGBA8888);
        out.fill(Qt::transparent);
        for (int y = 0; y < 200; ++y)
            for (int x = 0; x < 280; ++x)
                out.setPixelColor(pad + x, pad + y, QColor(0x14, 0x64, 0xDC, 0xFF));
        if (roundedCorners && pad >= 1) {
            out.setPixelColor(pad, pad, Qt::transparent);
            out.setPixelColor(pad + 279, pad + 199, Qt::transparent);
        }
        if (pad >= 4)
            out.setPixelColor(pad - 3, pad + 100, QColor(0, 0, 0, 84));
        return makeSpiBuffer(out);
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }

    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        ++captureAllDisplaysCalls;
        liveSessions = 1;
        if (beforeCaptureHook)
            beforeCaptureHook();
        janus::spi::CapturedDisplayFrame f;
        f.x = 0; f.y = 0; f.w = kDesktopW; f.h = kDesktopH; f.dpr = 1.0;
        f.name = "UiAutomationDisplay";
        f.physX = 0; f.physY = 0; f.physW = kDesktopW; f.physH = kDesktopH;
        f.hasPhysicalBounds = true;
        f.pixels = makeSpiBuffer(makeDesktopImage());
        return {std::move(f)};
    }

    void releaseCaptureSession() noexcept override {
        liveSessions = 0;
        ++releaseCalls;
    }

    int captureAllDisplaysCalls = 0;
    int releaseCalls = 0;
    int captureWindowCalls = 0;
    int liveSessions = 0;
    bool captureWindowEnabled = false;
    bool lastIncludeShadow = false;
    bool lastRoundedCorners = false;
    std::function<void()> beforeCaptureHook;
};

// Windows Per-Monitor-V2 mixed-DPI layout (the geometry that produced the most field bugs):
//   A  primary 175%: physical (0,0,1920,1080)          Qt logical (0,0,1098,618)
//   B  secondary 100%, staggered up 200: physical (1920,-200,1600,900), Qt logical the same
// Qt 6 reports each QScreen origin in physical coordinates but its size in DIPs, so the
// logical desktop has a void [1098,1920) that does not exist physically. Sizes are realistic
// (a 175% primary smaller than a toolbar could never host one).
constexpr QRect kMonAPhys(0, 0, 1920, 1080);
constexpr QRect kMonALog(0, 0, 1098, 618);   // 1920/1098 and 1080/618 stay below 1.75
constexpr QRect kMonBPhys(1920, -200, 1600, 900);
constexpr QRect kMonBLog(1920, -200, 1600, 900);
constexpr QRect kDualPv(0, -200, 3520, 1280);
// Qt-logical union of the two frames — includes the void [1097,1920); what FullScreen reports.
constexpr QRect kDualLogical(0, -200, 3520, 900);
constexpr QRect kNotesPhys(2100, -100, 600, 360);        // on B, 100%
constexpr QRect kDialogPhys(1300, 700, 420, 280);        // on A, 175%
// kDialogPhys mapped into A's Qt logical space with the product's per-edge formula.
inline const QRect kDialogLog = [] {
    const double sx = double(kMonAPhys.width()) / kMonALog.width();
    const double sy = double(kMonAPhys.height()) / kMonALog.height();
    return QRect(qRound(kDialogPhys.x() / sx), qRound(kDialogPhys.y() / sy),
                 qRound(kDialogPhys.width() / sx), qRound(kDialogPhys.height() / sy));
}();
constexpr QColor kMonBGreen(0x20, 0xB8, 0x50, 0xFF);
constexpr QColor kMonBMarker(0xFF, 0xE0, 0x10, 0xFF);

class DualMonitorMixedDpiBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override { return false; }
    bool hasCapturePermission() const override { return true; }
    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle&) const override {
        return {
            makeWindow(kDialogLog.x(), kDialogLog.y(), kDialogLog.width(), kDialogLog.height(),
                       "Dialog", "browser.exe", 0, false, kDialogPhys),
            makeWindow(kNotesPhys.x(), kNotesPhys.y(), kNotesPhys.width(), kNotesPhys.height(),
                       "Notes", "notes.exe"),
        };
    }
    bool uiElementAtPhysicalPoint(int32_t, int32_t, const janus::spi::NativeWindowHandle&,
                                  janus::spi::WindowHitRect&) const override {
        return false;
    }
    janus::spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }
    std::vector<janus::spi::CapturedDisplayFrame> captureAllDisplays() override {
        liveSessions = 1;
        janus::spi::CapturedDisplayFrame a;
        a.x = kMonALog.x(); a.y = kMonALog.y(); a.w = kMonALog.width(); a.h = kMonALog.height();
        a.dpr = 1.75; a.name = "DISPLAY1";
        a.physX = kMonAPhys.x(); a.physY = kMonAPhys.y();
        a.physW = kMonAPhys.width(); a.physH = kMonAPhys.height();
        a.hasPhysicalBounds = true;
        a.pixels = makeSpiBuffer(makeDesktopImage(kMonAPhys.size()));

        QImage bImg(kMonBPhys.size(), QImage::Format_RGBA8888);
        bImg.fill(kMonBGreen);
        bImg.setPixelColor(600, 840, kMonBMarker);   // inside the secondary-only drag below
        bImg.setPixelColor(kMonBPhys.width() - 1, kMonBPhys.height() - 1, kMonBMarker);
        janus::spi::CapturedDisplayFrame b;
        b.x = kMonBLog.x(); b.y = kMonBLog.y(); b.w = kMonBLog.width(); b.h = kMonBLog.height();
        b.dpr = 1.0; b.name = "DISPLAY2";
        b.physX = kMonBPhys.x(); b.physY = kMonBPhys.y();
        b.physW = kMonBPhys.width(); b.physH = kMonBPhys.height();
        b.hasPhysicalBounds = true;
        b.pixels = makeSpiBuffer(bImg);
        return {std::move(a), std::move(b)};
    }
    void releaseCaptureSession() noexcept override { liveSessions = 0; }
    int liveSessions = 0;
};

class TwoLineOcrService final : public janus::plugin::IOcrService {
public:
    QVector<janus::plugin::OcrLanguageInfo> availableLanguages() const override {
        return {{QStringLiteral("en-US"), QStringLiteral("English")}};
    }
    janus::plugin::OcrServiceResult recognize(const QImage& image, const QString&,
                                              const std::atomic_bool* cancel) const override {
        janus::plugin::OcrServiceResult res;
        if (image.isNull() || (cancel && cancel->load())) {
            res.cancelled = true;
            return res;
        }
        res.lines.push_back({QStringLiteral("LINE ONE"), QRectF(10, 10, 100, 20), {}});
        res.lines.push_back({QStringLiteral("LINE TWO"), QRectF(10, 40, 100, 20), {}});
        res.text = QStringLiteral("LINE ONE\nLINE TWO");
        return res;
    }
};

QWidget* captureOverlay() {
    for (QWidget* w : QApplication::topLevelWidgets())
        if (w->isVisible() && w->objectName() == QStringLiteral("screenshotCaptureOverlay"))
            return w;
    return nullptr;
}

QToolButton* barButton(QWidget* overlay, const char* objectName) {
    return overlay ? overlay->findChild<QToolButton*>(QString::fromLatin1(objectName)) : nullptr;
}

QWidget* bar(QWidget* overlay) {
    return overlay ? overlay->findChild<QWidget*>(QStringLiteral("inlineAnnotationBar")) : nullptr;
}

bool toolbarVisible(QWidget* overlay) {
    QWidget* b = bar(overlay);
    return b && b->isVisible();
}

// Waits until the overlay has actually been destroyed (not merely hidden) and nothing
// overlay-related remains visible. Must be called from a test slot (uses QTRY_*).
void overlayFullyGone(QPointer<QWidget> overlay) {
    QTRY_VERIFY_WITH_TIMEOUT(overlay.isNull(), 3000);
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (!w->isVisible()) continue;
        const QString n = w->objectName();
        QVERIFY2(n != QStringLiteral("screenshotCaptureOverlay")
                     && n != QStringLiteral("screenshotCountdownPill")
                     && !n.startsWith(QStringLiteral("inline")),
                 qPrintable(QStringLiteral("leaked visible top-level widget %1").arg(n)));
    }
}

// The toolbar is placed within the SCREEN rect of the selection, in the overlay's logical
// space. When that screen is narrower (in overlay logical px) than the toolbar — only possible
// when the overlay DPR exceeds the monitor's own, see
// scenarioDualMonitorChromeIsLaidOutInOverlayDpiNotMonitorDpi — no placement can satisfy it,
// so the containment invariant is asserted only when the toolbar fits that screen.
void verifyToolbarContained(QWidget* overlay, int monitorPhysicalWidth) {
    QWidget* b = bar(overlay);
    QVERIFY(b);
    g_lastToolbarWidth = b->width();
    const qreal logicalMonitorWidth = qreal(monitorPhysicalWidth) / std::max<qreal>(1.0, overlay->devicePixelRatioF());
    if (b->width() > logicalMonitorWidth)
        return;
    QVERIFY2(overlay->rect().contains(b->geometry()),
             qPrintable(QStringLiteral("toolbar %1 outside overlay %2 (dpr %3, screen %4 logical px)")
                            .arg(qs(b->geometry())).arg(qs(overlay->rect()))
                            .arg(overlay->devicePixelRatioF()).arg(logicalMonitorWidth)));
}

void wheel(QWidget* overlay, const QPoint& localPos, int angleDeltaY) {
    QWheelEvent ev(QPointF(localPos), overlay->mapToGlobal(localPos), QPoint(0, 0),
                   QPoint(0, angleDeltaY), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(overlay, &ev);
}

// Mirrors ScreenshotOverlay::resizedPhysical.
QRect resizedPhysical(const QRect& origin, int handle, const QPoint& physPos, const QRect& pv) {
    int l = origin.left(), t = origin.top();
    int r = origin.left() + origin.width(), b = origin.top() + origin.height();
    if (handle == 0 || handle == 3 || handle == 5) l = physPos.x();
    if (handle == 2 || handle == 4 || handle == 7) r = physPos.x();
    if (handle == 0 || handle == 1 || handle == 2) t = physPos.y();
    if (handle == 5 || handle == 6 || handle == 7) b = physPos.y();
    return QRect(QPoint(std::min(l, r), std::min(t, b)),
                 QSize(std::abs(r - l), std::abs(b - t))).intersected(pv);
}

std::shared_ptr<janus::spi::IScreenCaptureBackend> g_backend;
const char* const kDisplayChangeNotice = "截图已取消：显示器布局已变化";
const char* const kSessionLockNotice = "截图已取消：屏幕已锁定";

// Re-emits one of Qt's own layout signals through the meta-object — exactly what Qt does on a
// display configuration change. Nothing else in this process listens to them.
void fireDisplayLayoutChange(const char* which) {
    QScreen* screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    bool ok = false;
    if (qstrcmp(which, "screenRemoved") == 0)
        ok = QMetaObject::invokeMethod(qApp, "screenRemoved", Q_ARG(QScreen*, screen));
    else if (qstrcmp(which, "screenAdded") == 0)
        ok = QMetaObject::invokeMethod(qApp, "screenAdded", Q_ARG(QScreen*, screen));
    else if (qstrcmp(which, "physicalDotsPerInchChanged") == 0)
        ok = QMetaObject::invokeMethod(screen, "physicalDotsPerInchChanged",
                                       Q_ARG(qreal, screen->physicalDotsPerInch()));
    else
        ok = QMetaObject::invokeMethod(screen, "geometryChanged", Q_ARG(QRect, screen->geometry()));
    QVERIFY2(ok, which);
}

#ifdef Q_OS_WIN
// Pushes WM_WTSSESSION_CHANGE through Qt's native-filter chain the way the Win32 dispatcher
// does for the registered HWND; offscreen has no real HWND to receive the message.
void sendWtsSessionMessage(WPARAM reason) {
    MSG msg{};
    msg.message = WM_WTSSESSION_CHANGE;
    msg.wParam = reason;
    qintptr result = 0;
    QVERIFY(QAbstractEventDispatcher::instance() != nullptr);
    QAbstractEventDispatcher::instance()->filterNativeEvent(QByteArrayLiteral("windows_generic_MSG"),
                                                            &msg, &result);
}
#endif

QWidget* countdownPill() {
    for (QWidget* w : QApplication::topLevelWidgets())
        if (w->isVisible() && w->objectName() == QStringLiteral("screenshotCountdownPill"))
            return w;
    return nullptr;
}

// Minimal stitcher so ScrollCaptureController can run without the plugin's factory.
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

class ScreenshotOverlayUiAutomationTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();

    void scenarioFiveHotkeyCopyRoundsNeverLeakState();
    void scenarioKeyboardOnlyResizeNudgeAndEnterCopy();
    void scenarioEightResizeHandles_data();
    void scenarioEightResizeHandles();
    void scenarioMoveSelectionByDraggingInsideIt();
    void scenarioSelectionClampsToDesktopBounds();
    void scenarioTinyDragBelowMinimumFallsBackToIdle();
    void scenarioRightClickPeelsBackToolThenSelectionThenExits();
    void scenarioEveryAnnotationToolHotkeyDrawsAndBakesIntoOutput();
    void scenarioUndoRedoAndDeleteSelectedAnnotation();
    void scenarioTextToolInlineEditorCommitAndCancel();
    void scenarioToolbarButtonsEmitActions();
    void scenarioToolbarFlipsAboveSelectionAtBottomEdge();
    void scenarioMagnifierCopiesColorInHexRgbAndOklch();
    void scenarioWheelTogglesSubElementVsWindowSnap();
    void scenarioClickSnapsTopmostOverlappingWindow();
    void scenarioWindowHandleCaptureShadowToggleByKeyAndButton();
    void scenarioOcrRecognizesCopiesAndCarriesTextIntoOutcome();
    void scenarioEscapeAtEveryStageCancelsCleanly();
    void scenarioOwnerHiddenDuringSelectionAndRestoredOnEveryExit();
    void scenarioDoubleClickInsideSelectionCopies();

    void scenarioDualMonitorOverlayCoversWholePhysicalVirtualDesktop();
    void scenarioDualMonitorFullScreenHasNoSeamGap();
    void scenarioDualMonitorSecondaryIsNeverResampledByPrimaryDpi();
    void scenarioDualMonitorCrossSeamDragComposesWithoutGap();
    void scenarioDualMonitorSnapMapsSelectionToEachScreensLogicalRect();
    void scenarioDualMonitorChromeIsLaidOutInOverlayDpiNotMonitorDpi();

    void scenarioOverlayBindsToLargestOverlapScreen();
    void scenarioHandlesAndMagnifierFollowMonitorScale();
    void scenarioDisplayLayoutChangeCancelsActiveRegionSessionWithNotice();
    void scenarioDisplayLayoutChangeCancelsWindowAndScrollSessionsWithNotice();
    void scenarioSessionLockCancelsActiveSessionWithNotice();
    void scenarioDisplayChangeDuringCountdownDoesNotCancel();
    void scenarioEnvironmentWatchIsInertWhenIdleAndRearmsForTheNextSession();

private:
    void beginRegion(QWidget& owner, ScreenshotCapture& capture, QPointer<QWidget>& outOverlay,
                     ScreenshotCaptureOptions opts = {}, bool hideOwner = false) {
        outOverlay = nullptr;
        opts.hideOwnerWindow = hideOwner;
        capture.setCaptureDelayForTest(0);
        QVERIFY(capture.beginWithOptions(opts));
        QTRY_VERIFY_WITH_TIMEOUT(captureOverlay() != nullptr, 3000);
        outOverlay = QPointer<QWidget>(captureOverlay());
    }

    void installDualMonitorBackend() {
        g_backend = std::make_shared<DualMonitorMixedDpiBackend>();
        UiKitPlatformRegistry::setScreenCaptureBackend(g_backend);
    }
};

void ScreenshotOverlayUiAutomationTest::initTestCase() {
    QVERIFY(qobject_cast<QGuiApplication*>(QCoreApplication::instance()));
    qInfo().noquote() << QStringLiteral("[HiDPI] platform=%1 overlay-scale-source=%2")
                             .arg(QGuiApplication::platformName(),
                                  qEnvironmentVariable("QT_SCALE_FACTOR", "1"));
}

void ScreenshotOverlayUiAutomationTest::cleanupTestCase() {
    UiKitPlatformRegistry::setScreenCaptureBackend(nullptr);
    g_backend.reset();
}

void ScreenshotOverlayUiAutomationTest::init() {
    g_backend = std::make_shared<UiAutomationDesktopBackend>();
    UiKitPlatformRegistry::setScreenCaptureBackend(g_backend);
    QGuiApplication::clipboard()->clear();
}

// ---------------------------------------------------------------------------------------
// Round-trip regression modelled on snow-shot's screenshot_ctrl_c_uia_e2e_test: the same
// hotkey → drag → Ctrl+C journey repeated several times must yield an identical result every
// time and leave no overlay, toolbar or live capture session behind between rounds.
// ---------------------------------------------------------------------------------------
void ScreenshotOverlayUiAutomationTest::scenarioFiveHotkeyCopyRoundsNeverLeakState() {
    auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QSignalSpy completed(&capture, &ScreenshotCapture::captureCompleted);
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);

    constexpr int kRounds = 5;
    for (int round = 0; round < kRounds; ++round) {
        const QString ctx = QStringLiteral("round %1").arg(round + 1);
        QVERIFY2(capture.begin(ScreenshotMode::Region), qPrintable(ctx));
        QTRY_VERIFY_WITH_TIMEOUT(captureOverlay() != nullptr, 3000);
        QPointer<QWidget> overlay = captureOverlay();
        const View v(overlay);
        // Overlay spans the whole physical virtual desktop, in logical units of ITS screen.
        QVERIFY2(overlay->geometry() == QRect(QPoint(0, 0), v.localSize(QSize(kDesktopW, kDesktopH))),
                 qPrintable(ctx + QStringLiteral(": geometry %1 dpr %2").arg(qs(overlay->geometry())).arg(v.d)));
        QVERIFY2(!toolbarVisible(overlay), qPrintable(ctx + ": toolbar visible before selection"));

        const QRect want(QPoint(60, 50), QPoint(200, 150));      // physical, inclusive bottom-right
        verifyNoDrift(v, want.topLeft());
        verifyNoDrift(v, want.bottomRight());
        drag(v, want);
        const QRect seen = v.rt(want);
        QVERIFY2(toolbarVisible(overlay), qPrintable(ctx + ": toolbar not visible after drag"));
        QVERIFY2(barButton(overlay, "inlineCopyBtn") != nullptr, qPrintable(ctx));
        verifyToolbarContained(overlay, kDesktopW);
        QCOMPARE(requested.count(), round);

        // The plugin copies on captureRequested(Copy); mirror that step so the clipboard is
        // verified end-to-end exactly as the user would see it after pressing Ctrl+C.
        QGuiApplication::clipboard()->clear();
        QTest::keyClick(overlay, Qt::Key_C, Qt::ControlModifier);

        QTRY_COMPARE_WITH_TIMEOUT(requested.count(), round + 1, 3000);
        QCOMPARE(requested.last().at(1).value<ScreenshotAction>(), ScreenshotAction::Copy);
        overlayFullyGone(std::move(overlay));
        QVERIFY2(!capture.isActive(), qPrintable(ctx));
        QCOMPARE(backend->liveSessions, 0);
        QCOMPARE(cancelled.count(), 0);
        QCOMPARE(failed.count(), 0);

        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), seen.size());
        QCOMPARE(out.selectionGlobalRect, seen);
        QCOMPARE(out.image.format(), QImage::Format_RGBA8888);
        QVERIFY(out.captureLatencyMs >= 1);
        QVERIFY(!out.hasAlpha || out.image.pixelColor(0, 0).alpha() == 255);
        // A 100% monitor captured by an overlay bound to a 175% screen stays 1:1 (never resampled).
        QCOMPARE(out.image.devicePixelRatio(), 1.0);

        // Same pixels on every round, read through the round-tripped origin.
        QCOMPARE(out.image.pixelColor(10, 10), bandColor(seen.left() + 10));
        QCOMPARE(out.image.pixelColor(100, 50), bandColor(seen.left() + 100));

        PngClipboardExporter::copyRgbaImageToClipboard(out.image);
        const QImage clip = QGuiApplication::clipboard()->image();
        QVERIFY2(!clip.isNull(), qPrintable(ctx + ": clipboard empty"));
        QCOMPARE(clip.size(), seen.size());
        QCOMPARE(clip.pixelColor(10, 10), bandColor(seen.left() + 10));
        QCOMPARE(clip.pixelColor(100, 50), bandColor(seen.left() + 100));
        QVERIFY(QGuiApplication::clipboard()->mimeData()->hasFormat(QStringLiteral("image/png")));
    }
    QCOMPARE(completed.count(), kRounds);
    QCOMPARE(backend->captureAllDisplaysCalls, kRounds);
    QVERIFY(backend->releaseCalls >= kRounds);
}

void ScreenshotOverlayUiAutomationTest::scenarioKeyboardOnlyResizeNudgeAndEnterCopy() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
    const QRect base = v.rt(QRect(QPoint(60, 50), QPoint(200, 150)));
    QCOMPARE(requested.count(), 0);

    // Shift+Arrow grows from the bottom-right edge by 1 PHYSICAL px; plain Arrow nudges the box.
    for (int i = 0; i < 3; ++i) QTest::keyClick(overlay, Qt::Key_Right, Qt::ShiftModifier);
    for (int i = 0; i < 2; ++i) QTest::keyClick(overlay, Qt::Key_Down, Qt::ShiftModifier);
    for (int i = 0; i < 4; ++i) QTest::keyClick(overlay, Qt::Key_Right, Qt::NoModifier);
    QTest::keyClick(overlay, Qt::Key_Down, Qt::NoModifier);
    QCOMPARE(requested.count(), 0);

    // Other unbound keys must stay inert and keep the session alive.
    QTest::keyClick(overlay, Qt::Key_X, Qt::NoModifier);
    QTest::keyClick(overlay, Qt::Key_S, Qt::NoModifier);   // no snapped window → nothing to toggle
    QCOMPARE(requested.count(), 0);
    QVERIFY(capture.isActive());

    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(requested.first().at(1).value<ScreenshotAction>(), ScreenshotAction::Copy);
    const auto& out = capture.lastOutcome();
    QCOMPARE(out.selectionGlobalRect, QRect(base.topLeft() + QPoint(4, 1), base.size() + QSize(3, 2)));
    QCOMPARE(out.image.size(), base.size() + QSize(3, 2));
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioEightResizeHandles_data() {
    QTest::addColumn<int>("handle");
    // Initial box physical (100,80)-(220,160) inclusive → 120x80. Each handle is dragged by
    // (+10,+10) LOGICAL px from a press 2 logical px inside the handle's hit box.
    QTest::newRow("top-left")      << 0;
    QTest::newRow("top")           << 1;
    QTest::newRow("top-right")     << 2;
    QTest::newRow("left")          << 3;
    QTest::newRow("right")         << 4;
    QTest::newRow("bottom-left")   << 5;
    QTest::newRow("bottom")        << 6;
    QTest::newRow("bottom-right")  << 7;
}

void ScreenshotOverlayUiAutomationTest::scenarioEightResizeHandles() {
    QFETCH(int, handle);

    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    const QRect wantOrigin(QPoint(100, 80), QPoint(220, 160));            // 120 x 80 at dpr 1
    drag(v, wantOrigin);
    const QRect physOrigin = v.rt(wantOrigin);
    QCOMPARE(physOrigin, v.rt(wantOrigin));
    QVERIFY(qAbs(physOrigin.width() - 120) <= 2 && qAbs(physOrigin.height() - 80) <= 2);

    // Handles live on the LOCAL selection rect (ScreenshotOverlay::handlePoints).
    const QRect L = v.localOf(physOrigin);
    const int l = L.left(), t = L.top(), r = L.left() + L.width(), b = L.top() + L.height();
    const int cx = l + L.width() / 2, cy = t + L.height() / 2;
    const QList<QPoint> handles = {{l, t}, {cx, t}, {r, t}, {l, cy}, {r, cy}, {l, b}, {cx, b}, {r, b}};
    const QPoint press = handles.at(handle)
        + QPoint((handle == 2 || handle == 4 || handle == 7) ? -2 : 2,
                 (handle == 5 || handle == 6 || handle == 7) ? -2 : 2);
    const QPoint release = press + QPoint(10, 10);

    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, press);
    QTest::mouseMove(overlay, release);
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, release);
    QCOMPARE(requested.count(), 0);
    QVERIFY(toolbarVisible(overlay));

    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    const QRect expected = resizedPhysical(physOrigin, handle, v.toPhys(release),
                                           QRect(0, 0, kDesktopW, kDesktopH));
    QCOMPARE(capture.lastOutcome().selectionGlobalRect, expected);
    QCOMPARE(capture.lastOutcome().image.size(), expected.size());
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioMoveSelectionByDraggingInsideIt() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
    const QRect base = v.rt(QRect(QPoint(60, 50), QPoint(200, 150)));
    // (100,80) is inside the box and more than 8 logical px from every handle.
    drag(v, QRect(QPoint(100, 80), QPoint(130, 110)));
    QCOMPARE(requested.count(), 0);

    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(capture.lastOutcome().selectionGlobalRect,
             QRect(base.topLeft() + (v.rt(QPoint(130, 110)) - v.rt(QPoint(100, 80))), base.size()));
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioSelectionClampsToDesktopBounds() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(-60, -40), QPoint(kDesktopW + 600, kDesktopH + 500)));
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(capture.lastOutcome().selectionGlobalRect, QRect(0, 0, kDesktopW, kDesktopH));
    QCOMPARE(capture.lastOutcome().image.size(), QSize(kDesktopW, kDesktopH));
    QCOMPARE(capture.lastOutcome().image.pixelColor(kDesktopW - 1, kDesktopH - 1), bandColor(399));
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioTinyDragBelowMinimumFallsBackToIdle() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);
    // kMinimumSelection is 2 PHYSICAL px; at dpr != 1 a 1-physical-px drag cannot be expressed
    // through integer logical coordinates, so this scenario is only meaningful at 100%.
    if (v.d != 1.0)
        QSKIP("1 physical px is below the logical grid at this scale factor");

    // 1 px drag over bare desktop (no window to snap to) → back to Idle, no toolbar.
    drag(v, QRect(QPoint(10, 10), QPoint(11, 11)));
    QVERIFY(!toolbarVisible(overlay));
    QCOMPARE(requested.count(), 0);
    QVERIFY(capture.isActive());
    QVERIFY(overlay);

    // Exactly the 2 px minimum is a valid selection.
    drag(v, QRect(QPoint(10, 10), QPoint(12, 12)));
    QVERIFY(toolbarVisible(overlay));
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(capture.lastOutcome().image.size(), QSize(2, 2));
    overlayFullyGone(std::move(overlay));
}

// Snipaste / PixPin ergonomics: right-click removes one layer at a time.
void ScreenshotOverlayUiAutomationTest::scenarioRightClickPeelsBackToolThenSelectionThenExits() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
    QTest::keyClick(overlay, Qt::Key_A);                       // arrow tool
    QVERIFY(barButton(overlay, "inlineToolArrow")->isChecked());

    QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
    QVERIFY(!barButton(overlay, "inlineToolArrow")->isChecked());
    QVERIFY(toolbarVisible(overlay));                           // selection kept
    QCOMPARE(cancelled.count(), 0);

    QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
    QVERIFY(!toolbarVisible(overlay));                          // selection reset → Idle
    QVERIFY(overlay->isVisible());
    QCOMPARE(cancelled.count(), 0);
    QVERIFY(capture.isActive());

    QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
    QTRY_COMPARE(cancelled.count(), 1);
    QCOMPARE(requested.count(), 0);
    QVERIFY(!capture.isActive());
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioEveryAnnotationToolHotkeyDrawsAndBakesIntoOutput() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    const QRect selPhys(40, 30, 280, 200);
    drag(v, QRect(selPhys.topLeft(), selPhys.bottomRight()));
    const QRect sel = v.rt(selPhys);
    QCOMPARE(requested.count(), 0);

    struct Stroke { Qt::Key key; const char* button; QRect phys; };
    const Stroke strokes[] = {
        {Qt::Key_R, "inlineToolRect",      QRect(50, 40, 70, 50)},
        {Qt::Key_O, "inlineToolEllipse",   QRect(60, 100, 80, 60)},
        {Qt::Key_A, "inlineToolArrow",     QRect(150, 40, 50, 40)},
        {Qt::Key_L, "inlineToolLine",      QRect(210, 40, 50, 50)},
        {Qt::Key_P, "inlineToolFreehand",  QRect(50, 170, 100, 50)},
        {Qt::Key_H, "inlineToolHighlight", QRect(160, 170, 90, 50)},
        {Qt::Key_M, "inlineToolMosaic",    QRect(270, 40, 40, 50)},
        {Qt::Key_B, "inlineToolBlur",      QRect(270, 100, 40, 60)},
    };
    for (const Stroke& s : strokes) {
        QTest::keyClick(overlay, s.key);
        QVERIFY2(barButton(overlay, s.button)->isChecked(), s.button);
        QVERIFY(toolbarVisible(overlay));
        drag(v, s.phys);
        QCOMPARE(requested.count(), 0);
    }

    // Step number is a single click, not a drag.
    QTest::keyClick(overlay, Qt::Key_N);
    QVERIFY(barButton(overlay, "inlineToolStep")->isChecked());
    click(v, QPoint(80, 60));

    // 'V' returns to the pointer; toolbar and all 9 items must remain.
    QTest::keyClick(overlay, Qt::Key_V);
    QVERIFY(!barButton(overlay, "inlineToolRect")->isChecked());
    QVERIFY(barButton(overlay, "inlineUndoBtn")->isEnabled());
    QVERIFY(!barButton(overlay, "inlineRedoBtn")->isEnabled());
    QVERIFY(toolbarVisible(overlay));

    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    const auto& out = capture.lastOutcome();
    QVERIFY(!out.annotationJson.isEmpty());
    VectorAnnotationDoc doc;
    QString err;
    QVERIFY2(doc.fromJson(out.annotationJson, &err), qPrintable(err));
    QCOMPARE(doc.count(), 9);
    QVERIFY(doc.hasVisibleItems());
    QCOMPARE(out.rawBaseImage.size(), sel.size());
    QCOMPARE(out.image.size(), sel.size());
    QVERIFY(out.image != out.rawBaseImage);                     // annotations baked in
    // Composite must be reproducible from rawBase + json (library re-edit contract).
    QCOMPARE(VectorAnnotationDoc::compositeBaseWithJson(out.rawBaseImage, out.annotationJson), out.image);
    // Mosaic rect (270,40)-(310,90) → image-local straddles the desktop band boundary at
    // x=300, so the pixelated block must differ from the base across the whole block.
    const QRect mosaicLocal = v.rt(QRect(270, 40, 40, 50)).translated(-sel.topLeft());
    QVERIFY(sel.contains(v.rt(QRect(270, 40, 40, 50))));
    QVERIFY(out.image.copy(mosaicLocal) != out.rawBaseImage.copy(mosaicLocal));
    // Base is untouched outside every annotation: sample a bare pixel in the band-3 corner.
    QCOMPARE(out.image.pixelColor(sel.width() - 1, sel.height() - 1),
             out.rawBaseImage.pixelColor(sel.width() - 1, sel.height() - 1));
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioUndoRedoAndDeleteSelectedAnnotation() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(40, 30), QPoint(320, 230)));
    QTest::keyClick(overlay, Qt::Key_R);
    drag(v, QRect(QPoint(50, 40), QPoint(120, 90)));
    QVERIFY(barButton(overlay, "inlineUndoBtn")->isEnabled());

    QTest::keyClick(overlay, Qt::Key_Z, Qt::ControlModifier);
    QVERIFY(!barButton(overlay, "inlineUndoBtn")->isEnabled());
    QVERIFY(barButton(overlay, "inlineRedoBtn")->isEnabled());
    QTest::keyClick(overlay, Qt::Key_Y, Qt::ControlModifier);
    QVERIFY(barButton(overlay, "inlineUndoBtn")->isEnabled());
    QVERIFY(!barButton(overlay, "inlineRedoBtn")->isEnabled());

    // Pointer mode, click on the rect's top edge mid-span, nudge it, then delete it.
    QTest::keyClick(overlay, Qt::Key_V);
    click(v, QPoint(85, 40));
    QTest::keyClick(overlay, Qt::Key_Right);
    QTest::keyClick(overlay, Qt::Key_Down);
    QTest::keyClick(overlay, Qt::Key_Delete);
    QVERIFY(barButton(overlay, "inlineUndoBtn")->isEnabled());     // delete is undoable

    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    const auto& out = capture.lastOutcome();
    QVERIFY2(out.annotationJson.isEmpty(), "deleted annotation must not survive in output");
    QCOMPARE(out.image, out.rawBaseImage);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioTextToolInlineEditorCommitAndCancel() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(40, 30), QPoint(320, 230)));

    // Esc inside the editor discards the text and keeps the session open.
    QTest::keyClick(overlay, Qt::Key_T);
    click(v, QPoint(80, 80));
    QLineEdit* edit = overlay->findChild<QLineEdit*>(QStringLiteral("overlayInlineTextEdit"));
    QVERIFY(edit && edit->isVisible());
    QTest::keyClicks(edit, QStringLiteral("discard me"));
    QTest::keyClick(edit, Qt::Key_Escape);
    QVERIFY(!edit->isVisible());
    QVERIFY(overlay->isVisible());
    QCOMPARE(requested.count(), 0);
    QVERIFY(capture.isActive());
    QVERIFY(barButton(overlay, "inlineToolText")->isChecked());   // tool stays armed

    // Enter commits.
    click(v, QPoint(80, 80));
    QVERIFY(edit->isVisible());
    QTest::keyClicks(edit, QStringLiteral("hello world"));
    QTest::keyClick(edit, Qt::Key_Return);
    QVERIFY(!edit->isVisible());
    QVERIFY(barButton(overlay, "inlineUndoBtn")->isEnabled());
    QCOMPARE(requested.count(), 0);

    QTest::keyClick(overlay, Qt::Key_V);
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    VectorAnnotationDoc doc;
    QVERIFY(doc.fromJson(capture.lastOutcome().annotationJson));
    QCOMPARE(doc.count(), 1);
    const VectorAnnotationItem* item = doc.item(doc.idsByZ().first());
    QVERIFY(item);
    QCOMPARE(item->type, VectorAnnotationType::Text);
    QCOMPARE(item->text, QStringLiteral("hello world"));
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioToolbarButtonsEmitActions() {
    struct Case { const char* button; ScreenshotAction action; bool cancels; };
    const Case cases[] = {
        {"inlineCopyBtn",   ScreenshotAction::Copy,         false},
        {"inlinePinBtn",    ScreenshotAction::Pin,          false},
        {"inlineSaveBtn",   ScreenshotAction::Save,         false},
        {"inlineViewerBtn", ScreenshotAction::OpenInViewer, false},
        {"inlineCancelBtn", ScreenshotAction::Annotate,     true},
    };
    for (const Case& c : cases) {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY2(overlay, c.button);
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));

        QToolButton* btn = barButton(overlay, c.button);
        QVERIFY2(btn, c.button);
        QVERIFY2(btn->isVisible(), c.button);
        QTest::mouseClick(btn, Qt::LeftButton);
        if (c.cancels) {
            QTRY_COMPARE(cancelled.count(), 1);
            QCOMPARE(requested.count(), 0);
        } else {
            QTRY_COMPARE(requested.count(), 1);
            QCOMPARE(requested.first().at(1).value<ScreenshotAction>(), c.action);
            QCOMPARE(cancelled.count(), 0);
            QCOMPARE(capture.lastOutcome().action, c.action);
        }
        overlayFullyGone(std::move(overlay));
        QVERIFY(!capture.isActive());
    }
}

// Toolbar placement is the classic multi-screen edge case (bottom of the lower monitor, or a
// selection that touches the virtual-desktop edge): it must flip above the selection and never
// leave the overlay.
void ScreenshotOverlayUiAutomationTest::scenarioToolbarFlipsAboveSelectionAtBottomEdge() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    const QRect bottomSel(QPoint(100, kDesktopH - 50), QPoint(300, kDesktopH - 10));   // 200 x 40, at the very bottom
    drag(v, bottomSel);
    const QRect selLocal = v.localOf(v.rt(bottomSel));
    QVERIFY(toolbarVisible(overlay));
    QWidget* b = bar(overlay);
    verifyToolbarContained(overlay, kDesktopW);
    QVERIFY2(b->geometry().bottom() < selLocal.top(),
             qPrintable(QStringLiteral("toolbar %1 did not flip above selection %2 (dpr %3)")
                            .arg(qs(b->geometry())).arg(qs(selLocal)).arg(v.d)));

    // Right edge of the desktop: the toolbar is clamped inside horizontally.
    drag(v, QRect(QPoint(kDesktopW - 60, 40), QPoint(kDesktopW - 4, 120)));
    verifyToolbarContained(overlay, kDesktopW);
    QVERIFY(bar(overlay)->geometry().right() <= overlay->rect().right()
            || bar(overlay)->width() > kDesktopW / v.d);

    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioMagnifierCopiesColorInHexRgbAndOklch() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    // (350,250) is bare desktop in band 3 and outside every window, so only the magnifier shows.
    move(v, QPoint(340, 240));
    move(v, QPoint(350, 250));
    QVERIFY(!toolbarVisible(overlay));
    const QPoint sampled = v.floorPhys(v.toLocal(QPoint(350, 250)));
    QVERIFY(!QRect(20, 240, 200, 50).contains(sampled));        // not over Terminal
    const QString hex = bandColor(sampled.x()).name(QColor::HexRgb).toUpper();

    QTest::keyClick(overlay, Qt::Key_C, Qt::NoModifier);
    QCOMPARE(QGuiApplication::clipboard()->text(), hex);

    QTest::keyClick(overlay, Qt::Key_Shift, Qt::NoModifier);
    QTest::keyClick(overlay, Qt::Key_C, Qt::NoModifier);
    const QColor c = bandColor(sampled.x());
    QCOMPARE(QGuiApplication::clipboard()->text(),
             QStringLiteral("%1,%2,%3").arg(c.red()).arg(c.green()).arg(c.blue()));

    QTest::keyClick(overlay, Qt::Key_Shift, Qt::NoModifier);
    QTest::keyClick(overlay, Qt::Key_C, Qt::NoModifier);
    const QString oklch = QGuiApplication::clipboard()->text();
    QVERIFY2(oklch.startsWith(QStringLiteral("oklch(")), qPrintable(oklch));

    // Cycle wraps back to HEX.
    QTest::keyClick(overlay, Qt::Key_Shift, Qt::NoModifier);
    QTest::keyClick(overlay, Qt::Key_C, Qt::NoModifier);
    QCOMPARE(QGuiApplication::clipboard()->text(), hex);

    QCOMPARE(requested.count(), 0);
    QTest::keyClick(overlay, Qt::Key_Escape);
    QTRY_COMPARE(requested.count(), 0);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioWheelTogglesSubElementVsWindowSnap() {
    // Wheel up → deepest UI sub-element (AddressBar 200x24 inside Browser).
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        const QPoint phys(150, 50);
        QVERIFY(QRect(60, 40, 200, 24).contains(v.rt(phys)));
        move(v, phys);
        wheel(overlay, v.toLocal(phys), 120);
        click(v, phys);
        QVERIFY(toolbarVisible(overlay));
        QVERIFY(barButton(overlay, "inlineWindowShadowBtn")->isHidden());   // sub-elements never get the handle
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(capture.lastOutcome().image.size(), QSize(200, 24));
        QCOMPARE(capture.lastOutcome().selectionGlobalRect, QRect(60, 40, 200, 24));
        QCOMPARE(capture.lastOutcome().windowTitle, QStringLiteral("AddressBar"));
        overlayFullyGone(std::move(overlay));
    }
    // Wheel down → top-level window under the cursor (Browser 280x200).
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        const QPoint phys(150, 50);
        move(v, phys);
        wheel(overlay, v.toLocal(phys), -120);
        click(v, phys);
        QVERIFY(!barButton(overlay, "inlineWindowShadowBtn")->isHidden());
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(capture.lastOutcome().image.size(), QSize(280, 200));
        QCOMPARE(capture.lastOutcome().windowTitle, QStringLiteral("Browser"));
        overlayFullyGone(std::move(overlay));
    }
}

void ScreenshotOverlayUiAutomationTest::scenarioClickSnapsTopmostOverlappingWindow() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    // (260,200) is inside both Dialog and Browser; Dialog is higher in Z-order.
    const QPoint phys(260, 200);
    QVERIFY(QRect(220, 180, 120, 80).contains(v.rt(phys)));
    move(v, phys + QPoint(2, 2));
    click(v, phys);
    QVERIFY(toolbarVisible(overlay));
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    const auto& out = capture.lastOutcome();
    QCOMPARE(out.image.size(), QSize(120, 80));
    QCOMPARE(out.selectionGlobalRect, QRect(220, 180, 120, 80));
    QCOMPARE(out.windowTitle, QStringLiteral("Dialog"));
    QCOMPARE(out.sourceApp, QStringLiteral("browser.exe"));
    QCOMPARE(std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend)->captureWindowCalls, 0);
    QCOMPARE(out.image.pixelColor(0, 0), bandColor(220));
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioWindowHandleCaptureShadowToggleByKeyAndButton() {
    auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
    // 1. 'S' toggles; toolbar button toggles; Enter reuses the toggled state.
    {
        backend->captureWindowEnabled = true;
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        click(v, QPoint(100, 100));
        QToolButton* shadow = barButton(overlay, "inlineWindowShadowBtn");
        QVERIFY(shadow && !shadow->isHidden() && shadow->isChecked());

        QTest::keyClick(overlay, Qt::Key_S, Qt::NoModifier);
        QVERIFY(!shadow->isChecked());
        shadow->click();
        QVERIFY(shadow->isChecked());
        QTest::keyClick(overlay, Qt::Key_S, Qt::NoModifier);
        QVERIFY(!shadow->isChecked());

        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 0);              // OFF → flat desktop crop
        QCOMPARE(capture.lastOutcome().image.size(), QSize(280, 200));
        overlayFullyGone(std::move(overlay));
    }
    // 2. 'S' ON → capture via window handle with RGBA rounded corners + shadow padding.
    {
        backend->captureWindowEnabled = true;
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        click(v, QPoint(100, 100));
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 1);
        QVERIFY(backend->lastIncludeShadow);
        QVERIFY(backend->lastRoundedCorners);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.rawBaseImage.size(), QSize(280 + kShadowPad * 2, 200 + kShadowPad * 2));
        QVERIFY(out.hasAlpha);
        QCOMPARE(out.rawBaseImage.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(out.rawBaseImage.pixelColor(kShadowPad, kShadowPad).alpha(), 0);
        QCOMPARE(out.rawBaseImage.pixelColor(kShadowPad + 10, kShadowPad + 10), QColor(0x14, 0x64, 0xDC, 0xFF));
        QCOMPARE(out.selectionGlobalRect,
                 QRect(40 - kShadowPad, 30 - kShadowPad, 280 + kShadowPad * 2, 200 + kShadowPad * 2));
        overlayFullyGone(std::move(overlay));
    }
    // 3. Option windowIncludeShadow=false starts with the handle capture disabled.
    {
        backend->captureWindowEnabled = true;
        backend->captureWindowCalls = 0;
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        ScreenshotCaptureOptions opts;
        opts.windowIncludeShadow = false;
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay, opts);
        QVERIFY(overlay);
        const View v(overlay);
        click(v, QPoint(100, 100));
        QToolButton* shadow = barButton(overlay, "inlineWindowShadowBtn");
        QVERIFY(shadow && !shadow->isHidden() && !shadow->isChecked());
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(backend->captureWindowCalls, 0);
        overlayFullyGone(std::move(overlay));
    }
}

void ScreenshotOverlayUiAutomationTest::scenarioOcrRecognizesCopiesAndCarriesTextIntoOutcome() {
    janus::plugin::ServiceLocator services;
    TwoLineOcrService ocr;
    services.registerService<janus::plugin::IOcrService>(&ocr);

    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    ScreenshotCaptureOptions opts;
    opts.services = &services;
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay, opts);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(60, 50), QPoint(320, 230)));
    QToolButton* ocrBtn = barButton(overlay, "inlineOcrBtn");
    QVERIFY(ocrBtn && !ocrBtn->isHidden() && !ocrBtn->isChecked());

    QTest::keyClick(overlay, Qt::Key_O, Qt::ControlModifier);
    QVERIFY(ocrBtn->isChecked());
    QVERIFY(!barButton(overlay, "inlineToolRect")->isChecked());   // OCR disarms any tool

    // Recognition is asynchronous; keep polling Ctrl+A until the full text lands in the clipboard.
    QTRY_VERIFY_WITH_TIMEOUT(
        (QTest::keyClick(overlay, Qt::Key_A, Qt::ControlModifier),
         QGuiApplication::clipboard()->text() == QStringLiteral("LINE ONE\nLINE TWO")),
        4000);

    // Ctrl+C with nothing box-selected copies everything as well.
    QGuiApplication::clipboard()->clear();
    QTest::keyClick(overlay, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("LINE ONE\nLINE TWO"));
    QCOMPARE(requested.count(), 0);                                 // Ctrl+C in OCR mode copies TEXT, not the image

    // Right-click leaves OCR mode but keeps the selection; Enter then copies the image.
    QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
    QVERIFY(!ocrBtn->isChecked());
    QVERIFY(toolbarVisible(overlay));
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    QVERIFY2(capture.lastOutcome().ocrText.isEmpty(),
             "leaving OCR mode via right-click must not carry stale text");
    overlayFullyGone(std::move(overlay));

    // Staying in OCR mode through Enter carries the recognized text into the outcome.
    QWidget owner2;
    ScreenshotCapture capture2(&owner2);
    QSignalSpy requested2(&capture2, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay2;
    beginRegion(owner2, capture2, overlay2, opts);
    QVERIFY(overlay2);
    const View v2(overlay2);
    drag(v2, QRect(QPoint(60, 50), QPoint(320, 230)));
    QGuiApplication::clipboard()->clear();                         // drop round-1 text first
    QTest::keyClick(overlay2, Qt::Key_O, Qt::ControlModifier);
    QTRY_VERIFY_WITH_TIMEOUT(
        (QTest::keyClick(overlay2, Qt::Key_A, Qt::ControlModifier),
         QGuiApplication::clipboard()->text() == QStringLiteral("LINE ONE\nLINE TWO")),
        4000);
    QTest::keyClick(overlay2, Qt::Key_Return);
    QTRY_COMPARE(requested2.count(), 1);
    QCOMPARE(capture2.lastOutcome().ocrText, QStringLiteral("LINE ONE\nLINE TWO"));
    QCOMPARE(capture2.lastOutcome().action, ScreenshotAction::Copy);
    overlayFullyGone(std::move(overlay2));
}

void ScreenshotOverlayUiAutomationTest::scenarioEscapeAtEveryStageCancelsCleanly() {
    // (a) Esc on the bare overlay before any selection.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        QTest::keyClick(overlay, Qt::Key_Escape);
        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(requested.count(), 0);
        overlayFullyGone(std::move(overlay));
    }
    // (b) Esc in the middle of a drag (button still held).
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, v.toLocal(QPoint(60, 50)));
        QTest::mouseMove(overlay, v.toLocal(QPoint(200, 150)));
        QTest::keyClick(overlay, Qt::Key_Escape);
        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(requested.count(), 0);
        overlayFullyGone(std::move(overlay));
    }
    // (c) Esc with a tool armed and an annotation already drawn.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
        QTest::keyClick(overlay, Qt::Key_R);
        drag(v, QRect(QPoint(80, 70), QPoint(120, 100)));
        QTest::keyClick(overlay, Qt::Key_Escape);
        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(requested.count(), 0);
        overlayFullyGone(std::move(overlay));
    }
    // (d) Esc while the inline text editor is open only closes the editor.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
        QTest::keyClick(overlay, Qt::Key_T);
        click(v, QPoint(100, 80));
        QLineEdit* edit = overlay->findChild<QLineEdit*>(QStringLiteral("overlayInlineTextEdit"));
        QVERIFY(edit && edit->isVisible());
        QTest::keyClick(edit, Qt::Key_Escape);
        QVERIFY(!edit->isVisible());
        QCOMPARE(cancelled.count(), 0);
        QVERIFY(overlay->isVisible());
        QVERIFY(capture.isActive());
        QTest::keyClick(overlay, Qt::Key_Escape);
        QTRY_COMPARE(cancelled.count(), 1);
        overlayFullyGone(std::move(overlay));
    }
    QCOMPARE(std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend)->liveSessions, 0);
}

void ScreenshotOverlayUiAutomationTest::scenarioOwnerHiddenDuringSelectionAndRestoredOnEveryExit() {
    auto run = [](int exitMode) {
        QWidget owner;
        owner.show();
        QTRY_VERIFY(owner.isVisible());
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy completed(&capture, &ScreenshotCapture::captureCompleted);
        bool ownerHiddenAtGrab = false;
        // Observe owner visibility at the exact moment the real grabDesktop() path reaches
        // the backend (default grabber, fake backend via the registry).
        auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
        backend->beforeCaptureHook = [&] { ownerHiddenAtGrab = !owner.isVisible(); };
        const auto clearHook = qScopeGuard([backend] { backend->beforeCaptureHook = nullptr; });
        Q_UNUSED(clearHook);
        capture.setCaptureDelayForTest(0);
        ScreenshotCaptureOptions opts;
        opts.mode = ScreenshotMode::Region;
        opts.hideOwnerWindow = true;
        QVERIFY(capture.beginWithOptions(opts));
        QTRY_VERIFY_WITH_TIMEOUT(captureOverlay() != nullptr, 3000);
        QPointer<QWidget> overlay = captureOverlay();
        const View v(overlay);
        QVERIFY(ownerHiddenAtGrab);
        QVERIFY(!owner.isVisible());
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
        QVERIFY(!owner.isVisible());

        if (exitMode == 2) {
            QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
            QTest::mouseClick(overlay, Qt::RightButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
            QTRY_COMPARE(cancelled.count(), 1);
        } else if (exitMode == 1) {
            QTest::keyClick(overlay, Qt::Key_Return);
            QTRY_COMPARE(requested.count(), 1);
            QTRY_COMPARE(completed.count(), 1);
        } else {
            QTest::keyClick(overlay, Qt::Key_Escape);
            QTRY_COMPARE(cancelled.count(), 1);
        }
        QTRY_VERIFY(owner.isVisible());
        QVERIFY(!capture.isActive());
        overlayFullyGone(std::move(overlay));
    };
    run(1);
    run(0);
    run(2);
}

void ScreenshotOverlayUiAutomationTest::scenarioDoubleClickInsideSelectionCopies() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);

    drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
    const QRect base = v.rt(QRect(QPoint(60, 50), QPoint(200, 150)));
    QTest::mouseDClick(overlay, Qt::LeftButton, Qt::NoModifier, v.toLocal(QPoint(100, 80)));
    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(requested.first().at(1).value<ScreenshotAction>(), ScreenshotAction::Copy);
    QCOMPARE(capture.lastOutcome().selectionGlobalRect, base);
    overlayFullyGone(std::move(overlay));
}

// =======================================================================================
// Mixed-DPI dual monitor (Windows PMv2 layout: contiguous physical canvas, disjoint Qt
// logical rects). The overlay is bound to ONE screen whose DPR comes from QT_SCALE_FACTOR;
// frames A (175%) and B (100%) report their own DPRs independently of it.
// =======================================================================================

void ScreenshotOverlayUiAutomationTest::scenarioDualMonitorOverlayCoversWholePhysicalVirtualDesktop() {
    installDualMonitorBackend();
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay, kDualPv.topLeft());
    // Overlay position is the physical virtual-desktop origin; its logical size is the physical
    // size divided by the overlay's own DPR — no monitor is left uncovered, no void is painted.
    QCOMPARE(overlay->geometry().topLeft(), kDualPv.topLeft());
    QCOMPARE(overlay->size(), v.localSize(kDualPv.size()));
    // Every physical point of both monitors maps to a point INSIDE the overlay, with ≤1 px drift.
    for (const QPoint& p : {QPoint(0, -200), QPoint(1919, 879), QPoint(1920, -200),
                            QPoint(kDualPv.right(), kDualPv.bottom()), QPoint(1500, 100),
                            QPoint(1920, 60), QPoint(kMonBPhys.right(), kMonBPhys.top())}) {
        verifyNoDrift(v, p);
        // The far edge can round to a half logical pixel (1899/2 = 949.5 → 950) which QTest cannot
        // send as a QPoint; a real mouse produces it from the physical position. Allow at most
        // that one logical px past the overlay edge.
        QVERIFY2(overlay->rect().adjusted(0, 0, 1, 1).contains(v.toLocal(p)),
                 qPrintable(QStringLiteral("physical %1 maps outside overlay %2")
                                .arg(qs(QRect(p, QSize(1, 1)))).arg(qs(overlay->rect()))));
    }
    // A pointer 1 logical px right of the last column is outside; nothing wraps or clamps.
    QVERIFY(!overlay->rect().contains(v.toLocal(QPoint(kDualPv.right() + 2, 0))));

    QTest::keyClick(overlay, Qt::Key_Escape);
    QTRY_COMPARE(cancelled.count(), 1);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioDualMonitorFullScreenHasNoSeamGap() {
    installDualMonitorBackend();
    QWidget owner;
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    QSignalSpy captured(&capture, &ScreenshotCapture::captured);
    QSignalSpy failed(&capture, &ScreenshotCapture::failed);
    QVERIFY(capture.begin(ScreenshotMode::FullScreen));
    QTRY_COMPARE(captured.count(), 1);
    QCOMPARE(failed.count(), 0);
    const QImage img = captured.first().at(0).value<QImage>();
    QCOMPARE(img.size(), kDualPv.size());
    // Physical x=399 is the last column of A, x=400 the first column of B: contiguous, no gap,
    // and B is NOT upscaled by A's 175% (its 320 px stay 320 px).
    QCOMPARE(img.pixelColor(kMonAPhys.right() - 1, 200 + 150), bandColor(1919));
    QCOMPARE(img.pixelColor(kMonBPhys.left(), 200 + 150), kMonBGreen);
    QCOMPARE(img.pixelColor(kMonBPhys.x() + 600, 200 + (-200 + 840)), kMonBMarker);
    QCOMPARE(img.pixelColor(kMonBPhys.x() + kMonBPhys.width() - 1, 200 + (-200 + kMonBPhys.height() - 1)), kMonBMarker);
    // selectionGlobalRect is documented as the Qt LOGICAL rectangle: the union of the frames'
    // logical rects, void included — not the physical canvas.
    QCOMPARE(capture.lastOutcome().selectionGlobalRect, kDualLogical);
    // The staggered strip above A (x<400, y<0) is covered by no monitor: a full-virtual-desktop
    // capture keeps it transparent rather than inventing pixels.
    QCOMPARE(img.pixelColor(100, 20).alpha(), 0);
    QCOMPARE(img.pixelColor(kMonAPhys.right() - 1, 49).alpha(), 0);
    QCOMPARE(img.pixelColor(kMonBPhys.left(), 49), kMonBGreen);   // B starts exactly where it should
}

void ScreenshotOverlayUiAutomationTest::scenarioDualMonitorSecondaryIsNeverResampledByPrimaryDpi() {
    installDualMonitorBackend();
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay, kDualPv.topLeft());

    // Drag entirely on B (100%): output must be exactly the physical size at DPR 1.0.
    const QRect want(QPoint(2460, 600), QPoint(2580, 680));    // 120 x 80 physical on B, contains the marker
    const QRect seen = v.rt(want);
    QVERIFY(kMonBPhys.contains(seen));
    QVERIFY2(qAbs(seen.width() - 120) <= 2 && qAbs(seen.height() - 80) <= 2, qPrintable(qs(seen)));
    drag(v, want);
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    const auto& out = capture.lastOutcome();
    QCOMPARE(out.image.size(), seen.size());
    QCOMPARE(out.image.devicePixelRatio(), 1.0);              // NOT 1.75 from the primary
    QCOMPARE(out.image.pixelColor(kMonBPhys.x() + 600 - seen.left(), kMonBPhys.y() + 840 - seen.top()),
             kMonBMarker);
    // The logical rect lives in B's own coordinate space (identity at 100%).
    QCOMPARE(out.selectionGlobalRect, seen);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioDualMonitorCrossSeamDragComposesWithoutGap() {
    installDualMonitorBackend();
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay, kDualPv.topLeft());

    // 60 x 40 physical straddling the A|B seam at x=400, on rows covered by BOTH monitors
    // (A exists only for y >= 0, B for y >= -50).
    const QRect want(QPoint(1900, 10), QPoint(1960, 50));     // columns 1900..1959, rows 10..49
    const QRect seen = v.rt(want);
    QVERIFY2(qAbs(seen.width() - 60) <= 2 && qAbs(seen.height() - 40) <= 2, qPrintable(qs(seen)));
    QVERIFY(kMonAPhys.contains(QPoint(seen.left(), seen.top())));
    QVERIFY(kMonBPhys.contains(QPoint(seen.right(), seen.bottom())));
    drag(v, want);
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    const QImage img = capture.lastOutcome().image;
    QCOMPARE(img.size(), seen.size());
    QCOMPARE(capture.lastOutcome().selectionGlobalRect, seen);
    // Middle row: the last A column (399) and the first B column (400) are adjacent pixels —
    // no logical void [229,400) leaks into the picture.
    const int midRow = 30 - seen.top();
    QCOMPARE(img.pixelColor(1919 - seen.left(), midRow), bandColor(1919));
    QCOMPARE(img.pixelColor(1920 - seen.left(), midRow), kMonBGreen);
    QCOMPARE(img.pixelColor(0, 0), bandColor(seen.left()));
    QCOMPARE(img.pixelColor(img.width() - 1, img.height() - 1), kMonBGreen);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioDualMonitorSnapMapsSelectionToEachScreensLogicalRect() {
    installDualMonitorBackend();
    // Window on the 100% secondary: logical == physical, image is 1:1.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay, kDualPv.topLeft());
        const QPoint phys(2400, 80);
        QVERIFY(kNotesPhys.contains(v.rt(phys)));
        QVERIFY(!kDialogPhys.contains(v.rt(phys)));
        move(v, phys + QPoint(3, 3));
        click(v, phys);
        QVERIFY(toolbarVisible(overlay));
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), kNotesPhys.size());
        QCOMPARE(out.image.devicePixelRatio(), 1.0);
        QCOMPARE(out.selectionGlobalRect, kNotesPhys);
        QCOMPARE(out.windowTitle, QStringLiteral("Notes"));
        // Toolbar must stay inside the overlay when the snapped window sits on the staggered monitor.
        verifyToolbarContained(overlay, kMonBPhys.width());
        overlayFullyGone(std::move(overlay));
    }
    // Window on the 175% primary: image is 1:1 physical, logical rect is phys/1.7467 per edge
    // and stays inside A's Qt logical rect (never inside the void).
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay, kDualPv.topLeft());
        const QPoint phys(1500, 840);
        QVERIFY(kDialogPhys.contains(v.rt(phys)));
        move(v, phys + QPoint(3, 3));
        click(v, phys);
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        const auto& out = capture.lastOutcome();
        QCOMPARE(out.image.size(), kDialogPhys.size());
        QCOMPARE(out.image.devicePixelRatio(), 1.75);
        QCOMPARE(out.selectionGlobalRect, kDialogLog);
        QVERIFY(kMonALog.contains(out.selectionGlobalRect));
        QVERIFY(!kMonBLog.intersects(out.selectionGlobalRect));
        QCOMPARE(out.windowTitle, QStringLiteral("Dialog"));
        overlayFullyGone(std::move(overlay));
    }
}

// Chrome follows the monitor it is drawn on (ShareX dce413f35). The overlay still owns ONE
// devicePixelRatio, but ScreenshotOverlay scales the toolbar (InlineAnnotationBar::setUiScale),
// magnifier, hint bar, chips and handles by monitorDpr / overlayDpr, so their apparent size is
// the same on every monitor of a mixed-DPI desktop and the bar fits each monitor. This scenario
// used to pin the opposite (known-limitation) behaviour; it now asserts the fix.
void ScreenshotOverlayUiAutomationTest::scenarioDualMonitorChromeIsLaidOutInOverlayDpiNotMonitorDpi() {
    installDualMonitorBackend();
    int logicalBarHeightOnA = 0;
    int logicalBarHeightOnB = 0;
    int logicalBarWidthOnA = 0;
    int logicalBarWidthOnB = 0;
    qreal overlayDpr = 1.0;
    // Snap a window on the 175% primary.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay, kDualPv.topLeft());
        overlayDpr = v.d;
        move(v, QPoint(1503, 843));
        click(v, QPoint(1500, 840));
        QVERIFY(toolbarVisible(overlay));
        logicalBarHeightOnA = bar(overlay)->height();
        logicalBarWidthOnA = bar(overlay)->width();
        verifyToolbarContained(overlay, kMonAPhys.width());
        QTest::keyClick(overlay, Qt::Key_Escape);
        QTRY_VERIFY(!capture.isActive());
        overlayFullyGone(std::move(overlay));
    }
    // Snap a window on the 100% secondary.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay, kDualPv.topLeft());
        move(v, QPoint(2403, 83));
        click(v, QPoint(2400, 80));
        QVERIFY(toolbarVisible(overlay));
        logicalBarHeightOnB = bar(overlay)->height();
        logicalBarWidthOnB = bar(overlay)->width();
        verifyToolbarContained(overlay, kMonBPhys.width());
        QTest::keyClick(overlay, Qt::Key_Escape);
        QTRY_VERIFY(!capture.isActive());
        overlayFullyGone(std::move(overlay));
    }
    QVERIFY(logicalBarHeightOnA > 0 && logicalBarHeightOnB > 0);
    // Chrome is laid out in the overlay's logical space and scaled by monitorDpr / overlayDpr,
    // so its APPARENT size — device pixels divided by the monitor's own DPR — matches on both
    // monitors. (Literal device-pixel equality would be the old bug: a 63 px bar on a 100%.)
    const int deviceA = qRound(logicalBarHeightOnA * overlayDpr);
    const int deviceB = qRound(logicalBarHeightOnB * overlayDpr);
    const double apparentA = deviceA / 1.75;
    const double apparentB = deviceB / 1.0;
    qInfo().noquote() << QStringLiteral("[ChromeScale] overlay dpr=%1 | toolbar logical height A=%2 B=%3 | device px A=%4 B=%5 | apparent (device/monitorDpr) A=%6 B=%7 | logical width A=%8 B=%9")
                             .arg(overlayDpr).arg(logicalBarHeightOnA).arg(logicalBarHeightOnB)
                             .arg(deviceA).arg(deviceB).arg(apparentA, 0, 'f', 1).arg(apparentB, 0, 'f', 1)
                             .arg(logicalBarWidthOnA).arg(logicalBarWidthOnB);
    QVERIFY2(qAbs(apparentA - 36.0) <= 3.0, "36 monitor-logical px on the 175% primary");
    QVERIFY2(qAbs(apparentB - apparentA) <= 3.0, "same apparent height on the 100% secondary");
    // Both bars fit their monitor in the overlay's logical space.
    QVERIFY2(logicalBarWidthOnA <= kMonAPhys.width() / overlayDpr + 1, "toolbar fits the primary");
    QVERIFY2(logicalBarWidthOnB <= kMonBPhys.width() / overlayDpr + 1, "toolbar fits the secondary");
}

// =======================================================================================
// Overlay screen binding (ShareX 6ac07c199): the single virtual-desktop overlay must be created
// on the monitor Windows will take its DPI from — the one it overlaps most — or Qt's scale and
// Windows' disagree on mixed-DPI setups. The heuristic is a pure function so it can be checked
// on a single-screen offscreen CI.
// =======================================================================================

void ScreenshotOverlayUiAutomationTest::scenarioHandlesAndMagnifierFollowMonitorScale() {
    // Same heuristic as the overlay: the frame dominating a physical rect sets the scale
    // (frameDpr / overlayDpr), and the handle tolerance is max(3, round(10*scale) - 2).
    const auto frameScale = [](const QRect& phys, qreal overlayDpr) {
        const QRect frames[] = {kMonAPhys, kMonBPhys};
        const qreal dprs[] = {1.75, 1.0};
        int index = -1;
        qint64 best = 0;
        for (int i = 0; i < 2; ++i) {
            const QRect inter = frames[i].intersected(phys);
            const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
            if (area > best) { best = area; index = i; }
        }
        return dprs[index] / overlayDpr;
    };
    const auto tolerance = [](qreal scale) { return std::max(3, std::max(1, qRound(10 * scale)) - 2); };
    struct Case { const char* name; bool primary; QRect want; };
    const Case cases[] = {
        {"175% primary",   true,  QRect(QPoint(300, 300), QPoint(700, 600))},
        {"100% secondary", false, QRect(QPoint(2460, 600), QPoint(2580, 680))},
    };
    qreal scaleA = 0.0, scaleB = 0.0;
    for (const Case& c : cases) {
        installDualMonitorBackend();
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY2(overlay, c.name);
        const View v(overlay, kDualPv.topLeft());
        const qreal scale = frameScale(c.want, v.d);
        (c.primary ? scaleA : scaleB) = scale;
        const int tol = tolerance(scale);
        drag(v, c.want);
        const QRect physSel = v.rt(c.want);
        const QRect localSel = v.localOf(physSel);
        const QPoint corner(localSel.left() + localSel.width(), localSel.top() + localSel.height());

        // Inside the tolerance: the corner handle resizes to the release point.
        const QPoint hitPress = corner - QPoint(tol - 1, tol - 1);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, hitPress);
        QTest::mouseMove(overlay, hitPress + QPoint(tol + 4, tol + 3));
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, hitPress + QPoint(tol + 4, tol + 3));
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        const QPoint newBr = v.toPhys(hitPress + QPoint(tol + 4, tol + 3));
        const QSize expectedSize(newBr.x() - physSel.left(), newBr.y() - physSel.top());
        QVERIFY2(expectedSize.width() > 0 && expectedSize.height() > 0,
                 qPrintable(QStringLiteral("%1: resize geometry").arg(c.name)));
        QCOMPARE(capture.lastOutcome().image.size(), expectedSize);
        overlayFullyGone(std::move(overlay));
    }
    // Outside the tolerance (but inside the box): the same gesture moves the box instead.
    for (const Case& c : cases) {
        installDualMonitorBackend();
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY2(overlay, c.name);
        const View v(overlay, kDualPv.topLeft());
        const qreal scale = frameScale(c.want, v.d);
        const int tol = tolerance(scale);
        drag(v, c.want);
        const QRect physSel = v.rt(c.want);
        const QRect localSel = v.localOf(physSel);
        const QPoint corner(localSel.left() + localSel.width(), localSel.top() + localSel.height());
        const QPoint missPress = corner - QPoint(tol + 2, tol + 2);
        QVERIFY2(localSel.contains(missPress),
                 qPrintable(QStringLiteral("%1: miss press must stay inside the box").arg(c.name)));
        const QPoint delta(5, 4);
        QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, missPress);
        QTest::mouseMove(overlay, missPress + delta);
        QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, missPress + delta);
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(capture.lastOutcome().image.size(), physSel.size());     // moved, size kept
        QPoint expectedTl = physSel.topLeft() + (v.toPhys(missPress + delta) - v.toPhys(missPress));
        if (c.primary) {   // reported in A's Qt logical space: per-edge /sx,/sy like the product
            const double sx = double(kMonAPhys.width()) / kMonALog.width();
            const double sy = double(kMonAPhys.height()) / kMonALog.height();
            expectedTl = QPoint(kMonALog.x() + qRound(expectedTl.x() / sx),
                                kMonALog.y() + qRound(expectedTl.y() / sy));
        }
        QCOMPARE(capture.lastOutcome().selectionGlobalRect.topLeft(), expectedTl);
        overlayFullyGone(std::move(overlay));
    }
    // The higher-DPI primary gets the larger handles; at overlay dpr 1.75 the secondary's
    // tolerance is exactly 4 (scale 0.571).
    QVERIFY2(scaleA > scaleB, "primary scale exceeds secondary scale");
    if (qFuzzyCompare(scaleA, 1.0))
        QCOMPARE(tolerance(scaleB), 4);
    // Magnifier on the secondary at the scaled size still samples the pixel under the cursor:
    // B-local (600,840) is the marker; 'C' must copy its hex. Its physical position (2520,640)
    // maps to an exact logical point at every scale factor (2520 and 640+200 are multiples of
    // 1.25..3), so the overlay's floor(cursor*dpr) sampling lands on it without +-1 px drift.
    {
        installDualMonitorBackend();
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay, kDualPv.topLeft());
        moveDirect(v, QPoint(1920 + 600, -200 + 840));
        QTest::keyClick(overlay, Qt::Key_C, Qt::NoModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), kMonBMarker.name(QColor::HexRgb).toUpper());
        QTest::keyClick(overlay, Qt::Key_Escape);
        overlayFullyGone(std::move(overlay));
    }
}

void ScreenshotOverlayUiAutomationTest::scenarioOverlayBindsToLargestOverlapScreen() {
    // Same layout as the dual-monitor backend: A 175% 400x300, B 100% 1500x220 (staggered up).
    auto dualDesktop = [](QRect physB = kMonBPhys) {
        ScreenshotDesktop d;
        ScreenshotFrame a;
        a.geometry = kMonALog; a.image = QImage(kMonAPhys.size(), QImage::Format_RGBA8888);
        a.devicePixelRatio = 1.75; a.name = QStringLiteral("DISPLAY1"); a.physicalGeometry = kMonAPhys;
        ScreenshotFrame b;
        b.geometry = QRect(physB.topLeft(), physB.size()); b.image = QImage(physB.size(), QImage::Format_RGBA8888);
        b.devicePixelRatio = 1.0; b.name = QStringLiteral("DISPLAY2"); b.physicalGeometry = physB;
        d.frames = {a, b};
        d.geometry = kMonALog.united(b.geometry);
        d.physicalGeometry = kMonAPhys.united(physB);
        return d;
    };
    const QList<ScreenshotScreenCandidate> byName = {
        {QStringLiteral("DISPLAY1"), kMonALog},
        {QStringLiteral("DISPLAY2"), QRect(kMonBPhys.topLeft(), kMonBPhys.size())},
    };

    // 1. Largest physical frame wins by name match: A (2 073 600 px) over B (1 440 000 px).
    QCOMPARE(chooseOverlayScreenIndex(dualDesktop(), byName), 0);

    // 2. Names disagree (Qt screen names differ from backend names): logical-geometry overlap decides.
    const QList<ScreenshotScreenCandidate> byGeometry = {
        {QStringLiteral("HDMI-1"), kMonALog},
        {QStringLiteral("DP-1"), QRect(kMonBPhys.topLeft(), kMonBPhys.size())},
    };
    QCOMPARE(chooseOverlayScreenIndex(dualDesktop(), byGeometry), 0);

    // 3. Only the part of a frame on the physical desktop counts: B is 6000x900 raw (5.4 M)
    //    but just 1600x900 (1.44 M) lies on the desktop, so A (2.07 M) wins.
    ScreenshotDesktop clipped = dualDesktop(QRect(1920, -200, 6000, 900));
    clipped.geometry = kMonALog.united(clipped.frames.at(1).geometry);
    clipped.physicalGeometry = kDualPv;                    // A fully on it, B cut at x=3520
    QCOMPARE(chooseOverlayScreenIndex(clipped, byName), 0);

    // 4. Identical monitors tie -> first frame in enumeration order, deterministically.
    ScreenshotDesktop tie = dualDesktop();
    tie.frames[1].image = QImage(kMonAPhys.size(), QImage::Format_RGBA8888);
    tie.frames[1].geometry = kMonALog.translated(kMonALog.width(), 0);
    tie.frames[1].physicalGeometry = kMonAPhys.translated(kMonAPhys.width(), 0);
    tie.geometry = kMonALog.united(tie.frames[1].geometry);
    tie.physicalGeometry = kMonAPhys.united(tie.frames[1].physicalGeometry);
    QCOMPARE(chooseOverlayScreenIndex(tie, byName), 0);

    // 5. Nothing matches (no names, disjoint logical geometry) -> -1: caller falls back to the
    //    screen under the physical cursor, then the primary screen.
    ScreenshotDesktop anon = dualDesktop();
    anon.frames[0].name.clear(); anon.frames[1].name.clear();
    const QList<ScreenshotScreenCandidate> elsewhere = {
        {QStringLiteral("X"), QRect(5000, 5000, 100, 100)},
        {QStringLiteral("Y"), QRect(6000, 6000, 100, 100)},
    };
    QCOMPARE(chooseOverlayScreenIndex(anon, elsewhere), -1);
    QCOMPARE(chooseOverlayScreenIndex(anon, {}), -1);

    // 6. No physical layout (macOS/Linux logical canvas) -> not applicable.
    ScreenshotDesktop logical;
    logical.geometry = QRect(0, 0, 800, 600);
    logical.frames.push_back({logical.geometry, QImage(800, 600, QImage::Format_RGBA8888), 2.0, {}});
    QVERIFY(!logical.hasPhysicalLayout());
    QCOMPARE(chooseOverlayScreenIndex(logical, byName), -1);

    // 7. On this (single-screen) host the real overlay still binds before it is stretched: the
    //    overlay geometry equals the whole physical desktop in the overlay's own logical units.
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);
    QCOMPARE(overlay->geometry(), QRect(QPoint(0, 0), v.localSize(QSize(kDesktopW, kDesktopH))));
    QCOMPARE(overlay->screen(), QGuiApplication::primaryScreen());
    QTest::keyClick(overlay, Qt::Key_Escape);
    overlayFullyGone(std::move(overlay));
}

// =======================================================================================
// Environment changes during an active session. The overlay shows a frozen snapshot; once the
// physical layout changes (or the workstation locks) that snapshot no longer matches the screen,
// so the session must end as a clean cancel with a reason instead of cropping stale pixels.
// =======================================================================================

void ScreenshotOverlayUiAutomationTest::scenarioDisplayLayoutChangeCancelsActiveRegionSessionWithNotice() {
    auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
    for (const char* trigger : {"screenGeometryChanged", "physicalDotsPerInchChanged",
                                "screenAdded", "screenRemoved"}) {
        QWidget owner;
        owner.show();
        QTRY_VERIFY(owner.isVisible());
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QSignalSpy failed(&capture, &ScreenshotCapture::failed);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay, ScreenshotCaptureOptions{}, /*hideOwner=*/true);
        QVERIFY2(overlay, trigger);
        QVERIFY(!owner.isVisible());
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
        QVERIFY(capture.isActive());
        QVERIFY(cancelled.isEmpty() && notices.isEmpty());
        const int releasesBefore = backend->releaseCalls;

        fireDisplayLayoutChange(trigger);

        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(notices.count(), 1);
        QCOMPARE(notices.first().first().toString(), QString::fromUtf8(kDisplayChangeNotice));
        QCOMPARE(requested.count(), 0);
        QCOMPARE(failed.count(), 0);
        QVERIFY(backend->releaseCalls > releasesBefore);
        QVERIFY(!capture.isActive());
        QTRY_VERIFY(owner.isVisible());
        overlayFullyGone(std::move(overlay));
    }
}

void ScreenshotOverlayUiAutomationTest::scenarioDisplayLayoutChangeCancelsWindowAndScrollSessionsWithNotice() {
    auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
    // Window mode shares the overlay path.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
        ScreenshotCaptureOptions opts;
        opts.mode = ScreenshotMode::Window;
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay, opts);
        QVERIFY(overlay);
        const View v(overlay);
        move(v, QPoint(103, 103));
        click(v, QPoint(100, 100));                       // snap Browser
        QVERIFY(toolbarVisible(overlay));
        const int releasesBefore = backend->releaseCalls;
        fireDisplayLayoutChange("screenGeometryChanged");
        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(notices.count(), 1);
        QCOMPARE(notices.first().first().toString(), QString::fromUtf8(kDisplayChangeNotice));
        QVERIFY(backend->releaseCalls > releasesBefore);
        QVERIFY(!capture.isActive());
        overlayFullyGone(std::move(overlay));
    }
    // Scroll mode: the overlay is already gone, the ScrollCaptureController owns the session.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        capture.setScrollConfigurerForTest([](ScrollCaptureController& c) {
            c.setStitcher(std::make_unique<SingleFramePassThroughStitcher>());
            c.setWheelInjectorForTest([](const QPoint&, int) { return true; });
        });
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
        QSignalSpy failed(&capture, &ScreenshotCapture::failed);
        ScreenshotCaptureOptions opts;
        opts.mode = ScreenshotMode::ScrollRegion;
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay, opts);
        QVERIFY(overlay);
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(260, 250)));  // ≥ 16x32 → scroll capture starts
        QTRY_VERIFY(overlay.isNull());
        QTRY_VERIFY(capture.activeScrollController() != nullptr
                    && capture.activeScrollController()->isActive());
        QVERIFY(cancelled.isEmpty() && notices.isEmpty() && failed.isEmpty());
        const int releasesBefore = backend->releaseCalls;

        fireDisplayLayoutChange("screenGeometryChanged");

        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(notices.count(), 1);
        QCOMPARE(notices.first().first().toString(), QString::fromUtf8(kDisplayChangeNotice));
        QCOMPARE(failed.count(), 0);
        QVERIFY(backend->releaseCalls > releasesBefore);
        QTRY_VERIFY(capture.activeScrollController() == nullptr);
        QVERIFY(!capture.isActive());
    }
}

void ScreenshotOverlayUiAutomationTest::scenarioSessionLockCancelsActiveSessionWithNotice() {
#ifndef Q_OS_WIN
    QSKIP("WM_WTSSESSION_CHANGE is a Win32 message");
#else
    auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
    // Another session reason must not cancel: the session stays usable and finishes normally.
    {
        QWidget owner;
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay);
        QVERIFY(overlay);
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
        sendWtsSessionMessage(WTS_SESSION_UNLOCK);
        QTest::qWait(60);
        QCOMPARE(cancelled.count(), 0);
        QCOMPARE(notices.count(), 0);
        QVERIFY(capture.isActive());
        QVERIFY(overlay);
        QTest::keyClick(overlay, Qt::Key_Return);
        QTRY_COMPARE(requested.count(), 1);
        QCOMPARE(notices.count(), 0);
        overlayFullyGone(std::move(overlay));
    }
    // WTS_SESSION_LOCK during a session → cancel with the lock notice; owner restored.
    {
        QWidget owner;
        owner.show();
        QTRY_VERIFY(owner.isVisible());
        ScreenshotCapture capture(&owner);
        QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
        QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
        QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);
        QPointer<QWidget> overlay;
        beginRegion(owner, capture, overlay, ScreenshotCaptureOptions{}, /*hideOwner=*/true);
        QVERIFY(overlay);
        const View v(overlay);
        drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
        const int releasesBefore = backend->releaseCalls;

        sendWtsSessionMessage(WTS_SESSION_LOCK);

        QTRY_COMPARE(cancelled.count(), 1);
        QCOMPARE(notices.count(), 1);
        QCOMPARE(notices.first().first().toString(), QString::fromUtf8(kSessionLockNotice));
        QCOMPARE(requested.count(), 0);
        QVERIFY(backend->releaseCalls > releasesBefore);
        QVERIFY(!capture.isActive());
        QTRY_VERIFY(owner.isVisible());
        overlayFullyGone(std::move(overlay));
    }
#endif
}

void ScreenshotOverlayUiAutomationTest::scenarioDisplayChangeDuringCountdownDoesNotCancel() {
    QWidget owner;
    ScreenshotCapture capture(&owner);
    capture.setCaptureDelayForTest(0);
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
    ScreenshotCaptureOptions opts;
    opts.delaySeconds = 1;
    QVERIFY(capture.beginWithOptions(opts));
    QTRY_VERIFY(countdownPill() != nullptr);
    QVERIFY(capture.isActive());

    // Nothing has been grabbed yet; the capture after the countdown sees the new layout anyway.
    fireDisplayLayoutChange("screenGeometryChanged");
    QTest::qWait(80);
    QCOMPARE(cancelled.count(), 0);
    QCOMPARE(notices.count(), 0);
    QVERIFY(capture.isActive());

    QTRY_VERIFY(captureOverlay() != nullptr);
    QPointer<QWidget> overlay = captureOverlay();
    // A user cancel afterwards carries no notice.
    QTest::keyClick(overlay, Qt::Key_Escape);
    QTRY_COMPARE(cancelled.count(), 1);
    QCOMPARE(notices.count(), 0);
    overlayFullyGone(std::move(overlay));
}

void ScreenshotOverlayUiAutomationTest::scenarioEnvironmentWatchIsInertWhenIdleAndRearmsForTheNextSession() {
    auto backend = std::static_pointer_cast<UiAutomationDesktopBackend>(g_backend);
    QWidget owner;
    ScreenshotCapture capture(&owner);
    QSignalSpy cancelled(&capture, &ScreenshotCapture::cancelled);
    QSignalSpy notices(&capture, &ScreenshotCapture::cancelNotice);
    QSignalSpy requested(&capture, &ScreenshotCapture::captureRequested);

    // Idle: layout signals and a lock message are ignored, nothing is armed.
    fireDisplayLayoutChange("screenGeometryChanged");
    fireDisplayLayoutChange("screenRemoved");
#ifdef Q_OS_WIN
    sendWtsSessionMessage(WTS_SESSION_LOCK);
#endif
    QTest::qWait(40);
    QCOMPARE(cancelled.count(), 0);
    QCOMPARE(notices.count(), 0);
    QVERIFY(!capture.isActive());

    // Session A: a layout change cancels it (watch armed for the session).
    QPointer<QWidget> overlay;
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v(overlay);
    drag(v, QRect(QPoint(60, 50), QPoint(200, 150)));
    fireDisplayLayoutChange("screenAdded");
    QTRY_COMPARE(cancelled.count(), 1);
    QCOMPARE(notices.count(), 1);
    overlayFullyGone(std::move(overlay));

    // Idle again: the watch was disarmed by the cancel, so another change does nothing.
    fireDisplayLayoutChange("screenGeometryChanged");
    QTest::qWait(40);
    QCOMPARE(cancelled.count(), 1);

    // Session B: the same instance re-arms, so a change cancels again.
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v2(overlay);
    drag(v2, QRect(QPoint(60, 50), QPoint(200, 150)));
    fireDisplayLayoutChange("screenRemoved");
    QTRY_COMPARE(cancelled.count(), 2);
    QCOMPARE(notices.count(), 2);
    overlayFullyGone(std::move(overlay));

    // Session C: with no environment change the normal path is untouched.
    beginRegion(owner, capture, overlay);
    QVERIFY(overlay);
    const View v3(overlay);
    drag(v3, QRect(QPoint(60, 50), QPoint(200, 150)));
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_COMPARE(requested.count(), 1);
    QCOMPARE(cancelled.count(), 2);
    QCOMPARE(notices.count(), 2);
    overlayFullyGone(std::move(overlay));
    QVERIFY(backend->liveSessions == 0);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotOverlayUiAutomation, ScreenshotOverlayUiAutomationTest)
#include "ScreenshotOverlayUiAutomationTest.moc"
