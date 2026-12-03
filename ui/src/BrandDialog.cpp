#include "BrandDialog.h"

#include "DialogTitleBar.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/IconRepository.h"

#include <QFontInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

using janus::uikit::ChromeToken;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

BrandDialog::BrandDialog(const Frame& frame, ThemeMode mode, QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint), m_mode(mode) {
    using janus::uikit::chromeColor;
    using janus::uikit::tokenColor;
    setWindowTitle(frame.title);
    setModal(true);
    setFixedWidth(frame.width);
    ensurePolished();   // 先取全局 QSS 字号,设计字号按它等比缩放
    m_basePx = QFontInfo(font()).pixelSize();

    QColor tileInk;
    QColor tileSoft;
    switch (frame.tone) {
    case Tone::Danger:
        tileInk = tokenColor(ThemeToken::Danger, mode);
        tileSoft = chromeColor(ChromeToken::DangerSoft, mode);
        break;
    case Tone::Warning:
        tileInk = tokenColor(ThemeToken::Warning, mode);
        tileSoft = chromeColor(ChromeToken::WarningSoft, mode);
        break;
    case Tone::Accent:
        tileInk = chromeColor(ChromeToken::AccentInk, mode);
        tileSoft = tokenColor(ThemeToken::AccentCyanSoft, mode);
        break;
    }

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);   // 外缘 1px hairline(paintEvent)
    root->setSpacing(0);
    m_bar = new DialogTitleBar(frame.title, mode, /*showBadge=*/false, this);
    connect(m_bar, &DialogTitleBar::closeRequested, this, &QDialog::reject);
    root->addWidget(m_bar);

    // 没有图块(iconId 空)的是工作型对话框(自定义工具栏):内容直接从标题栏下开始。
    const bool bare = frame.iconId.isEmpty();
    auto* body = new QHBoxLayout;
    body->setContentsMargins(bare ? 20 : 24, bare ? 16 : 22, bare ? 20 : 24, 8);
    body->setSpacing(16);
    if (!bare) {
        auto* tile = new QLabel(this);
        tile->setObjectName(frame.part + QStringLiteral("Tile"));
        tile->setFixedSize(40, 40);
        tile->setAlignment(Qt::AlignCenter);
        tile->setStyleSheet(QStringLiteral("background: %1; border-radius: 10px;")
                                .arg(tileSoft.name(QColor::HexArgb)));
        tile->setPixmap(IconRepository::pixmap(frame.iconId, tileInk, 20));
        body->addWidget(tile, 0, Qt::AlignTop);
    }
    m_content = new QVBoxLayout;
    m_content->setSpacing(10);
    m_heading = new QLabel(frame.heading, this);
    m_heading->setObjectName(frame.part + QStringLiteral("Heading"));
    m_heading->setWordWrap(true);
    m_heading->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: %2px;"
                                            " font-weight: 600;")
                                 .arg(tokenColor(ThemeToken::Text, mode).name()).arg(px(14)));
    m_content->addWidget(m_heading);
    m_heading->setVisible(!frame.heading.isEmpty());
    if (!frame.body.isEmpty()) {
        auto* detail = new QLabel(frame.body, this);
        detail->setObjectName(frame.part + QStringLiteral("Body"));
        detail->setWordWrap(true);
        detail->setStyleSheet(QStringLiteral("background: transparent; color: %1;")
                                  .arg(tokenColor(ThemeToken::TextMuted, mode).name()));
        m_content->addWidget(detail);
    }
    body->addLayout(m_content, 1);
    root->addLayout(body);

    m_buttons = new QHBoxLayout;
    m_buttons->setContentsMargins(bare ? 20 : 24, bare ? 14 : 18, bare ? 20 : 24, bare ? 18 : 20);
    m_buttons->setSpacing(8);
    root->addLayout(m_buttons);
}

QPushButton* BrandDialog::addButton(const QString& text, ButtonKind kind,
                                    const QString& objectName) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(objectName);
    button->setAutoDefault(false);
    if (kind == ButtonKind::Danger) {
        // 危险操作是描边 + 警示图标 + 文字,不做实心按钮(简报 §2.7 第 5 条)。
        button->setProperty("janusDangerBtn", true);
        button->setIcon(IconRepository::icon(QStringLiteral("alert"),
                                             color(ThemeToken::Danger), 14));
    }
    m_buttons->addWidget(button);
    if (kind == ButtonKind::Primary) setPreferredButton(button);
    return button;
}

void BrandDialog::addButtonStretch() { m_buttons->addStretch(1); }

void BrandDialog::setPreferredButton(QPushButton* button) {
    for (QPushButton* other : findChildren<QPushButton*>())
        if (other != button) other->setDefault(false);
    button->setDefault(true);
    button->setFocus();
}

void BrandDialog::setTitle(const QString& title) {
    setWindowTitle(title);
    if (m_bar && m_bar->titleLabel()) m_bar->titleLabel()->setText(title);
}

void BrandDialog::setHeading(const QString& heading) { m_heading->setText(heading); }

QColor BrandDialog::color(ThemeToken token) const {
    return janus::uikit::tokenColor(token, m_mode);
}

int BrandDialog::px(qreal design) const {
    return std::max(8, qRound(m_basePx * design / 13.0));
}

void BrandDialog::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), color(ThemeToken::Surface));
    p.setPen(color(ThemeToken::Hairline));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
}

QString shortFileName(const QString& name) {
    constexpr int kMax = 48;
    if (name.size() <= kMax) return name;
    return name.left(26) + QStringLiteral("…") + name.right(kMax - 27);
}

}  // namespace janus::ui
