#include "janus/core/ThemeTokens.h"
#include "janus/core/OklchColor.h"

#include <array>

namespace janus::core {

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

struct Oklch { double l, c, h, a; };

constexpr int kCount = static_cast<int>(ThemeToken::Count);

// Light theme — tokens.css :root / [data-theme="light"]（单一事实源，逐值转录）。
constexpr std::array<Oklch, kCount> kLight = {{
    /* Stage           */ {0.925, 0.004, 240, 1.0},
    /* StageEdge        */ {0.90,  0.004, 240, 1.0},
    /* Surface          */ {0.992, 0.002, 240, 1.0},
    /* SurfaceRaised    */ {1.0,   0.0,   0,   1.0},
    /* SurfaceSunken    */ {0.965, 0.003, 240, 1.0},
    /* SurfaceHover     */ {0.955, 0.004, 240, 1.0},
    /* SurfaceActive    */ {0.93,  0.006, 240, 1.0},
    /* Hairline         */ {0.90,  0.004, 240, 1.0},
    /* HairlineStrong   */ {0.84,  0.005, 240, 1.0},
    /* Text             */ {0.28,  0.012, 250, 1.0},
    /* TextMuted        */ {0.50,  0.010, 250, 1.0},
    /* TextFaint        */ {0.64,  0.008, 250, 1.0},
    /* TextOnAccent     */ {0.99,  0.005, 220, 1.0},
    /* AccentCyan       */ {0.62,  0.115, 222, 1.0},
    /* AccentCyanHover  */ {0.56,  0.120, 222, 1.0},
    /* AccentCyanPress  */ {0.50,  0.120, 222, 1.0},
    /* AccentCyanSoft   */ {0.93,  0.035, 220, 1.0},   // 浅色 soft/line 为不透明浅调
    /* AccentCyanLine   */ {0.78,  0.075, 220, 1.0},
    /* AccentMagenta    */ {0.56,  0.175, 352, 1.0},
    /* AccentMagentaHov */ {0.50,  0.180, 352, 1.0},
    /* AccentMagentaPrs */ {0.44,  0.175, 352, 1.0},
    /* AccentMagentaSft */ {0.94,  0.045, 350, 1.0},
    /* AccentMagentaLin */ {0.80,  0.090, 350, 1.0},
    /* Success          */ {0.60,  0.13,  155, 1.0},
    /* Warning          */ {0.70,  0.14,  75,  1.0},
    /* Danger           */ {0.58,  0.18,  25,  1.0},
}};

// Dark theme — tokens.css [data-theme="dark"]。
// 注意：accent 明度高（0.7+），TextOnAccent 按设计为深色字。
constexpr std::array<Oklch, kCount> kDark = {{
    /* Stage           */ {0.155, 0.006, 250, 1.0},
    /* StageEdge        */ {0.12,  0.006, 250, 1.0},
    /* Surface          */ {0.215, 0.007, 250, 1.0},
    /* SurfaceRaised    */ {0.255, 0.008, 250, 1.0},
    /* SurfaceSunken    */ {0.185, 0.006, 250, 1.0},
    /* SurfaceHover     */ {0.275, 0.009, 250, 1.0},
    /* SurfaceActive    */ {0.315, 0.010, 250, 1.0},
    /* Hairline         */ {0.30,  0.008, 250, 1.0},   // 不透明灰，分割线不随底色漂移
    /* HairlineStrong   */ {0.38,  0.010, 250, 1.0},
    /* Text             */ {0.93,  0.004, 250, 1.0},
    /* TextMuted        */ {0.70,  0.008, 250, 1.0},
    /* TextFaint        */ {0.55,  0.008, 250, 1.0},
    /* TextOnAccent     */ {0.16,  0.01,  250, 1.0},
    /* AccentCyan       */ {0.74,  0.115, 220, 1.0},
    /* AccentCyanHover  */ {0.80,  0.110, 220, 1.0},
    /* AccentCyanPress  */ {0.68,  0.115, 220, 1.0},
    /* AccentCyanSoft   */ {0.74,  0.115, 220, 0.16},
    /* AccentCyanLine   */ {0.74,  0.115, 220, 0.40},
    /* AccentMagenta    */ {0.70,  0.165, 352, 1.0},
    /* AccentMagentaHov */ {0.76,  0.160, 352, 1.0},
    /* AccentMagentaPrs */ {0.64,  0.165, 352, 1.0},
    /* AccentMagentaSft */ {0.70,  0.165, 352, 0.16},
    /* AccentMagentaLin */ {0.70,  0.165, 352, 0.40},
    /* Success          */ {0.72,  0.13,  155, 1.0},
    /* Warning          */ {0.78,  0.13,  75,  1.0},
    /* Danger           */ {0.68,  0.17,  25,  1.0},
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
