#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QColor>

namespace janus::plugin {

// Event-bus topic published when the theme changes. Payload (QVariantMap):
//   "mode"   -> int (ThemeMode)   "accent" -> int (ThemeAccent)
inline constexpr const char* kThemeChangedTopic = "theme.changed";

// The active-theme query/control surface. Registered into the ServiceLocator by
// the app; plugins reach it via ctx->services()->get<IThemeService>().
// Header-only interface (no export macro), like IAutoEnhanceService.
class IThemeService {
public:
    virtual ~IThemeService() = default;

    virtual ThemeMode   mode()   const = 0;
    virtual ThemeAccent accent() const = 0;

    virtual void setMode(ThemeMode mode) = 0;
    virtual void setAccent(ThemeAccent accent) = 0;

    // Resolve a token to its sRGB value for the *current* mode.
    virtual QColor color(ThemeToken token) const = 0;
};

}  // namespace janus::plugin
