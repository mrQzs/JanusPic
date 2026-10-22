#include "BrowseStatePage.h"

#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
janus::plugin::ThemeMode modeOf(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128
        ? janus::plugin::ThemeMode::Dark : janus::plugin::ThemeMode::Light;
}
}  // namespace

BrowseStatePage::BrowseStatePage(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fbStatePage"));
    auto* outer = new QVBoxLayout(this);
    outer->addStretch(1);
    auto* col = new QVBoxLayout;
    col->setSpacing(10);
    m_tile = new QLabel(this);
    m_tile->setObjectName(QStringLiteral("fbStateTile"));
    m_tile->setFixedSize(68, 68);
    m_tile->setAlignment(Qt::AlignCenter);
    col->addWidget(m_tile, 0, Qt::AlignHCenter);
    col->addSpacing(4);
    m_title = new QLabel(this);
    m_title->setObjectName(QStringLiteral("fbStateTitle"));
    m_title->setAlignment(Qt::AlignCenter);
    QFont tf = m_title->font();
    tf.setPixelSize(18);
    tf.setWeight(QFont::DemiBold);
    m_title->setFont(tf);
    col->addWidget(m_title);
    m_body = new QLabel(this);
    m_body->setObjectName(QStringLiteral("fbStateBody"));
    m_body->setAlignment(Qt::AlignCenter);
    m_body->setWordWrap(true);
    m_body->setMaximumWidth(460);
    m_body->setProperty("janusRole", QStringLiteral("rowDesc"));
    col->addWidget(m_body, 0, Qt::AlignHCenter);
    m_path = new QLabel(this);
    m_path->setObjectName(QStringLiteral("fbStatePath"));
    m_path->setAlignment(Qt::AlignCenter);
    m_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QFont mono = m_path->font();
    mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                      QStringLiteral("Consolas"), QStringLiteral("Microsoft YaHei UI")});
    mono.setPixelSize(12);
    m_path->setFont(mono);
    col->addWidget(m_path, 0, Qt::AlignHCenter);
    col->addSpacing(6);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    row->addStretch(1);
    m_secondary = new QPushButton(this);
    m_secondary->setObjectName(QStringLiteral("fbStateSecondary"));
    m_secondary->setAutoDefault(false);
    m_primary = new QPushButton(this);
    m_primary->setObjectName(QStringLiteral("fbStatePrimary"));
    m_primary->setAutoDefault(false);
    m_primary->setProperty("janusPrimary", true);
    row->addWidget(m_secondary);
    row->addWidget(m_primary);
    row->addStretch(1);
    col->addLayout(row);
    outer->addLayout(col);
    outer->addStretch(1);
    connect(m_secondary, &QPushButton::clicked, this, &BrowseStatePage::secondaryTriggered);
    connect(m_primary, &QPushButton::clicked, this, &BrowseStatePage::primaryTriggered);
}

void BrowseStatePage::present(const QString& iconId, bool warning, const QString& title,
                              const QString& body, const QString& path,
                              const QString& secondaryText, const QString& primaryText) {
    m_iconId = iconId;
    m_warning = warning;
    m_title->setText(title);
    m_body->setText(body);
    m_body->setVisible(!body.isEmpty());
    m_path->setText(path);
    m_path->setVisible(!path.isEmpty());
    m_secondary->setText(secondaryText);
    m_secondary->setVisible(!secondaryText.isEmpty());
    m_primary->setText(primaryText);
    m_primary->setVisible(!primaryText.isEmpty());
    setAccessibleName(title);
    retint();
}

void BrowseStatePage::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) retint();
}

void BrowseStatePage::retint() {
    using janus::plugin::ThemeToken;
    const auto mode = modeOf(this);
    const QColor tone = m_warning ? janus::core::tokenColor(ThemeToken::Warning, mode)
                                  : janus::core::tokenColor(ThemeToken::TextMuted, mode);
    QColor tileBg = m_warning ? tone : janus::core::tokenColor(ThemeToken::SurfaceSunken, mode);
    if (m_warning) tileBg.setAlpha(36);
    m_tile->setStyleSheet(QStringLiteral("QLabel#fbStateTile{background:rgba(%1,%2,%3,%4);border-radius:16px;}")
        .arg(tileBg.red()).arg(tileBg.green()).arg(tileBg.blue()).arg(tileBg.alpha()));
    if (!m_iconId.isEmpty()) m_tile->setPixmap(IconRepository::pixmap(m_iconId, tone, 30));
    m_path->setStyleSheet(QStringLiteral("QLabel#fbStatePath{background:%1;border-radius:6px;padding:5px 10px;}")
        .arg(janus::core::tokenColor(ThemeToken::SurfaceSunken, mode).name()));
}

}  // namespace janus::ui
