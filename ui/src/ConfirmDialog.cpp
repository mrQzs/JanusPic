#include "ConfirmDialog.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"
#include <QFileInfo>
#include <QLocale>

#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

using janus::plugin::ThemeMode;

namespace {
BrandDialog::Frame frameOf(const ConfirmDialog::Spec& spec) {
    BrandDialog::Frame frame;
    frame.title = spec.title;
    frame.heading = spec.heading;
    frame.body = spec.body;
    frame.iconId = spec.iconId;
    frame.tone = spec.tone;
    frame.part = QStringLiteral("confirm");
    return frame;
}
}  // namespace

ConfirmDialog::ConfirmDialog(const Spec& spec, ThemeMode mode, QWidget* parent)
    : BrandDialog(frameOf(spec), mode, parent) {
    setObjectName(QStringLiteral("confirmDialog"));
    if (!spec.note.isEmpty())
        content()->addWidget(makeWarningNote(this, spec.note, color(janus::plugin::ThemeToken::Warning)));
    if (!spec.checkText.isEmpty()) {
        m_check = new QCheckBox(spec.checkText, this);
        m_check->setObjectName(QStringLiteral("confirmCheck"));
        m_check->setProperty("janusDockCheck", true);   // 主题化勾选框(原生框在红黑底上几乎看不见)
        content()->addWidget(m_check);
    }

    addButtonStretch();
    auto* cancel = addButton(qtTrId("取消"), ButtonKind::Secondary,
                             QStringLiteral("confirmCancel"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    auto* accept = addButton(spec.confirmText,
                             spec.tone == Tone::Danger ? ButtonKind::Danger : ButtonKind::Secondary,
                             QStringLiteral("confirmAccept"));
    connect(accept, &QPushButton::clicked, this, &QDialog::accept);
    setPreferredButton(spec.confirmIsDefault ? accept : cancel);
}

bool ConfirmDialog::isChecked() const { return m_check && m_check->isChecked(); }

QWidget* makeWarningNote(QWidget* parent, const QString& text, const QColor& color) {
    auto* row = new QWidget(parent);
    row->setObjectName(QStringLiteral("warningNote"));
    row->setStyleSheet(QStringLiteral("QWidget#warningNote { background: transparent; }"));
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* icon = new QLabel(row);
    const int side = std::max(12, row->fontMetrics().height() - 4);
    icon->setPixmap(IconRepository::pixmap(QStringLiteral("alert"), color, side));
    icon->setStyleSheet(QStringLiteral("background: transparent;"));
    auto* label = new QLabel(text, row);
    label->setObjectName(QStringLiteral("warningNoteText"));
    label->setWordWrap(true);
    label->setStyleSheet(QStringLiteral("background: transparent; color: %1;").arg(color.name()));
    layout->addWidget(icon, 0, Qt::AlignTop);
    layout->addWidget(label, 1);
    return row;
}

ChoiceDialog::ChoiceDialog(const Frame& frame, const QList<Choice>& choices, ThemeMode mode,
                           QWidget* parent, const QString& card)
    : BrandDialog(frame, mode, parent) {
    if (!card.isEmpty()) {
        // 等宽文件名卡片(sunken 底、8 圆角)。
        auto* box = new QFrame(this);
        box->setObjectName(QStringLiteral("choiceCard"));
        box->setStyleSheet(QStringLiteral(
            "QFrame#choiceCard { background: %1; border-radius: 8px; }"
            "QFrame#choiceCard QLabel { background: transparent; color: %2;"
            " font-family: 'JetBrains Mono','Cascadia Mono','Consolas','Microsoft YaHei UI'; }")
            .arg(color(janus::plugin::ThemeToken::SurfaceSunken).name(),
                 color(janus::plugin::ThemeToken::Text).name()));
        auto* layout = new QVBoxLayout(box);
        layout->setContentsMargins(12, 10, 12, 10);
        auto* name = new QLabel(shortFileName(card), box);
        name->setObjectName(QStringLiteral("choiceCardText"));
        layout->addWidget(name);
        content()->addWidget(box);
    }
    QPushButton* preferred = nullptr;
    bool stretched = false;
    for (const Choice& choice : choices) {
        if (!choice.alignLeft && !stretched) {
            addButtonStretch();
            stretched = true;
        }
        auto* button = addButton(choice.text, choice.kind, choice.objectName);
        const int code = choice.code;
        connect(button, &QPushButton::clicked, this, [this, code] { done(code); });
        if (choice.kind == ButtonKind::Primary) preferred = button;
    }
    if (preferred) setPreferredButton(preferred);
}

void ChoiceDialog::addField(const QString& label, const QString& value, const QString& objectName) {
    auto* row = new QWidget(this);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(10);
    auto* l = new QLabel(label, row);
    l->setFixedWidth(72);
    l->setStyleSheet(QStringLiteral("background: transparent; color: %1;")
                         .arg(color(janus::plugin::ThemeToken::TextMuted).name()));
    h->addWidget(l);
    auto* v = new QLabel(shortFileName(value), row);
    if (!objectName.isEmpty()) v->setObjectName(objectName);
    v->setStyleSheet(QStringLiteral(
        "background: %1; color: %2; border-radius: 6px; padding: 6px 10px;"
        " font-family: 'JetBrains Mono','Cascadia Mono','Consolas','Microsoft YaHei UI';")
        .arg(color(janus::plugin::ThemeToken::SurfaceSunken).name(),
             color(janus::plugin::ThemeToken::Text).name()));
    v->setToolTip(value);
    h->addWidget(v, 1);
    content()->addWidget(row);
}

bool confirmFileDelete(QWidget* parent, ThemeMode mode, const QStringList& names, bool permanent,
                       janus::base::IConfigStore* cfg, bool unsavedEdits) {
    if (names.isEmpty()) return false;
    const bool askTrash = !cfg || cfg->get(QStringLiteral("ui/general/confirmTrash"), true).toBool();
    if (!permanent && !askTrash && !unsavedEdits) return true;
    const bool many = names.size() > 1;
    ConfirmDialog::Spec spec;
    if (permanent) {
        spec.title = qtTrId("永久删除");
        spec.heading = many ? qtTrId("永久删除选中的 %1 个文件？").arg(names.size())
                            : qtTrId("永久删除「%1」？").arg(shortFileName(names.first()));
        spec.body = qtTrId("文件不会进入回收站，此操作无法撤销。");
        spec.confirmText = qtTrId("永久删除");
        spec.iconId = QStringLiteral("alert");
        spec.confirmIsDefault = false;
    } else {
        spec.title = qtTrId("删除");
        spec.heading = many ? qtTrId("将选中的 %1 个文件移到回收站？").arg(names.size())
                            : qtTrId("将「%1」移到回收站？").arg(shortFileName(names.first()));
        spec.confirmText = qtTrId("移到回收站");
        spec.iconId = QStringLiteral("trash");
        spec.checkText = qtTrId("不再询问");
    }
    if (many) {
        // B5-04:多选删除写出总大小(逐个 stat,只在确认时做一次)。
        qint64 bytes = 0;
        for (const QString& n : names) bytes += QFileInfo(n).size();
        if (bytes > 0) {
            const QString total = qtTrId("共 %1").arg(QLocale().formattedDataSize(bytes));
            spec.body = spec.body.isEmpty() ? total : total + QStringLiteral("。") + spec.body;
        }
    }
    if (unsavedEdits)
        spec.note = permanent ? qtTrId("当前图片有未保存的编辑，也会一并丢弃。")
                              : qtTrId("当前图片有未保存的编辑，删除后一并丢弃。");
    ConfirmDialog dialog(spec, mode, parent);
    dialog.setObjectName(QStringLiteral("fileDeleteDialog"));
    if (permanent) {   // B5-01:永久删除按钮用垃圾桶图标
        if (auto* accept = dialog.findChild<QPushButton*>(QStringLiteral("confirmAccept")))
            accept->setIcon(IconRepository::icon(QStringLiteral("trash"),
                janus::core::tokenColor(janus::plugin::ThemeToken::Danger, mode), 14));
    }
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
