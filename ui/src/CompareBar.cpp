#include "CompareBar.h"

#include "SegmentedControl.h"

#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>

#include <algorithm>
#include <cmath>

namespace janus::ui {

CompareBar::CompareBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("compareBar"));
    // 设计 shadow-3:悬浮条投影(blur/offset 按字高派生,适配 DPI)。
    auto* shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(fontMetrics().height() * 3 / 2);
    shadow->setOffset(0, fontMetrics().height() / 4);
    shadow->setColor(QColor(0, 0, 0, 90));
    setGraphicsEffect(shadow);
    // 只清本条自身背景(让 paintEvent 圆角面板露出);不清子控件——SegmentedControl
    // 靠全局 QSS 的 janusSegment 属性选择器着色,清了会连累段选背景(FloatToolbar 因按钮
    // 局部样式才连子树一起清,此处不同)。
    setStyleSheet(QStringLiteral("#compareBar { background: transparent; }"));

    // 默认主题:从调色板近似,宿主 setTheme 后校正(测试无主题服务也可用)。
    m_surface  = palette().color(QPalette::Base);
    m_hairline = palette().color(QPalette::Mid);

    const int pad = std::max(6, fontMetrics().height() / 2);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(pad, pad / 2, pad, pad / 2);
    row->setSpacing(pad);

    m_styleSeg = new SegmentedControl(this);
    m_styleSeg->setObjectName(QStringLiteral("cmpBarStyle"));
    m_styleSeg->setSegments({QStringLiteral("分屏"), QStringLiteral("淡入淡出")});
    row->addWidget(m_styleSeg);

    m_axisSeg = new SegmentedControl(this);
    m_axisSeg->setObjectName(QStringLiteral("cmpBarAxis"));
    m_axisSeg->setSegments({QStringLiteral("竖"), QStringLiteral("横")});
    row->addWidget(m_axisSeg);

    m_fadeLabel = new QLabel(QStringLiteral("原图"), this);
    m_fadeLabel->setObjectName(QStringLiteral("cmpBarFadeLabel"));
    row->addWidget(m_fadeLabel);
    m_fadeSlider = new QSlider(Qt::Horizontal, this);
    m_fadeSlider->setObjectName(QStringLiteral("cmpBarFade"));
    m_fadeSlider->setRange(0, 100);
    m_fadeSlider->setValue(50);
    m_fadeSlider->setFixedWidth(fontMetrics().height() * 8);
    row->addWidget(m_fadeSlider);

    // 段选/滑杆的初始默认选择在 setSegments 阶段已发过信号(此时尚未 connect,无副作用);
    // 下面连接后仅响应用户后续操作。
    connect(m_styleSeg, &SegmentedControl::currentIndexChanged, this, [this](int i) {
        applyStyleVisibility(i);
        emit styleChanged(i);
    });
    connect(m_axisSeg, &SegmentedControl::currentIndexChanged,
            this, &CompareBar::axisChanged);
    connect(m_fadeSlider, &QSlider::valueChanged, this, &CompareBar::fadeChanged);

    applyStyleVisibility(0);   // 初始分屏:显方向段、隐不透明度滑杆
}

void CompareBar::setTheme(const QColor& surface, const QColor& hairline) {
    m_surface  = surface;
    m_hairline = hairline;
    update();
}

int CompareBar::styleIndex() const { return m_styleSeg ? m_styleSeg->currentIndex() : 0; }
int CompareBar::axisIndex()  const { return m_axisSeg  ? m_axisSeg->currentIndex()  : 0; }
int CompareBar::fadeValue()  const { return m_fadeSlider ? m_fadeSlider->value()    : 0; }

void CompareBar::syncFrom(int styleIdx, int axisIdx, int fade) {
    // 防信号回环:回写控件值不再回发变更信号(否则 ImageView→bar→ImageView 抖动)。
    if (m_styleSeg)   { QSignalBlocker b(m_styleSeg);   m_styleSeg->setCurrentIndex(styleIdx); }
    if (m_axisSeg)    { QSignalBlocker b(m_axisSeg);    m_axisSeg->setCurrentIndex(axisIdx); }
    if (m_fadeSlider) { QSignalBlocker b(m_fadeSlider); m_fadeSlider->setValue(fade); }
    applyStyleVisibility(styleIdx);
}

void CompareBar::applyStyleVisibility(int styleIdx) {
    const bool split = (styleIdx == 0);
    if (m_axisSeg)    m_axisSeg->setVisible(split);      // 方向仅分屏有意义
    if (m_fadeLabel)  m_fadeLabel->setVisible(!split);   // 不透明度仅淡入淡出
    if (m_fadeSlider) m_fadeSlider->setVisible(!split);
    relayout();   // 宽度随之变化,重新贴底居中
}

void CompareBar::relayout() {
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    // 贴父下缘居中(FullScreenBar 式);留白至少容投影外扩。窄视口下 x/y 均钳到 ≥0,
    // 避免自适应宽度 > viewport 时 bar 左/上移出界(Codex 复核低 2)。
    const int margin = std::max(16, int(std::lround(fontMetrics().height() * 1.6)));
    move(std::max(0, (p->width() - width()) / 2),
         std::max(0, p->height() - height() - margin));
}

void CompareBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = std::max(8.0, height() * 0.30);
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter.fillPath(path, m_surface);
    painter.setPen(QPen(m_hairline, 1));
    painter.drawPath(path);
}

}  // namespace janus::ui
