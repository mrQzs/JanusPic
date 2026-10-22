#pragma once

#include <QColor>
#include <QWidget>

class QToolButton;
class QEvent;

namespace janus::ui {

// 自绘窗口控制:最小化 / 最大化(还原)/ 关闭(对齐设计稿 .winctrls)。
// 矢量图标取金属栏墨色;关闭键悬停底随主题(全局 QSS)。自适应:按钮尺寸由字高派生。
class WindowControls final : public QWidget {
    Q_OBJECT
public:
    explicit WindowControls(QWidget* parent = nullptr);

    void setMaximized(bool maximized);            // 切最大化/还原图标
    bool isMaximizedState() const { return m_maximized; }
    void retint(const QColor& color);             // 按主题色重渲图标
    // 金属栏:固定图标色(栏墨色,随主题由主窗口重设),此后 PaletteChange 不再
    // 覆写;传无效色恢复跟随调色板。hover 有效时为悬停(QIcon::Active,autoRaise
    // 悬停取该模式)色;closeHover 有效时关闭键悬停单独取色(红底白叉/白底绯叉)。
    void setFixedTint(const QColor& color, const QColor& hover = QColor(),
                      const QColor& closeHover = QColor());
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
    void changeEvent(QEvent* e) override;         // 字体/主题变化重算尺寸、重渲色
    bool event(QEvent* e) override;               // DevicePixelRatioChange 重渲图标(F16/P58)

private:
    void renderIcons();
    void relayout();

    QToolButton* m_min   = nullptr;
    QToolButton* m_max   = nullptr;
    QToolButton* m_close = nullptr;
    QColor       m_color;
    QColor       m_fixedTint;        // 有效时优先于 m_color(金属渐变右浅区深色)
    QColor       m_hoverTint;        // 有效时悬停(Active)强调色
    QColor       m_closeHoverTint;   // 有效时关闭键悬停专属色(红底白叉)
    bool         m_maximized = false;
    bool         m_maxHover = false;     // 非客户区悬停(HTMAXBUTTON)
    bool         m_maxPressed = false;   // 非客户区按下
    int          m_barHeight = 0;     // > 0:菜单项实际高度(覆盖字高派生值)
};

}  // namespace janus::ui
