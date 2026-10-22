#pragma once

#include <QPoint>
#include <QRect>
#include <QSize>

namespace janus::ui {

// 无边框主窗口的非客户区命中判定(WM_NCHITTEST 的决策部分,不依赖 Win32,可离屏测)。
// 设计稿 B2-12:最大化键要报成系统的「最大化按钮」,Windows 11 才会在悬停时弹出
// 贴靠布局;其它按钮归客户区;未最大化时四边四角可缩放;标题栏空白可拖。
enum class TitleHit {
    Client, Caption, MaxButton,
    Left, Right, Top, Bottom, TopLeft, TopRight, BottomLeft, BottomRight,
};

struct TitleHitQuery {
    QPoint local;              // 客户区逻辑坐标
    QSize  size;               // 客户区逻辑尺寸
    int    border = 8;         // 缩放边宽(逻辑像素)
    bool   resizable = true;   // 最大化 / 全屏时没有缩放边
    QRect  maxButton;          // 最大化键(客户区坐标);看不见时为空
    bool   onButton = false;   // 指针下是别的按钮(菜单栏右侧动作 / 最小化 / 关闭)
    bool   inCaption = false;  // 标题栏可拖的空白处
};

TitleHit titleBarHit(const TitleHitQuery& query);

}  // namespace janus::ui
