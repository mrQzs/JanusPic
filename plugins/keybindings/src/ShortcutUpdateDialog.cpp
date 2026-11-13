#include <QCoreApplication>
#include "ShortcutUpdateDialog.h"

#include "janus/plugin/CommandRegistry.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace {

// 菜单标题去掉助记符和省略号:「快捷键管理器(&K)...」→「快捷键管理器」。
QString plainTitle(const janus::plugin::ICommandRegistry* registry, const QString& id) {
    QString title = id;
    if (registry)
        for (const auto& cmd : registry->all())
            if (cmd.id == id && !cmd.title.isEmpty()) title = cmd.title;
    static const QRegularExpression mnemonic(QStringLiteral("\\(&.\\)"));
    title.remove(mnemonic);
    title.remove(QLatin1Char('&'));
    while (title.endsWith(QLatin1Char('.')) || title.endsWith(QChar(0x2026))) title.chop(1);
    return title.trimmed();
}

}  // namespace

ShortcutUpdateDialog::ShortcutUpdateDialog(const QVector<KeybindingsStore::DefaultsConflict>& conflicts,
                                           KeybindingsStore* store, janus::plugin::ICommandRegistry* registry,
                                           const QString& version, const QString& backupName, QWidget* parent)
    : QDialog(parent), m_conflicts(conflicts), m_store(store) {
    setObjectName(QStringLiteral("shortcutUpdateDialog"));
    setWindowTitle(qtTrId("快捷键更新"));
    const int fh = fontMetrics().height();
    setMinimumWidth(fh * 40);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(qRound(fh * 1.2), qRound(fh * 1.0), qRound(fh * 1.2), qRound(fh * 1.0));
    root->setSpacing(qRound(fh * 0.8));

    for (int i = 0; i < m_conflicts.size(); ++i) {
        const auto& c = m_conflicts.at(i);
        const QString mine = plainTitle(registry, c.userCommandId);
        const QString theirs = plainTitle(registry, c.commandId);
        auto* card = new QFrame(this);
        card->setObjectName(QStringLiteral("shortcutConflict%1").arg(i));
        card->setProperty("janusChip", true);
        auto* lay = new QVBoxLayout(card);
        lay->setContentsMargins(qRound(fh * 0.9), qRound(fh * 0.7), qRound(fh * 0.9), qRound(fh * 0.7));
        lay->setSpacing(qRound(fh * 0.4));
        auto* key = new QLabel(c.shortcut, card);
        QFont kf = key->font();
        kf.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas")});
        kf.setWeight(QFont::DemiBold);
        key->setFont(kf);
        auto* scope = new QLabel(qtTrId("同一作用域：主窗口 · %1 把它给了「%2」").arg(version, theirs), card);
        scope->setProperty("janusRole", QStringLiteral("rowDesc"));
        scope->setWordWrap(true);
        lay->addWidget(key);
        lay->addWidget(scope);
        auto* options = new QHBoxLayout;
        options->setSpacing(qRound(fh * 0.6));
        auto* group = new QButtonGroup(card);
        const auto option = [&](int id, const QString& title, const QString& desc) {
            auto* box = new QFrame(card);
            box->setProperty("janusChip", true);
            auto* boxLay = new QVBoxLayout(box);
            boxLay->setContentsMargins(qRound(fh * 0.6), qRound(fh * 0.5), qRound(fh * 0.6), qRound(fh * 0.5));
            boxLay->setSpacing(2);
            auto* radio = new QRadioButton(title, box);
            radio->setObjectName(QStringLiteral("shortcutConflict%1%2").arg(i).arg(id == 0 ? QStringLiteral("Keep")
                                                                                         : QStringLiteral("New")));
            auto* text = new QLabel(desc, box);
            text->setProperty("janusRole", QStringLiteral("rowDesc"));
            text->setWordWrap(true);
            text->setContentsMargins(qRound(fh * 1.4), 0, 0, 0);
            boxLay->addWidget(radio);
            boxLay->addWidget(text);
            group->addButton(radio, id);
            options->addWidget(box, 1);
        };
        option(0, qtTrId("保留我的设置"), qtTrId("仍然是「%1」；「%2」改为无快捷键").arg(mine, theirs));
        option(1, qtTrId("使用新默认"), qtTrId("改为「%1」；「%2」改为无快捷键").arg(theirs, mine));
        group->button(0)->setChecked(true);   // 默认尊重用户自己的设置
        m_groups << group;
        lay->addLayout(options);
        root->addWidget(card);
    }

    auto* footer = new QHBoxLayout;
    auto* note = new QLabel(qtTrId("选择会写入你的快捷键配置；之前的配置备份为 %1").arg(backupName), this);
    note->setObjectName(QStringLiteral("shortcutUpdateNote"));
    note->setProperty("janusRole", QStringLiteral("rowDesc"));
    note->setWordWrap(true);
    footer->addWidget(note, 1);
    auto* allNew = new QPushButton(qtTrId("全部用新默认"), this);
    allNew->setObjectName(QStringLiteral("shortcutUpdateAllNew"));
    allNew->setAutoDefault(false);
    auto* save = new QPushButton(qtTrId("保存这些选择"), this);
    save->setObjectName(QStringLiteral("shortcutUpdateSave"));
    save->setProperty("janusPrimary", true);
    save->setDefault(true);
    footer->addWidget(allNew);
    footer->addWidget(save);
    root->addLayout(footer);
    connect(allNew, &QPushButton::clicked, this, [this] {
        for (int i = 0; i < m_groups.size(); ++i) setUseNewDefault(i, true);
        accept();
    });
    connect(save, &QPushButton::clicked, this, &QDialog::accept);
}

bool ShortcutUpdateDialog::useNewDefault(int index) const {
    return index >= 0 && index < m_groups.size() && m_groups.at(index)->checkedId() == 1;
}

void ShortcutUpdateDialog::setUseNewDefault(int index, bool useNew) {
    if (index >= 0 && index < m_groups.size()) m_groups.at(index)->button(useNew ? 1 : 0)->setChecked(true);
}

void ShortcutUpdateDialog::applyChoices() {
    if (!m_store) return;
    for (int i = 0; i < m_conflicts.size(); ++i) m_store->resolveConflict(m_conflicts.at(i), useNewDefault(i));
}
