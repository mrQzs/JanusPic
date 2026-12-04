#pragma once

#include "janus/spi/UiShellPlatformSpi.h"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <memory>

namespace janus::ui::platform {

struct NativePaintProbe {
    bool     valid = false;
    bool     hasUpdate = false;
    bool     visible = false;
    bool     iconic = false;
    int32_t  x = 0;
    int32_t  y = 0;
    int32_t  width = 0;
    int32_t  height = 0;
    uint32_t message = 0;
    int64_t  wparam = 0;
    int64_t  showReason = 0;
    uint32_t positionFlags = 0;
};

janus::spi::ShellCapabilities queryDefaultShellCapabilities();
bool isInstallerManagedInstall(const QString& appDirPath);
bool probeNativePaintMessage(const QByteArray& eventType, void* message, NativePaintProbe& out);

std::shared_ptr<janus::spi::IFileAssociationService> createDefaultFileAssociationService();
std::shared_ptr<janus::spi::IHostShellService>       createDefaultHostShellService();
std::shared_ptr<janus::spi::IShareService>           createDefaultShareService();
std::shared_ptr<janus::spi::IWallpaperService>       createDefaultWallpaperService();
std::shared_ptr<janus::spi::IWindowChromeBridge>     createDefaultWindowChromeBridge();
std::shared_ptr<janus::spi::ITrayHostAdapter>        createDefaultTrayHostAdapter();
std::shared_ptr<janus::spi::IAppUpdateService>       createDefaultAppUpdateService();
std::shared_ptr<janus::spi::IPrinterStatusService>   createDefaultPrinterStatusService();

template <typename ServiceT, typename GetterFn, typename SetterFn, typename FactoryFn>
std::shared_ptr<ServiceT> resolveShellService(GetterFn getter, SetterFn setter, FactoryFn factory) {
    if (auto existing = getter()) {
        return existing;
    }
    auto created = factory();
    if (created) {
        setter(created);
    }
    return created;
}

}  // namespace janus::ui::platform
