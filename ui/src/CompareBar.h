#pragma once

#include <QColor>
#include <QWidget>

class QSlider;
class QLabel;

namespace janus::ui {

class SegmentedControl;

// 片F6b:前后对比悬浮控制条。对比激活时悬浮于看图画布下缘(骨架仿 FullScreenBar:
// viewport 子控件 + HUD 胶囊自绘 + 贴底居中 relayout)。内容:
//   [分屏 | 淡入淡出] 样式段选 · [竖 | 横] 分界方向段选(仅分屏) · 不透明度滑杆(仅淡入淡出)。
// 纯 UI 前端:变更发信号,由 MainWindow 转调 ImageView::setCompareStyle/Axis/Fade;
// ImageView::compareChanged 回来经 syncFrom() 防回环回写。分界位置(split)在画布上拖,不入本条。
class CompareBar final : public QWidget {
    Q_OBJECT
public:
    explicit CompareBar(QWidget* parent = nullptr);

    void relayout();   // 贴父(viewport)下缘居中,尺寸自适应字体
    void setTheme(const QColor& surface, const QColor& hairline);   // 宿主 retint 喂色(surface 面板)

    // 外部状态回写(防信号回环):styleIdx 0=分屏 1=淡入淡出;axisIdx 0=竖 1=横;fade [0,100]。
    void syncFrom(int styleIdx, int axisIdx, int fade);

    int styleIndex() const;   // 测试观察
    int axisIndex()  const;
    int fadeValue()  const;

signals:
    void styleChanged(int idx);     // 0=分屏(Split) 1=淡入淡出(Fade)
    void axisChanged(int idx);      // 0=竖(Vertical) 1=横(Horizontal)
    void fadeChanged(int percent);  // 不透明度 [0,100]

protected:
    void paintEvent(QPaintEvent*) override;   // HUD 胶囊底

private:
    void applyStyleVisibility(int styleIdx);  // 分屏→显方向段/隐滑杆;淡入→隐方向段/显滑杆

    SegmentedControl* m_styleSeg  = nullptr;
    SegmentedControl* m_axisSeg   = nullptr;
    QLabel*           m_fadeLabel = nullptr;
    QSlider*          m_fadeSlider = nullptr;
    QColor            m_surface;    // 面板底(SurfaceRaised);palette 兜底
    QColor            m_hairline;   // 描边(Hairline)
};

}  // namespace janus::ui
