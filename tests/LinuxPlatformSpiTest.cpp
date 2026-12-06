#include "TrayLifecycleCoordinator.h"
#include "UiShellBackend.h"
#include "janus/base/AutostartManager.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/CrashHandler.h"
#include "janus/base/GlobalHotkeyManager.h"
#include "janus/base/Logger.h"
#include "janus/base/SingleInstanceGuard.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/ui/MainWindow.h"
#include "janus/ui/UiShellRegistry.h"
#include "janus/ui/WindowGeometryPolicy.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#include <QByteArray>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QHash>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <sys/stat.h>
#include <unistd.h>

using namespace janus::base;
using namespace janus::spi;
using namespace janus::ui;
using namespace janus::uikit;

namespace {

struct EnvVarGuard {
    QByteArray name;
    bool       wasSet = false;
    QByteArray prev;

    explicit EnvVarGuard(const char* key) : name(key) {
        wasSet = qEnvironmentVariableIsSet(key);
        if (wasSet) {
            prev = qgetenv(key);
        }
    }
    void set(const QByteArray& val) const {
        qputenv(name.constData(), val);
    }
    void unset() const {
        qunsetenv(name.constData());
    }
    ~EnvVarGuard() {
        if (wasSet) {
            qputenv(name.constData(), prev);
        } else {
            qunsetenv(name.constData());
        }
    }
};

class InMemoryConfigStore final : public janus::base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue = {}) const override {
        return values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override {
        values.insert(key, value);
    }
    void remove(const QString& key) override {
        values.remove(key);
    }
    void sync() override {}

    QHash<QString, QVariant> values;
};

}  // namespace

class LinuxPlatformSpiTest : public QObject {
    Q_OBJECT
private slots:
    void nativeWindowHandleKindMatchesSession();
    void linuxFontconfigFallbacksPresent();
    void crashHandlerRejectsReadOnlyAndWritesDump();
    void autostartDetectsHiddenAndDisabledFlags();
    void fileAssociationXdgMimeappsRoundTrip();
    void fileRevealMissingAndDbusPayload();
    void singleInstanceXdgRuntimeAndActivationToken();
    void screenshotCaptureWaylandPortalMissingReturnsEmptyFast();
    void uiShellServicesCapabilitiesAndTrayResidency();
    void globalHotkeyWaylandReturnsFalse();
    void waylandMainWindowSessionPreservesSavedPosition();
};

void LinuxPlatformSpiTest::nativeWindowHandleKindMatchesSession() {
    const NativeWindowHandle noneHandle = janus::ui::platform::makeNativeWindowHandle(0);
    QCOMPARE(noneHandle.kind, NativeWindowHandle::Kind::None);
    QCOMPARE(noneHandle.handle, quint64(0));

    const NativeWindowHandle validHandle = janus::ui::platform::makeNativeWindowHandle(42);
    QVERIFY(validHandle.handle == 42);
    QVERIFY(validHandle.kind == NativeWindowHandle::Kind::X11Window ||
            validHandle.kind == NativeWindowHandle::Kind::WaylandSurface);
}

void LinuxPlatformSpiTest::linuxFontconfigFallbacksPresent() {
    const QStringList mono = janus::plugin::monoFontFamilies();
    QVERIFY(mono.contains(QStringLiteral("Noto Sans Mono")));
    QVERIFY(mono.contains(QStringLiteral("DejaVu Sans Mono")));

    const QString qss = generateStyleSheet(janus::plugin::ThemeMode::Dark,
                                           janus::plugin::ThemeAccent::Viewer);
    QVERIFY(!qss.isEmpty());
    QVERIFY(qss.contains(QStringLiteral("Noto Sans")));
}

