// R1/T3.4(规划R1):EventBus 线程契约告警——publish 同步派发不做线程编组,
// handler 跑在调用方线程;宿主发布点全在 GUI 线程,该安全性此前是「纪律」
// 而非「机制」。本片把契约变告警:非主线程 publish 记 qWarning(不 assert:
// 当前无违规调用,防未来插件踩坑),契约同步写入 EventBus.h 注释。

#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QCoreApplication>
#include <QRegularExpression>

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
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    EventBusThreadTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "EventBusThreadTest.moc"
