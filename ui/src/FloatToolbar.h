#pragma once

#include <QColor>
#include <QIcon>
#include <QPointer>
#include <QPointF>
#include <QString>
#include <QWidget>

class QVBoxLayout;
class QToolButton;
class QGraphicsDropShadowEffect;

namespace janus::ui { class FloatToolbarTip; }

namespace janus::ui {

// 窗口悬浮工具栏:对齐设计稿 .float-tools(z --z-toolbar-float,与全屏
// fs-bar 分属窗口/全屏态互斥出现)。竖向胶囊:拖拽把手 + 看图八件套
// (适应/实际/放大/缩小 ‖ 左旋/右旋 ‖ 信息/全屏)。
// 主题化 surface 浮层(随明暗主题,由宿主 retint 喂色,非 HUD 深底)。
// 拖拽:整条可拖、限制画布内;释放按相对画布比例记忆;双击把手复位
// 默认位(左缘、垂直居中)。自适应:尺寸按字高派生,不写死像素。
class FloatToolbar final : public QWidget {
    Q_OBJECT
public:
    struct Theme {
        QColor surface;     // 底(SurfaceRaised)
        QColor hairline;    // 描边(Hairline)
        QColor icon;        // 图标常态(TextMuted)
        QColor iconHover;   // 图标悬停(Text)
        QColor hoverBg;     // 悬停底(SurfaceHover)
        QColor accent;      // 按下图标(AccentCyan,设计 .ft-btn:active color)
        QColor accentSoft;  // 按下底(AccentCyanSoft,设计 .ft-btn:active background)
    };

    explicit FloatToolbar(QWidget* parent, bool deferInitialTint = false);
    ~FloatToolbar() override;            // 气泡挂画布(非本条子),须随条清理

    void    retint(const Theme& t);      // 主题变化时由宿主调用
    void    relayout();                  // 依父几何 + 位置状态摆放(父 resize 时调)
    void    setRelativePos(QPointF rel); // (0..1,0..1) 相对画布;任一分量为负 = 默认位
    QPointF relativePos() const;         // 无自定义位时返回 (-1,-1)
    bool    hasCustomPos() const { return m_hasCustomPos; }
    QRect   gripRect() const;            // 把手区(测试/双击命中)
    QWidget* tipBubbleForTest() const;   // HUD 气泡(懒建,未曾 hover 时为空)

signals:
    void fitRequested();
    void actualRequested();
    void zoomInRequested();
    void zoomOutRequested();
    void rotateLeftRequested();
    void rotateRightRequested();
    void infoRequested();
    void fullscreenRequested();
    void placementChanged();             // 拖拽释放/复位后(宿主持久化位置)

protected:
    void paintEvent(QPaintEvent* e) override;         // 底+描边+把手点阵
    void mousePressEvent(QMouseEvent* e) override;    // 非按钮区起拖
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;   // 把手双击复位
    void leaveEvent(QEvent* e) override;              // 清把手 hover 态
    void moveEvent(QMoveEvent* e) override;           // 条位移收气泡(防悬空分离)
    void resizeEvent(QResizeEvent* e) override;       // 条重排收气泡
    void changeEvent(QEvent* e) override;             // 字体变化重算/重渲
    bool event(QEvent* e) override;                   // DevicePixelRatioChange 重渲图标(F16/P58)
    bool eventFilter(QObject* o, QEvent* e) override; // 按钮 hover 显隐气泡+拦原生 tooltip

private:
    QToolButton* addButton(const QString& iconId, const QString& label,
                           const QString& shortcut, const QString& name, QVBoxLayout* col);
    void addSeparator(QVBoxLayout* col);
    void showTipFor(QToolButton* b);     // HUD 气泡:右弹,条在画布右半区时左弹
    void hideTip();
    void finishDrag(QPoint pos);         // 拖拽收尾(正常 release 与丢失捕获共用)
    void ensureTinted();
    void applyThemeNow();
    void relayoutMetrics(bool skipRetint = false);              // 按字高派生按钮/图标/边距
    void applyShadow();                  // 投影随拖拽态:静止 shadow-3 / 拖拽升影
    int  edgeMargin() const;             // 画布内钳制留边
    QPoint clampedTo(const QRect& area, QPoint p) const;

    Theme m_theme;
    QList<QToolButton*> m_buttons;
    QStringList m_iconIds;
    QStringList m_labels;                // 气泡操作名(「适应窗口」…)
    QStringList m_shortcuts;             // 气泡键位段(「Ctrl+0」…,mono 高亮)
    QList<QWidget*> m_seps;
    QPointer<FloatToolbarTip> m_tip;     // 画布子 widget;QPointer 防画布先析构悬空
    QList<QIcon> m_idleIcons;            // Normal=TextMuted + Active=Text(hover 增亮)
    QList<QIcon> m_pressIcons;           // 按下态 accent 单色(pressed/released 切换)
    QGraphicsDropShadowEffect* m_shadow = nullptr;

    QPointF m_rel{-1, -1};
    bool    m_hasCustomPos = false;
    bool    m_dragging     = false;
    bool    m_gripHover    = false;      // 把手 hover(点阵亮色+抓手光标)
    QPoint  m_dragOffset;
    int     m_gripH = 14;                // relayoutMetrics 派生
    bool    m_deferWhileHidden = false;
    bool    m_tintDirty = false;
};

}  // namespace janus::ui
