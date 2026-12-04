#pragma once

#include "janus/spi/UiShellPlatformSpi.h"
#include "janus/ui/janus_ui_export.h"

#include <memory>

namespace janus::ui {

class JANUS_UI_API UiShellRegistry final {
public:
    static void initializeDefaults();

    static void setShellCapabilities(janus::spi::ShellCapabilities caps);
    static janus::spi::ShellCapabilities shellCapabilities();

    static void setFileAssociationService(
        std::shared_ptr<janus::spi::IFileAssociationService> svc);
    static std::shared_ptr<janus::spi::IFileAssociationService> fileAssociationService();

    static void setHostShellService(
        std::shared_ptr<janus::spi::IHostShellService> svc);
    static std::shared_ptr<janus::spi::IHostShellService> hostShellService();

    static void setShareService(
        std::shared_ptr<janus::spi::IShareService> svc);
    static std::shared_ptr<janus::spi::IShareService> shareService();

    static void setWallpaperService(
        std::shared_ptr<janus::spi::IWallpaperService> svc);
    static std::shared_ptr<janus::spi::IWallpaperService> wallpaperService();

    static void setWindowChromeBridge(
        std::shared_ptr<janus::spi::IWindowChromeBridge> svc);
    static std::shared_ptr<janus::spi::IWindowChromeBridge> windowChromeBridge();

    static void setTrayHostAdapter(
        std::shared_ptr<janus::spi::ITrayHostAdapter> svc);
    static std::shared_ptr<janus::spi::ITrayHostAdapter> trayHostAdapter();

    static void setAppUpdateService(
        std::shared_ptr<janus::spi::IAppUpdateService> svc);
    static std::shared_ptr<janus::spi::IAppUpdateService> appUpdateService();

    static void setPrinterStatusService(
        std::shared_ptr<janus::spi::IPrinterStatusService> svc);
    static std::shared_ptr<janus::spi::IPrinterStatusService> printerStatusService();
};

}  // namespace janus::ui
