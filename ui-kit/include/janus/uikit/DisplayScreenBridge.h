#pragma once

#include "janus/core/DisplayColor.h"
#include "janus/uikit/janus_uikit_export.h"

class QScreen;

namespace janus::uikit {

class JANUS_UI_KIT_API DisplayScreenBridge final {
public:
    static janus::core::DisplayScreenDescriptor fromQScreen(const QScreen* screen);
    static janus::core::DisplayProfileInfo detectMonitorProfile(const QScreen* screen);
};

}  // namespace janus::uikit
