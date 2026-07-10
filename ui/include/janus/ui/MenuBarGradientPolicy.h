#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QtGlobal>

namespace janus::ui {

// 金属渐变菜单栏(app.html 改版)停靠点决策。设计字面量为比例
// 0.32(#1b1d22)/0.42(#82868e)/0.50(#c6c9ce),纯比例在窄窗下会把右簇
// 深色图标推进暗区(Codex 复核中级项):此处按实际 chrome 布局锚定——
// 浅区起点跟随右簇左缘(留 2% 余量),深区终点为菜单区让位并给过渡带
// 保底 6%,宽窗回落设计字面量。纯函数,便于独立测试(决策/执行分离)。
struct MenuBarGradientStops {
    qreal darkEnd;      // 深区保持结束(设计 0.32,#1b1d22 停靠)
    qreal mid;          // 过渡中点(设计 0.42,#82868e 停靠)
    qreal lightStart;   // 浅区起点(设计 0.50,#c6c9ce 停靠)
};

// menusEndFrac:菜单区右缘 / 菜单栏宽;clusterStartFrac:右角部件左缘 /
// 菜单栏宽。入参越界自动夹取到 [0,1]。
JANUS_UI_API MenuBarGradientStops menuBarGradientStops(qreal menusEndFrac,
                                                       qreal clusterStartFrac);

}  // namespace janus::ui
