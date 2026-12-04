#include <QCoreApplication>
#include "PagePill.h"
#include "janus/uikit/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

namespace {
QToolButton* arrowButton(QWidget* parent, const QString& icon, const QString& name,
                         const QString& tip) {
    auto* b = new QToolButton(parent);
    b->setObjectName(name);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    b->setCursor(Qt::PointingHandCursor);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    const int px = std::max(12, b->fontMetrics().height() - 2);
    QIcon set = IconRepository::icon(icon, QColor(0xF2, 0xF2, 0xF4), px);
    set.addPixmap(IconRepository::pixmap(icon, QColor(0xF2, 0xF2, 0xF4, 90), px), QIcon::Disabled);
    b->setIcon(set);
    b->setIconSize(QSize(px, px));
    return b;
}
}  // namespace

PagePill::PagePill(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("pagePill"));
    setStyleSheet(QStringLiteral(
        "QFrame#pagePill { background: rgba(18,20,23,204); border-radius: %1px; }"
        "QFrame#pagePill QLabel { background: transparent; color: #F2F2F4;"
        " font-family: 'JetBrains Mono','SF Mono','Menlo','Cascadia Mono','Consolas','PingFang SC','Microsoft YaHei UI'; }"
        "QFrame#pagePill QToolButton { background: transparent; border: none; border-radius: 4px; }"
        "QFrame#pagePill QToolButton:hover { background: rgba(255,255,255,26); }")
        .arg(fontMetrics().height()));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(6, 3, 6, 3);
    row->setSpacing(4);
    m_prev = arrowButton(this, QStringLiteral("prev"), QStringLiteral("pagePillPrev"),
                         qtTrId("上一页 (Ctrl+PgUp)"));
    m_label = new QLabel(this);
    m_label->setObjectName(QStringLiteral("pagePillText"));
    m_label->setTextFormat(Qt::RichText);
    m_next = arrowButton(this, QStringLiteral("next"), QStringLiteral("pagePillNext"),
                         qtTrId("下一页 (Ctrl+PgDn)"));
    row->addWidget(m_prev);
    row->addWidget(m_label);
    row->addWidget(m_next);
    connect(m_prev, &QToolButton::clicked, this, &PagePill::prevRequested);
    connect(m_next, &QToolButton::clicked, this, &PagePill::nextRequested);
    if (parent) parent->installEventFilter(this);
    hide();
}

void PagePill::setPage(int page1Based, int total, bool loading) {
    m_page = page1Based;
    m_total = total;
    m_loading = loading;
    if (total <= 1) {
        hide();
        return;
    }
    render();
    place();
    show();
    raise();
}

void PagePill::setAccent(const QColor& accent) {
    m_accent = accent;
    if (isVisible()) render();
}

void PagePill::setTopInset(int inset) {
    if (inset == m_topInset) return;
    m_topInset = inset;
    if (isVisible()) place();
}

QString PagePill::text() const {
    return qtTrId("第 %1 / %2 页").arg(m_page).arg(m_total);
}

void PagePill::render() {
    // 解码中目标页号写弱色(还没显示出来),到了再换强调色加粗。
    const QString number = m_loading
        ? QStringLiteral("<span style='color:#A9ACB5'>%1</span>").arg(m_page)
        : QStringLiteral("<span style='color:%1;font-weight:600'>%2</span>")
              .arg(m_accent.name()).arg(m_page);
    m_label->setText(qtTrId("第 %1 / %2 页").arg(number).arg(m_total));
    setAccessibleName(text());
    m_prev->setEnabled(m_page > 1);
    m_next->setEnabled(m_page < m_total);
    adjustSize();
}

void PagePill::place() {
    QWidget* p = parentWidget();
    if (!p) return;
    adjustSize();
    move((p->width() - width()) / 2, 16 + m_topInset);
}

bool PagePill::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) place();
    return QFrame::eventFilter(watched, event);
}

}  // namespace janus::ui
