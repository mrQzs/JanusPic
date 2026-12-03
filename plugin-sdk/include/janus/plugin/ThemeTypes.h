#pragma once

// Header-only theme vocabulary shared by core (generators), ui (ThemeService),
// and plugins (querying the active theme). No export macro — consumed by value.

namespace janus::plugin {

// Light / dark surface palette: Light = 「绿白」(metal cyan + white, default),
// Dark = 「红黑」(metal crimson + black).
enum class ThemeMode { Light, Dark };

// Kept for ABI compatibility. Each theme now has ONE accent family, so both
// values resolve to the same colors (opening an editor no longer recolors).
enum class ThemeAccent { Viewer, Editor };

// Design tokens (subset needed to theme the app chrome). Keep `Count` last —
// tests assert its value to catch accidental edits. The AccentCyan* and
// AccentMagenta* slots both resolve to the active theme's accent family
// (cyan in 绿白, crimson in 红黑). Source of truth: UI 设计简报 §2.7 and the
// B1-01 design-system board; values live in ui-kit/src/ThemeTokens.cpp.
enum class ThemeToken {
    Stage,
    StageEdge,
    Surface,
    SurfaceRaised,
    SurfaceSunken,
    SurfaceHover,
    SurfaceActive,
    Hairline,
    HairlineStrong,
    Text,
    TextMuted,
    TextFaint,
    TextOnAccent,
    AccentCyan,
    AccentCyanHover,
    AccentCyanPress,
    AccentCyanSoft,
    AccentCyanLine,
    AccentMagenta,
    AccentMagentaHover,
    AccentMagentaPress,
    AccentMagentaSoft,
    AccentMagentaLine,
    Success,
    Warning,
    Danger,
    Count   // sentinel — must stay last
};

}  // namespace janus::plugin
