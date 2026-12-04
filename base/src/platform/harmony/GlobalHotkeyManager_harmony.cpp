#include "BasePlatformHooks.h"

namespace janus::base::platform {
namespace {

class HarmonyGlobalHotkeyService final : public janus::spi::IGlobalHotkeyService {
public:
    bool registerHotkey(int /*id*/, uint32_t /*portableKeyCode*/, uint32_t /*modifiers*/) override {
        return false;
    }

    void unregisterHotkey(int /*id*/) override {}

    void setCallback(Callback cb) override {
        m_callback = std::move(cb);
    }

    bool isSupportedOnCurrentSession() const noexcept override {
        return false;
    }

private:
    Callback m_callback;
};

}  // namespace

std::unique_ptr<janus::spi::IGlobalHotkeyService> createDefaultGlobalHotkeyService() {
    return std::make_unique<HarmonyGlobalHotkeyService>();
}

}  // namespace janus::base::platform
