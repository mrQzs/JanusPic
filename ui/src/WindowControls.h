#pragma once

#include <QColor>
#include <QWidget>

class QToolButton;
class QEvent;

namespace janus::ui {

// 自绘窗口控制:最小化 / 最大化(还原)/ 关闭(对齐设计稿 .winctrls)。
// 矢量图标随主题色;关闭键悬停红(全局 QSS)。自适应:按钮尺寸由字高派生。
class WindowControls final : public QWidget {
    Q_OBJECT
public:
    explicit WindowControls(QWidget* parent = nullptr);

    void setMaximized(bool maximized);            // 切最大化/还原图标
    bool isMaximizedState() const { return m_maximized; }
    void retint(const QColor& color);             // 按主题色重渲图标
    // 渐变顶栏:固定图标色(恒白),此后 PaletteChange 不再覆写;传无效色恢复跟随调色板。
    void setFixedTint(const QColor& color);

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
    QColor       m_fixedTint;        // 有效时优先于 m_color(渐变顶栏恒白)
    bool         m_maximized = false;
};

}  // namespace janus::ui
