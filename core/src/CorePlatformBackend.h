#pragma once

#include "janus/spi/CorePlatformSpi.h"

#include <memory>
#include <vector>

namespace janus::core { class IImageSourceRegistry; }

namespace janus::core::platform {

std::shared_ptr<janus::spi::IMonitorColorProfileProvider> createDefaultMonitorColorProfileProvider();
std::shared_ptr<janus::spi::ISystemThumbnailProvider> createDefaultSystemThumbnailProvider();
std::shared_ptr<janus::spi::IVideoThumbnailProvider> createDefaultVideoThumbnailProvider();
std::shared_ptr<janus::spi::ICharsetDecoder> createDefaultCharsetDecoder();
std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> createDefaultPlatformImageDecoders();

// Registers the OS-native IImageSource fallback(s) (e.g. WicImageSource on Windows)
// when no custom IPlatformImageDecoder overrides were injected via CorePlatformRegistry.
void registerDefaultPlatformImageSources(IImageSourceRegistry& registry);

}  // namespace janus::core::platform
