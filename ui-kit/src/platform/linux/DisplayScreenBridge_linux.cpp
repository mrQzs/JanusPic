#include "UiKitPlatformBackend.h"

#include <QGuiApplication>
#include <QScreen>

namespace janus::uikit::platform {

void populateScreenPlatformDescriptor(const QScreen* screen,
                                      janus::core::DisplayScreenDescriptor& outDesc) {
    if (!screen) return;
    outDesc.platformToken = screen->name().toUtf8();
    if (QGuiApplication::platformName() == QLatin1String("xcb")) {
        const int idx = QGuiApplication::screens().indexOf(const_cast<QScreen*>(screen));
        outDesc.nativeDisplayHandle = static_cast<quintptr>(idx >= 0 ? idx : 0);
    }
}

}  // namespace janus::uikit::platform
