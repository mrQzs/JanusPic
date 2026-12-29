#include "janus/base/ConfigStore.h"
#include "janus/base/CrashHandler.h"
#include "janus/base/Logger.h"
#include "janus/base/TranslationManager.h"
#include "janus/core/CoreContext.h"
#include "janus/core/SystemThumbnailer.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"
#include "janus/spi/UiShellPlatformSpi.h"
#include "janus/ui/FileBrowserWindow.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/UiShellRegistry.h"
#include "janus/uikit/ThemeStyleSheet.h"

#include "ShortcutBinding.h"
#include "UiShellBackend.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QToolBar>
#include <QToolButton>
#include <QWindow>
#include <QtTest>

#ifdef Q_OS_MACOS
#include <objc/message.h>
#include <objc/objc.h>
#include <objc/runtime.h>
#include <unistd.h>
#endif

class MacPlatformSpiTest final : public QObject {
    Q_OBJECT
private slots:
    void nativeWindowHandleMatchesPlatform();
    void reservedMacShortcutsDetected();
    void coreTextFontFallbacksPresentInMonoAndStyleSheet();
#ifdef Q_OS_MACOS
    void crashHandlerRejectsReadOnlyDirectoryBeforeInstalling();
#endif
    void crashHandlerWritesDiagnosticDumpInTempDir();
    void translationManagerHandlesMissingBundleDirGracefully();
#ifdef Q_OS_MACOS
    void macOsUiShellSpiCapabilitiesAndServices();
    void macWindowChromeHandlesOffscreenWinIdSafely();
    void multiTabMainWindowPreservesCocoaFullSizeChrome();
    void fileBrowserToolbarClearsTrafficLightsWithoutHeightBloat();
    void corruptImageAndUnsupportedFormatFallbackSafely();
#endif
};

void MacPlatformSpiTest::nativeWindowHandleMatchesPlatform() {
    const auto empty = janus::ui::platform::makeNativeWindowHandle(0);
    QCOMPARE(empty.kind, janus::spi::NativeWindowHandle::Kind::None);
    QCOMPARE(empty.handle, quint64(0));

    const auto nonzero = janus::ui::platform::makeNativeWindowHandle(quintptr(0x1234));
    QCOMPARE(nonzero.handle, quint64(0x1234));
#if defined(Q_OS_WIN)
    QCOMPARE(nonzero.kind, janus::spi::NativeWindowHandle::Kind::Win32Hwnd);
#elif defined(Q_OS_MACOS)
    QCOMPARE(nonzero.kind, janus::spi::NativeWindowHandle::Kind::MacOsNSWindow);
#endif
}

void MacPlatformSpiTest::reservedMacShortcutsDetected() {
    QVERIFY(janus::keybindings::isReservedMacShortcut(QStringLiteral("Ctrl+Q")));
    QVERIFY(janus::keybindings::isReservedMacShortcut(QStringLiteral("Cmd+W")));
    QVERIFY(janus::keybindings::isReservedMacShortcut(QStringLiteral("ctrl+h")));
    QVERIFY(janus::keybindings::isReservedMacShortcut(QStringLiteral("Ctrl+M")));

    QVERIFY(!janus::keybindings::isReservedMacShortcut(QStringLiteral("Ctrl+I")));
    QVERIFY(!janus::keybindings::isReservedMacShortcut(QStringLiteral("Ctrl+Shift+M")));
    QVERIFY(!janus::keybindings::isReservedMacShortcut(QStringLiteral("Ctrl+Shift+H")));
    QVERIFY(!janus::keybindings::isReservedMacShortcut(QString()));
}

void MacPlatformSpiTest::coreTextFontFallbacksPresentInMonoAndStyleSheet() {
    const QStringList& mono = janus::plugin::monoFontFamilies();
    QVERIFY(mono.contains(QStringLiteral("JetBrains Mono")));
    QVERIFY(mono.contains(QStringLiteral("SF Mono")));
    QVERIFY(mono.contains(QStringLiteral("Menlo")));
    QVERIFY(mono.contains(QStringLiteral("PingFang SC")));

    const QString qss = janus::uikit::generateStyleSheet(
        janus::plugin::ThemeMode::Dark, janus::plugin::ThemeAccent::Viewer);
    QVERIFY(!qss.contains(QStringLiteral("%ui-font%")));
    QVERIFY(!qss.contains(QStringLiteral("%mono-font%")));
    QVERIFY(qss.contains(QStringLiteral("PingFang SC")));
    QVERIFY(qss.contains(QStringLiteral("SF Mono")));
    QVERIFY(qss.contains(QStringLiteral(".AppleSystemUIFont")));
}

