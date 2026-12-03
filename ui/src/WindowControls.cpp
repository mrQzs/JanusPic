#include <QCoreApplication>
#include "WindowControls.h"

#include "janus/uikit/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QToolButton>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

WindowControls::WindowControls(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("windowControls"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    const auto mk = [&](const QString& name, const QString& label) {
        auto* b = new QToolButton(this);
        b->setObjectName(name);
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("janusWinBtn", true);   // 全局 QSS:透明底,悬停只靠圆钮提亮
        b->setToolTip(label);
        b->setAccessibleName(label);
        row->addWidget(b);
        return b;
    };
    m_min   = mk(QStringLiteral("winMinBtn"), qtTrId("最小化"));
    m_max   = mk(QStringLiteral("winMaxBtn"), qtTrId("最大化"));
    m_close = mk(QStringLiteral("winCloseBtn"), qtTrId("关闭"));

    connect(m_min,   &QToolButton::clicked, this, &WindowControls::minimizeRequested);
    connect(m_max,   &QToolButton::clicked, this, &WindowControls::maximizeToggleRequested);
    connect(m_close, &QToolButton::clicked, this, &WindowControls::closeRequested);

    relayout();
    renderIcons();
}

void WindowControls::relayout() {
    // B2-12:窗控占满标题栏高、每个 46 宽(Windows 习惯的命中区,关闭键贴屏角);
    // 圆钮约为栏高一半。由字高派生(13px 基准字高≈18 → 40),随 DPI/字号缩放。
    const int h = m_barHeight > 0 ? m_barHeight : std::max(28, fontMetrics().height() + 22);
    const int w = qRound(h * 46.0 / 40.0);
    const int ball = std::max(12, qRound(h / 2.0));
    for (QToolButton* b : {m_min, m_max, m_close}) {
        if (!b) continue;
        b->setFixedSize(w, h);
        b->setIconSize(QSize(ball, ball));
    }
}

void WindowControls::setBarHeight(int height) {
    if (height == m_barHeight) return;
    m_barHeight = height;
    relayout();
    renderIcons();   // 圆钮边长随高度变,按新尺寸重渲
}

void WindowControls::renderIcons() {
    // 悬停提亮经 QIcon::Active 生效:autoRaise 按钮悬停时样式取 Active 模式位图。
    const auto mk = [](const QString& id, int px) {
        QIcon icon(IconRepository::windowControl(id, px));
        icon.addPixmap(IconRepository::windowControl(id, px, true), QIcon::Active);
        return icon;
    };
    if (m_min) m_min->setIcon(mk(QStringLiteral("min"), m_min->iconSize().width()));
    if (m_max) {
        const int px = m_max->iconSize().width();
        // 非客户区悬停时样式拿不到 MouseOver,提亮的圆钮直接当常态图标用。
        m_max->setIcon(m_maxHover || m_maxPressed
                           ? QIcon(IconRepository::windowControl(QStringLiteral("max"), px, true))
                           : mk(QStringLiteral("max"), px));
    }
    if (m_close) m_close->setIcon(mk(QStringLiteral("close"), m_close->iconSize().width()));
}

void WindowControls::refreshMaxLabel() {
    const QString label = m_maximized ? qtTrId("还原") : qtTrId("最大化");
    m_max->setToolTip(label);
    m_max->setAccessibleName(label);
}

QRect WindowControls::maxButtonRect(const QWidget* ancestor) const {
    if (!m_max || !ancestor || !m_max->isVisibleTo(ancestor) || !isVisible()) return {};
    return QRect(m_max->mapTo(ancestor, QPoint(0, 0)), m_max->size());
}

void WindowControls::setMaxHover(bool hover) {
    if (m_maxHover == hover) return;
    m_maxHover = hover;
    if (!hover) m_maxPressed = false;
    renderIcons();
}

void WindowControls::setMaxPressed(bool pressed) {
    if (m_maxPressed == pressed) return;
    m_maxPressed = pressed;
    renderIcons();
}

void WindowControls::triggerMax() {
    emit maximizeToggleRequested();
}

void WindowControls::setMaximized(bool maximized) {
    if (m_maximized == maximized) return;
    m_maximized = maximized;
    refreshMaxLabel();
}

void WindowControls::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) {
        relayout();
        renderIcons();
    }
}

bool WindowControls::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发(QWidget::event 内部消化后 break),
    // 须在 event() 直接拦截:跨屏/热插拔更高 DPI 屏时按新最高屏 DPR 重缩圆钮(F16/P58)。
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) renderIcons();
    return handled;
}

}  // namespace janus::ui
