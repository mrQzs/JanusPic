#include "BasePlatformHooks.h"
#include "janus/base/GlobalHotkeyManager.h"

#include <QByteArray>
#include <QString>

#ifdef JANUS_HAS_QT_DBUS
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#endif

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#if __has_include(<xcb/xcb.h>) && __has_include(<xcb/xcb_keysyms.h>)
#include <xcb/xcb.h>
#include <xcb/xcb_keysyms.h>
#define JANUS_HAS_XCB_HOTKEY 1
#endif

namespace janus::base::platform {
namespace {

bool isHeadlessQpaEnv() {
    const QString qpa = qEnvironmentVariable("QT_QPA_PLATFORM").trimmed().toLower();
    return qpa == QLatin1String("offscreen") || qpa == QLatin1String("minimal");
}

bool isWaylandSessionEnv() {
    const QString qpa = qEnvironmentVariable("QT_QPA_PLATFORM").trimmed().toLower();
    if (qpa == QLatin1String("xcb")) return false;
    if (qpa.startsWith(QLatin1String("wayland"))) return true;
    const QString xdg = qEnvironmentVariable("XDG_SESSION_TYPE").trimmed().toLower();
    if (xdg == QLatin1String("wayland")) return true;
    return !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY");
}

bool hasGlobalShortcutsPortal() {
#ifdef JANUS_HAS_QT_DBUS
    if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) return false;
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) return false;
    QDBusInterface iface(QStringLiteral("org.freedesktop.portal.Desktop"),
                         QStringLiteral("/org/freedesktop/portal/desktop"),
                         QStringLiteral("org.freedesktop.portal.GlobalShortcuts"),
                         bus);
    return iface.isValid();
#else
    return false;
#endif
}

bool mapPortableKeyToX11KeySym(uint32_t vk, uint32_t& outKeySym) {
    if (vk >= 'A' && vk <= 'Z') {
        outKeySym = uint32_t('a' + (vk - 'A'));
        return true;
    }
    if (vk >= '0' && vk <= '9') {
        outKeySym = vk;
        return true;
    }
    switch (vk) {
    case 0x08: outKeySym = 0xff08u; return true;  // XK_BackSpace
    case 0x09: outKeySym = 0xff09u; return true;  // XK_Tab
    case 0x0D: outKeySym = 0xff0du; return true;  // XK_Return
    case 0x13: outKeySym = 0xff13u; return true;  // XK_Pause
    case 0x1B: outKeySym = 0xff1bu; return true;  // XK_Escape
    case 0x20: outKeySym = 0x0020u; return true;  // XK_space
    case 0x21: outKeySym = 0xff55u; return true;  // XK_Page_Up
    case 0x22: outKeySym = 0xff56u; return true;  // XK_Page_Down
    case 0x23: outKeySym = 0xff57u; return true;  // XK_End
    case 0x24: outKeySym = 0xff50u; return true;  // XK_Home
    case 0x25: outKeySym = 0xff51u; return true;  // XK_Left
    case 0x26: outKeySym = 0xff52u; return true;  // XK_Up
    case 0x27: outKeySym = 0xff53u; return true;  // XK_Right
    case 0x28: outKeySym = 0xff54u; return true;  // XK_Down
    case 0x2C: outKeySym = 0xff61u; return true;  // XK_Print
    case 0x2D: outKeySym = 0xff63u; return true;  // XK_Insert
    case 0x2E: outKeySym = 0xffffu; return true;  // XK_Delete
    case 0x91: outKeySym = 0xff14u; return true;  // XK_Scroll_Lock
    case 0xBA: outKeySym = 0x003bu; return true;  // ';'
    case 0xBB: outKeySym = 0x003du; return true;  // '='
    case 0xBC: outKeySym = 0x002cu; return true;  // ','
    case 0xBD: outKeySym = 0x002du; return true;  // '-'
    case 0xBE: outKeySym = 0x002eu; return true;  // '.'
    case 0xBF: outKeySym = 0x002fu; return true;  // '/'
    case 0xC0: outKeySym = 0x0060u; return true;  // '`'
    case 0xDB: outKeySym = 0x005bu; return true;  // '['
    case 0xDC: outKeySym = 0x005cu; return true;  // '\\'
    case 0xDD: outKeySym = 0x005du; return true;  // ']'
    case 0xDE: outKeySym = 0x0027u; return true;  // '\''
    default: break;
    }
    if (vk >= 0x70 && vk <= 0x87) {
        outKeySym = 0xffbeu + (vk - 0x70u);  // XK_F1 .. XK_F24
        return true;
    }
    return false;
}

