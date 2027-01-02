#pragma once

#include "SpiTypes.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace janus::spi {

struct ShellCapabilities {
    bool fileAssociation      = false;
    bool openWithChooser      = false;
    bool fileManagerReveal    = false;
    bool systemShare          = false;
    bool desktopWallpaper     = false;
    bool lockScreenWallpaper  = false;
    bool globalHotkey         = false;
    bool printerHardwareProbe = false;
    bool windowLevelCapture   = false;
    bool customWindowChrome   = false;
    bool nativeTrafficLights  = false;
    std::string hostPlatformName;
};

struct WindowHitRect {
    int32_t     x = 0;
    int32_t     y = 0;
    int32_t     w = 0;
    int32_t     h = 0;
    double      scale = 1.0;
    std::string title;
    std::string ownerApp;
    uint64_t    nativeWindowId = 0;
    bool        isSubElement = false;
    int32_t     physX = 0;
    int32_t     physY = 0;
    int32_t     physW = 0;
    int32_t     physH = 0;
    bool        hasPhysicalBounds = false;
};

struct CapturedDisplayFrame {
    int32_t     x = 0;
    int32_t     y = 0;
    int32_t     w = 0;
    int32_t     h = 0;
    double      dpr = 1.0;
    std::string name;
    PixelBuffer pixels;
    int32_t     physX = 0;
    int32_t     physY = 0;
    int32_t     physW = 0;
    int32_t     physH = 0;
    bool        hasPhysicalBounds = false;
};

class IScreenCaptureBackend {
public:
    virtual ~IScreenCaptureBackend() = default;
    virtual bool requiresUserPermissionGrant() const noexcept = 0;
    virtual bool hasCapturePermission() const = 0;
    // Actively ask the OS for screen-capture permission (macOS
    // CGRequestScreenCaptureAccess shows the system TCC prompt and registers the
    // app in System Settings). Default: no interactive grant path.
    virtual bool requestCapturePermission() { return hasCapturePermission(); }
    // Open the OS privacy pane where the user can grant screen recording.
    virtual void openSystemCapturePermissionSettings() {}
    // Keep a floating companion window (pin / scroll progress) visible when the
    // app deactivates or hides its main window (macOS NSPanel hidesOnDeactivate).
    virtual bool configurePersistentFloatingWindow(const NativeWindowHandle& window) {
        (void)window;
        return false;
    }
    // Hide a window with zero fade so an immediate desktop capture sees no ghost
    // (macOS orderOut inside a zero-duration NSAnimationContext). Returns true
    // when the platform already ordered the window out; callers still run the
    // Qt-level hide() to keep widget visibility state in sync.
    virtual bool hideWindowForCapture(const NativeWindowHandle& window) {
        (void)window;
        return false;
    }
    virtual std::vector<WindowHitRect> enumerateVisibleWindows(
        const NativeWindowHandle& excludeSelf) const = 0;
    virtual bool windowAtCursor(const NativeWindowHandle& excludeSelf,
                                WindowHitRect& outRect) const {
        (void)excludeSelf;
        (void)outRect;
        return false;
    }
    virtual bool uiElementAtPoint(int32_t globalLogicalX,
                                  int32_t globalLogicalY,
                                  const NativeWindowHandle& excludeSelf,
                                  WindowHitRect& outRect) const {
        (void)globalLogicalX;
        (void)globalLogicalY;
        return windowAtCursor(excludeSelf, outRect);
    }
    virtual PixelBuffer captureWindow(uint64_t nativeWindowId,
                                      bool includeShadow,
                                      bool roundedCorners) {
        (void)nativeWindowId;
        (void)includeShadow;
        (void)roundedCorners;
        return {};
    }
    virtual bool setWindowExcludedFromCapture(const NativeWindowHandle& window,
                                              bool excluded) {
        (void)window;
        (void)excluded;
        return false;
    }
    virtual bool setWindowClickThrough(const NativeWindowHandle& window,
                                       bool clickThrough) {
        (void)window;
        (void)clickThrough;
        return false;
    }
    virtual PixelBuffer captureDisplayOrPortal(bool interactivePortalPreferred) = 0;
    virtual std::vector<CapturedDisplayFrame> captureAllDisplays() {
        return {};
    }
    virtual void releaseCaptureSession() noexcept {}
    virtual bool injectMouseWheelAtGlobalPoint(int32_t globalLogicalX,
                                               int32_t globalLogicalY,
                                               int32_t wheelDelta) {
        (void)globalLogicalX;
        (void)globalLogicalY;
        (void)wheelDelta;
        return false;
    }
    virtual bool uiElementAtPhysicalPoint(int32_t physX,
                                          int32_t physY,
                                          const NativeWindowHandle& excludeSelf,
                                          WindowHitRect& outRect) const {
        return uiElementAtPoint(physX, physY, excludeSelf, outRect);
    }
    virtual bool queryPhysicalCursorPos(int32_t& outPhysX, int32_t& outPhysY) const {
        (void)outPhysX;
        (void)outPhysY;
        return false;
    }
    virtual bool setPhysicalCursorPos(int32_t physX, int32_t physY) const {
        (void)physX;
        (void)physY;
        return false;
    }
    virtual bool configureVirtualDesktopOverlayWindow(const NativeWindowHandle& window,
                                                      int32_t physX,
                                                      int32_t physY,
                                                      int32_t physW,
                                                      int32_t physH) {
        (void)window;
        (void)physX;
        (void)physY;
        (void)physW;
        (void)physH;
        return false;
    }
};

