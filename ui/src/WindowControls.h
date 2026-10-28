#pragma once

#include <QWidget>

class QToolButton;
class QEvent;

namespace janus::ui {

// 自绘窗口控制:最小化 / 最大化(还原)/ 关闭三颗品牌圆钮(IconRepository::windowControl,
// 由 window-controls-4k-transparent 生成),悬停提亮。按钮尺寸由栏高派生,圆钮约为栏高一半;
// 圆钮自带颜色,不随主题换色。
class WindowControls final : public QWidget {
    Q_OBJECT
public:
    explicit WindowControls(QWidget* parent = nullptr);

    void setMaximized(bool maximized);            // 最大化键的提示与读屏名切到「还原」
    bool isMaximizedState() const { return m_maximized; }
    // 与菜单项同高:QMenuBar 不垂直居中菜单项(从顶边起排,栏高 = 项高 + 底部 1px),
    // 窗控取菜单项实际高度才与菜单文字同一中线;传 0 恢复按字高派生。
    void setBarHeight(int height);
    int  barHeight() const { return m_barHeight; }

    // B2-12 贴靠布局:最大化键在 WM_NCHITTEST 里报 HTMAXBUTTON(Windows 11 悬停才弹贴靠
    // 布局),于是它收不到 Qt 的客户区鼠标事件;悬停 / 按下外观与点击由主窗口按非客户区
    // 消息驱动。
    QRect maxButtonRect(const QWidget* ancestor) const;   // 看不见时为空
    void  setMaxHover(bool hover);
    void  setMaxPressed(bool pressed);
    bool  maxPressed() const { return m_maxPressed; }
    void  triggerMax();

signals:
    void minimizeRequested();
    void maximizeToggleRequested();
    void closeRequested();

protected:
    void changeEvent(QEvent* e) override;         // 字体变化重算尺寸
    bool event(QEvent* e) override;               // DevicePixelRatioChange 重渲圆钮(F16/P58)

private:
    void renderIcons();
    void relayout();
    void refreshMaxLabel();

    QToolButton* m_min   = nullptr;
    QToolButton* m_max   = nullptr;
    QToolButton* m_close = nullptr;
    bool         m_maximized = false;
    bool         m_maxHover = false;     // 非客户区悬停(HTMAXBUTTON)
    bool         m_maxPressed = false;   // 非客户区按下
    int          m_barHeight = 0;     // > 0:菜单项实际高度(覆盖字高派生值)
};

}  // namespace janus::ui
