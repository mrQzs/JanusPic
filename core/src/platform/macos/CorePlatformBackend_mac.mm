#include "CorePlatformBackend.h"

namespace janus::core::platform {

std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> createDefaultPlatformImageDecoders() {
    return {};
}

void registerDefaultPlatformImageSources(IImageSourceRegistry& /*registry*/) {}

}  // namespace janus::core::platform
