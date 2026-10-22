#include "ConfirmDialog.h"

#include "DialogTitleBar.h"
#include "janus/base/ConfigStore.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QCheckBox>
#include <QFontInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::ui {

using janus::core::ChromeToken;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

ConfirmDialog::ConfirmDialog(const Spec& spec, ThemeMode mode, QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint), m_mode(mode) {
    using janus::core::chromeColor;
    using janus::core::tokenColor;
    setObjectName(QStringLiteral("confirmDialog"));
    setWindowTitle(spec.title);
    setModal(true);
    setFixedWidth(520);
    ensurePolished();   // 先取全局 QSS 字号,设计字号按它等比缩放
    const int base = QFontInfo(font()).pixelSize();
    const auto px = [base](qreal design) { return std::max(8, qRound(base * design / 13.0)); };
    const bool danger = spec.tone == Tone::Danger;
    const QColor toneInk = tokenColor(danger ? ThemeToken::Danger : ThemeToken::Warning, mode);
    const QColor toneSoft = chromeColor(danger ? ChromeToken::DangerSoft : ChromeToken::WarningSoft,
                                        mode);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(1, 1, 1, 1);   // 外缘 1px hairline(paintEvent)
    root->setSpacing(0);
    auto* bar = new DialogTitleBar(spec.title, mode, /*showBadge=*/false, this);
    connect(bar, &DialogTitleBar::closeRequested, this, &QDialog::reject);
    root->addWidget(bar);

    auto* body = new QHBoxLayout;
    body->setContentsMargins(24, 22, 24, 8);
    body->setSpacing(16);
    auto* tile = new QLabel(this);
    tile->setObjectName(QStringLiteral("confirmTile"));
    tile->setFixedSize(40, 40);
    tile->setAlignment(Qt::AlignCenter);
    tile->setStyleSheet(QStringLiteral("background: %1; border-radius: 10px;")
                            .arg(toneSoft.name(QColor::HexArgb)));
    tile->setPixmap(IconRepository::pixmap(spec.iconId, toneInk, 20));
    body->addWidget(tile, 0, Qt::AlignTop);
    auto* text = new QVBoxLayout;
    text->setSpacing(10);
    auto* heading = new QLabel(spec.heading, this);
    heading->setObjectName(QStringLiteral("confirmHeading"));
    heading->setWordWrap(true);
    heading->setStyleSheet(QStringLiteral("background: transparent; color: %1; font-size: %2px;"
                                          " font-weight: 600;")
                               .arg(tokenColor(ThemeToken::Text, mode).name()).arg(px(14)));
    text->addWidget(heading);
    if (!spec.body.isEmpty()) {
        auto* detail = new QLabel(spec.body, this);
        detail->setObjectName(QStringLiteral("confirmBody"));
        detail->setWordWrap(true);
        detail->setStyleSheet(QStringLiteral("background: transparent; color: %1;")
                                  .arg(tokenColor(ThemeToken::TextMuted, mode).name()));
        text->addWidget(detail);
    }
    if (!spec.checkText.isEmpty()) {
        m_check = new QCheckBox(spec.checkText, this);
        m_check->setObjectName(QStringLiteral("confirmCheck"));
        m_check->setProperty("janusDockCheck", true);   // 主题化勾选框(原生框在红黑底上几乎看不见)
        text->addWidget(m_check);
    }
    body->addLayout(text, 1);
    root->addLayout(body);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(24, 18, 24, 20);
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* cancel = new QPushButton(qtTrId("取消"), this);
    cancel->setObjectName(QStringLiteral("confirmCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addWidget(cancel);
    auto* accept = new QPushButton(spec.confirmText, this);
    accept->setObjectName(QStringLiteral("confirmAccept"));
    if (danger) {
        accept->setProperty("janusDangerBtn", true);
        accept->setIcon(IconRepository::icon(QStringLiteral("alert"), toneInk, 14));
    }
    connect(accept, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(accept);
    root->addLayout(buttons);

    QPushButton* preferred = spec.confirmIsDefault ? accept : cancel;
    accept->setAutoDefault(false);
    cancel->setAutoDefault(false);
    preferred->setDefault(true);
    preferred->setFocus();
}

bool ConfirmDialog::isChecked() const { return m_check && m_check->isChecked(); }

void ConfirmDialog::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), janus::core::tokenColor(ThemeToken::Surface, m_mode));
    p.setPen(janus::core::tokenColor(ThemeToken::Hairline, m_mode));
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
}

namespace {
// 超长文件名(无空格时 QLabel 无法折行)按字符中段省略,保住开头与扩展名。
QString shortName(const QString& name) {
    constexpr int kMax = 48;
    if (name.size() <= kMax) return name;
    return name.left(26) + QStringLiteral("…") + name.right(kMax - 27);
}
}  // namespace

bool confirmFileDelete(QWidget* parent, ThemeMode mode, const QStringList& names, bool permanent,
                       janus::base::IConfigStore* cfg) {
    if (names.isEmpty()) return false;
    const bool askTrash = !cfg || cfg->get(QStringLiteral("ui/general/confirmTrash"), true).toBool();
    if (!permanent && !askTrash) return true;
    const bool many = names.size() > 1;
    ConfirmDialog::Spec spec;
    if (permanent) {
        spec.title = qtTrId("永久删除");
        spec.heading = many ? qtTrId("永久删除选中的 %1 个文件？").arg(names.size())
                            : qtTrId("永久删除「%1」？").arg(shortName(names.first()));
        spec.body = qtTrId("文件不会进入回收站，此操作无法撤销。");
        spec.confirmText = qtTrId("永久删除");
        spec.iconId = QStringLiteral("alert");
        spec.confirmIsDefault = false;
    } else {
        spec.title = qtTrId("删除");
        spec.heading = many ? qtTrId("将选中的 %1 个文件移到回收站？").arg(names.size())
                            : qtTrId("将「%1」移到回收站？").arg(shortName(names.first()));
        spec.confirmText = qtTrId("移到回收站");
        spec.iconId = QStringLiteral("trash");
        spec.checkText = qtTrId("不再询问");
    }
    ConfirmDialog dialog(spec, mode, parent);
    dialog.setObjectName(QStringLiteral("fileDeleteDialog"));
    if (dialog.exec() != QDialog::Accepted) return false;
    if (!permanent && dialog.isChecked() && cfg)
        cfg->set(QStringLiteral("ui/general/confirmTrash"), false);
    return true;
}

ThemeMode themeModeOf(const QWidget* widget) {
    const QColor window = widget ? widget->palette().color(QPalette::Window) : QColor(Qt::white);
    return window.lightness() < 128 ? ThemeMode::Dark : ThemeMode::Light;
}

}  // namespace janus::ui
