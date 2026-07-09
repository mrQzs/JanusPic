#include "WindowControls.h"

#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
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
    // 自适应:按钮高度由字高派生(随 DPI/字号缩放),宽度约 1.55× 高。
    const int h = std::max(24, fontMetrics().height() + 12);
    const int w = h * 31 / 20;
    const int icon = std::max(12, h - 14);
    for (QToolButton* b : {m_min, m_max, m_close}) {
        if (!b) continue;
        b->setFixedSize(w, h);
        b->setIconSize(QSize(icon, icon));
    }
}

void WindowControls::renderIcons() {
    const QColor c = m_fixedTint.isValid() ? m_fixedTint : m_color;
    if (m_min)   m_min->setIcon(IconRepository::icon(QStringLiteral("win-min"), c, m_min->iconSize().width()));
    if (m_max)   m_max->setIcon(IconRepository::icon(
                     m_maximized ? QStringLiteral("win-restore") : QStringLiteral("win-max"),
                     c, m_max->iconSize().width()));
    if (m_close) m_close->setIcon(IconRepository::icon(QStringLiteral("win-close"), c, m_close->iconSize().width()));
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

void WindowControls::setFixedTint(const QColor& color) {
    m_fixedTint = color;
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
