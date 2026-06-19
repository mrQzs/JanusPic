#pragma once

// Header-only theme vocabulary shared by core (generators), ui (ThemeService),
// and plugins (querying the active theme). No export macro — consumed by value.

namespace janus::plugin {

// Light / dark surface palette.
enum class ThemeMode { Light, Dark };

// Which brand accent drives interactive elements:
//   Viewer = 青 (cyan, 看图态)   Editor = 品红 (magenta, 编辑态).
enum class ThemeAccent { Viewer, Editor };

// Design tokens (subset needed to theme the app chrome; extended by later UI
// plans). Keep `Count` last — tests assert its value to catch accidental edits.
// Source of truth: design_handoff_januspic/tokens.css.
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
