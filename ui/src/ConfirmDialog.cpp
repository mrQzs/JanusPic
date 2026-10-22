#include "ConfirmDialog.h"

#include "janus/base/ConfigStore.h"

#include <QCheckBox>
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