#ifdef JANUS_HAS_XCB_HOTKEY
struct XcbBindings {
    void* libXcb = nullptr;
    void* libKeySyms = nullptr;

    decltype(&xcb_connect)                    connect = nullptr;
    decltype(&xcb_connection_has_error)       connError = nullptr;
    decltype(&xcb_disconnect)                 disconnect = nullptr;
    decltype(&xcb_get_setup)                  getSetup = nullptr;
    decltype(&xcb_setup_roots_iterator)       rootsIter = nullptr;
    decltype(&xcb_screen_next)                screenNext = nullptr;
    decltype(&xcb_get_file_descriptor)        getFd = nullptr;
    decltype(&xcb_flush)                      flush = nullptr;
    decltype(&xcb_grab_key_checked)           grabKeyChecked = nullptr;
    decltype(&xcb_ungrab_key)                 ungrabKey = nullptr;
    decltype(&xcb_request_check)              requestCheck = nullptr;
    decltype(&xcb_poll_for_event)             pollEvent = nullptr;

    decltype(&xcb_key_symbols_alloc)          symsAlloc = nullptr;
    decltype(&xcb_key_symbols_free)           symsFree = nullptr;
    decltype(&xcb_key_symbols_get_keycode)    symsGetKeycode = nullptr;

    bool load() {
        if (libXcb && libKeySyms) return true;
        libXcb = dlopen("libxcb.so.1", RTLD_LAZY);
        libKeySyms = dlopen("libxcb-keysyms.so.1", RTLD_LAZY);
        if (!libXcb || !libKeySyms) {
            unload();
            return false;
        }
        connect = reinterpret_cast<decltype(&xcb_connect)>(dlsym(libXcb, "xcb_connect"));
        connError = reinterpret_cast<decltype(&xcb_connection_has_error)>(dlsym(libXcb, "xcb_connection_has_error"));
        disconnect = reinterpret_cast<decltype(&xcb_disconnect)>(dlsym(libXcb, "xcb_disconnect"));
        getSetup = reinterpret_cast<decltype(&xcb_get_setup)>(dlsym(libXcb, "xcb_get_setup"));
        rootsIter = reinterpret_cast<decltype(&xcb_setup_roots_iterator)>(dlsym(libXcb, "xcb_setup_roots_iterator"));
        screenNext = reinterpret_cast<decltype(&xcb_screen_next)>(dlsym(libXcb, "xcb_screen_next"));
        getFd = reinterpret_cast<decltype(&xcb_get_file_descriptor)>(dlsym(libXcb, "xcb_get_file_descriptor"));
        flush = reinterpret_cast<decltype(&xcb_flush)>(dlsym(libXcb, "xcb_flush"));
        grabKeyChecked = reinterpret_cast<decltype(&xcb_grab_key_checked)>(dlsym(libXcb, "xcb_grab_key_checked"));
        ungrabKey = reinterpret_cast<decltype(&xcb_ungrab_key)>(dlsym(libXcb, "xcb_ungrab_key"));
        requestCheck = reinterpret_cast<decltype(&xcb_request_check)>(dlsym(libXcb, "xcb_request_check"));
        pollEvent = reinterpret_cast<decltype(&xcb_poll_for_event)>(dlsym(libXcb, "xcb_poll_for_event"));

        symsAlloc = reinterpret_cast<decltype(&xcb_key_symbols_alloc)>(dlsym(libKeySyms, "xcb_key_symbols_alloc"));
        symsFree = reinterpret_cast<decltype(&xcb_key_symbols_free)>(dlsym(libKeySyms, "xcb_key_symbols_free"));
        symsGetKeycode = reinterpret_cast<decltype(&xcb_key_symbols_get_keycode)>(dlsym(libKeySyms, "xcb_key_symbols_get_keycode"));

        if (!connect || !connError || !disconnect || !getSetup || !rootsIter || !screenNext
            || !getFd || !flush || !grabKeyChecked || !ungrabKey || !requestCheck
            || !pollEvent || !symsAlloc || !symsFree || !symsGetKeycode) {
            unload();
            return false;
        }
        return true;
    }

