#import <Carbon/Carbon.h>

#include "BasePlatformHooks.h"
#include "janus/base/GlobalHotkeyManager.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace janus::base::platform {
namespace {

constexpr FourCharCode kJanusHotKeySignature = 'JNUS';

bool mapPortableKeyToMacVirtualKey(uint32_t vk, UInt32& outKeyCode) {
    switch (vk) {
    case 'A': outKeyCode = kVK_ANSI_A; return true;
    case 'B': outKeyCode = kVK_ANSI_B; return true;
    case 'C': outKeyCode = kVK_ANSI_C; return true;
    case 'D': outKeyCode = kVK_ANSI_D; return true;
    case 'E': outKeyCode = kVK_ANSI_E; return true;
    case 'F': outKeyCode = kVK_ANSI_F; return true;
    case 'G': outKeyCode = kVK_ANSI_G; return true;
    case 'H': outKeyCode = kVK_ANSI_H; return true;
    case 'I': outKeyCode = kVK_ANSI_I; return true;
    case 'J': outKeyCode = kVK_ANSI_J; return true;
    case 'K': outKeyCode = kVK_ANSI_K; return true;
    case 'L': outKeyCode = kVK_ANSI_L; return true;
    case 'M': outKeyCode = kVK_ANSI_M; return true;
    case 'N': outKeyCode = kVK_ANSI_N; return true;
    case 'O': outKeyCode = kVK_ANSI_O; return true;
    case 'P': outKeyCode = kVK_ANSI_P; return true;
    case 'Q': outKeyCode = kVK_ANSI_Q; return true;
    case 'R': outKeyCode = kVK_ANSI_R; return true;
    case 'S': outKeyCode = kVK_ANSI_S; return true;
    case 'T': outKeyCode = kVK_ANSI_T; return true;
    case 'U': outKeyCode = kVK_ANSI_U; return true;
    case 'V': outKeyCode = kVK_ANSI_V; return true;
    case 'W': outKeyCode = kVK_ANSI_W; return true;
    case 'X': outKeyCode = kVK_ANSI_X; return true;
    case 'Y': outKeyCode = kVK_ANSI_Y; return true;
    case 'Z': outKeyCode = kVK_ANSI_Z; return true;
    case '0': outKeyCode = kVK_ANSI_0; return true;
    case '1': outKeyCode = kVK_ANSI_1; return true;
    case '2': outKeyCode = kVK_ANSI_2; return true;
    case '3': outKeyCode = kVK_ANSI_3; return true;
    case '4': outKeyCode = kVK_ANSI_4; return true;
    case '5': outKeyCode = kVK_ANSI_5; return true;
    case '6': outKeyCode = kVK_ANSI_6; return true;
    case '7': outKeyCode = kVK_ANSI_7; return true;
    case '8': outKeyCode = kVK_ANSI_8; return true;
    case '9': outKeyCode = kVK_ANSI_9; return true;
    case 0x08: outKeyCode = kVK_Delete; return true;
    case 0x09: outKeyCode = kVK_Tab; return true;
    case 0x0D: outKeyCode = kVK_Return; return true;
    case 0x1B: outKeyCode = kVK_Escape; return true;
    case 0x20: outKeyCode = kVK_Space; return true;
    case 0x21: outKeyCode = kVK_PageUp; return true;
    case 0x22: outKeyCode = kVK_PageDown; return true;
    case 0x23: outKeyCode = kVK_End; return true;
    case 0x24: outKeyCode = kVK_Home; return true;
    case 0x25: outKeyCode = kVK_LeftArrow; return true;
    case 0x26: outKeyCode = kVK_UpArrow; return true;
    case 0x27: outKeyCode = kVK_RightArrow; return true;
    case 0x28: outKeyCode = kVK_DownArrow; return true;
    case 0x2E: outKeyCode = kVK_ForwardDelete; return true;
    case 0x70: outKeyCode = kVK_F1; return true;
    case 0x71: outKeyCode = kVK_F2; return true;
    case 0x72: outKeyCode = kVK_F3; return true;
    case 0x73: outKeyCode = kVK_F4; return true;
    case 0x74: outKeyCode = kVK_F5; return true;
    case 0x75: outKeyCode = kVK_F6; return true;
    case 0x76: outKeyCode = kVK_F7; return true;
    case 0x77: outKeyCode = kVK_F8; return true;
    case 0x78: outKeyCode = kVK_F9; return true;
    case 0x79: outKeyCode = kVK_F10; return true;
    case 0x7A: outKeyCode = kVK_F11; return true;
    case 0x7B: outKeyCode = kVK_F12; return true;
    case 0x7C: outKeyCode = kVK_F13; return true;
    case 0x7D: outKeyCode = kVK_F14; return true;
    case 0x7E: outKeyCode = kVK_F15; return true;
    case 0x7F: outKeyCode = kVK_F16; return true;
    case 0x80: outKeyCode = kVK_F17; return true;
    case 0x81: outKeyCode = kVK_F18; return true;
    case 0x82: outKeyCode = kVK_F19; return true;
    case 0x83: outKeyCode = kVK_F20; return true;
    case 0xBA: outKeyCode = kVK_ANSI_Semicolon; return true;
    case 0xBB: outKeyCode = kVK_ANSI_Equal; return true;
    case 0xBC: outKeyCode = kVK_ANSI_Comma; return true;
    case 0xBD: outKeyCode = kVK_ANSI_Minus; return true;
    case 0xBE: outKeyCode = kVK_ANSI_Period; return true;
    case 0xBF: outKeyCode = kVK_ANSI_Slash; return true;
    case 0xC0: outKeyCode = kVK_ANSI_Grave; return true;
    case 0xDB: outKeyCode = kVK_ANSI_LeftBracket; return true;
    case 0xDC: outKeyCode = kVK_ANSI_Backslash; return true;
    case 0xDD: outKeyCode = kVK_ANSI_RightBracket; return true;
    case 0xDE: outKeyCode = kVK_ANSI_Quote; return true;
    default: return false;
    }
}

UInt32 mapModifiers(uint32_t mods) {
    UInt32 out = 0;
    if (mods & janus::base::GlobalHotkeyManager::Alt)     out |= optionKey;
    if (mods & janus::base::GlobalHotkeyManager::Control) out |= controlKey;
    if (mods & janus::base::GlobalHotkeyManager::Shift)   out |= shiftKey;
    if (mods & janus::base::GlobalHotkeyManager::Win)     out |= cmdKey;
    return out;
}

class MacGlobalHotkeyService;

struct HotkeyDispatchTarget {
    MacGlobalHotkeyService* service = nullptr;
    int userId = 0;
};

struct CarbonRegistryState {
    std::mutex mutex;
    EventHandlerRef handlerRef = nullptr;
    uint32_t nextUniqueId = 1;
    std::unordered_map<uint32_t, HotkeyDispatchTarget> dispatchMap;
    std::unordered_set<uint64_t> activeCombos;
};

CarbonRegistryState& registryState() {
    static CarbonRegistryState state;
    return state;
}

uint64_t comboKey(UInt32 macKey, UInt32 macMods) {
    return (uint64_t(macMods) << 32) | uint64_t(macKey);
}

class MacGlobalHotkeyService final : public janus::spi::IGlobalHotkeyService {
public:
    ~MacGlobalHotkeyService() override {
        std::vector<int> ids;
        {
            std::lock_guard<std::mutex> lock(m_instanceMutex);
            ids.reserve(m_entries.size());
            for (const auto& kv : m_entries) ids.push_back(kv.first);
        }
        for (int id : ids) {
            unregisterHotkey(id);
        }
    }

