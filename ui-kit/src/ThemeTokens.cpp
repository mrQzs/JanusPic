#include "janus/uikit/ThemeTokens.h"

#include <QtGlobal>

#include <array>
#include <cmath>

namespace janus::uikit {

namespace {
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

// sRGB 0xRRGGBB + alpha(0–1)。设计令牌一律十六进制(简报 §2.8 A2:不用 oklch)。
struct Srgb { unsigned rgb; double a; };

QColor toColor(const Srgb& v) {
    QColor c(QRgb(0xFF000000u | v.rgb));
    if (v.a < 1.0) c.setAlphaF(v.a);
    return c;
}

constexpr int kCount = static_cast<int>(ThemeToken::Count);

// 「绿白」(浅色,默认)——简报 §2.7 + B1-01 设计系统板(tk('light'))。
// AccentCyan* / AccentMagenta* 两族同值:每套主题只有一个强调族,
// 编辑态不再换色(简报 §2.8 C)。
constexpr std::array<Srgb, kCount> kLight = {{
    /* Stage            */ {0xE6E6E6, 1.0},   // bg.stage,无彩
    /* StageEdge        */ {0xDADADC, 1.0},   // 舞台内凹边(比 stage 深一阶)
    /* Surface          */ {0xFFFFFF, 1.0},   // bg.surface
    /* SurfaceRaised    */ {0xFFFFFF, 1.0},   // bg.raised(靠描边/阴影区分)
    /* SurfaceSunken    */ {0xF5F5F6, 1.0},   // bg.sunken
    /* SurfaceHover     */ {0xF0F0F2, 1.0},   // 次要按钮悬停
    /* SurfaceActive    */ {0xE4E4E8, 1.0},   // 次要按钮按下
    /* Hairline         */ {0xE2E2E6, 1.0},   // border.hair
    /* HairlineStrong   */ {0xC9CAD0, 1.0},   // border.strong
    /* Text             */ {0x121722, 1.0},   // text.primary
    /* TextMuted        */ {0x4B5161, 1.0},   // text.secondary
    /* TextFaint        */ {0x626876, 1.0},   // text.tertiary
    /* TextOnAccent     */ {0x06222B, 1.0},   // accent.onFill(青底深青字 10.9:1)
    /* AccentCyan       */ {0x52E4FC, 1.0},   // accent.fill
    /* AccentCyanHover  */ {0x3CD9F5, 1.0},   // accent.hover
    /* AccentCyanPress  */ {0x1FC6E9, 1.0},   // accent.press
    /* AccentCyanSoft   */ {0xDDF7FC, 1.0},   // accent.soft
    /* AccentCyanLine   */ {0x0089C7, 1.0},   // accent.edge(填充控件 1px 边)
    /* AccentMagenta    */ {0x52E4FC, 1.0},
    /* AccentMagentaHov */ {0x3CD9F5, 1.0},
    /* AccentMagentaPrs */ {0x1FC6E9, 1.0},
    /* AccentMagentaSft */ {0xDDF7FC, 1.0},
    /* AccentMagentaLin */ {0x0089C7, 1.0},
    /* Success          */ {0x1F7A47, 1.0},
    /* Warning          */ {0x9A5800, 1.0},
    /* Danger           */ {0xC0391B, 1.0},
}};

// 「红黑」(深色)——tk('dark')。绯底白字(6.7:1)。
constexpr std::array<Srgb, kCount> kDark = {{
    /* Stage            */ {0x161616, 1.0},
    /* StageEdge        */ {0x101011, 1.0},
    /* Surface          */ {0x111113, 1.0},
    /* SurfaceRaised    */ {0x1A1A1E, 1.0},
    /* SurfaceSunken    */ {0x0D0D0F, 1.0},
    /* SurfaceHover     */ {0x1F1F24, 1.0},
    /* SurfaceActive    */ {0x26262B, 1.0},
    /* Hairline         */ {0x26262B, 1.0},
    /* HairlineStrong   */ {0x393A41, 1.0},
    /* Text             */ {0xF2F2F4, 1.0},
    /* TextMuted        */ {0xA9ACB5, 1.0},
    /* TextFaint        */ {0x8B8E98, 1.0},
    /* TextOnAccent     */ {0xFFFFFF, 1.0},
    /* AccentCyan       */ {0xB60651, 1.0},
    /* AccentCyanHover  */ {0xCC0A5D, 1.0},
    /* AccentCyanPress  */ {0x9E0547, 1.0},
    /* AccentCyanSoft   */ {0x3C0E23, 1.0},
    /* AccentCyanLine   */ {0xFF4F9D, 1.0},
    /* AccentMagenta    */ {0xB60651, 1.0},
    /* AccentMagentaHov */ {0xCC0A5D, 1.0},
    /* AccentMagentaPrs */ {0x9E0547, 1.0},
    /* AccentMagentaSft */ {0x3C0E23, 1.0},
    /* AccentMagentaLin */ {0xFF4F9D, 1.0},
    /* Success          */ {0x4CC38A, 1.0},
    /* Warning          */ {0xF0A43A, 1.0},
    /* Danger           */ {0xFF7A5C, 1.0},
}};

constexpr int kChromeCount = static_cast<int>(ChromeToken::Count);

constexpr std::array<Srgb, kChromeCount> kChromeLight = {{
    /* Chrome            */ {0xF3F3F4, 1.0},
    /* AccentInk         */ {0x0072A8, 1.0},   // 青不能当字:强调字用深青
    /* AccentRing        */ {0x0089C7, 1.0},
    /* AccentFillTop     */ {0x7EECFD, 1.0},
    /* AccentFillBottom  */ {0x3CD9F5, 1.0},
    /* AccentHoverTop    */ {0x5FE6FC, 1.0},
    /* AccentHoverBottom */ {0x27CDEE, 1.0},
    /* HoverWash         */ {0x121722, 0.06},
    /* PressWash         */ {0x121722, 0.11},
    /* DangerHover       */ {0xC0391B, 0.07},
    /* DangerPress       */ {0xC0391B, 0.13},
    /* DangerSoft        */ {0xFBE9E4, 1.0},
    /* WarningSoft       */ {0xFBF1E2, 1.0},
    /* Scrim             */ {0x000000, 0.40},
    /* OverlayCanvas     */ {0x121417, 0.80},
    /* OverlayText       */ {0xF2F2F4, 1.0},
    /* OverlayTextMuted  */ {0xA9ACB5, 1.0},
    /* OverlayAccent     */ {0x52E4FC, 1.0},
    /* OverlayAccentInk  */ {0x06222B, 1.0},
}};

constexpr std::array<Srgb, kChromeCount> kChromeDark = {{
    /* Chrome            */ {0x0A0A0B, 1.0},
    /* AccentInk         */ {0xFF4F9D, 1.0},   // 绯不能当字:强调字用亮绯
    /* AccentRing        */ {0xFF4F9D, 1.0},
    /* AccentFillTop     */ {0xC70B5D, 1.0},
    /* AccentFillBottom  */ {0xA1044A, 1.0},
    /* AccentHoverTop    */ {0xDA1C6E, 1.0},
    /* AccentHoverBottom */ {0xB2084F, 1.0},
    /* HoverWash         */ {0xFFFFFF, 0.07},
    /* PressWash         */ {0xFFFFFF, 0.12},
    /* DangerHover       */ {0xFF7A5C, 0.10},
    /* DangerPress       */ {0xFF7A5C, 0.18},
    /* DangerSoft        */ {0x3A1A12, 1.0},
    /* WarningSoft       */ {0x2E2210, 1.0},
    /* Scrim             */ {0x000000, 0.55},
    /* OverlayCanvas     */ {0x121417, 0.80},   // 画布浮层底不随主题
    /* OverlayText       */ {0xF2F2F4, 1.0},
    /* OverlayTextMuted  */ {0xA9ACB5, 1.0},
    /* OverlayAccent     */ {0xFF4F9D, 1.0},
    /* OverlayAccentInk  */ {0x1A0A10, 1.0},
}};

// 金属栏两种材质:取自拉丝金属 Logo(Logo/Logo.png)实测亮度分位——
// 青瓣暗部 #016FAE / 中值 #029DD9 / 高光 #3CD8FD–#65ECFC;绯瓣暗部 #A70144 /
// 中值 #E00E6A / 高光 #FD3594–#FC87D7。栏上要放字:青栏取青瓣上半段(深青字
// 处处 ≥ 6:1),绯栏取绯瓣中下段(白字 ≥ 5:1),更亮的高光只留给顶部受光、
// 镜面高光与倒角这些不压字的细节。横向两条亮带仿拉丝金属的各向异性反光。
struct Band { double pos; Srgb color; };
struct Metal {
    Band bands[8];
    Srgb sheen, shade, glint, brushLight, brushDark, bevelLight, bevelDark;
    Srgb ink, ink2, hover, press, separator, track;
};
constexpr Metal kCyanMetal = {
    {{0.00, {0x19BEF3, 1.0}}, {0.12, {0x2ACCF8, 1.0}}, {0.26, {0x4FE2FD, 1.0}},
     {0.38, {0x27C7F7, 1.0}}, {0.56, {0x15B5EE, 1.0}}, {0.74, {0x33D1FA, 1.0}},
     {0.88, {0x1DBFF3, 1.0}}, {1.00, {0x11ADE9, 1.0}}},
    /* sheen      */ {0xFFFFFF, 0.30},
    /* shade      */ {0x015D99, 0.22},   // Logo 青瓣暗部
    /* glint      */ {0xFFFFFF, 0.24},
    /* brushLight */ {0xFFFFFF, 0.07},
    /* brushDark  */ {0x016FAE, 0.07},
    /* bevelLight */ {0xFFFFFF, 0.60},
    /* bevelDark  */ {0x015D99, 0.35},
    /* ink        */ {0x06222B, 1.0},
    /* ink2       */ {0x0B3A46, 1.0},
    /* hover      */ {0x06222B, 0.14},
    /* press      */ {0x06222B, 0.22},
    /* separator  */ {0x06222B, 0.28},
    /* track      */ {0x06222B, 0.22},
};
constexpr Metal kCrimsonMetal = {
    {{0.00, {0xA90246, 1.0}}, {0.12, {0xB8054F, 1.0}}, {0.26, {0xCF0D61, 1.0}},
     {0.38, {0xBA0652, 1.0}}, {0.56, {0xAC0349, 1.0}}, {0.74, {0xC4095A, 1.0}},
     {0.88, {0xB30450, 1.0}}, {1.00, {0xA40144, 1.0}}},
    /* sheen      */ {0xFFFFFF, 0.16},
    /* shade      */ {0x2A0010, 0.30},
    /* glint      */ {0xFF8AC8, 0.20},   // Logo 绯瓣高光色调
    /* brushLight */ {0xFFFFFF, 0.05},
    /* brushDark  */ {0x000000, 0.07},
    /* bevelLight */ {0xFF9ACF, 0.55},
    /* bevelDark  */ {0x000000, 0.35},
    /* ink        */ {0xFFFFFF, 1.0},
    /* ink2       */ {0xFFEAF3, 1.0},
    /* hover      */ {0xFFFFFF, 0.16},
    /* press      */ {0xFFFFFF, 0.24},
    /* separator  */ {0xFFFFFF, 0.32},
    /* track      */ {0xFFFFFF, 0.28},
};

double channelLuminance(int c8) {
    const double c = c8 / 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double relativeLuminance(const QColor& c) {
    return 0.2126 * channelLuminance(c.red())
         + 0.7152 * channelLuminance(c.green())
         + 0.0722 * channelLuminance(c.blue());
}
}  // namespace

QColor tokenColor(ThemeToken token, ThemeMode mode) {
    const int i = static_cast<int>(token);
    if (i < 0 || i >= kCount)
        return QColor();
    return toColor((mode == ThemeMode::Dark) ? kDark[i] : kLight[i]);
}

QColor chromeColor(ChromeToken token, ThemeMode mode) {
    const int i = static_cast<int>(token);
    if (i < 0 || i >= kChromeCount)
        return QColor();
    return toColor((mode == ThemeMode::Dark) ? kChromeDark[i] : kChromeLight[i]);
}

MetalBarPalette metalBarPalette(MetalBar bar, ThemeMode mode) {
    const bool dark = mode == ThemeMode::Dark;
    // 标题栏 = 本主题品牌色;状态栏 = 另一种品牌色。
    const bool cyan = (bar == MetalBar::Title) ? !dark : dark;
    const Metal& m = cyan ? kCyanMetal : kCrimsonMetal;
    MetalBarPalette p;
    for (const Band& b : m.bands)
        p.bands.append({b.pos, toColor(b.color)});
    p.sheen      = toColor(m.sheen);
    p.shade      = toColor(m.shade);
    p.glint      = toColor(m.glint);
    p.brushLight = toColor(m.brushLight);
    p.brushDark  = toColor(m.brushDark);
    p.bevelLight = toColor(m.bevelLight);
    p.bevelDark  = toColor(m.bevelDark);
    p.ink        = toColor(m.ink);
    p.ink2       = toColor(m.ink2);
    p.hover      = toColor(m.hover);
    p.press      = toColor(m.press);
    p.separator  = toColor(m.separator);
    p.track      = toColor(m.track);
    // 投影 / 光晕:绿白在白区投品牌色调的柔和阴影;红黑黑区里阴影看不见,
    // 改为品牌色微光溢出(B2-12「光影」)。
    if (bar == MetalBar::Title)
        p.cast = toColor(dark ? Srgb{0xD00D61, 0.24} : Srgb{0x015D99, 0.22});
    else
        p.cast = toColor(dark ? Srgb{0x3CD8FD, 0.16} : Srgb{0x7A0030, 0.16});
    // 交界发丝线:标题栏底边取本主题强调边;状态栏顶边取设计专值。
    if (bar == MetalBar::Title)
        p.edge = toColor(dark ? Srgb{0xFF4F9D, 1.0} : Srgb{0x0089C7, 1.0});
    else
        p.edge = toColor(dark ? Srgb{0x52E4FC, 1.0} : Srgb{0x86043C, 1.0});
    // 关闭键悬停:绿白系统红底白叉;红黑系统红与绯栏仅 1.2:1 → 白底绯叉。
    p.closeHover = toColor(dark ? Srgb{0xFFFFFF, 1.0} : Srgb{0xC42B1C, 1.0});
    p.closeInk   = toColor(dark ? Srgb{0xB60651, 1.0} : Srgb{0xFFFFFF, 1.0});
    // 扁平 Logo 同色瓣在栏上只有 1.4–1.9:1,徽标必须垫中性圆底;红黑采用香槟鎏金外圈。
    p.badge     = toColor(dark ? Srgb{0x0A0A0B, 1.0} : Srgb{0xFFFFFF, 1.0});
    p.badgeRing = toColor(dark ? Srgb{0xCE9F58, 0.94} : Srgb{0x06222B, 0.18});
    // 失焦:两条栏叠一层,降低存在感但保留品牌色(栏上文字仍 ≥ 4.5:1)。
    p.inactive  = toColor(dark ? Srgb{0x0A0A0B, 0.30} : Srgb{0xFFFFFF, 0.35});
    return p;
}

double contrastRatio(const QColor& a, const QColor& b) {
    const double la = relativeLuminance(a);
    const double lb = relativeLuminance(b);
    const double hi = qMax(la, lb), lo = qMin(la, lb);
    return (hi + 0.05) / (lo + 0.05);
}

}  // namespace janus::uikit
