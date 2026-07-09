#include "FullScreenBar.h"

#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace janus::ui {

namespace {
// HUD 配色(tokens.css --hud-*,跨主题恒定的深底悬浮层,不随明暗主题)。
const QColor kHudBg(35, 39, 47, 199);        // oklch(0.22 0.02 250 / 0.78)
const QColor kHudHairline(255, 255, 255, 31); // 白 12% 发丝
const QColor kHudText(249, 250, 251);         // oklch(0.98) 近白
}  // namespace

FullScreenBar::FullScreenBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fullScreenBar"));
    // 全局 QSS 给 QWidget 涂 surface 底,会盖住自绘半透明胶囊;本子树背景清零
    // (按钮/页码的局部样式随后单独设置,优先级高于此作用域规则)。
    setStyleSheet(QStringLiteral(
        "#fullScreenBar, #fullScreenBar QWidget { background: transparent; }"));

    auto* row = new QHBoxLayout(this);
    row->setSpacing(2);   // 设计稿 gap:2px;外边距在 relayoutMetrics 按字高派生

    addButton(QStringLiteral("prev"), QStringLiteral("上一张 (←)"),
              QStringLiteral("fsPrev"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::prevRequested);

    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("fsCount"));
    m_count->setAlignment(Qt::AlignCenter);
    QFont numFont = m_count->font();
    numFont.setFeature(QFont::Tag("tnum"), 1);   // 等宽数字,翻页不抖动(Qt 6.7+)
    m_count->setFont(numFont);
    row->addWidget(m_count);
    setCount(0, 0);

    addButton(QStringLiteral("next"), QStringLiteral("下一张 (→)"),
              QStringLiteral("fsNext"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::nextRequested);
    addSeparator(row);
    addButton(QStringLiteral("fit"), QStringLiteral("适应窗口"),
              QStringLiteral("fsFit"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::fitRequested);
    addButton(QStringLiteral("actual"), QStringLiteral("实际大小"),
              QStringLiteral("fsActual"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::actualRequested);
    addSeparator(row);
    addButton(QStringLiteral("rotate-cw"), QStringLiteral("向右旋转 90°"),
              QStringLiteral("fsRotate"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::rotateRequested);
    addButton(QStringLiteral("info"), QStringLiteral("图像信息"),
              QStringLiteral("fsInfo"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::infoRequested);
    addSeparator(row);
    addButton(QStringLiteral("fullscreen-exit"), QStringLiteral("退出全屏 (Esc)"),
              QStringLiteral("fsExit"), row);
    connect(m_buttons.last(), &QToolButton::clicked, this, &FullScreenBar::exitRequested);

    relayoutMetrics();
}

QToolButton* FullScreenBar::addButton(const QString& iconId, const QString& tip,
                                      const QString& name, QHBoxLayout* row) {
    auto* b = new QToolButton(this);
    b->setObjectName(name);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::NoFocus);   // 全屏浏览键盘焦点留在画布
    row->addWidget(b);
    m_buttons.append(b);
    m_iconIds.append(iconId);
    return b;
}

void FullScreenBar::addSeparator(QHBoxLayout* row) {
    auto* s = new QFrame(this);
    s->setObjectName(QStringLiteral("fsSep"));
    s->setFixedWidth(1);
    s->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    s->setStyleSheet(QStringLiteral("background:rgba(255,255,255,31); border:none;"));
    row->addSpacing(5);
    row->addWidget(s);
    row->addSpacing(5);
}

void FullScreenBar::relayoutMetrics() {
    // 设计稿 36px 按钮 @13px 基准字 ≈ 2.2×字高;图标取按钮一半(qbar 同款 18)。
    const int btn  = std::max(28, int(std::lround(fontMetrics().height() * 2.2)));
    const int icon = int(std::lround(btn * 0.5));
    const int pad  = std::max(4, btn / 6);   // 设计稿 padding:6px
    auto* row = static_cast<QHBoxLayout*>(layout());
    row->setContentsMargins(pad, pad, pad, pad);
    for (int i = 0; i < m_buttons.size(); ++i) {
        QToolButton* b = m_buttons.at(i);
        b->setFixedSize(btn, btn);
        b->setIconSize(QSize(icon, icon));
        b->setIcon(IconRepository::icon(m_iconIds.at(i), kHudText, icon));
        b->setStyleSheet(QStringLiteral(
            "QToolButton{border:none;background:transparent;border-radius:%1px;}"
            "QToolButton:hover{background:rgba(255,255,255,31);}"
            "QToolButton:pressed{background:rgba(255,255,255,46);}").arg(btn / 2));
    }
    // 页码:HUD 白、等宽数字,按最宽样本预留(设计稿 min-width:78px @ 13px)。
    m_count->setStyleSheet(QStringLiteral("color:rgba(249,250,251,255); padding:0 %1px;")
                               .arg(std::max(6, btn / 3)));
    m_count->setMinimumWidth(m_count->fontMetrics()
                                 .horizontalAdvance(QStringLiteral("888 / 888")));
    adjustSize();
}

void FullScreenBar::setCount(int current, int total) {
    if (!m_count) return;
    m_count->setText(total > 0 && current > 0
                         ? QStringLiteral("%1 / %2").arg(current).arg(total)
                         : QStringLiteral("– / –"));
}

QString FullScreenBar::countText() const {
    return m_count ? m_count->text() : QString();
}

void FullScreenBar::relayout() {
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    // 底部居中,离底间距按字高派生(设计稿 26px @13px 基准 ≈ 1.6×字高)。
    const int margin = std::max(16, int(std::lround(fontMetrics().height() * 1.6)));
    move((p->width() - width()) / 2, p->height() - height() - margin);
}

void FullScreenBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const qreal radius = height() / 2.0;   // 胶囊
    QPainterPath path;
    path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter.fillPath(path, kHudBg);
    painter.setPen(QPen(kHudHairline, 1));
    painter.drawPath(path);
}

void FullScreenBar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) { relayoutMetrics(); relayout(); }
}

bool FullScreenBar::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发,须在 event() 拦截(F16/P58):
    // 跨屏/热插拔更高 DPI 屏时重渲图标(relayoutMetrics 内经 IconRepository 按新
    // 最高屏 DPR 供给),保持锐利。先走基类更新 DPI 缓存再重渲。
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) { relayoutMetrics(); relayout(); }
    return handled;
}

}  // namespace janus::ui