    bool registerHotkey(int id, uint32_t portableKeyCode, uint32_t modifiers) override {
        UInt32 macKey = 0;
        if (!mapPortableKeyToMacVirtualKey(portableKeyCode, macKey)) {
            return false;
        }
        const UInt32 macMods = mapModifiers(modifiers);
        const bool isFunctionKey = (portableKeyCode >= 0x70u && portableKeyCode <= 0x83u);
        if (macMods == 0 && !isFunctionKey) {
            return false;
        }
        EventTargetRef target = GetApplicationEventTarget();
        if (!target) {
            return false;
        }

        unregisterHotkey(id);

        auto& st = registryState();
        std::lock_guard<std::mutex> globalLock(st.mutex);
        if (!ensureEventHandlerLocked(st, target)) {
            return false;
        }
        const uint64_t combo = comboKey(macKey, macMods);
        if (st.activeCombos.find(combo) != st.activeCombos.end()) {
            return false;
        }

        const uint32_t carbonId = st.nextUniqueId++;
        EventHotKeyID hkId{kJanusHotKeySignature, carbonId};
        EventHotKeyRef hkRef = nullptr;
        const OSStatus status = RegisterEventHotKey(macKey, macMods, hkId, target, 0, &hkRef);
        if (status != noErr || !hkRef) {
            return false;
        }

        st.activeCombos.insert(combo);
        st.dispatchMap[carbonId] = HotkeyDispatchTarget{this, id};

        std::lock_guard<std::mutex> instLock(m_instanceMutex);
        m_entries[id] = Entry{hkRef, carbonId, combo, modifiers};
        return true;
    }

