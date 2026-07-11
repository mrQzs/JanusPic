#include "SettingsForm.h"

#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

namespace janus::ui {

SettingsGroup::SettingsGroup(const QString& title, const QString& iconId,
                             QWidget* parent)
    : QWidget(parent), m_iconId(iconId) {
    const int fh = fontMetrics().height();
    m_lay = new QVBoxLayout(this);
    // 设计 .sgroup padding 22px 0 4px @ fm≈18。
    m_lay->setContentsMargins(0, qRound(fh * 1.2), 0, qRound(fh * 0.22));
    m_lay->setSpacing(0);

    auto* head = new QWidget(this);
    auto* headLay = new QHBoxLayout(head);
    headLay->setContentsMargins(0, 0, 0, 0);
    headLay->setSpacing(qRound(fh * 0.4));
    if (IconRepository::has(m_iconId)) {
        m_iconLabel = new QLabel(head);
        headLay->addWidget(m_iconLabel);
    }
    auto* titleLabel = new QLabel(title, head);
    titleLabel->setProperty("janusRole", QStringLiteral("groupTitle"));
    headLay->addWidget(titleLabel);
    headLay->addStretch(1);
    m_lay->addWidget(head);
    m_lay->addSpacing(qRound(fh * 0.22));
    retintIcon();
}

void SettingsGroup::setDescription(const QString& text) {
    auto* desc = new QLabel(text, this);
    desc->setProperty("janusRole", QStringLiteral("groupDesc"));
    desc->setWordWrap(true);
    // 插在组头(index 0)与首行之间;spacing 项占 index 1。
    m_lay->insertWidget(1, desc);
}

QWidget* SettingsGroup::addRow(const QString& title, const QString& desc,
                               QWidget* control) {
    const int fh = fontMetrics().height();
    auto* row = new QWidget(this);
    row->setProperty("janusSettingsRow", true);
    auto* lay = new QHBoxLayout(row);
    // 设计 .srow padding 13px 0、左右块 gap 24px @ fm≈18。
    lay->setContentsMargins(0, qRound(fh * 0.72), 0, qRound(fh * 0.72));
    lay->setSpacing(qRound(fh * 1.33));
    auto* labels = new QVBoxLayout;
    labels->setContentsMargins(0, 0, 0, 0);
    labels->setSpacing(qRound(fh * 0.17));
    auto* lt = new QLabel(title, row);
    lt->setProperty("janusRole", QStringLiteral("rowTitle"));
    labels->addWidget(lt);
    if (!desc.isEmpty()) {
        auto* ld = new QLabel(desc, row);
        ld->setProperty("janusRole", QStringLiteral("rowDesc"));
        ld->setWordWrap(true);
        labels->addWidget(ld);
    }
    lay->addLayout(labels, 1);
    if (control) lay->addWidget(control, 0, Qt::AlignVCenter);
    return appendRow(row);
}

QWidget* SettingsGroup::addWideRow(QWidget* content) {
    const int fh = fontMetrics().height();
    auto* row = new QWidget(this);
    row->setProperty("janusSettingsRow", true);
    auto* lay = new QVBoxLayout(row);
    lay->setContentsMargins(0, qRound(fh * 0.72), 0, qRound(fh * 0.72));
    lay->setSpacing(0);
    lay->addWidget(content);
    return appendRow(row);
}

QWidget* SettingsGroup::appendRow(QWidget* row) {
    if (m_rowCount > 0) {
        // 行间 hairline(设计 .srow border-bottom,末行无线 → 只在行间插)。
        auto* sep = new QFrame(this);
        sep->setProperty("janusHairline", true);
        sep->setFrameShape(QFrame::NoFrame);
        sep->setFixedHeight(1);
        m_lay->addWidget(sep);
    }
    m_lay->addWidget(row);
    ++m_rowCount;
    return row;
}

// 组头图标随主题重着色:强调色(设计 .sgroup-t 即 accent 色)。调色板
// Highlight 由 buildPalette 恒等于当前强调色,无须依赖主题服务。
void SettingsGroup::retintIcon() {
    if (!m_iconLabel) return;
    const int px = qMax(10, qRound(fontMetrics().height() * 0.78));   // 设计 14px
    m_iconLabel->setPixmap(IconRepository::pixmap(
        m_iconId, palette().color(QPalette::Highlight), px));
}

void SettingsGroup::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange
        || e->type() == QEvent::ApplicationPaletteChange
        || e->type() == QEvent::FontChange)
        retintIcon();
}

QWidget* wrapSettingsPage(QWidget* page) {
    auto* scroll = new QScrollArea;
    scroll->setObjectName(page->objectName() + QStringLiteral("Scroll"));
    scroll->setProperty("janusSettingsPage", true);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    return scroll;
}

}  // namespace janus::ui