#ifdef Q_OS_MACOS
void MacPlatformSpiTest::crashHandlerRejectsReadOnlyDirectoryBeforeInstalling() {
    if (::geteuid() == 0) {
        QSKIP("root bypasses 0555 directory permissions");
    }
    QTemporaryDir roTmp;
    QVERIFY(roTmp.isValid());
    QVERIFY(QFile::setPermissions(
        roTmp.path(),
        QFileDevice::ReadOwner | QFileDevice::ExeOwner
            | QFileDevice::ReadGroup | QFileDevice::ExeGroup
            | QFileDevice::ReadOther | QFileDevice::ExeOther));
    const auto restorePerms = qScopeGuard([&roTmp] {
        QFile::setPermissions(
            roTmp.path(),
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    });
    const auto status = janus::base::installCrashHandler(roTmp.path());
    QVERIFY(!status.installed);
    QVERIFY(!janus::base::isCrashHandlerInstalled());
}
#endif

void MacPlatformSpiTest::crashHandlerWritesDiagnosticDumpInTempDir() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const auto status = janus::base::installCrashHandler(tmp.path());
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    QVERIFY(status.available);
    QVERIFY(status.installed);
    QVERIFY(janus::base::isCrashHandlerInstalled());
    QVERIFY(janus::base::writeDiagnosticMinidump());
    const QFileInfoList dumps = QDir(tmp.path()).entryInfoList(
        {QStringLiteral("*.dmp")}, QDir::Files);
    QVERIFY(!dumps.isEmpty());
    QVERIFY(dumps.first().size() > 0);
#else
    Q_UNUSED(status);
#endif
}

void MacPlatformSpiTest::translationManagerHandlesMissingBundleDirGracefully() {
    janus::base::TranslationManager tm;
    QVERIFY(tm.install(*QCoreApplication::instance(), QStringLiteral("zh_CN")));
    QCOMPARE(tm.activeLanguage(), QStringLiteral("zh_CN"));
}

#ifdef Q_OS_MACOS
void MacPlatformSpiTest::macOsUiShellSpiCapabilitiesAndServices() {
    janus::ui::UiShellRegistry::initializeDefaults();
    const auto caps = janus::ui::UiShellRegistry::shellCapabilities();
    QVERIFY(caps.customWindowChrome);
    QVERIFY(caps.nativeTrafficLights);
    QVERIFY(caps.openWithChooser);
    QVERIFY(caps.fileManagerReveal);
    QVERIFY(caps.systemShare);
    QVERIFY(caps.desktopWallpaper);
    QVERIFY(!caps.lockScreenWallpaper);
    QVERIFY(caps.globalHotkey);
    QVERIFY(caps.printerHardwareProbe);
    QVERIFY(caps.windowLevelCapture);

    const auto shell = janus::ui::UiShellRegistry::hostShellService();
    QVERIFY(shell != nullptr);
    const auto revealRes = shell->revealInFileManager("/nonexistent/januspic/path/missing.png");
    QVERIFY(!revealRes.ok);
    QVERIFY(!revealRes.detail.empty());

    const auto share = janus::ui::UiShellRegistry::shareService();
    QVERIFY(share != nullptr);
    QVERIFY(share->isSupported());
    int32_t shareErr = 0;
    std::string shareDetail;
    const auto shareStatus = share->shareFiles(
        {}, {"/nonexistent/januspic/missing.png"}, shareErr, shareDetail);
    QVERIFY(shareStatus != janus::spi::IShareService::Status::Ok);
    QVERIFY(!shareDetail.empty());

    const auto wallpaper = janus::ui::UiShellRegistry::wallpaperService();
    QVERIFY(wallpaper != nullptr);
    QVERIFY(!wallpaper->supportsLockScreen());
    int32_t wpErr = 0;
    std::string wpDetail;
    const auto wpStatus = wallpaper->setDesktopWallpaper(
        "/nonexistent/januspic/missing.png",
        janus::spi::IWallpaperService::FitStyle::Fill, wpErr, wpDetail);
    QVERIFY(wpStatus == janus::spi::IWallpaperService::Status::FileMissing);
    QVERIFY(!wpDetail.empty());

    const auto printer = janus::ui::UiShellRegistry::printerStatusService();
    QVERIFY(printer != nullptr);
    QCOMPARE(printer->probePrinterProblem(""),
             janus::spi::IPrinterStatusService::PrinterProblem::None);
    const auto prob = printer->probePrinterProblem("NonExistentJanusPrinter_12345");
    QVERIFY(prob == janus::spi::IPrinterStatusService::PrinterProblem::None
            || prob == janus::spi::IPrinterStatusService::PrinterProblem::Offline);

    const auto updater = janus::ui::UiShellRegistry::appUpdateService();
    QVERIFY(updater != nullptr);
    QVERIFY(!updater->launchInstaller("/nonexistent/januspic/update.dmg", {}));

    const auto tray = janus::ui::UiShellRegistry::trayHostAdapter();
    QVERIFY(tray != nullptr);
    QVERIFY(tray->preparePopupActivation(janus::ui::platform::makeNativeWindowHandle(0)));
}