    void unload() {
        if (libKeySyms) {
            dlclose(libKeySyms);
            libKeySyms = nullptr;
        }
        if (libXcb) {
            dlclose(libXcb);
            libXcb = nullptr;
        }
    }
};

uint16_t mapXcbModifiers(uint32_t mods) {
    uint16_t out = 0;
    if (mods & janus::base::GlobalHotkeyManager::Shift)   out |= XCB_MOD_MASK_SHIFT;
    if (mods & janus::base::GlobalHotkeyManager::Control) out |= XCB_MOD_MASK_CONTROL;
    if (mods & janus::base::GlobalHotkeyManager::Alt)     out |= XCB_MOD_MASK_1;
    if (mods & janus::base::GlobalHotkeyManager::Win)     out |= XCB_MOD_MASK_4;
    return out;
}
#endif

class LinuxGlobalHotkeyService final : public janus::spi::IGlobalHotkeyService {
public:
    ~LinuxGlobalHotkeyService() override {
        shutdownX11();
    }

    bool registerHotkey(int id, uint32_t portableKeyCode, uint32_t modifiers) override {
        if (isHeadlessQpaEnv()) return false;
        if (isWaylandSessionEnv()) {
            // Wayland GlobalShortcuts portal requires an interactive user session/token;
            // synchronous background registration without portal consent must never fake success.
            (void)hasGlobalShortcutsPortal();
            return false;
        }
#ifdef JANUS_HAS_XCB_HOTKEY
        if (qEnvironmentVariableIsEmpty("DISPLAY")) return false;
        uint32_t keysym = 0;
        if (!mapPortableKeyToX11KeySym(portableKeyCode, keysym)) return false;
        const uint16_t xcbMods = mapXcbModifiers(modifiers);
        const bool isUnmodifiedAllowed = (portableKeyCode >= 0x70u && portableKeyCode <= 0x87u)
            || portableKeyCode == 0x2Cu || portableKeyCode == 0x13u
            || portableKeyCode == 0x2Du || portableKeyCode == 0x91u;
        if (xcbMods == 0 && !isUnmodifiedAllowed) return false;

        std::lock_guard<std::mutex> lock(m_mutex);
        if (!ensureX11Locked()) return false;

        if (m_entries.find(id) != m_entries.end()) {
            ungrabEntryLocked(m_entries[id]);
            m_entries.erase(id);
        }

        xcb_keycode_t* codes = m_xcb.symsGetKeycode(m_syms, xcb_keysym_t(keysym));
        if (!codes) return false;
        xcb_keycode_t keycode = XCB_NO_SYMBOL;
        for (int i = 0; codes[i] != XCB_NO_SYMBOL; ++i) {
            keycode = codes[i];
            break;
        }
        std::free(codes);
        if (keycode == XCB_NO_SYMBOL) return false;

        for (const auto& kv : m_entries) {
            if (kv.second.keycode == keycode && kv.second.baseMods == xcbMods) {
                return false;
            }
        }

        constexpr uint16_t kIgnoredMasks[] = {
            0,
            XCB_MOD_MASK_LOCK,
            XCB_MOD_MASK_2,
            uint16_t(XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2),
        };

        std::vector<uint16_t> grabbedMasks;
        for (uint16_t extra : kIgnoredMasks) {
            const uint16_t mask = uint16_t(xcbMods | extra);
            xcb_void_cookie_t cookie = m_xcb.grabKeyChecked(
                m_conn, 1, m_root, mask, keycode,
                XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC);
            xcb_generic_error_t* err = m_xcb.requestCheck(m_conn, cookie);
            if (err) {
                std::free(err);
                for (uint16_t prev : grabbedMasks) {
                    m_xcb.ungrabKey(m_conn, keycode, m_root, prev);
                }
                m_xcb.flush(m_conn);
                return false;
            }
            grabbedMasks.push_back(mask);
        }
        m_xcb.flush(m_conn);

        m_entries[id] = Entry{keycode, xcbMods, modifiers};
        startThreadLocked();
        return true;
#else
        Q_UNUSED(id);
        Q_UNUSED(portableKeyCode);
        Q_UNUSED(modifiers);
        return false;
#endif
    }

