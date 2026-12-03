// B11-T2「快捷键更新」对话框:每处冲突一张卡,默认「保留我的设置」;「全部用新默认」一键改完。
#include "ShortcutUpdateDialog.h"

#include "janus/base/ConfigStore.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QApplication>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>

using namespace janus;

namespace {
plugin::Command command(const QString& id, const QString& title, const QString& shortcut) {
    plugin::Command cmd;
    cmd.id = id;
    cmd.title = title;
    cmd.anchor = QStringLiteral("main_menu/plugins");
    cmd.shortcut = shortcut;
    cmd.trigger = [] {};
    return cmd;
}
}  // namespace

class ShortcutUpdateDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void choicesDefaultToKeepAndApply() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ShortcutUpdateDialog"));
        cfg.remove(QStringLiteral("keybindings"));
        plugin::CommandRegistry registry;
        plugin::EventBus bus;
        registry.registerCommand(command(QStringLiteral("cmd.watermark"), QStringLiteral("添加水印(&W)..."), QString()));
        registry.registerCommand(command(QStringLiteral("cmd.flip"), QStringLiteral("垂直翻转"), QString()));
        KeybindingsStore store(&cfg, &registry, &bus);
        store.storeDefaultsSnapshot(QStringLiteral("2.0.0"));
        store.setOverride(QStringLiteral("cmd.watermark"), QStringLiteral("Ctrl+Alt+K"));
        store.setOverride(QStringLiteral("cmd.flip"), QStringLiteral("Ctrl+Alt+V"));
        registry.registerCommand(command(QStringLiteral("cmd.keys"), QStringLiteral("快捷键管理器(&K)..."), QStringLiteral("Ctrl+Alt+K")));
        registry.registerCommand(command(QStringLiteral("cmd.convert"), QStringLiteral("格式转换"), QStringLiteral("Ctrl+Alt+V")));
        const auto conflicts = store.defaultsConflicts();
        QCOMPARE(conflicts.size(), 2);

        ShortcutUpdateDialog dlg(conflicts, &store, &registry, QStringLiteral("2.1.0"),
                                 QStringLiteral("shortcuts-2.0.0.bak"));
        QVERIFY(dlg.findChild<QWidget*>(QStringLiteral("shortcutConflict0")));
        QVERIFY(dlg.findChild<QWidget*>(QStringLiteral("shortcutConflict1")));
        QVERIFY(!dlg.useNewDefault(0) && !dlg.useNewDefault(1));   // 默认保留用户的
        bool mentionsTitle = false;
        for (auto* label : dlg.findChildren<QLabel*>())
            mentionsTitle = mentionsTitle || label->text().contains(QStringLiteral("「快捷键管理器」"));
        QVERIFY(mentionsTitle);   // 标题去掉了助记符和省略号

        const int keys = conflicts.at(0).commandId == QStringLiteral("cmd.keys") ? 0 : 1;
        dlg.setUseNewDefault(keys, true);
        dlg.applyChoices();
        QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.keys")), QStringLiteral("Ctrl+Alt+K"));
        QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.watermark")), QString());
        QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.convert")), QString());   // 保留:新命令没有快捷键
        QCOMPARE(store.effectiveShortcut(QStringLiteral("cmd.flip")), QStringLiteral("Ctrl+Alt+V"));

        ShortcutUpdateDialog again(conflicts, &store, &registry, QStringLiteral("2.1.0"), QStringLiteral("x.bak"));
        again.findChild<QPushButton*>(QStringLiteral("shortcutUpdateAllNew"))->click();
        QVERIFY(again.useNewDefault(0) && again.useNewDefault(1));
        QCOMPARE(again.result(), int(QDialog::Accepted));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ShortcutUpdateDialog, ShortcutUpdateDialogTest)
#include "ShortcutUpdateDialogTest.moc"
