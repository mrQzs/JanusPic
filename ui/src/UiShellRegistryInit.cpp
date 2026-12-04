#include "janus/ui/UiShellRegistry.h"

#include "UiShellBackend.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

namespace janus::ui {

void UiShellRegistry::initializeDefaults() {
    janus::uikit::UiKitPlatformRegistry::initializeDefaults();
    (void)shellCapabilities();
    if (!fileAssociationService()) setFileAssociationService(platform::createDefaultFileAssociationService());
    if (!hostShellService())       setHostShellService(platform::createDefaultHostShellService());
    if (!shareService())           setShareService(platform::createDefaultShareService());
    if (!wallpaperService())       setWallpaperService(platform::createDefaultWallpaperService());
    if (!windowChromeBridge())     setWindowChromeBridge(platform::createDefaultWindowChromeBridge());
    if (!trayHostAdapter())        setTrayHostAdapter(platform::createDefaultTrayHostAdapter());
    if (!appUpdateService())       setAppUpdateService(platform::createDefaultAppUpdateService());
    if (!printerStatusService())   setPrinterStatusService(platform::createDefaultPrinterStatusService());
}

}  // namespace janus::ui
