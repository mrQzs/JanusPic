#include "janus/uikit/UiKitPlatformRegistry.h"

#include "UiKitPlatformBackend.h"

#include <QCoreApplication>

#include <mutex>

namespace janus::uikit {
namespace {

struct UiKitRegistryState {
    std::mutex mutex;
    std::shared_ptr<janus::spi::IScreenCaptureBackend> screenCaptureBackend;
    bool postRoutineArmed = false;
};

UiKitRegistryState& state() {
    static UiKitRegistryState s;
    return s;
}

void resetRegistryOnAppShutdown() {
    auto& st = state();
    std::shared_ptr<janus::spi::IScreenCaptureBackend> oldBackend;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        oldBackend = std::move(st.screenCaptureBackend);
        st.postRoutineArmed = false;
    }
    // Destroy outside mutex before main() exits so WinRT WGC sessions, D3D11 devices,
    // and UIA worker threads shut down cleanly prior to DLL_PROCESS_DETACH Loader Lock.
    oldBackend.reset();
}

void armShutdownCleanupLocked(UiKitRegistryState& st) {
    if (!st.postRoutineArmed && st.screenCaptureBackend && QCoreApplication::instance()) {
        st.postRoutineArmed = true;
        qAddPostRoutine(resetRegistryOnAppShutdown);
    }
}

}  // namespace

void UiKitPlatformRegistry::initializeDefaults() {
    (void)screenCaptureBackend();
}

void UiKitPlatformRegistry::setScreenCaptureBackend(
    std::shared_ptr<janus::spi::IScreenCaptureBackend> backend) {
    auto& st = state();
    std::shared_ptr<janus::spi::IScreenCaptureBackend> replaced;
    {
        std::lock_guard<std::mutex> lock(st.mutex);
        replaced = std::move(st.screenCaptureBackend);
        st.screenCaptureBackend = std::move(backend);
        armShutdownCleanupLocked(st);
    }
    replaced.reset();
}

std::shared_ptr<janus::spi::IScreenCaptureBackend> UiKitPlatformRegistry::screenCaptureBackend() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.screenCaptureBackend) {
        st.screenCaptureBackend = platform::createDefaultScreenCaptureBackend();
    }
    armShutdownCleanupLocked(st);
    return st.screenCaptureBackend;
}

}  // namespace janus::uikit
