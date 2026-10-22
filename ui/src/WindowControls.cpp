#include "WindowControls.h"

#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QStyle>
#include <QToolButton>

#include <algorithm>

namespace janus::ui {

WindowControls::WindowControls(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("windowControls"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    const auto mk = [&](const QString& name, bool isClose) {
        auto* b = new QToolButton(this);
        b->setObjectName(name);
        b->setAutoRaise(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setProperty("janusWinBtn", true);              // 全局 QSS 取 .winbtn 风格
        if (isClose) b->setProperty("janusWinClose", true);   // 悬停红
        row->addWidget(b);
        return b;
    };
    m_min   = mk(QStringLiteral("winMinBtn"), false);
    m_max   = mk(QStringLiteral("winMaxBtn"), false);
    m_close = mk(QStringLiteral("winCloseBtn"), true);

    connect(m_min,   &QToolButton::clicked, this, &WindowControls::minimizeRequested);
    connect(m_max,   &QToolButton::clicked, this, &WindowControls::maximizeToggleRequested);
    connect(m_close, &QToolButton::clicked, this, &WindowControls::closeRequested);

    m_color = palette().color(QPalette::WindowText);
    relayout();
    renderIcons();
}

void WindowControls::relayout() {
    // B2-12:窗控占满 40 高标题栏、每个 46 宽,图标 10px。由字高派生
    // (13px 基准字高≈18 → 40),随 DPI/字号缩放。
    const int h = m_barHeight > 0 ? m_barHeight : std::max(28, fontMetrics().height() + 22);
    const int w = qRound(h * 46.0 / 40.0);
    const int icon = std::max(10, qRound(h / 4.0));
    for (QToolButton* b : {m_min, m_max, m_close}) {
        if (!b) continue;
        b->setFixedSize(w, h);
        b->setIconSize(QSize(icon, icon));
    }
}

void WindowControls::setBarHeight(int height) {
    if (height == m_barHeight) return;
    m_barHeight = height;
    relayout();
    renderIcons();   // 图标边长随高度变,按新尺寸重渲
}

void WindowControls::renderIcons() {
    const QColor c = m_fixedTint.isValid() ? m_fixedTint : m_color;
    // 悬停色经 QIcon::Active 生效:autoRaise 按钮悬停时样式取 Active 模式位图。
    // 关闭键悬停底随主题(绿白系统红 / 红黑白底,全局 QSS)→ closeHover 单独取叉色。
    const auto mk = [&](const QString& id, int px, const QColor& hover) {
        QIcon icon = IconRepository::icon(id, c, px);
        if (hover.isValid() && !icon.isNull())
            icon.addPixmap(IconRepository::pixmap(id, hover, px), QIcon::Active);
        return icon;
    };
    if (m_min)   m_min->setIcon(mk(QStringLiteral("win-min"),
                                   m_min->iconSize().width(), m_hoverTint));
    if (m_max) {
        const QString id = m_maximized ? QStringLiteral("win-restore") : QStringLiteral("win-max");
        const int px = m_max->iconSize().width();
        // 非客户区悬停时样式拿不到 MouseOver,悬停色直接当常态图标用。
        m_max->setIcon((m_maxHover || m_maxPressed) && m_hoverTint.isValid()
                           ? IconRepository::icon(id, m_hoverTint, px)
                           : mk(id, px, m_hoverTint));
    }
    if (m_close) m_close->setIcon(mk(QStringLiteral("win-close"),
                                     m_close->iconSize().width(),
                                     m_closeHoverTint.isValid() ? m_closeHoverTint
                                                                : m_hoverTint));
}

QRect WindowControls::maxButtonRect(const QWidget* ancestor) const {
    if (!m_max || !ancestor || !m_max->isVisibleTo(ancestor) || !isVisible()) return {};
    return QRect(m_max->mapTo(ancestor, QPoint(0, 0)), m_max->size());
}

void WindowControls::setMaxHover(bool hover) {
    if (m_maxHover == hover) return;
    m_maxHover = hover;
    if (!hover) m_maxPressed = false;
    m_max->setProperty("janusNcHover", hover);
    m_max->setProperty("janusNcPressed", m_maxPressed);
    m_max->style()->unpolish(m_max);
    m_max->style()->polish(m_max);
    renderIcons();
}

void WindowControls::setMaxPressed(bool pressed) {
    if (m_maxPressed == pressed) return;
    m_maxPressed = pressed;
    m_max->setProperty("janusNcPressed", pressed);
    m_max->style()->unpolish(m_max);
    m_max->style()->polish(m_max);
    renderIcons();
}

void WindowControls::triggerMax() {
    emit maximizeToggleRequested();
}

void WindowControls::setMaximized(bool maximized) {
    if (m_maximized == maximized) return;
    m_maximized = maximized;
    renderIcons();
}

void WindowControls::retint(const QColor& color) {
    m_color = color;
    renderIcons();
}

void WindowControls::setFixedTint(const QColor& color, const QColor& hover,
                                  const QColor& closeHover) {
    m_fixedTint      = color;
    m_hoverTint      = hover;
    m_closeHoverTint = closeHover;
    renderIcons();
}

void WindowControls::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) {
        relayout();
        renderIcons();
    } else if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) {
        m_color = palette().color(QPalette::WindowText);   // 主题切换自更新图标色
        renderIcons();
    }
}

bool WindowControls::event(QEvent* e) {
    // DevicePixelRatioChange 不经 changeEvent 派发(QWidget::event 内部消化后 break),
    // 须在 event() 直接拦截:跨屏/热插拔更高 DPI 屏时重渲图标,令 IconRepository
    // 按新最高屏 DPR 供给保持锐利。先走基类(更新字体/DPI 缓存)再重渲(F16/P58)。
    const bool handled = QWidget::event(e);
    if (e->type() == QEvent::DevicePixelRatioChange) renderIcons();
    return handled;
}

}  // namespace janus::ui
