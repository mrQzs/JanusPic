#include "UiKitPlatformBackend.h"

#include <QScreen>

namespace janus::uikit::platform {

void populateScreenPlatformDescriptor(const QScreen* screen,
                                      janus::core::DisplayScreenDescriptor& outDesc) {
    if (!screen) return;
    outDesc.platformToken = screen->name().toUtf8();
}

}  // namespace janus::uikit::platform
