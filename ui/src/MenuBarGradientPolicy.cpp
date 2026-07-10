#include "janus/ui/MenuBarGradientPolicy.h"

#include <algorithm>

namespace janus::ui {

MenuBarGradientStops menuBarGradientStops(qreal menusEndFrac,
                                          qreal clusterStartFrac) {
    // 设计字面量(app.html .menubar 105° 渐变的横向近似)。
    constexpr qreal kDarkEnd    = 0.32;
    constexpr qreal kLightStart = 0.50;
    // 设计过渡中点在过渡带内的相对位置:(0.42-0.32)/(0.50-0.32) = 5/9。
    constexpr qreal kMidRatio   = (0.42 - kDarkEnd) / (kLightStart - kDarkEnd);

    const qreal menus   = std::clamp(menusEndFrac, 0.0, 1.0);
    const qreal cluster = std::clamp(clusterStartFrac, 0.0, 1.0);

    MenuBarGradientStops s;
    // 浅区起点:不晚于设计 0.50,不早于右簇左缘减 2% 余量;地板 0.18
    // 兜极端窄窗(此时深区已被压扁,浅区不再退让)。
    s.lightStart = std::max<qreal>(0.18, std::min(kLightStart, cluster - 0.02));
    // 深区终点:不早于设计 0.32,菜单区更宽时随之延伸;但给过渡带保底
    // 6%(地板 0.05 防止负值;lightStart≥0.18 保证 clamp 上下界有序)。
    s.darkEnd = std::clamp<qreal>(std::max<qreal>(kDarkEnd, menus + 0.01),
                                  0.05, s.lightStart - 0.06);
    s.mid = s.darkEnd + (s.lightStart - s.darkEnd) * kMidRatio;
    return s;
}

}  // namespace janus::ui