void LinuxPlatformSpiTest::crashHandlerRejectsReadOnlyAndWritesDump() {
    QTemporaryDir roDir;
    QVERIFY(roDir.isValid());
    const QByteArray roNative = QFile::encodeName(roDir.path());
    QCOMPARE(::chmod(roNative.constData(), 0555), 0);
    if (::geteuid() != 0) {
        const CrashHandlerStatus denied = installCrashHandler(roDir.path());
        QVERIFY(!denied.installed);
    }
    QCOMPARE(::chmod(roNative.constData(), 0755), 0);

    QTemporaryDir rwDir;
    QVERIFY(rwDir.isValid());
    const CrashHandlerStatus ok = installCrashHandler(rwDir.path());
    QVERIFY(ok.available);
    QVERIFY(ok.installed);
    QVERIFY(isCrashHandlerInstalled());
    QVERIFY(writeDiagnosticMinidump());

    const QDir dir(rwDir.path());
    const QStringList dumps = dir.entryList({QStringLiteral("*.dmp")}, QDir::Files);
    QVERIFY(!dumps.isEmpty());
}

void LinuxPlatformSpiTest::autostartDetectsHiddenAndDisabledFlags() {
    QTemporaryDir xdgDir;
    QVERIFY(xdgDir.isValid());
    EnvVarGuard xdgGuard("XDG_CONFIG_HOME");
    xdgGuard.set(QFile::encodeName(xdgDir.path()));

    const QString exePath = QCoreApplication::applicationFilePath();
    AutostartManager mgr(QStringLiteral("com.janus.JanusPic"), exePath);
    QCOMPARE(mgr.status(), AutostartManager::Status::Absent);
    QVERIFY(mgr.setEnabled(true));
    QCOMPARE(mgr.status(), AutostartManager::Status::EnabledHere);

    const QString desktopPath = xdgDir.path() + QStringLiteral("/autostart/com.janus.JanusPic.desktop");
    QVERIFY(QFileInfo::exists(desktopPath));

    {
        QFile f(desktopPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text));
        f.write("[Desktop Entry]\nType=Application\nName=JanusPic\nHidden=true\nExec=\"");
        f.write(exePath.toUtf8());
        f.write("\" --tray-start\n");
    }
    QCOMPARE(mgr.status(), AutostartManager::Status::StaleOrForeign);

    {
        QFile f(desktopPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text));
        f.write("[Desktop Entry]\nType=Application\nName=JanusPic\nX-GNOME-Autostart-enabled=false\nExec=\"");
        f.write(exePath.toUtf8());
        f.write("\" --tray-start\n");
    }
    QCOMPARE(mgr.status(), AutostartManager::Status::StaleOrForeign);
    QVERIFY(mgr.clearStaleEntry());
    QCOMPARE(mgr.status(), AutostartManager::Status::Absent);
}

void LinuxPlatformSpiTest::fileAssociationXdgMimeappsRoundTrip() {
    UiShellRegistry::initializeDefaults();
    const auto svc = UiShellRegistry::fileAssociationService();
    QVERIFY(svc != nullptr);
    QVERIFY(svc->canMutateAtRuntime());

    const std::vector<std::string> exts = {"png", "jxl", "avif"};
    QVERIFY(svc->registeredExtensions("JanusPic.Image", exts, "relative-non-root").empty());

    QTemporaryDir xdgRoot;
    QVERIFY(xdgRoot.isValid());
    const std::string scope = xdgRoot.path().toUtf8().toStdString();
    const std::string exePath = QCoreApplication::applicationFilePath().toUtf8().toStdString();

    QVERIFY(svc->registerExtensions("JanusPic.Image", "JanusPic Image", "JanusPic",
                                    exts, exts, exePath, scope));

    const auto reg = svc->registeredExtensions("JanusPic.Image", exts, scope);
    QVERIFY(std::find(reg.begin(), reg.end(), "png") != reg.end());
    QVERIFY(std::find(reg.begin(), reg.end(), "jxl") != reg.end());
    QCOMPARE(svc->registeredExecutablePath("JanusPic.Image", scope), exePath);

    QVERIFY(svc->unregisterAll("JanusPic.Image", exts, scope));
    QVERIFY(svc->registeredExtensions("JanusPic.Image", exts, scope).empty());
}

