#include "UiShellBackend.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>

namespace janus::ui::platform {
namespace {

class Win32WindowChromeBridge final : public janus::spi::IWindowChromeBridge {
public:
    bool usesCustomFramelessChrome() const noexcept override { return true; }
    bool usesNativeTrafficLights() const noexcept override { return false; }

    bool applyFramelessChrome(const janus::spi::NativeWindowHandle& window,
                              bool /*darkTheme*/) override {
        if (window.kind != janus::spi::NativeWindowHandle::Kind::Win32Hwnd
            || window.handle == 0) {
            return false;
        }
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(window.handle));
        if (!hwnd) return false;
        const MARGINS shadow{0, 0, 0, 1};
        DwmExtendFrameIntoClientArea(hwnd, &shadow);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return true;
    }

    bool beginSystemMove(const janus::spi::NativeWindowHandle& /*window*/) override {
        return false;
    }

    bool beginSystemResize(const janus::spi::NativeWindowHandle& /*window*/,
                           uint32_t /*edgeMask*/) override {
        return false;
    }

    bool handleNativeWindowMessage(const janus::spi::NativeWindowHandle& /*window*/,
                                   const void* nativeMsg,
                                   intptr_t* outResult,
                                   FramelessHitHost* host) override {
        if (!nativeMsg || !outResult) return false;
        auto* msg = const_cast<MSG*>(static_cast<const MSG*>(nativeMsg));
        switch (msg->message) {
        case WM_NCCALCSIZE: {
            if (msg->wParam == FALSE) break;
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
            WINDOWPLACEMENT wp{};
            wp.length = sizeof(wp);
            if (GetWindowPlacement(msg->hwnd, &wp) && wp.showCmd == SW_SHOWMAXIMIZED) {
                const UINT dpi = GetDpiForWindow(msg->hwnd);
                const int fx = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi)
                             + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int fy = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi)
                             + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                p->rgrc[0].left += fx;
                p->rgrc[0].right -= fx;
                p->rgrc[0].top += fy;
                p->rgrc[0].bottom -= fy;
            }
            *outResult = 0;
            return true;
        }
        case WM_NCHITTEST: {
            if (!host) break;
            POINT pt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
            ScreenToClient(msg->hwnd, &pt);
            int32_t hitCode = 0;
            if (!host->queryHitTest(int32_t(pt.x), int32_t(pt.y), 1.0, hitCode)) {
                break;
            }
            switch (hitCode) {
            case 2:  *outResult = HTMAXBUTTON; break;
            case 1:  *outResult = HTCAPTION; break;
            case 3:  *outResult = HTLEFT; break;
            case 4:  *outResult = HTRIGHT; break;
            case 5:  *outResult = HTTOP; break;
            case 6:  *outResult = HTBOTTOM; break;
            case 7:  *outResult = HTTOPLEFT; break;
            case 8:  *outResult = HTTOPRIGHT; break;
            case 9:  *outResult = HTBOTTOMLEFT; break;
            case 10: *outResult = HTBOTTOMRIGHT; break;
            default: *outResult = HTCLIENT; break;
            }
            return true;
        }
        case WM_NCMOUSEMOVE:
            if (host) {
                const bool overMax = msg->wParam == HTMAXBUTTON;
                host->setMaxHover(overMax);
                if (overMax) {
                    TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT,
                                          msg->hwnd, 0};
                    TrackMouseEvent(&track);
                }
            }
            break;
        case WM_NCMOUSELEAVE:
        case WM_MOUSEMOVE:
            if (host) host->setMaxHover(false);
            break;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            if (msg->wParam == HTMAXBUTTON && host) {
                host->setMaxPressed(true);
                *outResult = 0;
                return true;
            }
            break;
        case WM_NCLBUTTONUP:
            if (msg->wParam == HTMAXBUTTON && host) {
                const bool pressed = host->maxPressed();
                host->setMaxPressed(false);
                if (pressed) host->triggerMax();
                *outResult = 0;
                return true;
            }
            break;
        default:
            break;
        }
        return false;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IWindowChromeBridge> createDefaultWindowChromeBridge() {
    return std::make_shared<Win32WindowChromeBridge>();
}

}  // namespace janus::ui::platform
