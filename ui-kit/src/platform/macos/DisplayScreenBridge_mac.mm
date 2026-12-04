#include "UiKitPlatformBackend.h"

#include <QScreen>

namespace janus::uikit::platform {

void populateScreenPlatformDescriptor(const QScreen* screen,
                                      janus::core::DisplayScreenDescriptor& outDesc) {
    if (!screen) return;
    const QByteArray utf8 = screen->name().toUtf8();
    outDesc.platformToken = utf8;
}

}  // namespace janus::uikit::platform
