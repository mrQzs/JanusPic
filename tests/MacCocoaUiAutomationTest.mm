// MacCocoaUiAutomationTest — real Cocoa QPA UI automation (no offscreen blind spot).
//
// Runs with QT_QPA_PLATFORM=cocoa on a physical Mac (or a GUI CI runner). When
// no Aqua WindowServer session is available the process exits with code 77 so
// CTest reports it as Skipped instead of failing.
//
// Coverage (8 groups):
//  1. Fused title bar / brand badge real synthetic drag moves the NSWindow.
//  2. Frameless DialogTitleBar dialogs (About / Brand / Update) drag.
//  3. Fusion base style + 13px-baseline font metrics + traffic-light centering.
//  4. "截图 ▾" split button geometry / menu + 截屏专栏 library window.
//  5. Tool dialogs resizable/maximizable + dual-theme render snapshots.
//  6. Screen-recording permission denied -> friendly guidance (owner stays).
//  7. Full-screen overlay: y==0 menu-bar zero offset, survives owner hide,
//     selection + Enter copies to clipboard.
//  8. Tray (Accessory) residency: PinWindow stays visible across deactivation.

#import <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CGSession.h>

#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"
#include "janus/ui/UsageModes.h"
#include "janus/ui/ScreenshotLibraryWindow.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/UiKitPlatformRegistry.h"
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/PinWindow.h"
#include "janus/uikit/PinWindowManager.h"
#include "ScreenshotCapture.h"
#include "AboutDialog.h"
#include "BrandDialog.h"
#include "UpdateDialog.h"
#include "DialogTitleBar.h"

#include <QtTest>
#include <QAbstractButton>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QSignalSpy>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

using namespace janus;

namespace {

bool hasAquaSession() {
    CFDictionaryRef sess = CGSessionCopyCurrentDictionary();
    if (!sess) return false;
    bool onConsole = false;
    CFTypeRef v = CFDictionaryGetValue(sess, kCGSessionOnConsoleKey);
    if (v && CFGetTypeID(v) == CFBooleanGetTypeID()) {
        onConsole = CFBooleanGetValue(static_cast<CFBooleanRef>(v));
    }
    CFRelease(sess);
    return onConsole;
}

NSWindow* nsWindowFor(QWidget* w) {
    if (!w) return nil;
    const WId wid = w->internalWinId() ? w->internalWinId() : w->winId();
    if (!wid) return nil;
    id obj = (__bridge id)reinterpret_cast<void*>(static_cast<uintptr_t>(wid));
    if ([obj isKindOfClass:[NSWindow class]]) return static_cast<NSWindow*>(obj);
    if ([obj isKindOfClass:[NSView class]]) return [static_cast<NSView*>(obj) window];
    return nil;
}

QWidget* findTopLevelByObjectName(const QString& name) {
    const auto tops = QApplication::topLevelWidgets();
    for (QWidget* w : tops) {
        if (w && w->objectName() == name) return w;
    }
    return nullptr;
}

void synthesizeDrag(QWidget* target, const QPoint& pressLocal, const QPoint& delta) {
    QTest::mousePress(target, Qt::LeftButton, Qt::NoModifier, pressLocal);
    QTest::mouseMove(target, pressLocal + delta);
    QTest::mouseRelease(target, Qt::LeftButton, Qt::NoModifier, pressLocal + delta);
}

bool posNear(const QPoint& a, const QPoint& b, int tol = 1) {
    return qAbs(a.x() - b.x()) <= tol && qAbs(a.y() - b.y()) <= tol;
}

// Config-isolated MainWindow fixture (mirrors MainWindowChromeTest setup).
struct WindowFixture {
    base::ConfigStore cfg;
    core::CoreContext ctx;
    ui::ThemeService theme;
    QPointer<ui::MainWindow> window;

