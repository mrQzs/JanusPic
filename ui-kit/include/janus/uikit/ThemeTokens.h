#pragma once

#include "janus/uikit/janus_uikit_export.h"
#include "janus/plugin/ThemeTypes.h"

#include <QColor>
#include <QGradient>

namespace janus::uikit {

// Resolve a design token to its sRGB color for the given mode.
// Light = 「绿白」(metal cyan + white), Dark = 「红黑」(metal crimson + black).
// Each theme has ONE accent family: the AccentCyan* and AccentMagenta* slots
// (kept for the plugin ABI) resolve to the same values.
JANUS_UI_KIT_API QColor tokenColor(janus::plugin::ThemeToken token,
                                 janus::plugin::ThemeMode mode);

// App-internal tokens the plugin-visible ThemeToken set cannot carry (that
// enum is plugin ABI and stays frozen). Source: UI 设计简报 §2.7 + the
// B1-01 design-system board. All values are sRGB.
enum class ChromeToken {
    Chrome,             // bg.chrome: toolbars, thumbnail strip
    AccentInk,          // accent.ink: accent text, icons, links, selected labels
    AccentRing,         // accent.ring: focus rings, selected outlines
    AccentFillTop,      // primary-button fill gradient, top stop (mid = AccentCyan)
    AccentFillBottom,   //   ... bottom stop
    AccentHoverTop,     // hovered primary-button gradient, top stop (mid = AccentCyanHover)
    AccentHoverBottom,  //   ... bottom stop
    HoverWash,          // ghost / link button hover wash
    PressWash,          // ghost / link button press wash
    DangerHover,        // danger (outline) button hover wash
    DangerPress,        // danger (outline) button press wash
    DangerSoft,         // danger banner background
    WarningSoft,        // warning banner background
    Scrim,              // overlay.scrim: modal / command-palette backdrop
    OverlayCanvas,      // overlay.canvas: HUD, aerial view, full-screen bar (theme-independent)
    OverlayText,        // primary text on overlay.canvas
    OverlayTextMuted,   // secondary text on overlay.canvas
    OverlayAccent,      // accent on overlay.canvas
    OverlayAccentInk,   // text / icons drawn on an OverlayAccent fill
    Count
};

JANUS_UI_KIT_API QColor chromeColor(ChromeToken token,
                                  janus::plugin::ThemeMode mode);

// The two brand-metal bars. The title bar wears the theme's own metal and the
// status bar the other one: 绿白 = cyan title / crimson status, 红黑 = crimson
// title / cyan status (B1-01 rule 1, B2-12, B3-10). The metal is sampled from
// the brushed-metal logo (Logo/Logo.png): cyan keeps to the logo's upper tones
// and crimson to its lower-middle tones, so bar text stays ≥ 4.5:1 everywhere.
enum class MetalBar { Title, Status };

struct MetalBarPalette {
    QGradientStops bands;          // horizontal light bands of the brushed metal (0 → 1)
    QColor sheen;                  // top light, fading to transparent by 45% of the height
    QColor shade;                  // bottom shade, rising from 60% of the height
    QColor glint;                  // soft specular glint near the upper left
    QColor brushLight, brushDark;  // brushed-texture streaks (peak alpha)
    QColor bevelLight;             // 1px lit edge along the top inside the bar
    QColor bevelDark;              // 1px shadowed edge along the bottom inside the bar
    QColor edge;                   // 1px seam towards the white / black body
    QColor cast;                   // shadow (绿白) or glow (红黑) cast onto the body at the seam
    QColor ink, ink2;              // primary / secondary text and icons on the bar
    QColor hover, press;           // item hover / press washes
    QColor separator;              // segment separators (status bar)
    QColor track;                  // progress track on the bar
    QColor closeHover, closeInk;   // close button hover background / glyph
    QColor badge, badgeRing;       // neutral disc behind the flat logo
    QColor inactive;               // wash laid over the bar while the window is inactive
};

JANUS_UI_KIT_API MetalBarPalette metalBarPalette(MetalBar bar,
                                               janus::plugin::ThemeMode mode);

// WCAG 2.x contrast ratio of two opaque sRGB colors (1.0 – 21.0).
JANUS_UI_KIT_API double contrastRatio(const QColor& a, const QColor& b);

}  // namespace janus::uikit
