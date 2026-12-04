#include "UiShellBackend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace janus::ui::platform {
namespace {

bool sameDiskPath(const QString& a, const QString& b) {
    const auto norm = [](const QString& p) {
        const QFileInfo info(p);
        const QString canonical = info.canonicalFilePath();
        return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
    };
    return norm(a).compare(norm(b), Qt::CaseInsensitive) == 0;
}

}  // namespace

janus::spi::ShellCapabilities queryDefaultShellCapabilities() {
    janus::spi::ShellCapabilities caps;
    caps.fileAssociation      = true;
    caps.openWithChooser      = true;
    caps.fileManagerReveal    = true;
    caps.systemShare          = true;
    caps.desktopWallpaper     = true;
    caps.lockScreenWallpaper  = true;
    caps.globalHotkey         = true;
    caps.printerHardwareProbe = true;
    caps.windowLevelCapture   = true;
    caps.customWindowChrome   = true;
    caps.nativeTrafficLights  = false;
    caps.hostPlatformName     = "Windows";
    return caps;
}

bool isInstallerManagedInstall(const QString& appDirPath) {
    const QSettings uninstall(
        QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion"
                       "\\Uninstall\\{4F6CCB90-BCBB-482A-A2D1-6CF3B5AC56E4}_is1"),
        QSettings::NativeFormat);
    const QString location = uninstall.value(QStringLiteral("InstallLocation")).toString();
    return !location.isEmpty() && sameDiskPath(location, appDirPath);
}

}  // namespace janus::ui::platform
