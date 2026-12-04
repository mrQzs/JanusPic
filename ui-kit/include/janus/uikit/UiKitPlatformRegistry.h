#pragma once

#include "janus/spi/UiShellPlatformSpi.h"
#include "janus/uikit/janus_uikit_export.h"

#include <memory>

namespace janus::uikit {

class JANUS_UI_KIT_API UiKitPlatformRegistry final {
public:
    static void initializeDefaults();

    static void setScreenCaptureBackend(
        std::shared_ptr<janus::spi::IScreenCaptureBackend> backend);
    static std::shared_ptr<janus::spi::IScreenCaptureBackend>
    screenCaptureBackend();
};

}  // namespace janus::uikit
