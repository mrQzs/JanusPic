#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/plugin/ThemeTypes.h"

#include <QColor>

namespace janus::core {

// Resolve a design token to its sRGB color for the given mode.
JANUS_CORE_API QColor tokenColor(janus::plugin::ThemeToken token,
                                 janus::plugin::ThemeMode mode);

}  // namespace janus::core
