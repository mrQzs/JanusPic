// 命令注册表:注销通知(onCommandUnregistered)——UI 层据此清理菜单项。

#include "janus/plugin/CommandRegistry.h"

#include <QtTest>

#include <stdexcept>
#include <utility>

using janus::plugin::Command;
using janus::plugin::CommandRegistry;

namespace {
// 复审片3 P3-2:带开关的可调用体——复制构造在开关武装时才抛。注册期(开关关)复制
// 成功入表;武装后 trigger 复制其 std::function target 才抛,验证 trigger 的复制在
// 异常边界内(正是 Codex 复现:注册成功后打开开关使复制构造抛异常)。
bool g_copyThrowArmed = false;
struct CondThrowOnCopy {
    CondThrowOnCopy() = default;
    CondThrowOnCopy(const CondThrowOnCopy&) {
        if (g_copyThrowArmed) throw std::runtime_error("copy boom");
    }
    CondThrowOnCopy(CondThrowOnCopy&&) noexcept = default;
    void operator()() const {}
};
}  // namespace

class CommandRegistryTest : public QObject {
    Q_OBJECT
private slots:
    void unregisterNotifiesWithCommandId();
    void unknownIdDoesNotNotify();
    void unregisteredCommandGoneFromAll();
    void triggerIsolatesCallbackException();
    void triggerIsolatesCallableCopyException();
    void registerNotifyIsolatesListenerException();
    void unregisterNotifyIsolatesListenerException();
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

// 审查 H4 片3:命令回调(第三方插件代码)抛异常被隔离——trigger 正常返回、不穿透
// 逃入宿主事件循环、不崩;注册表未被破坏,后续命令仍可触发。
void CommandRegistryTest::triggerIsolatesCallbackException() {
    CommandRegistry reg;
    Command bad;
    bad.id      = QStringLiteral("com.janus.test.throwing");
    bad.trigger = [] { throw std::runtime_error("boom"); };
    QVERIFY(reg.registerCommand(bad));
    QVERIFY(reg.trigger(bad.id));   // 回调抛异常被隔离,命令确已派发→true,不崩

    int ran = 0;
    Command good;
    good.id      = QStringLiteral("com.janus.test.good");
    good.trigger = [&ran] { ++ran; };
    QVERIFY(reg.registerCommand(good));
    QVERIFY(reg.trigger(good.id));
    QCOMPARE(ran, 1);   // 注册表未被破坏
}

// 复审片3 P3-2:trigger 复制命令回调(std::function target)时抛异常被隔离——不从
// trigger 穿透逃入宿主事件循环。move 入表避免注册期复制;trigger 内复制才触发抛出。
void CommandRegistryTest::triggerIsolatesCallableCopyException() {
    CommandRegistry reg;
    Command cmd;
    cmd.id      = QStringLiteral("com.janus.test.copythrow");
    cmd.trigger = CondThrowOnCopy{};
    g_copyThrowArmed = false;
    QVERIFY(reg.registerCommand(cmd));   // 开关关:注册期复制成功入表
    g_copyThrowArmed = true;             // 武装:此后复制该回调即抛
    // trigger 复制注册表内的回调副本→抛异常→被 trigger 的复制异常边界隔离,不崩。
    QVERIFY(reg.trigger(QStringLiteral("com.janus.test.copythrow")));
    g_copyThrowArmed = false;            // 复位,避免影响后续用例/析构
}

// 审查 H2 片2:onCommandRegistered 监听器抛异常被隔离——registerCommand 仍正常返回
// true、命令入表(否则调用它的作用域上下文漏记账→回滚落空 UAF)。
void CommandRegistryTest::registerNotifyIsolatesListenerException() {
    CommandRegistry reg;
    reg.onCommandRegistered([](const Command&) { throw std::runtime_error("listener boom"); });
    Command cmd;
    cmd.id      = QStringLiteral("com.janus.test.cmd");
    cmd.trigger = [] {};
    QVERIFY(reg.registerCommand(cmd));
    QCOMPARE(reg.all().size(), 1);
}

// 审查 H2 片2:onCommandUnregistered 监听器抛异常被隔离——注销仍成功(回滚经此注销,
// 监听器抛出不得中断后续项)。
void CommandRegistryTest::unregisterNotifyIsolatesListenerException() {
    CommandRegistry reg;
    Command cmd;
    cmd.id      = QStringLiteral("com.janus.test.cmd");
    cmd.trigger = [] {};
    QVERIFY(reg.registerCommand(cmd));
    reg.onCommandUnregistered([](const QString&) { throw std::runtime_error("boom"); });
    QVERIFY(reg.unregisterCommand(cmd.id));
    QVERIFY(reg.all().isEmpty());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(CommandRegistry, CommandRegistryTest)
#include "CommandRegistryTest.moc"
