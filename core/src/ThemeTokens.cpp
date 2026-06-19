#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

#include <array>

namespace janus::core {

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

struct Oklch { double l, c, h, a; };

constexpr int kCount = static_cast<int>(ThemeToken::Count);

// Light theme — tokens.css :root / [data-theme="light"].
constexpr std::array<Oklch, kCount> kLight = {{
    /* Stage           */ {0.93,  0.004, 250, 1.0},
    /* StageEdge        */ {0.875, 0.005, 250, 1.0},
    /* Surface          */ {0.985, 0.002, 250, 1.0},
    /* SurfaceRaised    */ {1.0,   0.0,   0,   1.0},
    /* SurfaceSunken    */ {0.965, 0.003, 250, 1.0},
    /* SurfaceHover     */ {0.945, 0.004, 250, 1.0},
    /* SurfaceActive    */ {0.915, 0.005, 250, 1.0},
    /* Hairline         */ {0.90,  0.004, 250, 1.0},
    /* HairlineStrong   */ {0.82,  0.006, 250, 1.0},
    /* Text             */ {0.27,  0.012, 250, 1.0},
    /* TextMuted        */ {0.46,  0.012, 250, 1.0},
    /* TextFaint        */ {0.62,  0.010, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.0,   0,   1.0},
    /* AccentCyan       */ {0.575, 0.135, 232, 1.0},
    /* AccentCyanHover  */ {0.515, 0.135, 232, 1.0},
    /* AccentCyanPress  */ {0.515, 0.135, 232, 1.0},
    /* AccentCyanSoft   */ {0.575, 0.135, 232, 0.12},
    /* AccentCyanLine   */ {0.575, 0.135, 232, 0.42},
    /* AccentMagenta    */ {0.585, 0.205, 352, 1.0},
    /* AccentMagentaHov */ {0.525, 0.205, 352, 1.0},
    /* AccentMagentaPrs */ {0.525, 0.205, 352, 1.0},
    /* AccentMagentaSft */ {0.585, 0.205, 352, 0.12},
    /* AccentMagentaLin */ {0.585, 0.205, 352, 0.42},
    /* Success          */ {0.60,  0.15,  150, 1.0},
    /* Warning          */ {0.72,  0.15,  75,  1.0},
    /* Danger           */ {0.58,  0.20,  25,  1.0},
}};

// Dark theme — tokens.css [data-theme="dark"].
constexpr std::array<Oklch, kCount> kDark = {{
    /* Stage           */ {0.185, 0.006, 250, 1.0},
    /* StageEdge        */ {0.115, 0.005, 250, 1.0},
    /* Surface          */ {0.175, 0.006, 250, 1.0},
    /* SurfaceRaised    */ {0.215, 0.008, 250, 1.0},
    /* SurfaceSunken    */ {0.135, 0.006, 250, 1.0},
    /* SurfaceHover     */ {0.255, 0.009, 250, 1.0},
    /* SurfaceActive    */ {0.305, 0.011, 250, 1.0},
    /* Hairline         */ {1.0,   0.0,   0,   0.09},
    /* HairlineStrong   */ {1.0,   0.0,   0,   0.17},
    /* Text             */ {0.945, 0.003, 250, 1.0},
    /* TextMuted        */ {0.72,  0.009, 250, 1.0},
    /* TextFaint        */ {0.55,  0.009, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.0,   0,   1.0},
    /* AccentCyan       */ {0.67,  0.135, 232, 1.0},
    /* AccentCyanHover  */ {0.74,  0.135, 232, 1.0},
    /* AccentCyanPress  */ {0.74,  0.135, 232, 1.0},
    /* AccentCyanSoft   */ {0.67,  0.135, 232, 0.18},
    /* AccentCyanLine   */ {0.67,  0.135, 232, 0.48},
    /* AccentMagenta    */ {0.66,  0.205, 352, 1.0},
    /* AccentMagentaHov */ {0.73,  0.205, 352, 1.0},
    /* AccentMagentaPrs */ {0.73,  0.205, 352, 1.0},
    /* AccentMagentaSft */ {0.66,  0.205, 352, 0.18},
    /* AccentMagentaLin */ {0.66,  0.205, 352, 0.48},
    /* Success          */ {0.70,  0.15,  150, 1.0},
    /* Warning          */ {0.78,  0.15,  75,  1.0},
    /* Danger           */ {0.66,  0.20,  25,  1.0},
}};
}  // namespace

QColor tokenColor(ThemeToken token, ThemeMode mode) {
    const int i = static_cast<int>(token);
    if (i < 0 || i >= kCount)
        return QColor();
    const Oklch& v = (mode == ThemeMode::Dark) ? kDark[i] : kLight[i];
    return oklchToSrgb(v.l, v.c, v.h, v.a);
}

}  // namespace janus::core
