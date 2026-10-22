#include "TitleBarHitTest.h"

namespace janus::ui {

TitleHit titleBarHit(const TitleHitQuery& q) {
    // 1) 最大化键优先:贴着窗口上缘也算按钮,不让给缩放边。
    if (!q.maxButton.isEmpty() && q.maxButton.contains(q.local)) return TitleHit::MaxButton;
    // 2) 其它贴边按钮归客户区,整键可点。
    if (q.onButton) return TitleHit::Client;
    // 3) 缩放边(最大化 / 全屏时没有)。
    if (q.resizable) {
        const bool left = q.local.x() < q.border;
        const bool right = q.local.x() >= q.size.width() - q.border;
        const bool top = q.local.y() < q.border;
        const bool bottom = q.local.y() >= q.size.height() - q.border;
        if (top && left) return TitleHit::TopLeft;
        if (top && right) return TitleHit::TopRight;
        if (bottom && left) return TitleHit::BottomLeft;
        if (bottom && right) return TitleHit::BottomRight;
        if (left) return TitleHit::Left;
        if (right) return TitleHit::Right;
        if (top) return TitleHit::Top;
        if (bottom) return TitleHit::Bottom;
    }
    // 4) 标题栏空白拖动,其余客户区。
    return q.inCaption ? TitleHit::Caption : TitleHit::Client;
}

}  // namespace janus::ui
