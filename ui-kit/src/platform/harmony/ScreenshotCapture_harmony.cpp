#include "UiKitPlatformBackend.h"

namespace janus::uikit::platform {
namespace {

class HarmonyScreenCaptureStubBackend final : public janus::spi::IScreenCaptureBackend {
public:
    bool requiresUserPermissionGrant() const noexcept override { return true; }
    bool hasCapturePermission() const override { return false; }

    std::vector<janus::spi::WindowHitRect> enumerateVisibleWindows(
        const janus::spi::NativeWindowHandle& /*excludeSelf*/) const override {
        return {};
    }

    janus::spi::PixelBuffer captureDisplayOrPortal(bool /*interactivePortalPreferred*/) override {
        return {};
    }
};

}  // namespace

std::shared_ptr<janus::spi::IScreenCaptureBackend> createDefaultScreenCaptureBackend() {
    return std::make_shared<HarmonyScreenCaptureStubBackend>();
}

}  // namespace janus::uikit::platform
