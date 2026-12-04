#include "janus/core/CorePlatformRegistry.h"

#include "CorePlatformBackend.h"

#include <mutex>

namespace janus::core {
namespace {

struct CoreRegistryState {
    std::mutex mutex;
    std::shared_ptr<janus::spi::IMonitorColorProfileProvider> monitorColorProfileProvider;
    std::shared_ptr<janus::spi::ISystemThumbnailProvider> systemThumbnailProvider;
    std::shared_ptr<janus::spi::IVideoThumbnailProvider> videoThumbnailProvider;
    std::shared_ptr<janus::spi::ICharsetDecoder> charsetDecoder;
    bool hasCustomDecoders = false;
    std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> platformImageDecoders;
};

CoreRegistryState& state() {
    static CoreRegistryState s;
    return s;
}

}  // namespace

void CorePlatformRegistry::initializeDefaults() {
    (void)monitorColorProfileProvider();
    (void)systemThumbnailProvider();
    (void)videoThumbnailProvider();
    (void)charsetDecoder();
    (void)platformImageDecoders();
}

void CorePlatformRegistry::setMonitorColorProfileProvider(
    std::shared_ptr<janus::spi::IMonitorColorProfileProvider> provider) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.monitorColorProfileProvider = std::move(provider);
}

std::shared_ptr<janus::spi::IMonitorColorProfileProvider>
CorePlatformRegistry::monitorColorProfileProvider() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.monitorColorProfileProvider) {
        st.monitorColorProfileProvider = platform::createDefaultMonitorColorProfileProvider();
    }
    return st.monitorColorProfileProvider;
}

void CorePlatformRegistry::setSystemThumbnailProvider(
    std::shared_ptr<janus::spi::ISystemThumbnailProvider> provider) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.systemThumbnailProvider = std::move(provider);
}

std::shared_ptr<janus::spi::ISystemThumbnailProvider>
CorePlatformRegistry::systemThumbnailProvider() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.systemThumbnailProvider) {
        st.systemThumbnailProvider = platform::createDefaultSystemThumbnailProvider();
    }
    return st.systemThumbnailProvider;
}

void CorePlatformRegistry::setVideoThumbnailProvider(
    std::shared_ptr<janus::spi::IVideoThumbnailProvider> provider) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.videoThumbnailProvider = std::move(provider);
}

std::shared_ptr<janus::spi::IVideoThumbnailProvider>
CorePlatformRegistry::videoThumbnailProvider() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.videoThumbnailProvider) {
        st.videoThumbnailProvider = platform::createDefaultVideoThumbnailProvider();
    }
    return st.videoThumbnailProvider;
}

void CorePlatformRegistry::setCharsetDecoder(
    std::shared_ptr<janus::spi::ICharsetDecoder> decoder) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.charsetDecoder = std::move(decoder);
}

std::shared_ptr<janus::spi::ICharsetDecoder> CorePlatformRegistry::charsetDecoder() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.charsetDecoder) {
        st.charsetDecoder = platform::createDefaultCharsetDecoder();
    }
    return st.charsetDecoder;
}

void CorePlatformRegistry::setPlatformImageDecoders(
    std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> decoders) {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    st.hasCustomDecoders = true;
    st.platformImageDecoders = std::move(decoders);
}

bool CorePlatformRegistry::hasCustomPlatformImageDecoders() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    return st.hasCustomDecoders;
}

std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>>
CorePlatformRegistry::platformImageDecoders() {
    auto& st = state();
    std::lock_guard<std::mutex> lock(st.mutex);
    if (!st.hasCustomDecoders && st.platformImageDecoders.empty()) {
        st.platformImageDecoders = platform::createDefaultPlatformImageDecoders();
    }
    return st.platformImageDecoders;
}

}  // namespace janus::core