    explicit WindowFixture(const QString& scope, const QString& usageMode = {})
        : cfg(QStringLiteral("JanusPicTest"), scope),
          ctx(&base::Logger::instance(), &cfg),
          theme(&cfg, ctx.eventBus()) {
        ctx.registerBuiltinImageSources();
        if (!usageMode.isEmpty()) {
            cfg.set(QStringLiteral("ui/usageMode"), usageMode);
        }
        ctx.services()->registerService<plugin::IThemeService>(&theme);
        theme.apply();
        window = new ui::MainWindow(&ctx);
    }
    ~WindowFixture() {
        delete window;
        ctx.services()->unregisterService<plugin::IThemeService>();
    }
};

// Counting fake backend for the permission-gate / synthetic-desktop tests.
// Native window configuration is delegated to the real platform backend so the
// Cocoa NSWindow setup paths are exercised with synthetic pixels.
class FakeCaptureBackend final : public spi::IScreenCaptureBackend {
public:
    std::shared_ptr<spi::IScreenCaptureBackend> real;
    bool denied = false;
    int requestCalls = 0;
    int settingsCalls = 0;

    bool requiresUserPermissionGrant() const noexcept override { return true; }
    bool hasCapturePermission() const override { return !denied; }
    bool requestCapturePermission() override { ++requestCalls; return !denied; }
    void openSystemCapturePermissionSettings() override { ++settingsCalls; }
    std::vector<spi::WindowHitRect> enumerateVisibleWindows(
        const spi::NativeWindowHandle&) const override { return {}; }
    spi::PixelBuffer captureDisplayOrPortal(bool) override { return {}; }
    bool configureVirtualDesktopOverlayWindow(const spi::NativeWindowHandle& w,
                                              int32_t x, int32_t y, int32_t cw, int32_t ch) override {
        return real ? real->configureVirtualDesktopOverlayWindow(w, x, y, cw, ch) : false;
    }
    bool configurePersistentFloatingWindow(const spi::NativeWindowHandle& w) override {
        return real ? real->configurePersistentFloatingWindow(w) : false;
    }
    bool hideWindowForCapture(const spi::NativeWindowHandle& w) override {
        return real ? real->hideWindowForCapture(w) : false;
    }
    bool setWindowExcludedFromCapture(const spi::NativeWindowHandle& w, bool excluded) override {
        return real ? real->setWindowExcludedFromCapture(w, excluded) : false;
    }
};

QImage checkerboard(const QSize& physicalSize, qreal dpr) {
    QImage img(physicalSize, QImage::Format_RGBA8888);
    img.fill(Qt::white);
    QPainter p(&img);
    const int cell = qMax(8, qRound(32 * dpr));
    for (int y = 0; y < physicalSize.height(); y += cell) {
        for (int x = 0; x < physicalSize.width(); x += cell) {
            if (((x / cell) + (y / cell)) % 2 == 0) {
                p.fillRect(QRect(x, y, cell, cell), QColor(70, 110, 160));
            }
        }
    }
    p.end();
    img.setDevicePixelRatio(dpr);
    return img;
}

}  // namespace

// BrandDialog's constructor is protected (family base); expose it for the drag test.
class TestBrandDialog final : public ui::BrandDialog {
public:
    TestBrandDialog(const Frame& frame, janus::plugin::ThemeMode mode, QWidget* parent)
        : ui::BrandDialog(frame, mode, parent) {}
};

class MacCocoaUiAutomationTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void fusedTitleBarDragMovesWindow();
    void framelessDialogsDrag();
    void fusionStyleFontMetricsAndTrafficLights();
    void screenshotSplitButtonAndLibrary();
    void toolDialogsResizableAndDualTheme();
    void permissionDeniedShowsGuidance();
    void overlayZeroOffsetSurvivesOwnerHide();
    void trayResidencyPinSurvivesDeactivation();
};

void MacCocoaUiAutomationTest::initTestCase() {
    if (QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) != 0) {
        QSKIP("Requires QT_QPA_PLATFORM=cocoa (MACOS_NATIVE_QPA test)");
    }
    if (!hasAquaSession()) {
        QSKIP("No Aqua WindowServer console session; native Cocoa UI automation skipped");
    }
}

