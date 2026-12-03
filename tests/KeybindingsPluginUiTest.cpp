// P08 / B10-08 快捷键管理器插件端到端：插件装载 → 插件菜单出现"快捷键管理器" →
// 对话框列出全部命令 → 双击收藏 toggle 那一行、在单元格里按 J → 主窗口动作快捷键
// 实时变更且配置落盘 → 冲突键被拒绝并提示,仍在录制;Esc 退出录制。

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
#include <QLabel>
#include <QMenu>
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
    auto* hint  = dlg->findChild<QLabel*>(QStringLiteral("keybindingsHint"));
    QVERIFY(table);
    QVERIFY(hint);
    const QString idleHint = hint->text();
    QVERIFY(!idleHint.isEmpty());
    const auto recordRow = [table](int row) {
        // 双击快捷键单元格开始录制(单元格里出现录制框,不再另有输入框)。
        const QRect cell = table->visualItemRect(table->item(row, 1));
        QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, cell.center());
        QTest::mouseDClick(table->viewport(), Qt::LeftButton, {}, cell.center());
    };
    const auto recording = [table](int row) {
        return table->item(row, 1)->data(Qt::UserRole + 2).isValid();
    };

    // 列出全部命令：至少收藏 toggle/panel 与管理器自身。
    const QString toggleId = QStringLiteral("com.janus.favorites.toggle");
    const QString panelId  = QStringLiteral("com.janus.favorites.panel");
    QVERIFY(table->rowCount() >= 3);
    const int toggleRow = rowOfCommand(table, toggleId);
    QVERIFY2(toggleRow >= 0, "表格缺少收藏 toggle 命令行");
    QVERIFY(rowOfCommand(table, QStringLiteral("com.janus.keybindings.manager")) >= 0);

    // 收藏 toggle（声明键 F）:双击后按 J,不冲突立即生效——动作实时换键 + 配置落盘。
    QCOMPARE(table->item(toggleRow, 1)->text(), QKeySequence(Qt::Key_F).toString(QKeySequence::NativeText));
    recordRow(toggleRow);
    QVERIFY(recording(toggleRow));
    QVERIFY(hint->text() != idleHint);   // 录制中换成 Esc / Backspace 的说明
    QTest::keyClick(table, Qt::Key_J);
    QAction* toggleAct = findActionByText(&window, QStringLiteral("收藏/取消收藏"));
    QVERIFY(toggleAct);
    QTRY_COMPARE_WITH_TIMEOUT(toggleAct->shortcut(), QKeySequence(Qt::Key_J), 5000);
    QCOMPARE(cfg.get(QStringLiteral("keybindings/overrides/") + toggleId, {}).toString(),
             QStringLiteral("J"));
    const int toggleRowAfter = rowOfCommand(table, toggleId);
    QVERIFY(!recording(toggleRowAfter));
    QCOMPARE(table->item(toggleRowAfter, 1)->text(), QKeySequence(Qt::Key_J).toString(QKeySequence::NativeText));
    QCOMPARE(hint->text(), idleHint);

    // 冲突：把收藏面板也录成 J → 不落盘、提示占用方,仍在录制;Esc 退出,面板动作保持原键。
    const int panelRow = rowOfCommand(table, panelId);
    QVERIFY(panelRow >= 0);
    recordRow(panelRow);
    QVERIFY(recording(panelRow));
    QTest::keyClick(table, Qt::Key_J);
    // B10-08:冲突提示写占用方的命令名(不再露命令 id)。
    QVERIFY2(hint->text().contains(QStringLiteral("收藏/取消收藏")), "冲突提示应指出占用方命令");
    QVERIFY(recording(panelRow));
    QCOMPARE(cfg.get(QStringLiteral("keybindings/overrides/") + panelId,
                     QStringLiteral("<none>")).toString(), QStringLiteral("<none>"));
    QTest::keyClick(table, Qt::Key_Escape);
    QVERIFY(!recording(panelRow));
    QVERIFY(dlg->isVisible());   // Esc 只退出录制,不关管理器
    QAction* panelAct = findActionByText(&window, QStringLiteral("收藏夹"));
    QVERIFY(panelAct);
    QCOMPARE(panelAct->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+B")));
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(KeybindingsPluginUi) {
    QApplication app(argc, argv);
    KeybindingsPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "KeybindingsPluginUiTest.moc"
