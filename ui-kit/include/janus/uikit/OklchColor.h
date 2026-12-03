#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <QColor>

namespace janus::uikit {

// Convert an oklch color (L in [0,1], C chroma >= 0, H hue degrees, alpha in
// [0,1]) to an 8-bit sRGB QColor. Uses Ottosson's OKLab matrices; out-of-gamut
// results are clamped per-channel.
JANUS_UI_KIT_API QColor oklchToSrgb(double L, double C, double H, double alpha = 1.0);

}  // namespace janus::uikit
