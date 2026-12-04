#include "UiShellBackend.h"

namespace janus::ui::platform {
namespace {

class HarmonyFileAssociationStub final : public janus::spi::IFileAssociationService {
public:
    bool canMutateAtRuntime() const noexcept override { return false; }
    std::string queryDefaultAppName(std::string_view) const override { return {}; }
    bool isRegisteredDefault(std::string_view) const override { return false; }
    bool registerExtensions(std::string_view, std::string_view, std::string_view,
                            const std::vector<std::string>&, const std::vector<std::string>&,
                            std::string_view, std::string_view) override { return false; }
    bool unregisterAll(std::string_view, const std::vector<std::string>&, std::string_view) override {
        return false;
    }
};

class HarmonyHostShellStub final : public janus::spi::IHostShellService {
public:
    janus::spi::ShellActionResult revealInFileManager(std::string_view) override {
        return {false, 0, "unsupported"};
    }
    janus::spi::ShellActionResult showOpenWithDialog(const janus::spi::NativeWindowHandle&,
                                                     std::string_view) override {
        return {false, 0, "unsupported"};
    }
    bool openDefaultAppsSettings(std::string_view) override { return false; }
    bool openExternalUri(std::string_view) override { return false; }
};

class HarmonyShareStub final : public janus::spi::IShareService {
public:
    bool isSupported() const noexcept override { return false; }
    Status shareFiles(const janus::spi::NativeWindowHandle&, const std::vector<std::string>&,
                      int32_t& outNativeError, std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        return Status::NotSupported;
    }
};

class HarmonyWallpaperStub final : public janus::spi::IWallpaperService {
public:
    Status setDesktopWallpaper(std::string_view, FitStyle,
                               int32_t& outNativeError, std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        return Status::NotSupported;
    }
    bool supportsLockScreen() const noexcept override { return false; }
    Status setLockScreenWallpaper(std::string_view,
                                  int32_t& outNativeError, std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        return Status::NotSupported;
    }
};

class HarmonyWindowChromeStub final : public janus::spi::IWindowChromeBridge {
public:
    bool usesCustomFramelessChrome() const noexcept override { return false; }
    bool usesNativeTrafficLights() const noexcept override { return false; }
    bool applyFramelessChrome(const janus::spi::NativeWindowHandle&, bool) override { return false; }
    bool beginSystemMove(const janus::spi::NativeWindowHandle&) override { return false; }
    bool beginSystemResize(const janus::spi::NativeWindowHandle&, uint32_t) override { return false; }
};

class HarmonyTrayHostStub final : public janus::spi::ITrayHostAdapter {
public:
    bool isTraySupported() const noexcept override { return false; }
    bool supportsAnchoredFlyout() const noexcept override { return false; }
    bool preparePopupActivation(const janus::spi::NativeWindowHandle&) override { return false; }
};

class HarmonyAppUpdateStub final : public janus::spi::IAppUpdateService {
public:
    bool supportsInAppSignatureVerification() const noexcept override { return false; }
    UpdateVerifyResult verifyPackageSignature(std::string_view, std::string_view) override {
        return {};
    }
    UpdateVerifyResult verifyPackageVersion(std::string_view, std::string_view) override {
        return {};
    }
    bool launchInstaller(std::string_view, const std::vector<std::string>&) override {
        return false;
    }
};

class HarmonyPrinterStatusStub final : public janus::spi::IPrinterStatusService {
public:
    PrinterProblem probePrinterProblem(std::string_view) override { return PrinterProblem::None; }
    uint32_t lastPrintErrorCode() const noexcept override { return 0; }
};

}  // namespace

std::shared_ptr<janus::spi::IFileAssociationService> createDefaultFileAssociationService() {
    return std::make_shared<HarmonyFileAssociationStub>();
}
std::shared_ptr<janus::spi::IHostShellService> createDefaultHostShellService() {
    return std::make_shared<HarmonyHostShellStub>();
}
std::shared_ptr<janus::spi::IShareService> createDefaultShareService() {
    return std::make_shared<HarmonyShareStub>();
}
std::shared_ptr<janus::spi::IWallpaperService> createDefaultWallpaperService() {
    return std::make_shared<HarmonyWallpaperStub>();
}
std::shared_ptr<janus::spi::IWindowChromeBridge> createDefaultWindowChromeBridge() {
    return std::make_shared<HarmonyWindowChromeStub>();
}
std::shared_ptr<janus::spi::ITrayHostAdapter> createDefaultTrayHostAdapter() {
    return std::make_shared<HarmonyTrayHostStub>();
}
std::shared_ptr<janus::spi::IAppUpdateService> createDefaultAppUpdateService() {
    return std::make_shared<HarmonyAppUpdateStub>();
}
std::shared_ptr<janus::spi::IPrinterStatusService> createDefaultPrinterStatusService() {
    return std::make_shared<HarmonyPrinterStatusStub>();
}

}  // namespace janus::ui::platform