struct OcrTextLine {
    std::string text;
    double      x = 0.0;
    double      y = 0.0;
    double      w = 0.0;
    double      h = 0.0;
    double      confidence = 1.0;
};

class IOcrBackend {
public:
    virtual ~IOcrBackend() = default;
    virtual std::string              backendId() const = 0;
    virtual std::vector<std::string> supportedLanguages() const = 0;
    virtual std::vector<OcrTextLine> recognize(const PixelBufferView& image,
                                               std::string_view languageTag,
                                               std::string& outError) = 0;
};

struct ShellActionResult {
    bool        ok = false;
    int32_t     nativeError = 0;
    std::string detail;
};

class IHostShellService {
public:
    virtual ~IHostShellService() = default;
    virtual ShellActionResult revealInFileManager(std::string_view filePath) = 0;
    virtual ShellActionResult showOpenWithDialog(const NativeWindowHandle& owner,
                                                 std::string_view filePath) = 0;
    virtual bool openDefaultAppsSettings(std::string_view fallbackUri = {}) = 0;
    virtual bool openExternalUri(std::string_view uri) = 0;
    virtual bool isInstallerManaged(std::string_view appDirUtf8) const {
        (void)appDirUtf8;
        return false;
    }
};

class IFileAssociationService {
public:
    virtual ~IFileAssociationService() = default;
    virtual bool        canMutateAtRuntime() const noexcept = 0;
    virtual std::string queryDefaultAppName(std::string_view extension) const = 0;
    virtual bool        isRegisteredDefault(std::string_view extension) const = 0;
    virtual std::vector<std::string> defaultExtensions(
        const std::vector<std::string>& extensions) const {
        std::vector<std::string> out;
        for (const std::string& ext : extensions) {
            if (isRegisteredDefault(ext)) out.push_back(ext);
        }
        return out;
    }
    virtual std::vector<std::string> registeredExtensions(
        std::string_view progId,
        const std::vector<std::string>& allExtensions,
        std::string_view scopeRoot) const {
        (void)progId;
        (void)allExtensions;
        (void)scopeRoot;
        return {};
    }
    virtual std::string registeredExecutablePath(std::string_view progId,
                                                 std::string_view scopeRoot) const {
        (void)progId;
        (void)scopeRoot;
        return {};
    }
    virtual bool registerExtensions(std::string_view progId,
                                    std::string_view typeDisplayName,
                                    std::string_view appDescription,
                                    const std::vector<std::string>& selectedExtensions,
                                    const std::vector<std::string>& allExtensions,
                                    std::string_view exePath,
                                    std::string_view scopeRoot) = 0;
    virtual bool unregisterAll(std::string_view progId,
                               const std::vector<std::string>& allExtensions,
                               std::string_view scopeRoot) = 0;
};

class IShareService {
public:
    enum class Status {
        Ok = 0,
        NotSupported,
        InvalidOwner,
        FileMissing,
        InitFailed,
        Failed
    };
    virtual ~IShareService() = default;
    virtual bool isSupported() const noexcept = 0;
    virtual Status shareFiles(const NativeWindowHandle& owner,
                              const std::vector<std::string>& filePaths,
                              int32_t& outNativeError,
                              std::string& outDetail) = 0;
};