void LinuxPlatformSpiTest::fileRevealMissingAndDbusPayload() {
    UiShellRegistry::initializeDefaults();
    const auto host = UiShellRegistry::hostShellService();
    QVERIFY(host != nullptr);

    const ShellActionResult emptyRes = host->revealInFileManager("");
    QVERIFY(!emptyRes.ok);
    QCOMPARE(emptyRes.detail, std::string("missing"));

    const ShellActionResult missingRes = host->revealInFileManager("/nonexistent/janus/path/missing.png");
    QVERIFY(!missingRes.ok);
    QCOMPARE(missingRes.detail, std::string("missing"));

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString samplePath = dir.path() + QStringLiteral("/sample.png");
    {
        QFile f(samplePath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("PNG");
    }

    EnvVarGuard dbusGuard("DBUS_SESSION_BUS_ADDRESS");
    dbusGuard.unset();
    const QString plat = QGuiApplication::platformName().trimmed().toLower();
    if (plat == QLatin1String("offscreen") || plat == QLatin1String("minimal")) {
        const ShellActionResult noBusRes = host->revealInFileManager(samplePath.toUtf8().toStdString());
        QVERIFY(!noBusRes.ok);
        QCOMPARE(noBusRes.detail, std::string("dbus_unavailable"));
    }

    QVERIFY(host->isInstallerManaged("/usr/bin"));
    QVERIFY(host->isInstallerManaged("/app/bin"));
    QVERIFY(!host->isInstallerManaged("/home/tester/JanusPic"));
}

void LinuxPlatformSpiTest::singleInstanceXdgRuntimeAndActivationToken() {
    QTemporaryDir runtimeDir;
    QVERIFY(runtimeDir.isValid());
    EnvVarGuard runtimeGuard("XDG_RUNTIME_DIR");
    EnvVarGuard tokenGuard("XDG_ACTIVATION_TOKEN");
    runtimeGuard.set(QFile::encodeName(runtimeDir.path()));

    const QString key = QStringLiteral("janus-linux-spi-test-%1").arg(::getpid());
    SingleInstanceGuard primary(key);
    QVERIFY(primary.tryBecomePrimary());

    QSignalSpy spy(&primary, &SingleInstanceGuard::requestReceived);

    tokenGuard.set("xdg-act-token-42");
    SingleInstanceGuard secondary(key);
    QVERIFY(!secondary.tryBecomePrimary());
    LaunchRequest req;
    req.activationToken = qEnvironmentVariable("XDG_ACTIVATION_TOKEN");
    req.paths = {QStringLiteral("/tmp/example.jxl")};
    QVERIFY(secondary.sendRequestToPrimary(req));

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2000);
    const LaunchRequest got = spy.at(0).at(0).value<LaunchRequest>();
    QCOMPARE(got.activationToken, QStringLiteral("xdg-act-token-42"));
    QCOMPARE(got.paths, QStringList{QStringLiteral("/tmp/example.jxl")});
}

void LinuxPlatformSpiTest::screenshotCaptureWaylandPortalMissingReturnsEmptyFast() {
    UiKitPlatformRegistry::initializeDefaults();
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    QVERIFY(backend != nullptr);

    EnvVarGuard portalGuard("JANUS_TEST_SCREENSHOT_PORTAL");
    EnvVarGuard timeoutGuard("JANUS_TEST_PORTAL_TIMEOUT_MS");
    EnvVarGuard dbusGuard("DBUS_SESSION_BUS_ADDRESS");
    portalGuard.set("1");
    timeoutGuard.set("150");
    dbusGuard.unset();

    QVERIFY(backend->requiresUserPermissionGrant());
    QVERIFY(!backend->hasCapturePermission());

    QElapsedTimer timer;
    timer.start();
    const PixelBuffer buf = backend->captureDisplayOrPortal(false);
    QVERIFY(buf.empty());
    QVERIFY(timer.elapsed() < 2000);
}

