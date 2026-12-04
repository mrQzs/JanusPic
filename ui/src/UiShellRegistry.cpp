#include "janus/ui/UiShellRegistry.h"

#include "UiShellBackend.h"

#include <mutex>

namespace janus::ui {
namespace {

struct UiShellState {
    std::mutex mutex;
    bool capabilitiesSet = false;
    janus::spi::ShellCapabilities capabilities;
    std::shared_ptr<janus::spi::IFileAssociationService> fileAssociation;
    std::shared_ptr<janus::spi::IHostShellService>       hostShell;
    std::shared_ptr<janus::spi::IShareService>           share;
    std::shared_ptr<janus::spi::IWallpaperService>       wallpaper;
    std::shared_ptr<janus::spi::IWindowChromeBridge>     windowChrome;
    std::shared_ptr<janus::spi::ITrayHostAdapter>        trayHost;
    std::shared_ptr<janus::spi::IAppUpdateService>       appUpdate;
    std::shared_ptr<janus::spi::IPrinterStatusService>   printerStatus;
};

UiShellState& state() {
    static UiShellState s;
    return s;
}

}  // namespace

void UiShellRegistry::setShellCapabilities(janus::spi::ShellCapabilities caps) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.capabilities = std::move(caps);
    st.capabilitiesSet = true;
}

janus::spi::ShellCapabilities UiShellRegistry::shellCapabilities() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.capabilitiesSet) {
        st.capabilities = platform::queryDefaultShellCapabilities();
        st.capabilitiesSet = true;
    }
    return st.capabilities;
}

void UiShellRegistry::setFileAssociationService(
    std::shared_ptr<janus::spi::IFileAssociationService> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.fileAssociation = std::move(svc);
}

std::shared_ptr<janus::spi::IFileAssociationService> UiShellRegistry::fileAssociationService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.fileAssociation;
}

void UiShellRegistry::setHostShellService(
    std::shared_ptr<janus::spi::IHostShellService> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.hostShell = std::move(svc);
}

std::shared_ptr<janus::spi::IHostShellService> UiShellRegistry::hostShellService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.hostShell;
}

void UiShellRegistry::setShareService(
    std::shared_ptr<janus::spi::IShareService> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.share = std::move(svc);
}

std::shared_ptr<janus::spi::IShareService> UiShellRegistry::shareService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.share;
}

void UiShellRegistry::setWallpaperService(
    std::shared_ptr<janus::spi::IWallpaperService> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.wallpaper = std::move(svc);
}

std::shared_ptr<janus::spi::IWallpaperService> UiShellRegistry::wallpaperService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.wallpaper;
}

void UiShellRegistry::setWindowChromeBridge(
    std::shared_ptr<janus::spi::IWindowChromeBridge> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.windowChrome = std::move(svc);
}

std::shared_ptr<janus::spi::IWindowChromeBridge> UiShellRegistry::windowChromeBridge() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.windowChrome;
}

void UiShellRegistry::setTrayHostAdapter(
    std::shared_ptr<janus::spi::ITrayHostAdapter> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.trayHost = std::move(svc);
}

std::shared_ptr<janus::spi::ITrayHostAdapter> UiShellRegistry::trayHostAdapter() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.trayHost;
}

void UiShellRegistry::setAppUpdateService(
    std::shared_ptr<janus::spi::IAppUpdateService> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.appUpdate = std::move(svc);
}

std::shared_ptr<janus::spi::IAppUpdateService> UiShellRegistry::appUpdateService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.appUpdate;
}

void UiShellRegistry::setPrinterStatusService(
    std::shared_ptr<janus::spi::IPrinterStatusService> svc) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.printerStatus = std::move(svc);
}

std::shared_ptr<janus::spi::IPrinterStatusService> UiShellRegistry::printerStatusService() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.printerStatus;
}

}  // namespace janus::ui
