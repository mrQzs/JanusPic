#include "UiShellBackend.h"

#include <QDesktopServices>
#include <QFileInfo>
#include <QUrl>

namespace janus::ui::platform {
namespace {

class MacFileAssociationStub final : public janus::spi::IFileAssociationService {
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

class MacHostShellStub final : public janus::spi::IHostShellService {
public:
    janus::spi::ShellActionResult revealInFileManager(std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QFileInfo fi(QString::fromUtf8(filePath.data(), qsizetype(filePath.size())));
        if (!fi.isFile()) { out.detail = "missing"; return out; }
        out.ok = QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absolutePath()));
        if (!out.ok) out.detail = "unsupported";
        return out;
    }

    janus::spi::ShellActionResult showOpenWithDialog(const janus::spi::NativeWindowHandle&,
                                                     std::string_view filePath) override {
        janus::spi::ShellActionResult out;
        const QFileInfo fi(QString::fromUtf8(filePath.data(), qsizetype(filePath.size())));
        if (!fi.isFile()) { out.detail = "missing"; return out; }
        out.ok = QDesktopServices::openUrl(QUrl::fromLocalFile(fi.absoluteFilePath()));
        if (!out.ok) out.detail = "unsupported";
        return out;
    }

    bool openDefaultAppsSettings(std::string_view) override { return false; }
    bool openExternalUri(std::string_view uri) override {
        return QDesktopServices::openUrl(
            QUrl::fromUserInput(QString::fromUtf8(uri.data(), qsizetype(uri.size()))));
    }
};

class MacShareStub final : public janus::spi::IShareService {
public:
    bool isSupported() const noexcept override { return false; }
    Status shareFiles(const janus::spi::NativeWindowHandle&, const std::vector<std::string>&,
                      int32_t& outNativeError, std::string& outDetail) override {
        outNativeError = 0;
        outDetail.clear();
        return Status::NotSupported;
    }
};

class MacWallpaperStub final : public janus::spi::IWallpaperService {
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

class MacWindowChromeStub final : public janus::spi::IWindowChromeBridge {
public:
    bool usesCustomFramelessChrome() const noexcept override { return false; }
    bool usesNativeTrafficLights() const noexcept override { return false; }
    bool applyFramelessChrome(const janus::spi::NativeWindowHandle&, bool) override { return false; }
    bool beginSystemMove(const janus::spi::NativeWindowHandle&) override { return false; }
    bool beginSystemResize(const janus::spi::NativeWindowHandle&, uint32_t) override { return false; }
};

class MacTrayHostStub final : public janus::spi::ITrayHostAdapter {
public:
    bool isTraySupported() const noexcept override { return true; }
    bool supportsAnchoredFlyout() const noexcept override { return true; }
    bool preparePopupActivation(const janus::spi::NativeWindowHandle&) override { return true; }
};

class MacAppUpdateStub final : public janus::spi::IAppUpdateService {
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

class MacPrinterStatusStub final : public janus::spi::IPrinterStatusService {
public:
    PrinterProblem probePrinterProblem(std::string_view) override { return PrinterProblem::None; }
    uint32_t lastPrintErrorCode() const noexcept override { return 0; }
};

}  // namespace

std::shared_ptr<janus::spi::IFileAssociationService> createDefaultFileAssociationService() {
    return std::make_shared<MacFileAssociationStub>();
}
std::shared_ptr<janus::spi::IHostShellService> createDefaultHostShellService() {
    return std::make_shared<MacHostShellStub>();
}
std::shared_ptr<janus::spi::IShareService> createDefaultShareService() {
    return std::make_shared<MacShareStub>();
}
std::shared_ptr<janus::spi::IWallpaperService> createDefaultWallpaperService() {
    return std::make_shared<MacWallpaperStub>();
}
std::shared_ptr<janus::spi::IWindowChromeBridge> createDefaultWindowChromeBridge() {
    return std::make_shared<MacWindowChromeStub>();
}
std::shared_ptr<janus::spi::ITrayHostAdapter> createDefaultTrayHostAdapter() {
    return std::make_shared<MacTrayHostStub>();
}
std::shared_ptr<janus::spi::IAppUpdateService> createDefaultAppUpdateService() {
    return std::make_shared<MacAppUpdateStub>();
}
std::shared_ptr<janus::spi::IPrinterStatusService> createDefaultPrinterStatusService() {
    return std::make_shared<MacPrinterStatusStub>();
}

}  // namespace janus::ui::platform
