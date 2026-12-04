#include "janus/uikit/DisplayScreenBridge.h"

#include "UiKitPlatformBackend.h"

#include <QScreen>

namespace janus::uikit {

janus::core::DisplayScreenDescriptor DisplayScreenBridge::fromQScreen(const QScreen* screen) {
    janus::core::DisplayScreenDescriptor desc;
    if (!screen) return desc;
    desc.screenName = screen->name();
    platform::populateScreenPlatformDescriptor(screen, desc);
    return desc;
}

janus::core::DisplayProfileInfo DisplayScreenBridge::detectMonitorProfile(const QScreen* screen) {
    return janus::core::detectMonitorProfile(fromQScreen(screen));
}

}  // namespace janus::uikit
