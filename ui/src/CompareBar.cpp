#include <QCoreApplication>
#include "CompareBar.h"
#include "SegmentedControl.h"
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QPushButton>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <algorithm>
#include <cmath>

namespace janus::ui {

CompareBar::CompareBar(QWidget* parent, bool deferInitialStyle) : QWidget(parent) {
    setObjectName(QStringLiteral("compareBar"));
    setAccessibleName(qtTrId("前后对比"));
    // 不挂投影效果:条下面是持续刷新的画布,效果会让每次刷新都离屏重绘一遍(规则 5)。
    const int fh = fontMetrics().height();
    const int pad = std::max(6, fh / 2);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(pad + pad / 2, pad / 2, pad, pad / 2);
    row->setSpacing(pad + pad / 3);

    m_modeSeg = new SegmentedControl(this);
    m_modeSeg->setObjectName(QStringLiteral("cmpBarMode"));
    m_modeSeg->setAccessibleName(qtTrId("对比方式"));
    m_modeSeg->setSegments({qtTrId("竖向分屏"), qtTrId("横向分屏"), qtTrId("淡入淡出")});
    row->addWidget(m_modeSeg);

    m_afterLabel = new QLabel(qtTrId("编辑后"), this);
    m_afterLabel->setObjectName(QStringLiteral("cmpBarAfterLabel"));
    row->addWidget(m_afterLabel);
    m_fadeSlider = new QSlider(Qt::Horizontal, this);
    m_fadeSlider->setObjectName(QStringLiteral("cmpBarFade"));
    m_fadeSlider->setAccessibleName(qtTrId("原图不透明度"));
    m_fadeSlider->setRange(0, 100);
    m_fadeSlider->setValue(50);
    m_fadeSlider->setFixedWidth(std::max(100, qRound(fh * 8.2)));   // 设计 140
    row->addWidget(m_fadeSlider);
    m_fadeLabel = new QLabel(qtTrId("原图"), this);
    m_fadeLabel->setObjectName(QStringLiteral("cmpBarFadeLabel"));
    row->addWidget(m_fadeLabel);

    auto* sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("cmpBarSep"));
    sep->setFixedSize(1, std::max(14, qRound(fh * 1.05)));
    row->addWidget(sep, 0, Qt::AlignVCenter);
    auto* exit = new QPushButton(qtTrId("退出对比") + QStringLiteral("  \\"), this);
    exit->setObjectName(QStringLiteral("cmpBarExit"));
    exit->setAccessibleName(qtTrId("退出对比"));
    exit->setFocusPolicy(Qt::NoFocus);
    exit->setCursor(Qt::PointingHandCursor);
    row->addWidget(exit);
    connect(exit, &QPushButton::clicked, this, &CompareBar::exitRequested);

    // 方式 → (样式, 方向):竖向分屏 = (分屏, 竖)、横向分屏 = (分屏, 横)、淡入淡出 = (淡入, 方向不变)。
    connect(m_modeSeg, &SegmentedControl::currentIndexChanged, this, [this](int i) {
        const int style = i == 2 ? 1 : 0;
        const int axis = i == 2 ? m_axis : i;
        const bool styleChangedNow = style != m_style;
        const bool axisChangedNow = axis != m_axis;
        m_style = style;
        m_axis = axis;
        applyStyleVisibility(style);
        if (styleChangedNow) emit styleChanged(style);
        if (axisChangedNow) emit axisChanged(axis);
    });
    connect(m_fadeSlider, &QSlider::valueChanged, this, &CompareBar::fadeChanged);

    if (deferInitialStyle) {
        m_deferWhileHidden = true;
        m_styleDirty = true;
    } else {
        restyle();
    }
    applyStyleVisibility(0);   // 初始竖向分屏:不透明度一行收起
}

void CompareBar::ensureStyled() {
    m_deferWhileHidden = false;
    if (!m_styleDirty) return;
    m_styleDirty = false;
    restyle();
}

void CompareBar::setAccent(const QColor& accent, const QColor& ink) {
    m_accent = accent;
    m_ink = ink;
    if (m_deferWhileHidden && isHidden()) {
        m_styleDirty = true;
        return;
    }
    m_styleDirty = false;
    restyle();
}

void CompareBar::restyle() {
    // 画布浮层深色域(不随主题),选中方式用浮层强调色;本条与子控件的样式都只写在本条上。
    setStyleSheet(QStringLiteral(
        "#compareBar { background: transparent; }"
        "#compareBar QLabel { background: transparent; color: #A9ACB5; }"
        "QFrame#cmpBarSep { background: rgba(242,242,244,56); border: none; }"
        "QWidget#cmpBarMode { background: rgba(242,242,244,26); border-radius: 13px; }"
        "#compareBar QPushButton[janusSegment] { background: transparent; border: 0;"
        " border-radius: 12px; padding: 4px 10px; color: #F2F2F4; }"
        "#compareBar QPushButton[janusSegment]:hover { background: rgba(255,255,255,26); }"
        "#compareBar QPushButton[janusSegment]:checked { background: %1; color: %2; font-weight: 600; }"
        "QPushButton#cmpBarExit { background: transparent; border: 0; border-radius: 13px;"
        " padding: 4px 10px; color: #F2F2F4; }"
        "QPushButton#cmpBarExit:hover { background: rgba(255,255,255,26); }"
        "QSlider#cmpBarFade::groove:horizontal { height: 4px; border-radius: 2px;"
        " background: rgba(242,242,244,51); }"
        "QSlider#cmpBarFade::sub-page:horizontal { height: 4px; border-radius: 2px; background: %1; }"
        "QSlider#cmpBarFade::handle:horizontal { width: 14px; height: 14px; margin: -5px 0;"
        " border-radius: 7px; background: #FFFFFF; }")
        .arg(m_accent.name(), m_ink.name()));
    update();
}

int CompareBar::styleIndex() const { return m_style; }
int CompareBar::axisIndex()  const { return m_axis; }
int CompareBar::fadeValue()  const { return m_fadeSlider ? m_fadeSlider->value() : 0; }

void CompareBar::syncFrom(int styleIdx, int axisIdx, int fade) {
    // 防信号回环:回写控件值不再回发变更信号(否则 ImageView→bar→ImageView 抖动)。
    m_style = styleIdx;
    m_axis = axisIdx;
    if (m_modeSeg) { QSignalBlocker b(m_modeSeg); m_modeSeg->setCurrentIndex(styleIdx == 1 ? 2 : axisIdx); }
    if (m_fadeSlider) { QSignalBlocker b(m_fadeSlider); m_fadeSlider->setValue(fade); }
    applyStyleVisibility(styleIdx);
}

void CompareBar::applyStyleVisibility(int styleIdx) {
    const bool fadeMode = styleIdx == 1;
    if (m_afterLabel) m_afterLabel->setVisible(fadeMode);
    if (m_fadeSlider) m_fadeSlider->setVisible(fadeMode);
    if (m_fadeLabel)  m_fadeLabel->setVisible(fadeMode);
    relayout();   // 宽度随之变化,重新贴底居中
}

void CompareBar::relayout() {
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    // 贴父下缘居中,离底 16(设计稿)。窄视口下 x/y 均钳到 ≥0,
    // 避免自适应宽度 > viewport 时 bar 左/上移出界(Codex 复核低 2)。
    const int margin = std::max(12, int(std::lround(fontMetrics().height() * 0.95)));
    move(std::max(0, (p->width() - width()) / 2),
         std::max(0, p->height() - height() - margin));
}

bool CompareBar::event(QEvent* e) {
    if (e->type() == QEvent::Show) {
        const bool wasDirty = m_styleDirty;
        ensureStyled();
        if (wasDirty) relayout();
    }
    return QWidget::event(e);
}

void CompareBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = height() / 2.0;   // 胶囊
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter.fillPath(path, QColor(0x12, 0x14, 0x17, 219));
    painter.setPen(QPen(QColor(242, 242, 244, 31), 1));
    painter.drawPath(path);
}

}  // namespace janus::ui
