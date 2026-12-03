// P08 切片 1（内核接线）：命令 QAction 的快捷键可被配置覆盖与总线事件改写。
// - 创建动作时优先读 keybindings/overrides/<command-id> 配置；
// - 订阅 keybindings.changed {id, shortcut}，运行时改写既有动作快捷键；
// - 改写后新键触发命令、旧键失效。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QVariantMap>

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

}  // namespace

class KeybindingsCoreTest : public QObject {
    Q_OBJECT
private slots:
    void overrideAppliesAndBusEventRebinds();
    void emptyOverridePersistsUnbindAcrossStartup();
};

void KeybindingsCoreTest::overrideAppliesAndBusEventRebinds() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("KeybindingsCore"));
    cfg.remove(QStringLiteral("keybindings"));
    const QString cmdId = QStringLiteral("com.janus.test.rebindable");
    // 启动前已有覆盖：注册命令声明 G，配置覆盖为 J。
    cfg.set(QStringLiteral("keybindings/overrides/") + cmdId, QStringLiteral("J"));
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    int fired = 0;
    plugin::Command cmd;
    cmd.id       = cmdId;
    cmd.title    = QStringLiteral("可重绑测试命令");
    cmd.anchor   = QStringLiteral("main_menu/plugins");
    cmd.shortcut = QStringLiteral("G");
    cmd.trigger  = [&fired]() { ++fired; };
    QVERIFY(ctx.commands()->registerCommand(cmd));

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findActionByText(&window, QStringLiteral("可重绑测试命令"))) != nullptr, 5000);

    // 配置覆盖生效：J 而非注册时声明的 G。
    QCOMPARE(act->shortcut(), QKeySequence(Qt::Key_J));
    QTest::keyClick(window.windowHandle(), Qt::Key_J);
    QTRY_COMPARE_WITH_TIMEOUT(fired, 1, 3000);
    QTest::keyClick(window.windowHandle(), Qt::Key_G);   // 声明键未生效
    QTest::qWait(100);
    QCOMPARE(fired, 1);

    // 运行时重绑：keybindings.changed → 动作换成 K，J 失效。
    QVariantMap payload;
    payload.insert(QStringLiteral("id"), cmdId);
    payload.insert(QStringLiteral("shortcut"), QStringLiteral("K"));
    ctx.eventBus()->publish(QStringLiteral("keybindings.changed"), payload);
    QTRY_COMPARE_WITH_TIMEOUT(act->shortcut(), QKeySequence(Qt::Key_K), 5000);

    QTest::keyClick(window.windowHandle(), Qt::Key_K);
    QTRY_COMPARE_WITH_TIMEOUT(fired, 2, 3000);
    QTest::keyClick(window.windowHandle(), Qt::Key_J);
    QTest::qWait(100);
    QCOMPARE(fired, 2);

    // 清空快捷键：空串移除绑定。
    payload.insert(QStringLiteral("shortcut"), QString());
    ctx.eventBus()->publish(QStringLiteral("keybindings.changed"), payload);
    QTRY_VERIFY_WITH_TIMEOUT(act->shortcut().isEmpty(), 5000);
}

// 回归（Codex review 质疑点）：用户解绑（空覆盖）后重启，声明键不得复活。
void KeybindingsCoreTest::emptyOverridePersistsUnbindAcrossStartup() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("KeybindingsCoreUnbind"));
    cfg.remove(QStringLiteral("keybindings"));
    const QString cmdId = QStringLiteral("com.janus.test.unbound");
    cfg.set(QStringLiteral("keybindings/overrides/") + cmdId, QString());   // 解绑覆盖
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    int fired = 0;
    plugin::Command cmd;
    cmd.id       = cmdId;
    cmd.title    = QStringLiteral("解绑持久化测试命令");
    cmd.anchor   = QStringLiteral("main_menu/plugins");
    cmd.shortcut = QStringLiteral("G");   // 声明键不得在解绑后复活
    cmd.trigger  = [&fired]() { ++fired; };
    QVERIFY(ctx.commands()->registerCommand(cmd));

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findActionByText(&window, QStringLiteral("解绑持久化测试命令"))) != nullptr, 5000);
    QVERIFY2(act->shortcut().isEmpty(), "空覆盖（解绑）重启后必须保持无快捷键");
    QTest::keyClick(window.windowHandle(), Qt::Key_G);
    QTest::qWait(100);
    QCOMPARE(fired, 0);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(KeybindingsCore) {
    QApplication app(argc, argv);
    KeybindingsCoreTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "KeybindingsCoreTest.moc"
