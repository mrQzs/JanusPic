#include "janus/uikit/UiKitPlatformRegistry.h"

#include "UiKitPlatformBackend.h"

#include <mutex>

namespace janus::uikit {
namespace {

struct UiKitRegistryState {
    std::mutex mutex;
    std::shared_ptr<janus::spi::IScreenCaptureBackend> screenCaptureBackend;
};

UiKitRegistryState& state() {
    static UiKitRegistryState s;
    return s;
}

}  // namespace

void UiKitPlatformRegistry::initializeDefaults() {
    (void)screenCaptureBackend();
}

void UiKitPlatformRegistry::setScreenCaptureBackend(
    std::shared_ptr<janus::spi::IScreenCaptureBackend> backend) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.screenCaptureBackend = std::move(backend);
}

std::shared_ptr<janus::spi::IScreenCaptureBackend> UiKitPlatformRegistry::screenCaptureBackend() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.screenCaptureBackend) {
        st.screenCaptureBackend = platform::createDefaultScreenCaptureBackend();
    }
    return st.screenCaptureBackend;
}

}  // namespace janus::uikit