// 1. Fused title bar + brand badge drag; interactive buttons never drag.
void MacCocoaUiAutomationTest::fusedTitleBarDragMovesWindow() {
    WindowFixture f(QStringLiteral("CocoaDragMain"));
    auto* w = f.window.data();
    w->resize(1000, 700);
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));
    auto* bar = w->findChild<QToolBar*>(QStringLiteral("macTitleBar"));
    QVERIFY2(bar, "macOS fused title bar must exist under cocoa QPA");
    QCOMPARE(bar->height(), 38);

    const QPoint start = w->pos();
    const QPoint press(bar->width() - 60, bar->height() / 2);
    synthesizeDrag(bar, press, QPoint(40, 25));
    QVERIFY2(posNear(w->pos(), start + QPoint(40, 25)),
             qPrintable(QStringLiteral("title bar drag: expected delta (40,25), got (%1,%2)")
                            .arg(w->pos().x() - start.x()).arg(w->pos().y() - start.y())));
    NSWindow* ns = nsWindowFor(w);
    QVERIFY(ns);
    QVERIFY(qAbs(NSMinX(ns.frame) - w->pos().x()) <= 1.0);

    // Brand badge (child labels are mouse-transparent) drags too.
    auto* brand = w->findChild<QWidget*>(QStringLiteral("brandBadge"));
    QVERIFY(brand);
    const QPoint start2 = w->pos();
    synthesizeDrag(brand, QPoint(brand->width() / 2, brand->height() / 2), QPoint(-30, 15));
    QVERIFY(posNear(w->pos(), start2 + QPoint(-30, 15)));

    // Pressing a real tool button and releasing outside must NOT move the window.
    auto* openBtn = w->findChild<QToolButton*>(QStringLiteral("qbOpen"));
    QVERIFY(openBtn);
    const QPoint start3 = w->pos();
    QTest::mousePress(openBtn, Qt::LeftButton, Qt::NoModifier, openBtn->rect().center());
    QTest::mouseMove(openBtn, openBtn->rect().center() + QPoint(200, 200));
    QTest::mouseRelease(openBtn, Qt::LeftButton, Qt::NoModifier,
                        openBtn->rect().center() + QPoint(200, 200));
    QCOMPARE(w->pos(), start3);
}

// 2. Every frameless DialogTitleBar dialog drags via the shared controller.
void MacCocoaUiAutomationTest::framelessDialogsDrag() {
    WindowFixture f(QStringLiteral("CocoaDragDialogs"));
    auto* w = f.window.data();
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));

    ui::AboutInfo info;
    info.version = QStringLiteral("1.2.1");
    info.platform = QStringLiteral("macOS arm64");
    info.qtVersion = QString::fromLatin1(qVersion());
    auto* about = new ui::AboutDialog(info, plugin::ThemeMode::Light, w);
    about->setAttribute(Qt::WA_DeleteOnClose);
    about->show();
    QVERIFY(QTest::qWaitForWindowExposed(about));

    ui::BrandDialog::Frame frame;
    frame.title = QStringLiteral("Brand");
    frame.heading = QStringLiteral("JanusPic");
    frame.body = QStringLiteral("ONE VISION · TWO FACES");
    frame.width = 480;
    auto* brand = new TestBrandDialog(frame, plugin::ThemeMode::Light, w);
    brand->setAttribute(Qt::WA_DeleteOnClose);
    brand->show();
    QVERIFY(QTest::qWaitForWindowExposed(brand));

    auto* update = new ui::UpdateDialog(plugin::ThemeMode::Light, w);
    update->setAttribute(Qt::WA_DeleteOnClose);
    update->show();
    QVERIFY(QTest::qWaitForWindowExposed(update));

    const auto dragDialog = [](QDialog* dlg) {
        // DialogTitleBar subclasses rename the bar (aboutTitleBar etc.); find by class.
        QWidget* bar = nullptr;
        const auto children = dlg->findChildren<QWidget*>();
        for (QWidget* c : children) {
            if (QLatin1String(c->metaObject()->className()) == QLatin1String("janus::ui::DialogTitleBar")) {
                bar = c;
                break;
            }
        }
        QVERIFY(bar);
        const QPoint start = dlg->pos();
        // Blank strip left of the 46px close button.
        synthesizeDrag(bar, QPoint(bar->width() - 100, bar->height() / 2), QPoint(35, 20));
        QVERIFY2(posNear(dlg->pos(), start + QPoint(35, 20)),
                 "DialogTitleBar drag must move the dialog");
    };
    dragDialog(about);
    dragDialog(brand);
    dragDialog(update);

    about->close();
    brand->close();
    update->close();
}

