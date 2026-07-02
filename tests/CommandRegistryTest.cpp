// 命令注册表:注销通知(onCommandUnregistered)——UI 层据此清理菜单项。

#include "janus/plugin/CommandRegistry.h"

#include <QtTest>

using janus::plugin::Command;
using janus::plugin::CommandRegistry;

class CommandRegistryTest : public QObject {
    Q_OBJECT
private slots:
    void unregisterNotifiesWithCommandId();
    void unknownIdDoesNotNotify();
    void unregisteredCommandGoneFromAll();
};

void CommandRegistryTest::unregisterNotifiesWithCommandId() {
    CommandRegistry reg;
    QStringList removed;
    reg.onCommandUnregistered([&removed](const QString& id) { removed << id; });

    Command cmd;
    cmd.id      = QStringLiteral("com.janus.test.cmd");
    cmd.trigger = []() {};
    QVERIFY(reg.registerCommand(cmd));
    QVERIFY(reg.unregisterCommand(cmd.id));
    QCOMPARE(removed, QStringList{QStringLiteral("com.janus.test.cmd")});
}

void CommandRegistryTest::unknownIdDoesNotNotify() {
    CommandRegistry reg;
    int called = 0;
    reg.onCommandUnregistered([&called](const QString&) { ++called; });
    QVERIFY(!reg.unregisterCommand(QStringLiteral("no.such.cmd")));
    QCOMPARE(called, 0);
}

void CommandRegistryTest::unregisteredCommandGoneFromAll() {
    CommandRegistry reg;
    Command cmd;
    cmd.id      = QStringLiteral("com.janus.test.gone");
    cmd.trigger = []() {};
    QVERIFY(reg.registerCommand(cmd));
    QVERIFY(reg.unregisterCommand(cmd.id));
    QVERIFY(reg.all().isEmpty());
    QVERIFY(!reg.trigger(cmd.id));   // 注销后不可再触发
}

QTEST_MAIN(CommandRegistryTest)
#include "CommandRegistryTest.moc"