    void unregisterHotkey(int id) override {
        Entry entry{};
        {
            std::lock_guard<std::mutex> instLock(m_instanceMutex);
            auto it = m_entries.find(id);
            if (it == m_entries.end()) return;
            entry = it->second;
            m_entries.erase(it);
        }

        auto& st = registryState();
        std::lock_guard<std::mutex> globalLock(st.mutex);
        st.dispatchMap.erase(entry.carbonId);
        st.activeCombos.erase(entry.combo);
        if (entry.hkRef) {
            UnregisterEventHotKey(entry.hkRef);
        }
    }

    void setCallback(Callback cb) override {
        std::lock_guard<std::mutex> lock(m_cbMutex);
        m_callback = std::move(cb);
    }

    bool isSupportedOnCurrentSession() const noexcept override {
        return GetApplicationEventTarget() != nullptr;
    }

    uint32_t effectiveModifiers(int id) const noexcept override {
        std::lock_guard<std::mutex> instLock(m_instanceMutex);
        auto it = m_entries.find(id);
        return it == m_entries.end() ? 0 : it->second.effectiveModifiers;
    }

    void invokeCallback(int id) {
        Callback cb;
        {
            std::lock_guard<std::mutex> lock(m_cbMutex);
            cb = m_callback;
        }
        if (cb) cb(id);
    }

private:
    struct Entry {
        EventHotKeyRef hkRef = nullptr;
        uint32_t carbonId = 0;
        uint64_t combo = 0;
        uint32_t effectiveModifiers = 0;
    };

    static OSStatus carbonHotKeyHandler(EventHandlerCallRef /*nextHandler*/,
                                          EventRef event,
                                          void* /*userData*/) {
        EventHotKeyID hkId{};
        const OSStatus status = GetEventParameter(
            event, kEventParamDirectObject, typeEventHotKeyID, nullptr,
            sizeof(hkId), nullptr, &hkId);
        if (status != noErr || hkId.signature != kJanusHotKeySignature) {
            return eventNotHandledErr;
        }

        HotkeyDispatchTarget target{};
        {
            auto& st = registryState();
            std::lock_guard<std::mutex> lock(st.mutex);
            auto it = st.dispatchMap.find(hkId.id);
            if (it == st.dispatchMap.end()) return eventNotHandledErr;
            target = it->second;
        }
        if (target.service) {
            target.service->invokeCallback(target.userId);
            return noErr;
        }
        return eventNotHandledErr;
    }

    static bool ensureEventHandlerLocked(CarbonRegistryState& st, EventTargetRef target) {
        if (st.handlerRef) return true;
        EventTypeSpec spec{kEventClassKeyboard, kEventHotKeyPressed};
        const OSStatus err = InstallEventHandler(
            target, &MacGlobalHotkeyService::carbonHotKeyHandler,
            1, &spec, nullptr, &st.handlerRef);
        return err == noErr && st.handlerRef != nullptr;
    }

    mutable std::mutex m_instanceMutex;
    std::unordered_map<int, Entry> m_entries;
    std::mutex m_cbMutex;
    Callback m_callback;
};

}  // namespace

std::unique_ptr<janus::spi::IGlobalHotkeyService> createDefaultGlobalHotkeyService() {
    return std::make_unique<MacGlobalHotkeyService>();
}

}  // namespace janus::base::platform