// 3. Fusion base style, pixel-baseline font metrics, traffic-light centering.
void MacCocoaUiAutomationTest::fusionStyleFontMetricsAndTrafficLights() {
    WindowFixture f(QStringLiteral("CocoaStyleGate"));
    auto* w = f.window.data();
    w->resize(1000, 700);
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));

    // App-level QSS wraps the base style in a QStyleSheetStyle proxy (private,
    // not exported). Lift the sheet momentarily to audit the real widget style
    // base (Fusion, not QMacStyle), then restore it.
    const QString activeQss = qApp->styleSheet();
    qApp->setStyleSheet(QString());
    const QString baseStyleName = qApp->style()->objectName().toLower();
    qApp->setStyleSheet(activeQss);
    QCOMPARE(baseStyleName, QStringLiteral("fusion"));

    const int fh = w->fontMetrics().height();
    QVERIFY2(fh >= 15 && fh <= 20,
             qPrintable(QStringLiteral("MainWindow font height %1px outside 15..20 (72-DPI shrink?)").arg(fh)));
    uikit::InlineAnnotationBar inlineBar(nullptr, &f.cfg);
    const int ifh = inlineBar.fontMetrics().height();
    QVERIFY2(ifh >= 15 && ifh <= 20,
             qPrintable(QStringLiteral("InlineAnnotationBar font height %1px outside 15..20").arg(ifh)));

    auto* bar = w->findChild<QToolBar*>(QStringLiteral("macTitleBar"));
    QVERIFY(bar);
    NSWindow* ns = nsWindowFor(w);
    QVERIFY(ns);
    const NSWindowButton buttons[] = {
        NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};
    for (NSWindowButton kind : buttons) {
        NSButton* btn = [ns standardWindowButton:kind];
        QVERIFY2(btn && !btn.hidden, "traffic light button must be visible");
        NSView* superView = btn.superview;
        QVERIFY(superView);
        const CGFloat centerFromTop =
            superView.bounds.size.height - (btn.frame.origin.y + btn.frame.size.height * 0.5);
        QVERIFY2(qAbs(centerFromTop - bar->height() * 0.5) <= 2.0,
                 qPrintable(QStringLiteral("traffic light center %1pt vs title bar center %2pt")
                                .arg(centerFromTop).arg(bar->height() * 0.5)));
    }
}

