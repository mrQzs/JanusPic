#include "UiShellBackend.h"

namespace janus::ui::platform {

janus::spi::ShellCapabilities queryDefaultShellCapabilities() {
    janus::spi::ShellCapabilities caps;
    caps.hostPlatformName = "Linux";
    return caps;
}

bool isInstallerManagedInstall(const QString& /*appDirPath*/) {
    return false;
}

}  // namespace janus::ui::platform
