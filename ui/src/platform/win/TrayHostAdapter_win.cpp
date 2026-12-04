#include "UiShellBackend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace janus::ui::platform {
namespace {

class Win32TrayHostAdapter final : public janus::spi::ITrayHostAdapter {
public:
    bool isTraySupported() const noexcept override { return true; }
    bool supportsAnchoredFlyout() const noexcept override { return true; }

    bool preparePopupActivation(const janus::spi::NativeWindowHandle& popupWindow) override {
        if (popupWindow.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd
            || popupWindow.handle == 0) {
            return false;
        }
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(popupWindow.handle));
        return ::SetForegroundWindow(hwnd) != FALSE;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ITrayHostAdapter> createDefaultTrayHostAdapter() {
    return std::make_shared<Win32TrayHostAdapter>();
}

}  // namespace janus::ui::platform
