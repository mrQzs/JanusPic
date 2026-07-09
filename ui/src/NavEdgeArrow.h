#pragma once

#include <QAbstractButton>
#include <QColor>

class QEnterEvent;
class QEvent;
class QPaintEvent;

namespace janus::ui {

// 显示区边缘导航箭头(用户需求):骑 ImageView viewport 左/右缘垂直居中
// 的圆形按钮,点击与菜单「上一张/下一张」同链路切图。glyph 恒定品牌双色
// (左青 #21d3ef / 右品红 #ed6ef3,logo 双色,不随明暗主题),底盘/边线
// 随主题令牌换肤。自适应:尺寸由字高派生;chevron 矢量图标每次绘制按
// 当前 DPR 取图,跨屏自愈锐利(F16/P58)。
class NavEdgeArrow final : public QAbstractButton {
    Q_OBJECT
public:
    enum class Direction { Prev, Next };
    explicit NavEdgeArrow(Direction dir, QWidget* parent = nullptr);

    struct Theme {
        QColor surface, hover, hairline;
    };
    void retint(const Theme& t);   // 随主题令牌换肤(glyph 品牌色恒定)

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    Direction m_dir;
    Theme     m_theme;
    QColor    m_glyph;   // 构造期按方向定死的品牌色
    bool      m_hover = false;
};

}  // namespace janus::ui