// 4. Split "截图 ▾" button geometry + dropdown menu + 截屏专栏 library window.
void MacCocoaUiAutomationTest::screenshotSplitButtonAndLibrary() {
    WindowFixture f(QStringLiteral("CocoaSplitBtn"), QStringLiteral("office"));
    auto* w = f.window.data();
    // Register the screenshot commands so the Office-mode split tool appears.
    const auto regCmd = [&](const char* id, const QString& title) {
        plugin::Command cmd;
        cmd.id = QString::fromLatin1(id);
        cmd.title = title;
        cmd.anchor = QStringLiteral("main_menu/plugins/tools");
        cmd.trigger = [] {};
        f.ctx.commands()->registerCommand(cmd);
    };
    regCmd("com.janus.screenshot.capture-region", qtTrId("截图"));
    regCmd("com.janus.screenshot.capture-scroll", qtTrId("滚动长截图"));
    regCmd("com.janus.screenshot.capture-fullscreen", qtTrId("全屏截图"));
    w->resize(1200, 750);
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));
    QCoreApplication::processEvents();

    auto* split = w->findChild<QToolButton*>(QStringLiteral("qbTool_screenshot"));
    QTRY_VERIFY_WITH_TIMEOUT(split != nullptr, 5000);
    QVERIFY2(split, "Office quick bar must expose the 截图 split tool");
    QVERIFY(split->menu());
    QCOMPARE(split->popupMode(), QToolButton::MenuButtonPopup);
    QStyleOptionToolButton opt;
    opt.initFrom(split);
    opt.rect = split->rect();
    opt.subControls = QStyle::SC_ToolButton | QStyle::SC_ToolButtonMenu;
    opt.activeSubControls = QStyle::SC_None;
    const QRect arrowRect = split->style()->subControlRect(
        QStyle::CC_ToolButton, &opt, QStyle::SC_ToolButtonMenu, split);
    QVERIFY(!arrowRect.isEmpty());
    QVERIFY2(arrowRect.left() > split->width() / 2,
             "dropdown arrow region must sit in the right half of the split button");
    // Mirror QToolButton::mousePressEvent's own decision path: the arrow rect
    // (SC_ToolButtonMenu) routes to the menu, points outside it route to the
    // main action. The two hit regions must not overlap.
    const QPoint mainPoint(arrowRect.left() / 2, split->height() / 2);
    QVERIFY2(!arrowRect.contains(mainPoint),
             "main trigger area must not overlap the dropdown arrow region");
    QVERIFY(arrowRect.contains(arrowRect.center()));

    // On Cocoa the arrow click enters native NSMenu tracking (a modal run loop
    // synthetic Qt events cannot dismiss). Arm an in-process native Escape via
    // NSApp postEvent (no Accessibility TCC needed, unlike CGEventPost) as a
    // safety valve, and assert routing via aboutToShow + the menu's action list.
    QSignalSpy menuShownSpy(split->menu(), &QMenu::aboutToShow);
    QTimer::singleShot(800, [] {
        NSEvent* esc = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                        location:NSZeroPoint
                                   modifierFlags:0
                                       timestamp:0
                                    windowNumber:0
                                         context:nil
                                      characters:@"\e"
                        charactersIgnoringModifiers:@"\e"
                                       isARepeat:NO
                                         keyCode:53];
        if (esc) [NSApp postEvent:esc atStart:YES];
    });
    QTest::mouseClick(split, Qt::LeftButton, Qt::NoModifier, arrowRect.center());
    QVERIFY2(menuShownSpy.count() >= 1,
             "arrow click must route to the dropdown menu (aboutToShow)");
    bool hasScroll = false, hasFull = false;
    const auto actions = split->menu()->actions();
    for (QAction* a : actions) {
        if (a->text() == qtTrId("滚动长截图")) hasScroll = true;
        if (a->text() == qtTrId("全屏截图")) hasFull = true;
    }
    QVERIFY(hasScroll);
    QVERIFY(hasFull);
    QCoreApplication::processEvents();

    auto* libBtn = w->findChild<QToolButton*>(QStringLiteral("qbScreenshotLib"));
    if (!libBtn) {
        // Office mode surfaces the library tool through the mode-tool table.
        libBtn = w->findChild<QToolButton*>(QStringLiteral("qbTool_screenshotLibrary"));
    }
    QVERIFY(libBtn);
    QTest::mouseClick(libBtn, Qt::LeftButton);
    QWidget* lib = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (lib = findTopLevelByObjectName(QStringLiteral("screenshotLibraryWindow"))) != nullptr, 5000);
    QVERIFY(lib->isVisible());
    QVERIFY(lib->minimumSize() != lib->maximumSize());
    lib->close();
    lib->deleteLater();
}

// 5. Tool dialogs resizable/maximizable + dual-theme render snapshots.
void MacCocoaUiAutomationTest::toolDialogsResizableAndDualTheme() {
    WindowFixture f(QStringLiteral("CocoaDialogs"));
    auto* w = f.window.data();
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));

    QTemporaryDir libRoot;
    QVERIFY(libRoot.isValid());
    auto* library = new ui::ScreenshotLibraryWindow(&f.ctx, libRoot.path(), w);
    library->setAttribute(Qt::WA_DeleteOnClose);

    const auto checkDialog = [&](QWidget* dlg, const char* name) {
        dlg->show();
        QVERIFY(QTest::qWaitForWindowExposed(dlg));
        QVERIFY2(dlg->minimumSize() != dlg->maximumSize(),
                 qPrintable(QStringLiteral("%1 must be resizable").arg(name)));
        QVERIFY2(dlg->windowFlags() & Qt::WindowMaximizeButtonHint,
                 qPrintable(QStringLiteral("%1 must offer maximize/zoom").arg(name)));
        for (auto mode : {plugin::ThemeMode::Light, plugin::ThemeMode::Dark}) {
            f.theme.setMode(mode);
            QCoreApplication::processEvents();
            const QPixmap shot = dlg->grab();
            QVERIFY2(!shot.isNull() && shot.width() > 0 && shot.height() > 0,
                     qPrintable(QStringLiteral("%1 rendered empty under theme %2").arg(name).arg(int(mode))));
        }
        dlg->close();
    };
    checkDialog(library, "ScreenshotLibraryWindow");
    f.theme.setMode(plugin::ThemeMode::Light);
}

// 6. Permission denied: single request hook + guidance dialog, owner untouched.
void MacCocoaUiAutomationTest::permissionDeniedShowsGuidance() {
    WindowFixture f(QStringLiteral("CocoaPermDenied"));
    auto* w = f.window.data();
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));

    auto fake = std::make_shared<FakeCaptureBackend>();
    fake->denied = true;
    auto prev = uikit::UiKitPlatformRegistry::screenCaptureBackend();
    uikit::UiKitPlatformRegistry::setScreenCaptureBackend(fake);
    const auto restore = qScopeGuard([&] {
        uikit::UiKitPlatformRegistry::setScreenCaptureBackend(prev);
    });

    uikit::ScreenshotCapture capture(w);
    capture.setCaptureDelayForTest(0);
    QSignalSpy failedSpy(&capture, &uikit::ScreenshotCapture::failed);
    QVERIFY(capture.begin(uikit::ScreenshotMode::Region));

    QMessageBox* box = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (box = findTopLevelByObjectName(QStringLiteral("capturePermissionGuidance"))
                   ? qobject_cast<QMessageBox*>(findTopLevelByObjectName(QStringLiteral("capturePermissionGuidance")))
                   : nullptr) != nullptr, 5000);
    QCOMPARE(fake->requestCalls, 1);
    QVERIFY2(w->isVisible(), "owner must NOT be hidden while permission is denied");
    QVERIFY(!findTopLevelByObjectName(QStringLiteral("screenshotCaptureOverlay")));

    QPushButton* openBtn = nullptr;
    const auto buttons = box->buttons();
    for (QAbstractButton* b : buttons) {
        if (b->text() == qtTrId("打开系统设置")) openBtn = qobject_cast<QPushButton*>(b);
    }
    QVERIFY2(openBtn, "guidance must offer the Open System Settings action");
    openBtn->click();
    QCOMPARE(fake->settingsCalls, 1);

    box->reject();
    QTRY_VERIFY(!capture.isActive());
}

