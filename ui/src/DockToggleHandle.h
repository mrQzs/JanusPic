#pragma once

#include <QAbstractButton>
#include <QColor>

class QEnterEvent;
class QEvent;
class QPaintEvent;

namespace janus::ui {

// 缩略图坞折叠手柄(对齐设计稿 app.html .dock-toggle):骑在坞上缘正中的
// 收纳把手,顶部圆角、左/上/右一像素边线、无下边线;点击切换坞显隐,
// 坞收起时箭头旋转 180° 朝上。自适应:尺寸由字高派生;箭头矢量图标每次
// 绘制按当前 DPR 取图,跨屏自愈锐利(F16/P58)。
class DockToggleHandle final : public QAbstractButton {
    Q_OBJECT
    // 集成测试经 meta 属性读态(类未导出,QObject::property 不需要头文件)。
    Q_PROPERTY(bool collapsed READ isCollapsed)
    Q_PROPERTY(bool inverted READ isInverted)   // 确认轮:顶置形态可测
public:
    explicit DockToggleHandle(QWidget* parent = nullptr);

    struct Theme {
        QColor surface, hover, hairline, icon;
    };
    void retint(const Theme& t);          // 随主题令牌换肤
    void setCollapsed(bool collapsed);    // 坞已收起 → 箭头朝上
    bool isCollapsed() const { return m_collapsed; }
    // S-SETTINGS 片2 复核修正(低5):坞可顶置——手柄整体翻转(圆角朝下、
    // 箭头语义镜像),骑坞下缘;默认 false = 既有底置形态。
    void setInverted(bool inverted);
    bool isInverted() const { return m_inverted; }

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    Theme m_theme;
    bool  m_collapsed = false;
    bool  m_inverted  = false;   // 复核修正 低5:顶置坞翻转形态
    bool  m_hover = false;
};

}  // namespace janus::ui
