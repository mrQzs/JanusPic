#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <QSlider>

namespace janus::uikit {

// 批0 UI-Kit:药丸滑块(设计 settings.css .sslider / edit.css .slider 双族;
// UI 一致性返工路线图「头号共性问题」——全仓 65 根原生 QSlider 逐屏替换)。
// 继承 QSlider 保 range/value/信号/键盘/滚轮 API(findChild<QSlider*> 与既有
// 测试兼容),整体自绘 track/fill/knob/双极中点 tick;点击即跳值 + 拖拽跟随
// (设计 .slider 透明 input 语义)。尺寸按字高派生不写死;颜色取调色板
// (Highlight=当前强调族,Window/WindowText 混色作轨道),深底 HUD 场景由
// 父件 setPalette 局部换色。读数标签不内嵌——设计两族读数位置不同(设置族
// 在右侧 mono、编辑族在上方标签行),由使用方摆放。设计无垂直变体,构造
// 入参 Vertical 一律降级 Horizontal。
class JANUS_UI_KIT_API JanusSlider : public QSlider {
    Q_OBJECT
    Q_PROPERTY(bool bipolar READ isBipolar WRITE setBipolar)
public:
    // 滑钮两族:Solid=实心强调钮 + 浅底描边(设置页 .sslider 族,缺省);
    // Outline=浅底钮 + 强调描边(编辑轨 .slider 族)。
    enum class KnobStyle { Solid, Outline };

    explicit JanusSlider(QWidget* parent = nullptr);
    explicit JanusSlider(Qt::Orientation orientation,
                         QWidget* parent = nullptr);

    // 双极:填充自中点向值侧生长 + 中点 tick(edit.js data-bip 语义)。
    void setBipolar(bool on);
    bool isBipolar() const { return m_bipolar; }
    void setKnobStyle(KnobStyle s);
    KnobStyle knobStyle() const { return m_knobStyle; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    // 复核修正 M1:属性系统/基类槽改竖向一律拉回横向(设计无垂直变体)。
    void sliderChange(SliderChange change) override;

private:
    int   valueFromX(int x) const;   // 点击/拖拽位置 → 值(钮半径留边)
    qreal knobDiameter() const;
    // 复核修正 H2:水平滑杆方向真值 = RTL 布局 ⊕ invertedAppearance
    // (QStyleOptionSlider 同规则),命中/值点/填充锚共用。
    bool  upsideDown() const;

    bool      m_bipolar   = false;
    KnobStyle m_knobStyle = KnobStyle::Solid;
};

}  // namespace janus::uikit
