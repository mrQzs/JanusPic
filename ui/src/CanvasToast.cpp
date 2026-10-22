#include <QCoreApplication>
#include "CanvasToast.h"
#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace janus::ui {

CanvasToast::CanvasToast(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("canvasToast"));
    setFocusPolicy(Qt::NoFocus);
    auto* row = new QHBoxLayout(this);
    row->setSpacing(10);   // 设计稿 gap 10;边距在 place() 前由字高派生

    m_icon = new QLabel(this);
    m_icon->setObjectName(QStringLiteral("canvasToastIcon"));
    row->addWidget(m_icon);
    m_text = new QLabel(this);
    m_text->setObjectName(QStringLiteral("canvasToastText"));
    row->addWidget(m_text);
    m_detail = new QLabel(this);
    m_detail->setObjectName(QStringLiteral("canvasToastDetail"));
    QFont mono = m_detail->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas")});
    mono.setPixelSize(12);
    m_detail->setFont(mono);
    m_detail->hide();
    row->addWidget(m_detail);
    m_action = new QToolButton(this);
    m_action->setObjectName(QStringLiteral("canvasToastAction"));
    m_action->setFocusPolicy(Qt::NoFocus);   // 不抢画布键盘焦点(撤销不占 Ctrl+Z)
    m_action->setCursor(Qt::PointingHandCursor);
    m_action->setAutoRaise(true);
    row->addWidget(m_action);
    connect(m_action, &QToolButton::clicked, this, [this] {
        dismiss();
        emit actionTriggered();
    });
    m_action2 = new QToolButton(this);
    m_action2->setObjectName(QStringLiteral("canvasToastAction2"));
    m_action2->setFocusPolicy(Qt::NoFocus);
    m_action2->setCursor(Qt::PointingHandCursor);
    m_action2->setAutoRaise(true);
    m_action2->hide();
    row->addWidget(m_action2);
    connect(m_action2, &QToolButton::clicked, this, [this] {
        dismiss();
        emit secondaryTriggered();
    });

    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &CanvasToast::onTimeout);
    if (parent) parent->installEventFilter(this);   // 画布尺寸变化时重新贴底居中
    m_iconColor = palette().color(QPalette::WindowText);
    renderIcon();
    hide();
}

void CanvasToast::popup(const QString& text, const QString& action) {
    popup(text, {}, action, {});
}

void CanvasToast::popup(const QString& text, const QString& detail, const QString& action,
                        const QString& secondaryAction) {
    m_text->setText(text);
    m_detail->setText(detail);
    m_detail->setVisible(!detail.isEmpty());
    m_action->setText(action);
    m_action->setVisible(!action.isEmpty());
    m_action2->setText(secondaryAction);
    m_action2->setVisible(!secondaryAction.isEmpty());
    setAccessibleName(detail.isEmpty() ? text : text + detail);
    const int fh = fontMetrics().height();
    layout()->setContentsMargins(int(std::lround(fh * 0.8)), int(std::lround(fh * 0.5)),
                                 int(std::lround(fh * 0.8)), int(std::lround(fh * 0.5)));
    place();
    show();
    raise();
    m_timer.start(m_timeoutMs);
}

void CanvasToast::dismiss() {
    m_timer.stop();
    hide();
}

void CanvasToast::setBottomInset(int inset) {
    if (inset == m_inset) return;
    m_inset = inset;
    if (isVisible()) place();
}

void CanvasToast::setIconColor(const QColor& color) {
    m_iconColor = color;
    renderIcon();
}

void CanvasToast::setIconId(const QString& iconId) {
    if (iconId == m_iconId) return;
    m_iconId = iconId;
    renderIcon();
}

void CanvasToast::renderIcon() {
    const int side = std::max(12, int(std::lround(fontMetrics().height() * 0.9)));
    m_icon->setPixmap(IconRepository::pixmap(m_iconId, m_iconColor, side));
}

void CanvasToast::place() {
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    // 设计稿离底 20px;底部有别的浮条时站在它上面。
    const int gap = std::max(12, int(std::lround(fontMetrics().height() * 1.2)));
    move((p->width() - width()) / 2, p->height() - m_inset - gap - height());
}

void CanvasToast::onTimeout() {
    if (underMouse()) {   // 指针停在提示上(多半要点撤销):先不收
        m_timer.start(1000);
        return;
    }
    hide();
}

bool CanvasToast::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) place();
    return QFrame::eventFilter(watched, event);
}

bool CanvasToast::event(QEvent* event) {
    const bool handled = QFrame::event(event);
    if (event->type() == QEvent::DevicePixelRatioChange || event->type() == QEvent::FontChange)
        renderIcon();
    return handled;
}

}  // namespace janus::ui
