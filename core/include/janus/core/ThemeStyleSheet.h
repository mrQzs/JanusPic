#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/plugin/ThemeTypes.h"

#include <QPalette>
#include <QString>

namespace janus::core {

// Generate the baseline app-chrome QSS for the given mode + active accent.
JANUS_CORE_API QString generateStyleSheet(janus::plugin::ThemeMode mode,
                                          janus::plugin::ThemeAccent accent);

// Build a QPalette aligned with the token table for the given mode + accent.
JANUS_CORE_API QPalette buildPalette(janus::plugin::ThemeMode mode,
                                     janus::plugin::ThemeAccent accent);

}  // namespace janus::core