void LinuxPlatformSpiTest::uiShellServicesCapabilitiesAndTrayResidency() {
    UiShellRegistry::initializeDefaults();
    const ShellCapabilities caps = UiShellRegistry::shellCapabilities();
    QVERIFY(caps.fileAssociation);
    QVERIFY(caps.openWithChooser);
    QVERIFY(caps.fileManagerReveal);
    QVERIFY(caps.printerHardwareProbe);
    QCOMPARE(caps.hostPlatformName, std::string("Linux"));

    const auto chrome = UiShellRegistry::windowChromeBridge();
    QVERIFY(chrome != nullptr);
    QVERIFY(!chrome->usesNativeTrafficLights());

    const auto tray = UiShellRegistry::trayHostAdapter();
    QVERIFY(tray != nullptr);
    QVERIFY(!tray->isTraySupported());
    QVERIFY(!TrayLifecycleCoordinator::effectiveResidencyCapable(true, false));
    QVERIFY(TrayLifecycleCoordinator::effectiveResidencyCapable(true, true));

    QVERIFY(UiShellRegistry::wallpaperService() != nullptr);
    QVERIFY(!caps.systemShare);
    const auto share = UiShellRegistry::shareService();
    QVERIFY(share != nullptr);
    QVERIFY(!share->isSupported());
    QVERIFY(UiShellRegistry::printerStatusService() != nullptr);

    const auto updater = UiShellRegistry::appUpdateService();
    QVERIFY(updater != nullptr);
    QVERIFY(!updater->supportsInAppSignatureVerification());
    QTemporaryDir updDir;
    QVERIFY(updDir.isValid());
    const QString fakePkg = updDir.path() + QStringLiteral("/JanusPic-2.0.0-linux-x86_64.deb");
    {
        QFile f(fakePkg);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("!<arch>\ndummy");
    }
    const IAppUpdateService::UpdateVerifyResult sigRes =
        updater->verifyPackageSignature(fakePkg.toUtf8().toStdString(), "ExpectedPublisher");
    QCOMPARE(sigRes.status, IAppUpdateService::UpdateVerifyResult::Status::Unsupported);
    QVERIFY(sigRes.actualPublisher.empty());
}

void LinuxPlatformSpiTest::globalHotkeyWaylandReturnsFalse() {
    EnvVarGuard qpaGuard("QT_QPA_PLATFORM");
    EnvVarGuard waylandGuard("WAYLAND_DISPLAY");
    EnvVarGuard sessionGuard("XDG_SESSION_TYPE");
    qpaGuard.set("wayland");
    waylandGuard.set("wayland-0");
    sessionGuard.set("wayland");

    GlobalHotkeyManager mgr;
    QVERIFY(!mgr.registerHotkey(1, 'S', GlobalHotkeyManager::Control | GlobalHotkeyManager::Alt));
    mgr.unregisterHotkey(1);
}

void LinuxPlatformSpiTest::waylandMainWindowSessionPreservesSavedPosition() {
    if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive)) {
        QSKIP("Requires wayland QPA platform to verify Wayland MainWindow geometry preservation");
    }

    InMemoryConfigStore cfg;
    const QByteArray initialPolicy = QJsonDocument(
        windowGeometryToJson(QRect(250, 180, 900, 600), false, false)).toJson(QJsonDocument::Compact);
    cfg.set(QStringLiteral("ui/windowGeometryPolicy"), initialPolicy);

    janus::core::CoreContext ctx(&Logger::instance(), &cfg);
    MainWindow win(&ctx);
    win.show();
    QTest::qWait(50);
    QCoreApplication::processEvents();
    win.resize(980, 640);
    QTest::qWait(50);
    QCoreApplication::processEvents();
    win.close();

    const QByteArray savedBytes = cfg.get(QStringLiteral("ui/windowGeometryPolicy")).toByteArray();
    const QJsonDocument savedDoc = QJsonDocument::fromJson(savedBytes);
    QVERIFY(savedDoc.isObject());
    const auto parsed = parseWindowGeometry(savedDoc.object());
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->normalGeometry.x(), 250);
    QCOMPARE(parsed->normalGeometry.y(), 180);
    QCOMPARE(parsed->normalGeometry.width(), 980);
    QCOMPARE(parsed->normalGeometry.height(), 640);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(LinuxPlatformSpi, LinuxPlatformSpiTest)
#include "LinuxPlatformSpiTest.moc"
