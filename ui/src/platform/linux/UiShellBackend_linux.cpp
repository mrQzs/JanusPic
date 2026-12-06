#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QString>

namespace janus::ui::platform {
namespace {

bool isHeadlessQpa() {
    if (!QGuiApplication::instance()) return true;
    const QString p = QGuiApplication::platformName().trimmed().toLower();
    return p == QLatin1String("offscreen") || p == QLatin1String("minimal");
}

bool isWaylandQpa() {
    if (!QGuiApplication::instance()) return false;
    return QGuiApplication::platformName().startsWith(QLatin1String("wayland"), Qt::CaseInsensitive);
}

bool readCustomChromeEnabled() {
    if (qEnvironmentVariableIsSet("JANUS_LINUX_CUSTOM_CHROME")) {
        return qEnvironmentVariableIntValue("JANUS_LINUX_CUSTOM_CHROME") != 0;
    }
    if (!QCoreApplication::instance()) return true;
    janus::base::ConfigStore cfg(QStringLiteral("JanusPic"), QStringLiteral("JanusPic"));
    return cfg.get(QStringLiteral("ui/linux/customTitleBar"), true).toBool();
}

bool hasSupportedWallpaperDesktop() {
    if (isHeadlessQpa()) return false;
    const QString d = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
    return d.contains(QLatin1String("gnome"))
        || d.contains(QLatin1String("ubuntu"))
        || d.contains(QLatin1String("unity"))
        || d.contains(QLatin1String("budgie"))
        || d.contains(QLatin1String("cinnamon"))
        || d.contains(QLatin1String("kde"))
        || d.contains(QLatin1String("plasma"))
        || d.contains(QLatin1String("xfce"));
}

bool hasSharePortal() {
    return false;
}

}  // namespace

janus::spi::ShellCapabilities queryDefaultShellCapabilities() {
    const bool headless = isHeadlessQpa();
    const bool wayland = isWaylandQpa();
    janus::spi::ShellCapabilities caps;
    caps.fileAssociation      = true;
    caps.openWithChooser      = true;
    caps.fileManagerReveal    = true;
    caps.systemShare          = hasSharePortal();
    caps.desktopWallpaper     = hasSupportedWallpaperDesktop();
    caps.lockScreenWallpaper  = false;
    caps.globalHotkey         = !headless && !wayland && !qEnvironmentVariableIsEmpty("DISPLAY");
    caps.printerHardwareProbe = true;
    caps.windowLevelCapture   = !headless && !wayland;
    caps.customWindowChrome   = readCustomChromeEnabled();
    caps.nativeTrafficLights  = false;
    caps.hostPlatformName     = "Linux";
    return caps;
}

bool isInstallerManagedInstall(const QString& appDirPath) {
    return appDirPath.startsWith(QLatin1String("/usr/bin"))
        || appDirPath.startsWith(QLatin1String("/usr/lib"))
        || appDirPath.startsWith(QLatin1String("/opt/januspic"))
        || appDirPath.startsWith(QLatin1String("/app/bin"));
}

}  // namespace janus::ui::platform
