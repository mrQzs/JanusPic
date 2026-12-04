#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/spi/CorePlatformSpi.h"

#include <memory>
#include <vector>

namespace janus::core {

class JANUS_CORE_API CorePlatformRegistry final {
public:
    // Explicit composition-root initialization (idempotent). Standalone unit tests
    // may omit this call and rely on link-time platform defaults.
    static void initializeDefaults();

    static void setMonitorColorProfileProvider(
        std::shared_ptr<janus::spi::IMonitorColorProfileProvider> provider);
    static std::shared_ptr<janus::spi::IMonitorColorProfileProvider>
    monitorColorProfileProvider();

    static void setSystemThumbnailProvider(
        std::shared_ptr<janus::spi::ISystemThumbnailProvider> provider);
    static std::shared_ptr<janus::spi::ISystemThumbnailProvider>
    systemThumbnailProvider();

    static void setVideoThumbnailProvider(
        std::shared_ptr<janus::spi::IVideoThumbnailProvider> provider);
    static std::shared_ptr<janus::spi::IVideoThumbnailProvider>
    videoThumbnailProvider();

    static void setCharsetDecoder(
        std::shared_ptr<janus::spi::ICharsetDecoder> decoder);
    static std::shared_ptr<janus::spi::ICharsetDecoder> charsetDecoder();

    static void setPlatformImageDecoders(
        std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>> decoders);
    static bool hasCustomPlatformImageDecoders();
    static std::vector<std::shared_ptr<janus::spi::IPlatformImageDecoder>>
    platformImageDecoders();
};

}  // namespace janus::core