class IWallpaperService {
public:
    enum class FitStyle { Fill, Fit, Stretch, Tile, Center };
    enum class Status {
        Ok = 0,
        NotSupported,
        FileMissing,
        RegistryWriteFailed,
        SystemRejected,
        InitFailed,
        Failed
    };
    virtual ~IWallpaperService() = default;
    virtual Status setDesktopWallpaper(std::string_view imagePath,
                                       FitStyle fit,
                                       int32_t& outNativeError,
                                       std::string& outDetail) = 0;
    virtual bool supportsLockScreen() const noexcept = 0;
    virtual Status setLockScreenWallpaper(std::string_view imagePath,
                                          int32_t& outNativeError,
                                          std::string& outDetail) = 0;
};

class IWindowChromeBridge {
public:
    struct FramelessHitHost {
        virtual ~FramelessHitHost() = default;
        virtual bool queryHitTest(int32_t screenX, int32_t screenY, double dpr, int32_t& outHitCode) = 0;
        virtual bool isMaximized() const = 0;
        virtual void setMaxHover(bool hover) = 0;
        virtual void setMaxPressed(bool pressed) = 0;
        virtual bool maxPressed() const = 0;
        virtual void triggerMax() = 0;
    };

    virtual ~IWindowChromeBridge() = default;
    virtual bool usesCustomFramelessChrome() const noexcept = 0;
    virtual bool usesNativeTrafficLights() const noexcept = 0;
    virtual bool applyFramelessChrome(const NativeWindowHandle& window, bool darkTheme) = 0;
    virtual bool beginSystemMove(const NativeWindowHandle& window) = 0;
    virtual bool beginSystemResize(const NativeWindowHandle& window, uint32_t edgeMask) = 0;
    // Native title-bar double-click zoom (macOS performZoom:). Returns false when the
    // platform has no native zoom semantics; callers then toggle maximize/normal.
    virtual bool performWindowZoom(const NativeWindowHandle& window) {
        (void)window;
        return false;
    }
    virtual bool handleNativeWindowMessage(const NativeWindowHandle& window,
                                           const void* nativeMsg,
                                           intptr_t* outResult,
                                           FramelessHitHost* host) {
        (void)window;
        (void)nativeMsg;
        (void)outResult;
        (void)host;
        return false;
    }
    virtual std::string probeNativePaintMessage(const void* nativeMsg, bool isChildWidget) {
        (void)nativeMsg;
        (void)isChildWidget;
        return {};
    }
};

class ITrayHostAdapter {
public:
    virtual ~ITrayHostAdapter() = default;
    virtual bool isTraySupported() const noexcept = 0;
    virtual bool supportsAnchoredFlyout() const noexcept = 0;
    virtual bool preparePopupActivation(const NativeWindowHandle& popupWindow) = 0;
};

class IAppUpdateService {
public:
    struct UpdateVerifyResult {
        enum class Status {
            Ok = 0,
            Unsupported,
            TrustFailed,
            PublisherMismatch,
            VersionReadFailed,
            VersionMismatch
        };
        Status      status = Status::Unsupported;
        uint32_t    trustErrorCode = 0;
        std::string actualPublisher;
        std::string actualVersion;
    };

    virtual ~IAppUpdateService() = default;
    virtual bool supportsInAppSignatureVerification() const noexcept = 0;
    virtual UpdateVerifyResult verifyPackageSignature(std::string_view packagePath,
                                                      std::string_view expectedPublisher) = 0;
    virtual UpdateVerifyResult verifyPackageVersion(std::string_view packagePath,
                                                    std::string_view expectedVersion) = 0;
    virtual bool launchInstaller(std::string_view packagePath,
                                 const std::vector<std::string>& args) = 0;
};

class IPrinterStatusService {
public:
    enum class PrinterProblem {
        None = 0,
        Offline,
        PaperOut,
        PaperJam,
        DoorOpen,
        NoToner,
        UserIntervention,
        Error
    };

    virtual ~IPrinterStatusService() = default;
    virtual PrinterProblem probePrinterProblem(std::string_view printerName) = 0;
    virtual uint32_t       lastPrintErrorCode() const noexcept = 0;
};

} // namespace janus::spi
