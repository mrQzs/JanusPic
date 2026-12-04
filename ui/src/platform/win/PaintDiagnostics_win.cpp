#include "UiShellBackend.h"

#include <qt_windows.h>

namespace janus::ui::platform {

bool probeNativePaintMessage(const QByteArray& eventType, void* message, NativePaintProbe& out) {
    out = {};
    if (!message || eventType != "windows_generic_MSG") {
        return false;
    }
    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_PAINT && msg->message != WM_SHOWWINDOW
        && msg->message != WM_SIZE && msg->message != WM_WINDOWPOSCHANGED) {
        return false;
    }
    RECT rect{};
    out.valid = true;
    out.hasUpdate = GetUpdateRect(msg->hwnd, &rect, FALSE) != FALSE;
    out.visible = IsWindowVisible(msg->hwnd) != FALSE;
    out.iconic = IsIconic(msg->hwnd) != FALSE;
    out.x = rect.left;
    out.y = rect.top;
    out.width = rect.right - rect.left;
    out.height = rect.bottom - rect.top;
    out.message = msg->message;
    out.wparam = int64_t(msg->wParam);
    out.showReason = int64_t(msg->lParam);
    if (msg->message == WM_WINDOWPOSCHANGED && msg->lParam) {
        out.positionFlags = reinterpret_cast<const WINDOWPOS*>(msg->lParam)->flags;
    }
    return true;
}

}  // namespace janus::ui::platform