    void unregisterHotkey(int id) override {
#ifdef JANUS_HAS_XCB_HOTKEY
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_entries.find(id);
        if (it == m_entries.end()) return;
        ungrabEntryLocked(it->second);
        m_entries.erase(it);
        if (m_conn) m_xcb.flush(m_conn);
#else
        Q_UNUSED(id);
#endif
    }

    void setCallback(Callback cb) override {
        std::lock_guard<std::mutex> lock(m_cbMutex);
        m_callback = std::move(cb);
    }

    bool isSupportedOnCurrentSession() const noexcept override {
        if (isHeadlessQpaEnv()) return false;
        if (isWaylandSessionEnv()) {
            return false;
        }
#ifdef JANUS_HAS_XCB_HOTKEY
        if (qEnvironmentVariableIsEmpty("DISPLAY")) return false;
        XcbBindings probe;
        if (!probe.load()) return false;
        int screenNum = 0;
        xcb_connection_t* conn = probe.connect(nullptr, &screenNum);
        const bool ok = conn && !probe.connError(conn);
        if (conn) probe.disconnect(conn);
        probe.unload();
        return ok;
#else
        return false;
#endif
    }

    uint32_t effectiveModifiers(int id) const noexcept override {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_entries.find(id);
        return it == m_entries.end() ? 0 : it->second.effectiveModifiers;
    }

private:
    struct Entry {
#ifdef JANUS_HAS_XCB_HOTKEY
        xcb_keycode_t keycode = 0;
#else
        uint8_t keycode = 0;
#endif
        uint16_t baseMods = 0;
        uint32_t effectiveModifiers = 0;
    };

#ifdef JANUS_HAS_XCB_HOTKEY
    bool ensureX11Locked() {
        if (m_conn && m_syms && m_root != XCB_WINDOW_NONE) return true;
        if (!m_xcb.load()) return false;
        int screenNum = 0;
        m_conn = m_xcb.connect(nullptr, &screenNum);
        if (!m_conn || m_xcb.connError(m_conn)) {
            if (m_conn) {
                m_xcb.disconnect(m_conn);
                m_conn = nullptr;
            }
            return false;
        }
        const xcb_setup_t* setup = m_xcb.getSetup(m_conn);
        if (!setup) {
            m_xcb.disconnect(m_conn);
            m_conn = nullptr;
            return false;
        }
        xcb_screen_iterator_t it = m_xcb.rootsIter(setup);
        for (int i = 0; it.rem > 0 && i < screenNum; ++i) {
            m_xcb.screenNext(&it);
        }
        if (it.rem <= 0 || !it.data) {
            m_xcb.disconnect(m_conn);
            m_conn = nullptr;
            return false;
        }
        m_root = it.data->root;
        m_syms = m_xcb.symsAlloc(m_conn);
        if (!m_syms) {
            m_xcb.disconnect(m_conn);
            m_conn = nullptr;
            m_root = XCB_WINDOW_NONE;
            return false;
        }
        return true;
    }

    void ungrabEntryLocked(const Entry& e) {
        if (!m_conn || m_root == XCB_WINDOW_NONE) return;
        constexpr uint16_t kIgnoredMasks[] = {
            0,
            XCB_MOD_MASK_LOCK,
            XCB_MOD_MASK_2,
            uint16_t(XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2),
        };
        for (uint16_t extra : kIgnoredMasks) {
            m_xcb.ungrabKey(m_conn, e.keycode, m_root, uint16_t(e.baseMods | extra));
        }
    }

