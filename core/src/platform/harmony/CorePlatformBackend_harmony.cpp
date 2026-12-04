#include "CorePlatformBackend.h"

namespace janus::core::platform {
namespace {

class NullMonitorColorProfileProvider final : public janus::spi::IMonitorColorProfileProvider {
public:
    janus::spi::MonitorIccResult queryProfile(std::string_view screenId) const override {
        janus::spi::MonitorIccResult res;
        res.screenId = std::string(screenId);
        return res;
    }
};

class NullSystemThumbnailProvider final : public janus::spi::ISystemThumbnailProvider {
public:
    janus::spi::PixelBuffer extractThumbnail(std::string_view /*filePath*/, int /*targetEdgePx*/) override {
        return {};
    }
};

class NullVideoThumbnailProvider final : public janus::spi::IVideoThumbnailProvider {
public:
    janus::spi::VideoProbeResult probeVideo(std::string_view /*filePath*/, int /*targetEdgePx*/) override {
        return {};
    }
};

}  // namespace

std::shared_ptr<janus::spi::IMonitorColorProfileProvider> createDefaultMonitorColorProfileProvider() {
    return std::make_shared<NullMonitorColorProfileProvider>();
}

std::shared_ptr<janus::spi::ISystemThumbnailProvider> createDefaultSystemThumbnailProvider() {
    return std::make_shared<NullSystemThumbnailProvider>();
}

std::shared_ptr<janus::spi::IVideoThumbnailProvider> createDefaultVideoThumbnailProvider() {
    return std::make_shared<NullVideoThumbnailProvider>();
}

std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> createDefaultPlatformImageDecoders() {
    return {};
}

void registerDefaultPlatformImageSources(IImageSourceRegistry& /*registry*/) {}

}  // namespace janus::core::platform
