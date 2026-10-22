#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QToolButton;
class QVariantAnimation;
class QWindow;

namespace janus::ui {

// 全屏悬浮控制条(设计稿 B2-08):底部居中胶囊,上一张|页码|下一张 ‖ 适应|实际
// ‖ 旋转|属性 ‖ 退出全屏。进入全屏时连同顶部提示一起亮相;3 秒无操作后淡出,
// 只留底部一条短把手,鼠标移到底部唤回。提示与把手是父控件(画布视口)里的
// 兄弟控件,由本条统一摆放、统一收起。
// 自适应:按钮边长/边距按字高派生,随 DPI/字号缩放,不写死像素。
class FullScreenBar final : public QWidget {
    Q_OBJECT
public:
    // 画布浮层配色(ChromeToken::Overlay*);底与字不随主题,强调色随主题。
    struct Colors {
        QColor canvas{0x12, 0x14, 0x17, 204};
        QColor text{0xF2, 0xF2, 0xF4};
        QColor muted{0xA9, 0xAC, 0xB5};
        QColor accent{0x52, 0xE4, 0xFC};
    };

    explicit FullScreenBar(QWidget* parent);
    ~FullScreenBar() override;

    void    setCount(int current, int total);   // 1-based;无图传 0,显示占位横线
    QString countText() const;                  // 页码纯文本(测试/无障碍用)
    void    retint(const Colors& colors);
    void    relayout();                         // 依父几何摆放本条、提示与把手

    void enterFullScreen();   // 本条与提示亮相,开始无操作计时
    void leaveFullScreen();   // 全部收起,停计时,摘掉窗口事件过滤
    void dismissHint();       // 提示提前让位(如全屏里打开查找栏)
    void setIdleTimeout(int ms) { m_idleMs = ms; }

    [[nodiscard]] bool isActive() const { return m_active; }
    [[nodiscard]] bool barShown() const { return m_shown; }   // 目标态:淡出途中已为 false
    [[nodiscard]] int  restingTop() const;                     // 落定后的 y(不含进出场位移)

signals:
    void prevRequested();
    void nextRequested();
    void fitRequested();
    void actualRequested();
    void rotateRequested();
    void infoRequested();
    void exitRequested();
    void shownChanged(bool shown);   // 开始亮相 / 淡出收尾

protected:
    void paintEvent(QPaintEvent* e) override;   // 胶囊底 + 发丝描边
    void changeEvent(QEvent* e) override;       // 字体变化重算尺寸/重渲图标
    bool event(QEvent* e) override;             // DevicePixelRatioChange 重渲图标(F16/P58)
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    QToolButton* addButton(const QString& iconId, const QString& tip,
                           const QString& name, QHBoxLayout* row);
    void addSeparator(QHBoxLayout* row);
    void relayoutMetrics();   // 按字高派生按钮/图标/边距
    void renderCount();
    void reveal();
    void conceal();
    void animateTo(qreal target);
    void applyProgress(qreal progress);
    void onIdleTimeout();
    bool watchWindow();       // 新装上过滤时为 true
    void unwatchWindow();
    void restartEntry();
    [[nodiscard]] int bottomMargin() const;

    Colors m_colors;
    QLabel* m_count = nullptr;
    QList<QToolButton*> m_buttons;   // 重渲图标用(按加入序对应 m_iconIds)
    QStringList m_iconIds;
    QList<QWidget*> m_separators;
    int m_current = 0;
    int m_total = 0;
    int m_countPad = 0;

    QPointer<QWidget> m_hint;     // 顶部「已进入全屏」提示
    QPointer<QWidget> m_handle;   // 收起后底部的短把手
    QPointer<QWindow> m_window;   // 全屏期间装了事件过滤的顶层窗口
    QTimer m_idle;
    QElapsedTimer m_lastActivity;
    QVariantAnimation* m_anim = nullptr;
    qreal m_progress = 0.0;       // 0 = 收起,1 = 完全显示
    QPoint m_pointer;             // 最近一次指针位置(父控件坐标)
    bool m_pointerInside = false;
    int m_idleMs = 3000;
    bool m_active = false;
    bool m_shown = false;
    bool m_hintAlive = false;     // 提示随第一次自动收起一起退场
};

}  // namespace janus::ui