// 7. Overlay covers screen (0,0) with zero menu-bar offset, survives owner hide,
//    selection + Enter copies to the clipboard.
void MacCocoaUiAutomationTest::overlayZeroOffsetSurvivesOwnerHide() {
    WindowFixture f(QStringLiteral("CocoaOverlay"));
    auto* w = f.window.data();
    w->resize(800, 600);
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));

    auto fake = std::make_shared<FakeCaptureBackend>();
    fake->denied = false;
    auto prev = uikit::UiKitPlatformRegistry::screenCaptureBackend();
    fake->real = prev;
    uikit::UiKitPlatformRegistry::setScreenCaptureBackend(fake);
    const auto restore = qScopeGuard([&] {
        uikit::UiKitPlatformRegistry::setScreenCaptureBackend(prev);
    });

    QScreen* scr = QGuiApplication::primaryScreen();
    const QRect g = scr->geometry();
    const qreal dpr = scr->devicePixelRatio();
    uikit::ScreenshotDesktop desktop;
    desktop.geometry = g;
    uikit::ScreenshotFrame frame;
    frame.geometry = g;
    frame.image = checkerboard(g.size() * dpr, dpr);
    frame.devicePixelRatio = dpr;
    desktop.frames.append(frame);

    uikit::ScreenshotCapture capture(w);
    capture.setGrabberForTest([desktop] { return desktop; });
    capture.setCaptureDelayForTest(0);
    // The host plugin owns the clipboard write on Copy; emulate that connection.
    QObject::connect(&capture, &uikit::ScreenshotCapture::captureRequested, &capture,
                     [](const QImage& img, uikit::ScreenshotAction action) {
        if (action == uikit::ScreenshotAction::Copy)
            QGuiApplication::clipboard()->setImage(img);
    });
    uikit::ScreenshotCaptureOptions opts;
    opts.mode = uikit::ScreenshotMode::Region;
    opts.hideOwnerWindow = true;
    QVERIFY(capture.beginWithOptions(opts));

    QWidget* overlay = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (overlay = findTopLevelByObjectName(QStringLiteral("screenshotCaptureOverlay"))) != nullptr, 5000);
    QVERIFY(overlay->isVisible());
    QVERIFY2(!w->isVisible(), "owner must be hidden for the frozen desktop capture");

    NSWindow* ns = nsWindowFor(overlay);
    QVERIFY(ns);
    QVERIFY2(ns.level >= NSScreenSaverWindowLevel,
             "overlay must sit above the menu bar (NSScreenSaverWindowLevel)");
    if ([ns isKindOfClass:[NSPanel class]]) {
        QVERIFY2(!static_cast<NSPanel*>(ns).hidesOnDeactivate,
                 "overlay NSPanel must not hide on deactivate");
    }
    // Top edge exactly at Qt global (0,0): no 25~37pt menu-bar push-down.
    QCoreApplication::processEvents();
    const QPoint topLeft = overlay->mapToGlobal(QPoint(0, 0));
    QVERIFY2(qAbs(topLeft.x()) <= 1 && qAbs(topLeft.y()) <= 1,
             qPrintable(QStringLiteral("overlay top-left (%1,%2) != screen (0,0)").arg(topLeft.x()).arg(topLeft.y())));
    NSScreen* primary = [NSScreen screens].firstObject;
    QVERIFY(qAbs((ns.frame.origin.y + ns.frame.size.height) - primary.frame.size.height) <= 1.0);

    // Selection drag + Enter (Copy) -> clipboard image.
    QGuiApplication::clipboard()->clear();
    overlay->setFocus(Qt::OtherFocusReason);
    QTest::mousePress(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(60, 60));
    QTest::mouseMove(overlay, QPoint(260, 200));
    QTest::mouseRelease(overlay, Qt::LeftButton, Qt::NoModifier, QPoint(260, 200));
    QTest::keyClick(overlay, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!QGuiApplication::clipboard()->image().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!capture.isActive(), 5000);
    QVERIFY(w->isVisible());   // owner restored after finish
}

// 8. Tray residency: pin survives app deactivation + hidden owner.
void MacCocoaUiAutomationTest::trayResidencyPinSurvivesDeactivation() {
    WindowFixture f(QStringLiteral("CocoaTrayPin"));
    f.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    auto* w = f.window.data();
    w->setTrayAvailabilityProbe([]() { return true; });
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));

    QImage img(220, 160, QImage::Format_RGBA8888);
    img.fill(QColor(180, 60, 60));
    uikit::PinWindow* pin = uikit::PinWindowManager::instance().pinImage(img);
    QVERIFY(pin);
    QVERIFY(QTest::qWaitForWindowExposed(pin));

    NSWindow* ns = nsWindowFor(pin);
    QVERIFY(ns);
    if ([ns isKindOfClass:[NSPanel class]]) {
        QVERIFY2(!static_cast<NSPanel*>(ns).hidesOnDeactivate,
                 "PinWindow must not auto-hide when the app deactivates");
    }
    QVERIFY(ns.level >= NSFloatingWindowLevel);

    w->close();
    QTRY_VERIFY(w->residentForTest());
    QVERIFY(!w->isVisible());
    QVERIFY(pin->isVisible());

    [NSApp deactivate];
    QCoreApplication::processEvents();
    QTest::qWait(150);
    QVERIFY2(pin->isVisible(), "pin must stay visible while the app is inactive");

    QSignalSpy closedSpy(&uikit::PinWindowManager::instance(), &uikit::PinWindowManager::pinClosed);
    pin->close();
    QTRY_VERIFY(!pin->isVisible());
    QTRY_VERIFY(closedSpy.count() >= 1);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
}

int main(int argc, char** argv) {
    if (!hasAquaSession()) {
        fprintf(stderr, "SKIP: no Aqua WindowServer console session available\n");
        return 77;
    }
    QTemporaryDir configRoot;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, configRoot.path());
    QApplication app(argc, argv);
    MacCocoaUiAutomationTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "MacCocoaUiAutomationTest.moc"