    void startThreadLocked() {
        if (m_thread.joinable() || !m_conn) return;
        int pipes[2] = {-1, -1};
        if (::pipe(pipes) != 0) return;
        ::fcntl(pipes[0], F_SETFL, O_NONBLOCK);
        ::fcntl(pipes[1], F_SETFL, O_NONBLOCK);
        m_wakeReadFd = pipes[0];
        m_wakeWriteFd = pipes[1];
        m_stop.store(false);
        const int xcbFd = m_xcb.getFd(m_conn);
        m_thread = std::thread([this, xcbFd]() { eventLoop(xcbFd); });
    }

    void eventLoop(int xcbFd) {
        while (!m_stop.load()) {
            struct pollfd fds[2];
            fds[0].fd = xcbFd;
            fds[0].events = POLLIN;
            fds[0].revents = 0;
            fds[1].fd = m_wakeReadFd;
            fds[1].events = POLLIN;
            fds[1].revents = 0;

            const int rc = ::poll(fds, 2, 250);
            if (m_stop.load()) break;
            if (rc <= 0) continue;
            if (fds[1].revents & POLLIN) {
                char buf[64];
                while (::read(m_wakeReadFd, buf, sizeof(buf)) > 0) {}
                if (m_stop.load()) break;
            }

            std::vector<int> firedIds;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (!m_conn || m_stop.load()) break;
                while (xcb_generic_event_t* ev = m_xcb.pollEvent(m_conn)) {
                    const uint8_t kind = uint8_t(ev->response_type & ~0x80u);
                    if (kind == XCB_KEY_PRESS) {
                        const auto* kp = reinterpret_cast<const xcb_key_press_event_t*>(ev);
                        const uint16_t cleanState = uint16_t(
                            kp->state & ~(XCB_MOD_MASK_LOCK | XCB_MOD_MASK_2));
                        for (const auto& kv : m_entries) {
                            if (kv.second.keycode == kp->detail
                                && kv.second.baseMods == cleanState) {
                                firedIds.push_back(kv.first);
                            }
                        }
                    }
                    std::free(ev);
                }
            }
            if (!firedIds.empty()) {
                Callback cb;
                {
                    std::lock_guard<std::mutex> cbLock(m_cbMutex);
                    cb = m_callback;
                }
                if (cb) {
                    for (int id : firedIds) cb(id);
                }
            }
        }
    }
#endif

    void shutdownX11() {
#ifdef JANUS_HAS_XCB_HOTKEY
        m_stop.store(true);
        if (m_wakeWriteFd >= 0) {
            const char b = 1;
            const ssize_t unused = ::write(m_wakeWriteFd, &b, 1);
            (void)unused;
        }
        if (m_thread.joinable()) {
            m_thread.join();
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_conn) {
            for (const auto& kv : m_entries) {
                ungrabEntryLocked(kv.second);
            }
            m_entries.clear();
            m_xcb.flush(m_conn);
            if (m_syms) {
                m_xcb.symsFree(m_syms);
                m_syms = nullptr;
            }
            m_xcb.disconnect(m_conn);
            m_conn = nullptr;
        }
        m_root = XCB_WINDOW_NONE;
        if (m_wakeReadFd >= 0) {
            ::close(m_wakeReadFd);
            m_wakeReadFd = -1;
        }
        if (m_wakeWriteFd >= 0) {
            ::close(m_wakeWriteFd);
            m_wakeWriteFd = -1;
        }
        m_xcb.unload();
#endif
    }

    mutable std::mutex m_mutex;
    std::unordered_map<int, Entry> m_entries;
    std::mutex m_cbMutex;
    Callback m_callback;
#ifdef JANUS_HAS_XCB_HOTKEY
    XcbBindings m_xcb;
    xcb_connection_t* m_conn = nullptr;
    xcb_key_symbols_t* m_syms = nullptr;
    xcb_window_t m_root = XCB_WINDOW_NONE;
    std::atomic<bool> m_stop{false};
    int m_wakeReadFd = -1;
    int m_wakeWriteFd = -1;
    std::thread m_thread;
#endif
};

}  // namespace

std::unique_ptr<janus::spi::IGlobalHotkeyService> createDefaultGlobalHotkeyService() {
    return std::make_unique<LinuxGlobalHotkeyService>();
}

}  // namespace janus::base::platform
