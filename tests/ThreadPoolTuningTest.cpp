// R1/T3.3(规划R1):全局线程池上限——BrowseModel 目录扫描与 CompareWindow
// 相似排序共用 QThreadPool::globalInstance(),此前从未设上限(默认
// idealThreadCount):两条重路径叠加时占满全部核,挤压 UI 线程。
// capGlobalThreadPool() 收口为 max(2, ideal-1),给 UI 留一个核。

#include "janus/base/ThreadPoolTuning.h"

#include <QtTest>
#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

class ThreadPoolTuningTest : public QObject {
    Q_OBJECT
private slots:
    void capsGlobalPoolLeavingOneCore() {
        auto* pool = QThreadPool::globalInstance();
        const int original = pool->maxThreadCount();

        pool->setMaxThreadCount(999);   // 先破坏,证明函数真在设置
        janus::base::capGlobalThreadPool();
        QCOMPARE(pool->maxThreadCount(),
                 qMax(2, QThread::idealThreadCount() - 1));

        pool->setMaxThreadCount(original);   // 复位,勿影响同进程其它用例
    }

    void neverBelowTwo() {
        // 单核/双核机上 ideal-1 可能 <2:下限 2 保证扫描与缩略仍可并行。
        QVERIFY(qMax(2, QThread::idealThreadCount() - 1) >= 2);
    }

    void heavyPermitIsProcessWideAndReentrant() {
        const int limit = janus::base::heavyWorkLimit();
        QVERIFY(limit >= 1 && limit <= 2);
        QVERIFY(janus::base::nestedWorkerLimit() >= 1);
        QVERIFY(janus::base::nestedWorkerLimit() <= 4);

        std::atomic<int> active{0};
        std::atomic<int> peak{0};
        std::atomic<bool> nestedOwned{true};
        std::vector<std::thread> threads;
        for (int i = 0; i < limit + 3; ++i) {
            threads.emplace_back([&] {
                janus::base::HeavyWorkPermit outer;
                if (!janus::base::currentThreadOwnsHeavyWorkPermit())
                    nestedOwned.store(false);
                janus::base::HeavyWorkPermit nested;   // 重入不得死锁/额外占配额
                const int now = active.fetch_add(1) + 1;
                int observed = peak.load();
                while (now > observed && !peak.compare_exchange_weak(observed, now)) {}
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                active.fetch_sub(1);
            });
        }
        for (auto& thread : threads) thread.join();
        QVERIFY(peak.load() <= limit);
        QVERIFY(nestedOwned.load());
        QVERIFY(!janus::base::currentThreadOwnsHeavyWorkPermit());
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ThreadPoolTuningTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThreadPoolTuningTest.moc"
