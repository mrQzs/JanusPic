#include "janus/ui/JanusSlider.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace janus::ui {

namespace {
// 双色线性混合(SettingsForm 同法):轨道色 = 底面上前景弱化叠底,调色板
// 无 surface-active 角色。
QColor mixColor(const QColor& base, const QColor& over, qreal t) {
    return QColor(qRound(base.red()   + (over.red()   - base.red())   * t),
                  qRound(base.green() + (over.green() - base.green()) * t),
                  qRound(base.blue()  + (over.blue()  - base.blue())  * t));
}
}  // namespace

JanusSlider::JanusSlider(QWidget* parent) : QSlider(Qt::Horizontal, parent) {
    setFocusPolicy(Qt::TabFocus);   // 键盘可达(原生 QSlider 同语义)
}

JanusSlider::JanusSlider(Qt::Orientation, QWidget* parent)
    : JanusSlider(parent) {
    // 设计无垂直变体:入参一律降级 Horizontal(基类构造已固定)。
}

void JanusSlider::setBipolar(bool on) {
    if (m_bipolar == on) return;
    m_bipolar = on;
    update();
}

void JanusSlider::setKnobStyle(KnobStyle s) {
    if (m_knobStyle == s) return;
    m_knobStyle = s;
    update();
}

qreal JanusSlider::knobDiameter() const {
    // 设计 17px(Solid 族)/16px(Outline 族)@ 基准字 13(fm.height≈18)。
    const qreal fh = fontMetrics().height();
    return (m_knobStyle == KnobStyle::Solid) ? fh * 0.94 : fh * 0.89;
}

QSize JanusSlider::sizeHint() const {
    const int fh = fontMetrics().height();
    // 命中区高度 = 钮径 + 焦点环余量(设计 .slider 容器 18px≈1.0fh,取整钮不裁)。
    return QSize(qRound(fh * 12.0), qRound(knobDiameter()) + 6);
}

QSize JanusSlider::minimumSizeHint() const {
    const int fh = fontMetrics().height();
    return QSize(qRound(fh * 4.0), qRound(knobDiameter()) + 6);
}

int JanusSlider::valueFromX(int x) const {
    const qreal knobR = knobDiameter() / 2.0;
    const qreal usable = width() - knobDiameter();
    if (usable <= 0) return minimum();
    qreal ratio = (x - knobR) / usable;
    ratio = std::clamp(ratio, 0.0, 1.0);
    if (invertedAppearance()) ratio = 1.0 - ratio;
    return minimum() + qRound(ratio * (maximum() - minimum()));
}

void JanusSlider::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || maximum() <= minimum()) {
        QSlider::mousePressEvent(e);
        return;
    }
    // 设计 .slider 透明 input 语义:点击即取值,随后拖拽跟随。
    setSliderDown(true);
    setSliderPosition(valueFromX(int(e->position().x())));
    e->accept();
}

void JanusSlider::mouseMoveEvent(QMouseEvent* e) {
    if (isSliderDown()) {
        setSliderPosition(valueFromX(int(e->position().x())));
        e->accept();
        return;
    }
    QSlider::mouseMoveEvent(e);
}

void JanusSlider::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton && isSliderDown()) {
        setSliderDown(false);
        e->accept();
        return;
    }
    QSlider::mouseReleaseEvent(e);
}

void JanusSlider::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette::ColorGroup grp =
        isEnabled() ? QPalette::Normal : QPalette::Disabled;
    const QPalette& pal = palette();
    const QColor accent = pal.color(grp, QPalette::Highlight);
    const QColor raised = pal.color(grp, QPalette::Base);
    const QColor trackColor = mixColor(pal.color(grp, QPalette::Window),
                                       pal.color(grp, QPalette::WindowText),
                                       0.12);
    const int fh = fontMetrics().height();
    const qreal knobD = knobDiameter();
    const qreal knobR = knobD / 2.0;
    const qreal cy = height() / 2.0;
    // 设计轨道 4px @ 基准字 13(≈0.22fh),药丸圆角。
    const qreal trackH = qMax<qreal>(3.0, fh * 0.22);
    const QRectF track(knobR, cy - trackH / 2.0, width() - knobD, trackH);

    p.setPen(Qt::NoPen);
    p.setBrush(trackColor);
    p.drawRoundedRect(track, trackH / 2.0, trackH / 2.0);

    // 值点 x(与 valueFromX 同口径)。
    const int span = maximum() - minimum();
    qreal ratio = span > 0 ? qreal(sliderPosition() - minimum()) / span : 0.0;
    if (invertedAppearance()) ratio = 1.0 - ratio;
    const qreal vx = track.left() + ratio * track.width();

    // 填充:单极自左生长;双极自中点向值侧生长(edit.js data-bip 语义)。
    QRectF fill;
    if (m_bipolar) {
        const qreal cx = track.center().x();
        fill = (vx >= cx) ? QRectF(cx, track.top(), vx - cx, trackH)
                          : QRectF(vx, track.top(), cx - vx, trackH);
    } else {
        fill = QRectF(track.left(), track.top(), vx - track.left(), trackH);
    }
    if (fill.width() > 0.5) {
        p.setBrush(accent);
        p.drawRoundedRect(fill, trackH / 2.0, trackH / 2.0);
    }

    // 双极中点 tick(设计 .tick0:1×8px hairline-strong,轨上缘之上)。
    if (m_bipolar) {
        const QColor tickColor = mixColor(pal.color(grp, QPalette::Window),
                                          pal.color(grp, QPalette::WindowText),
                                          0.28);
        p.setPen(QPen(tickColor, 1.0));
        const qreal cx = track.center().x();
        p.drawLine(QPointF(cx, cy - trackH / 2.0 - fh * 0.33),
                   QPointF(cx, cy - trackH / 2.0 - 1.0));
    }

    // 焦点环:设计欠账(库内滑杆无 focus 态),按仓内焦点惯例补可见环。
    if (hasFocus()) {
        QColor ring = accent;
        ring.setAlphaF(0.35);
        p.setPen(QPen(ring, 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(vx, cy), knobR + 2.0, knobR + 2.0);
    }

    // 滑钮:Solid=实心强调 + 2px 浅底描边(设置族);Outline=浅底 + 1.5px
    // 强调描边(编辑族)。
    if (m_knobStyle == KnobStyle::Solid) {
        p.setPen(QPen(raised, qMax<qreal>(1.5, fh * 0.11)));
        p.setBrush(accent);
    } else {
        p.setPen(QPen(accent, qMax<qreal>(1.2, fh * 0.083)));
        p.setBrush(raised);
    }
    p.drawEllipse(QPointF(vx, cy), knobR - 1.0, knobR - 1.0);
}

}  // namespace janus::ui
