#include "DialogTitleBar.h"

#include "BrandBadge.h"
#include "MetalBar.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QToolButton>
#include <QWindow>

namespace janus::ui {

DialogTitleBar::DialogTitleBar(const QString& title, janus::plugin::ThemeMode mode,
                               bool showBadge, QWidget* parent)
    : QWidget(parent), m_mode(mode) {
    using janus::core::MetalBar;
    const auto bar = janus::core::metalBarPalette(MetalBar::Title, mode);
    setObjectName(QStringLiteral("dialogTitleBar"));
    setFixedHeight(36);
    m_decor = new MetalBarDecor(this, MetalEdge::Bottom, bar);

    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(showBadge ? 10 : 14, 0, 0, 0);
    row->setSpacing(0);
    if (showBadge) {
        m_badge = new QLabel(this);
        m_badge->setObjectName(QStringLiteral("dialogTitleBadge"));
        m_badge->setFixedSize(22, 22);
        row->addWidget(m_badge);
        row->addSpacing(8);
        refreshBadge();
    }
    m_title = new QLabel(title, this);
    m_title->setObjectName(QStringLiteral("dialogTitle"));
    m_title->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-weight: 500;")
                               .arg(bar.ink.name(QColor::HexRgb)));
    row->addWidget(m_title);
    row->addStretch(1);

    // 关闭键:46×36 方角(B2-12 窗控),悬停底走全局 QSS janusWinClose,叉色经 Active 位图。
    m_close = new QToolButton(this);
    m_close->setObjectName(QStringLiteral("dialogCloseBtn"));
    m_close->setProperty("janusWinBtn", true);
    m_close->setProperty("janusWinClose", true);
    m_close->setAutoRaise(true);
    m_close->setFocusPolicy(Qt::NoFocus);
    m_close->setFixedSize(46, 36);
    m_close->setIconSize(QSize(10, 10));
    m_close->setAccessibleName(qtTrId("关闭"));
    QIcon icon = IconRepository::icon(QStringLiteral("win-close"), bar.ink, 10);
    icon.addPixmap(IconRepository::pixmap(QStringLiteral("win-close"), bar.closeInk, 10),
                   QIcon::Active);
    m_close->setIcon(icon);
    connect(m_close, &QToolButton::clicked, this, &DialogTitleBar::closeRequested);
    row->addWidget(m_close);
}

void DialogTitleBar::refreshBadge() {
    if (!m_badge) return;
    const auto bar = janus::core::metalBarPalette(janus::core::MetalBar::Title, m_mode);
    m_badge->setPixmap(BrandBadge::composeBadge(m_badge->width(), devicePixelRatioF(),
                                                bar.badge, bar.badgeRing));
}

void DialogTitleBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (QWindow* handle = window()->windowHandle()) {
            handle->startSystemMove();
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void DialogTitleBar::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refreshBadge();   // 显示时按所在屏 DPR 重栅格徽标
}

}  // namespace janus::ui