void MacPlatformSpiTest::macWindowChromeHandlesOffscreenWinIdSafely() {
    janus::ui::UiShellRegistry::initializeDefaults();
    const auto chrome = janus::ui::UiShellRegistry::windowChromeBridge();
    QVERIFY(chrome != nullptr);
    QVERIFY(chrome->usesCustomFramelessChrome());
    QVERIFY(chrome->usesNativeTrafficLights());

    // Under QT_QPA_PLATFORM=offscreen, winId() is a small integer, not an NSView*.
    // The macOS chrome bridge must guard against invalid/small integer handles.
    chrome->applyFramelessChrome(
        janus::ui::platform::makeNativeWindowHandle(quintptr(1)), true);
    chrome->applyFramelessChrome(
        janus::ui::platform::makeNativeWindowHandle(quintptr(0)), false);
}

namespace {

class MemoryTestConfig final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue = {}) const override {
        return values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> values;
};

QString writeSpiTestPng(const QDir& dir, const QString& name, const QColor& color) {
    QImage img(240, 180, QImage::Format_RGB32);
    img.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) {
        qFatal("failed to save test image: %s", qPrintable(path));
    }
    return path;
}

void assertCocoaFullSizeChrome(QWidget& widget) {
    const WId wid = widget.winId();
    QVERIFY(wid > 0x1000);
    id obj = reinterpret_cast<id>(static_cast<uintptr_t>(wid));
    QVERIFY(obj != nullptr);

    using RespondsFn = BOOL (*)(id, SEL, SEL);
    using IdFn = id (*)(id, SEL);
    using BoolFn = BOOL (*)(id, SEL);
    using ULongFn = unsigned long (*)(id, SEL);

    id nsWin = obj;
    if (!reinterpret_cast<RespondsFn>(objc_msgSend)(
            obj, sel_registerName("respondsToSelector:"), sel_registerName("styleMask"))) {
        nsWin = reinterpret_cast<IdFn>(objc_msgSend)(obj, sel_registerName("window"));
    }
    QVERIFY(nsWin != nullptr);

    const unsigned long styleMask =
        reinterpret_cast<ULongFn>(objc_msgSend)(nsWin, sel_registerName("styleMask"));
    constexpr unsigned long kFullSizeContentViewMask = (1UL << 15);
    QVERIFY2((styleMask & kFullSizeContentViewMask) != 0,
             qPrintable(QStringLiteral("styleMask=0x%1").arg(styleMask, 0, 16)));

    const BOOL transparent =
        reinterpret_cast<BoolFn>(objc_msgSend)(nsWin, sel_registerName("titlebarAppearsTransparent"));
    QVERIFY(transparent == YES);

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    QWindow* qwin = widget.windowHandle();
    QVERIFY(qwin != nullptr);
    QVERIFY(qwin->flags().testFlag(Qt::ExpandedClientAreaHint));
    QVERIFY(qwin->flags().testFlag(Qt::NoTitleBarBackgroundHint));
#endif
}

}  // namespace

void MacPlatformSpiTest::multiTabMainWindowPreservesCocoaFullSizeChrome() {
    if (QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) != 0) {
        QSKIP("Cocoa QPA required");
    }
    janus::ui::UiShellRegistry::initializeDefaults();

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString imgA = writeSpiTestPng(QDir(tmp.path()), QStringLiteral("a.png"), Qt::darkCyan);
    const QString imgB = writeSpiTestPng(QDir(tmp.path()), QStringLiteral("b.png"), Qt::darkGreen);

    MemoryTestConfig cfg;
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    janus::ui::MainWindow win(&ctx);
    win.openImageInNewTab(imgA);
    win.openImageInNewTab(imgB);
    win.resize(1000, 700);
    win.show();
    QVERIFY(QTest::qWaitForWindowExposed(&win));
    QTest::qWait(250);

    QCOMPARE(win.tabCountForTest(), 2);
    assertCocoaFullSizeChrome(win);

    QVERIFY(win.closeTabForTest(1));
    QCOMPARE(win.tabCountForTest(), 1);
    QTest::qWait(100);
    assertCocoaFullSizeChrome(win);

    win.openImageInNewTab(imgB);
    QCOMPARE(win.tabCountForTest(), 2);
    QTest::qWait(100);
    assertCocoaFullSizeChrome(win);
}

