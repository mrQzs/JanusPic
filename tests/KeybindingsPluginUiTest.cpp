// P08 快捷键管理器插件端到端：插件装载 → 插件菜单出现"快捷键管理器" →
// 对话框列出全部命令 → 选中收藏 toggle 改键为 J 并应用 → 主窗口动作快捷键
// 实时变更且配置落盘 → 冲突键被拒绝并提示。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/PluginManager.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>

using namespace janus;

namespace {

QAction* findActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        const auto actions = menu->actions();
        for (QAction* action : actions) {
            if (action->text().contains(fragment)) return action;
        }
    }
    return nullptr;
}

int rowOfCommand(QTableWidget* table, const QString& id) {
    for (int r = 0; r < table->rowCount(); ++r) {
        auto* item = table->item(r, 0);
        if (item && item->data(Qt::UserRole).toString() == id) return r;
    }
    return -1;
}

}  // namespace

class KeybindingsPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void managerRebindsAndDetectsConflicts();
};

void KeybindingsPluginUiTest::managerRebindsAndDetectsConflicts() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("KeybindingsPluginUi"));
    cfg.remove(QStringLiteral("keybindings"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.keybindings"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "keybindings 插件未激活");

    QAction* managerAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (managerAct = findActionByText(&window, QStringLiteral("快捷键管理器"))) != nullptr, 5000);
    managerAct->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("keybindingsDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* table = dlg->findChild<QTableWidget*>(QStringLiteral("keybindingsTable"));
    auto* edit  = dlg->findChild<QKeySequenceEdit*>(QStringLiteral("keybindingsEdit"));
    auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("keybindingsApply"));
    auto* conflict = dlg->findChild<QLabel*>(QStringLiteral("keybindingsConflictLabel"));
    QVERIFY(table);
    QVERIFY(edit);
    QVERIFY(apply);
    QVERIFY(conflict);

    // 列出全部命令：至少收藏 toggle/panel 与管理器自身。
    const QString toggleId = QStringLiteral("com.janus.favorites.toggle");
    const QString panelId  = QStringLiteral("com.janus.favorites.panel");
    QVERIFY(table->rowCount() >= 3);
    const int toggleRow = rowOfCommand(table, toggleId);
    QVERIFY2(toggleRow >= 0, "表格缺少收藏 toggle 命令行");
    QVERIFY(rowOfCommand(table, QStringLiteral("com.janus.keybindings.manager")) >= 0);

    // 选中收藏 toggle（声明键 F），改为 J 应用：动作实时换键 + 配置落盘。
    table->setCurrentCell(toggleRow, 0);
    QCOMPARE(edit->keySequence(), QKeySequence(Qt::Key_F));   // 选中即载入当前生效键
    edit->setKeySequence(QKeySequence(Qt::Key_J));
    apply->click();
    QAction* toggleAct = findActionByText(&window, QStringLiteral("收藏/取消收藏"));
    QVERIFY(toggleAct);
    QTRY_COMPARE_WITH_TIMEOUT(toggleAct->shortcut(), QKeySequence(Qt::Key_J), 5000);
    QCOMPARE(cfg.get(QStringLiteral("keybindings/overrides/") + toggleId, {}).toString(),
             QStringLiteral("J"));
    QVERIFY(conflict->text().isEmpty());

    // 冲突：把收藏面板也改成 J → 拒绝应用并提示，面板动作保持原键。
    const int panelRow = rowOfCommand(table, panelId);
    QVERIFY(panelRow >= 0);
    table->setCurrentCell(panelRow, 0);
    edit->setKeySequence(QKeySequence(Qt::Key_J));
    apply->click();
    QTRY_VERIFY_WITH_TIMEOUT(!conflict->text().isEmpty(), 3000);
    // B10-08:冲突提示写占用方的命令名(不再露命令 id)。
    QVERIFY2(conflict->text().contains(QStringLiteral("收藏/取消收藏")), "冲突提示应指出占用方命令");
    QCOMPARE(cfg.get(QStringLiteral("keybindings/overrides/") + panelId,
                     QStringLiteral("<none>")).toString(), QStringLiteral("<none>"));
    QAction* panelAct = findActionByText(&window, QStringLiteral("收藏夹"));
    QVERIFY(panelAct);
    QCOMPARE(panelAct->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+B")));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    KeybindingsPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "KeybindingsPluginUiTest.moc"
