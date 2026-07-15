// R1/T3.4(规划R1):EventBus 线程契约告警——publish 同步派发不做线程编组,
// handler 跑在调用方线程;宿主发布点全在 GUI 线程,该安全性此前是「纪律」
// 而非「机制」。本片把契约变告警:非主线程 publish 记 qWarning(不 assert:
// 当前无违规调用,防未来插件踩坑),契约同步写入 EventBus.h 注释。

#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QCoreApplication>
#include <QRegularExpression>

#include <atomic>
#include <stdexcept>
#include <thread>

class EventBusThreadTest : public QObject {
    Q_OBJECT
private slots:
    // 主线程 publish:无告警(ignoreMessage 未消费会导致后续用例误配,
    // 故用「不期待告警 + handler 正常执行」双断言)。
    void mainThreadPublishIsSilent() {
        janus::plugin::EventBus bus;
        int hits = 0;
        bus.subscribe(QStringLiteral("t.main"), [&](const QVariantMap&) { ++hits; });
        bus.publish(QStringLiteral("t.main"), {});
        QCOMPARE(hits, 1);
    }

    // 非主线程 publish:告警一次,handler 仍在调用方线程执行(行为不变,
    // 只加可见性)。
    void workerThreadPublishWarns() {
        janus::plugin::EventBus bus;
        std::atomic<int> hits{0};
        bus.subscribe(QStringLiteral("t.worker"), [&](const QVariantMap&) { ++hits; });

        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression(QStringLiteral("EventBus::publish.*non-main")));
        std::thread th([&bus] { bus.publish(QStringLiteral("t.worker"), {}); });
        th.join();
        QCOMPARE(hits.load(), 1);
    }

    // 审查 H4 片3:一个订阅者回调抛异常被隔离——不中断对其余订阅者的派发、不穿透
    // publish 逃入调用方(宿主线程→terminate)。抛异常者前后的订阅者均执行。
    void publishIsolatesHandlerException() {
        janus::plugin::EventBus bus;
        int before = 0, after = 0;
        bus.subscribe(QStringLiteral("t.iso"), [&](const QVariantMap&) { ++before; });
        bus.subscribe(QStringLiteral("t.iso"),
                      [](const QVariantMap&) { throw std::runtime_error("handler boom"); });
        bus.subscribe(QStringLiteral("t.iso"), [&](const QVariantMap&) { ++after; });
        bus.publish(QStringLiteral("t.iso"), {});   // 不崩、不穿透
        QCOMPARE(before, 1);
        QCOMPARE(after, 1);   // 抛异常订阅者后的仍执行(派发未被中断)
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    EventBusThreadTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "EventBusThreadTest.moc"