void MacPlatformSpiTest::fileBrowserToolbarClearsTrafficLightsWithoutHeightBloat() {
    if (QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) != 0) {
        QSKIP("Cocoa QPA required");
    }
    janus::ui::UiShellRegistry::initializeDefaults();

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    writeSpiTestPng(QDir(tmp.path()), QStringLiteral("thumb.png"), Qt::gray);

    MemoryTestConfig cfg;
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    janus::ui::FileBrowserWindow fb(&ctx);
    fb.resize(1000, 700);
    fb.setDirectory(tmp.path());
    fb.show();
    QVERIFY(QTest::qWaitForWindowExposed(&fb));
    QTest::qWait(100);

    auto* tb = fb.findChild<QToolBar*>(QStringLiteral("fbToolbar"));
    QVERIFY(tb != nullptr);
    QAction* backAct = nullptr;
    for (QAction* act : tb->actions()) {
        if (act->property("fbIcon").toString() == QLatin1String("prev")) {
            backAct = act;
            break;
        }
    }
    QVERIFY(backAct != nullptr);
    auto* backBtn = qobject_cast<QToolButton*>(tb->widgetForAction(backAct));
    QVERIFY(backBtn != nullptr);

    QVERIFY2(backBtn->mapTo(&fb, QPoint(0, 0)).x() >= 72,
             qPrintable(QStringLiteral("backBtn x=%1").arg(backBtn->mapTo(&fb, QPoint(0, 0)).x())));
    QVERIFY2(tb->height() <= 68,
             qPrintable(QStringLiteral("fbToolbar height=%1").arg(tb->height())));
    assertCocoaFullSizeChrome(fb);

    ctx.eventBus()->publish(QString::fromUtf8(janus::plugin::kThemeChangedTopic), {});
    QTest::qWait(100);

    QVERIFY2(backBtn->mapTo(&fb, QPoint(0, 0)).x() >= 72,
             qPrintable(QStringLiteral("after theme change backBtn x=%1")
                            .arg(backBtn->mapTo(&fb, QPoint(0, 0)).x())));
    QVERIFY2(tb->height() <= 68,
             qPrintable(QStringLiteral("after theme change fbToolbar height=%1").arg(tb->height())));
    assertCocoaFullSizeChrome(fb);
}

void MacPlatformSpiTest::corruptImageAndUnsupportedFormatFallbackSafely() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    // Valid translucent RGBA PNG exercises ImageIO in-process decode + Accelerate vImage un-premultiply.
    const QString alphaPng = QDir(tmp.path()).absoluteFilePath(QStringLiteral("translucent.png"));
    {
        QImage src(96, 64, QImage::Format_RGBA8888);
        src.fill(QColor(200, 100, 40, 128));
        QVERIFY(src.save(alphaPng, "PNG"));
    }
    const QImage thumb = janus::core::SystemThumbnailer::load(alphaPng, 64);
    QVERIFY(!thumb.isNull());
    QVERIFY(thumb.width() > 0 && thumb.width() <= 64);
    QVERIFY(thumb.height() > 0 && thumb.height() <= 64);
    const QColor center = thumb.pixelColor(thumb.width() / 2, thumb.height() / 2);
    QVERIFY2(qAbs(center.alpha() - 128) <= 3, qPrintable(QString::number(center.alpha())));
    // Must be straight (un-premultiplied) RGB ~(200, 100, 40), not premultiplied ~(100, 50, 20).
    QVERIFY2(qAbs(center.red() - 200) <= 5, qPrintable(QString::number(center.red())));
    QVERIFY2(qAbs(center.green() - 100) <= 5, qPrintable(QString::number(center.green())));
    QVERIFY2(qAbs(center.blue() - 40) <= 5, qPrintable(QString::number(center.blue())));

    // FM-08: Corrupt JPEG/HEIC headers and spoofed unknown extension return null QImage cleanly.
    for (const QString& badName : {QStringLiteral("bad.jpg"), QStringLiteral("bad.heic"),
                                   QStringLiteral("fake.unknownext")}) {
        const QString badPath = QDir(tmp.path()).absoluteFilePath(badName);
        QFile f(badPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("\xFF\xD8\x00\x00corrupt-header-payload", 26);
        f.close();
        QVERIFY(janus::core::SystemThumbnailer::load(badPath, 128).isNull());
    }
}
#endif

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(MacPlatformSpi, MacPlatformSpiTest)
#include "MacPlatformSpiTest.moc"
