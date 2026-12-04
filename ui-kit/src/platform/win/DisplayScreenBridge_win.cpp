#include "UiKitPlatformBackend.h"

#include <QGuiApplication>
#include <QScreen>

namespace janus::uikit::platform {

void populateScreenPlatformDescriptor(const QScreen* screen,
                                      janus::core::DisplayScreenDescriptor& outDesc) {
    if (!screen) return;
    if (auto* winScreen = const_cast<QScreen*>(screen)
                              ->nativeInterface<QNativeInterface::QWindowsScreen>()) {
        outDesc.nativeDisplayHandle = reinterpret_cast<quintptr>(winScreen->handle());
    }
}

}  // namespace janus::uikit::platform
