#include "MacHandleSupport.h"
#include "UiShellBackend.h"
#include "janus/base/ConfigStore.h"

#include <QCoreApplication>

namespace janus::ui::platform {
namespace {

bool readNativeTitleBarFusionEnabled() {
    if (qEnvironmentVariableIsSet("JANUS_MAC_NATIVE_TITLEBAR_FUSION")) {
        return qEnvironmentVariableIntValue("JANUS_MAC_NATIVE_TITLEBAR_FUSION") != 0;
    }
    if (!QCoreApplication::instance()) {
        return true;
    }
    janus::base::ConfigStore cfg(QStringLiteral("JanusPic"), QStringLiteral("JanusPic"));
    return cfg.get(QStringLiteral("ui/macos/nativeTitleBarFusion"), true).toBool();
}

}  // namespace

janus::spi::ShellCapabilities queryDefaultShellCapabilities() {
    const bool fusion = readNativeTitleBarFusionEnabled();
    janus::spi::ShellCapabilities caps;
    caps.fileAssociation      = true;
    caps.openWithChooser      = true;
    caps.fileManagerReveal    = true;
    caps.systemShare          = true;
    caps.desktopWallpaper     = true;
    caps.lockScreenWallpaper  = false;
    caps.globalHotkey         = true;
    caps.printerHardwareProbe = true;
    caps.windowLevelCapture   = true;
    caps.customWindowChrome   = fusion;
    caps.nativeTrafficLights  = fusion;
    caps.hostPlatformName     = "macOS";
    return caps;
}

bool isInstallerManagedInstall(const QString& appDirPath) {
    return appDirPath.contains(QStringLiteral("/Applications/"))
        && appDirPath.contains(QStringLiteral(".app/"));
}

}  // namespace janus::ui::platform
