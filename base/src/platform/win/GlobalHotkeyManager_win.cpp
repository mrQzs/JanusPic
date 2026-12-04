#include "BasePlatformHooks.h"

#include <QHash>

#include <windows.h>

namespace janus::base::platform {
namespace {

constexpr wchar_t kWndClass[] = L"JanusGlobalHotkeyWindow";
constexpr uint32_t kModNoRepeat = 0x4000;  // MOD_NOREPEAT

class Win32GlobalHotkeyService final : public janus::spi::IGlobalHotkeyService {
public:
    ~Win32GlobalHotkeyService() override {
        if (m_hwnd) {
            for (auto it = m_registered.cbegin(); it != m_registered.cend(); ++it) {
                ::UnregisterHotKey(m_hwnd, it.key());
            }
            ::SetWindowLongPtrW(m_hwnd, GWLP_USERDATA, 0);
            ::DestroyWindow(m_hwnd);
            m_hwnd = nullptr;
        }
    }

    bool registerHotkey(int id, uint32_t portableKeyCode, uint32_t modifiers) override {
        if (!ensureWindow()) return false;
        if (m_registered.contains(id)) {
            ::UnregisterHotKey(m_hwnd, id);
            m_registered.remove(id);
        }
        const uint32_t effective = modifiers | kModNoRepeat;
        if (!::RegisterHotKey(m_hwnd, id, effective, portableKeyCode)) {
            return false;
        }
        m_registered.insert(id, effective);
        return true;
    }

    void unregisterHotkey(int id) override {
        if (!m_registered.contains(id)) return;
        if (m_hwnd) {
            ::UnregisterHotKey(m_hwnd, id);
        }
        m_registered.remove(id);
    }

    void setCallback(Callback cb) override {
        m_callback = std::move(cb);
    }

    bool isSupportedOnCurrentSession() const noexcept override {
        return true;
    }

    uint64_t nativeHandle() const noexcept override {
        return reinterpret_cast<uint64_t>(m_hwnd);
    }

    uint32_t effectiveModifiers(int id) const noexcept override {
        return m_registered.value(id, 0);
    }

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_HOTKEY) {
            auto* self = reinterpret_cast<Win32GlobalHotkeyService*>(
                ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (self) {
                const int id = int(wp);
                if (self->m_registered.contains(id) && self->m_callback) {
                    self->m_callback(id);
                }
            }
            return 0;
        }
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    }

    bool ensureWindow() {
        if (m_hwnd) return true;
        const HINSTANCE inst = ::GetModuleHandleW(nullptr);
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &Win32GlobalHotkeyService::wndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kWndClass;
        if (!::RegisterClassExW(&wc) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        HWND hwnd = ::CreateWindowExW(0, kWndClass, L"", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, inst, nullptr);
        if (!hwnd) return false;
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        m_hwnd = hwnd;
        return true;
    }

    HWND m_hwnd = nullptr;
    QHash<int, uint32_t> m_registered;
    Callback m_callback;
};

}  // namespace

std::unique_ptr<janus::spi::IGlobalHotkeyService> createDefaultGlobalHotkeyService() {
    return std::make_unique<Win32GlobalHotkeyService>();
}

}  // namespace janus::base::platform
