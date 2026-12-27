#pragma once

#include <QColor>
#include <QWidget>

class QSlider;
class QLabel;

namespace janus::ui {

class SegmentedControl;

// 前后对比悬浮控制条(设计稿 B3-05):画布下缘居中的深色胶囊——
//   [竖向分屏 | 横向分屏 | 淡入淡出] · (淡入淡出时)编辑后 [不透明度] 原图 · │ · 退出对比 \。
// 设计稿最左的「前后对比」标题不写(规则 6)。
// 纯 UI 前端:变更发信号,由 MainWindow 转调 ImageView::setCompareStyle/Axis/Fade;
// ImageView::compareChanged 回来经 syncFrom() 防回环回写。分界位置(split)在画布上拖,不入本条。
class CompareBar final : public QWidget {
    Q_OBJECT
public:
    explicit CompareBar(QWidget* parent = nullptr, bool deferInitialStyle = false);

    void relayout();   // 贴父(viewport)下缘居中,尺寸自适应字体
    void setAccent(const QColor& accent, const QColor& ink);   // 选中方式的浮层强调色 / 其上的字

    // 外部状态回写(防信号回环):styleIdx 0=分屏 1=淡入淡出;axisIdx 0=竖 1=横;fade [0,100]。
    void syncFrom(int styleIdx, int axisIdx, int fade);

    int styleIndex() const;   // 测试观察
    int axisIndex()  const;
    int fadeValue()  const;

signals:
    void styleChanged(int idx);     // 0=分屏(Split) 1=淡入淡出(Fade)
    void axisChanged(int idx);      // 0=竖(Vertical) 1=横(Horizontal)
    void fadeChanged(int percent);  // 不透明度 [0,100]
    void exitRequested();           // 退出对比(同 \ 键)

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent*) override;   // HUD 胶囊底

private:
    void ensureStyled();
    void applyStyleVisibility(int styleIdx);  // 淡入淡出才显示不透明度一行
    void restyle();

    SegmentedControl* m_modeSeg   = nullptr;  // 0 竖向分屏 / 1 横向分屏 / 2 淡入淡出
    QLabel*           m_afterLabel = nullptr;
    QLabel*           m_fadeLabel = nullptr;
    QSlider*          m_fadeSlider = nullptr;
    int               m_style = 0;
    int               m_axis = 0;
    QColor            m_accent{0x52, 0xE4, 0xFC};
    QColor            m_ink{0x06, 0x22, 0x2B};
    bool              m_deferWhileHidden = false;
    bool              m_styleDirty = false;
};

}  // namespace janus::ui
