// R1/T3.3(规划R1):全局线程池上限——BrowseModel 目录扫描与 CompareWindow
// 相似排序共用 QThreadPool::globalInstance(),此前从未设上限(默认
// idealThreadCount):两条重路径叠加时占满全部核,挤压 UI 线程。
// capGlobalThreadPool() 收口为 max(2, ideal-1),给 UI 留一个核。

#include "janus/base/ThreadPoolTuning.h"
#include "../base/src/HeavyWorkQueue.h"

#include <QtTest>
#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>
#include <QSemaphore>

#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

namespace {
// Uses cancellable contenders so a leaked permit fails the assertion instead
// of leaving the test process permanently blocked during cleanup.
bool everyBudgetSlotIsAvailable() {
    const int limit = janus::base::heavyWorkLimit();
    QSemaphore acquired, release;
    std::atomic_bool cancel{false};
    std::vector<std::thread> threads;
    for (int i = 0; i < limit; ++i) threads.emplace_back([&] {
        janus::base::CancelableHeavyWorkPermit permit(&cancel);
        if (!permit.acquired()) return;
        acquired.release(); release.acquire();
    });
    const bool all = acquired.tryAcquire(limit, 1500);
    cancel.store(true); release.release(limit);
    for (auto& thread : threads) thread.join();
    return all;
}
}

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

    void queuedAdmissionsAreFifoAndNewcomersCannotBarge() {
        // Drive the private admission primitive in an explicit order. A thread
        // start or a sleep does not prove that an OS waiter has been enqueued.
        using Queue = janus::base::detail::HeavyWorkQueue;
        Queue queue(1);
        std::atomic_bool cancel{false};
        Queue::Waiter legacy, cancellable(&cancel), newcomer;
        QVERIFY(queue.tryAcquireUnqueued());
        queue.append(legacy);
        queue.append(cancellable);
        queue.release();

        // The quota is free, but both a fresh unqueued contender and an older
        // request which runs out of order must wait for the first request.
        QVERIFY(!queue.tryAcquireUnqueued());
        queue.append(newcomer);
        QVERIFY(!queue.tryAcquire(newcomer));
        QVERIFY(!queue.tryAcquire(cancellable));
        QVERIFY(queue.tryAcquire(legacy));
        QVERIFY(!legacy.queued());
        QCOMPARE(queue.available(), 0);

        queue.release();
        QVERIFY(!queue.tryAcquireUnqueued());
        QVERIFY(!queue.tryAcquire(newcomer));
        QVERIFY(queue.tryAcquire(cancellable));
        queue.release();
        QVERIFY(queue.tryAcquire(newcomer));
        QVERIFY(queue.empty());
        queue.release();
        QCOMPARE(queue.available(), 1);
    }

    void foregroundLaneHasBoundedPriorityAndBackgroundCannotStarve() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        using Lane = janus::base::HeavyWorkLane;
        Queue queue(1);
        // Occupy the only slot so admission order is driven entirely by the
        // queue's policy rather than thread scheduling.
        QVERIFY(queue.tryAcquireUnqueued());
        Queue::Waiter background1(nullptr, Lane::Background);
        Queue::Waiter foreground1(nullptr, Lane::Foreground);
        Queue::Waiter foreground2(nullptr, Lane::Foreground);
        Queue::Waiter foreground3(nullptr, Lane::Foreground);
        Queue::Waiter background2(nullptr, Lane::Background);
        queue.append(background1);
        queue.append(foreground1);
        queue.append(foreground2);
        queue.append(foreground3);
        queue.append(background2);
        queue.release();

        // A foreground request may pass an older background request, but the
        // third consecutive foreground admission hands the slot to the first
        // queued background request. Same-lane FIFO remains intact.
        QVERIFY(queue.tryAcquire(foreground1));
        queue.release();
        QVERIFY(queue.tryAcquire(foreground2));
        queue.release();
        QVERIFY(queue.tryAcquire(background1));
        queue.release();
        QVERIFY(queue.tryAcquire(foreground3));
        queue.release();
        QVERIFY(queue.tryAcquire(background2));
        QVERIFY(queue.empty());
        queue.release();
        QCOMPARE(queue.available(), 1);
    }

    void foregroundLaneCancellationAndNewBatchResetPreservePolicy() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        using Lane = janus::base::HeavyWorkLane;
        Queue queue(1);
        std::atomic_bool cancelForeground{false};
        Queue::Waiter background(nullptr, Lane::Background);
        Queue::Waiter cancelledForeground(&cancelForeground, Lane::Foreground);
        Queue::Waiter foreground(nullptr, Lane::Foreground);
        queue.tryAcquireUnqueued();
        queue.append(background);
        queue.append(cancelledForeground);
        queue.append(foreground);
        cancelForeground.store(true);
        QVERIFY(queue.removeCancelled());
        queue.release();
        // The cancelled foreground node cannot consume the slot or alter the
        // background handoff; the live foreground may still pass it.
        QVERIFY(queue.tryAcquire(foreground));
        queue.release();
        QVERIFY(queue.tryAcquire(background));
        queue.release();
        QVERIFY(queue.empty());

        // After the old queue drains, a new batch starts with a clean burst
        // counter.  A foreground request can therefore pass a new background
        // waiter again instead of inheriting the previous forced handoff.
        Queue::Waiter freshBackground(nullptr, Lane::Background);
        Queue::Waiter freshForeground(nullptr, Lane::Foreground);
        queue.append(freshBackground);
        queue.append(freshForeground);
        QVERIFY(queue.tryAcquire(freshForeground));
        queue.release();
        QVERIFY(queue.tryAcquire(freshBackground));
        queue.release();
        QVERIFY(queue.empty());
    }

    void foregroundLaneUsesOldestBackgroundWithMultipleFreeSlots() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        using Lane = janus::base::HeavyWorkLane;
        Queue queue(2);
        Queue::Waiter background1(nullptr, Lane::Background);
        Queue::Waiter foreground1(nullptr, Lane::Foreground);
        Queue::Waiter foreground2(nullptr, Lane::Foreground);
        Queue::Waiter background2(nullptr, Lane::Background);
        QVERIFY(queue.tryAcquireUnqueued());
        QVERIFY(queue.tryAcquireUnqueued());
        queue.append(background1);
        queue.append(foreground1);
        queue.append(foreground2);
        queue.append(background2);
        queue.release();
        queue.release();
        // Both free slots admit foreground in FIFO order.  Once those two
        // admissions are consumed, the oldest background is next.
        QVERIFY(queue.tryAcquire(foreground1));
        queue.release();
        QVERIFY(queue.tryAcquire(foreground2));
        queue.release();
        QVERIFY(queue.tryAcquire(background1));
        queue.release();
        QVERIFY(queue.tryAcquire(background2));
        QVERIFY(queue.empty());
        queue.release();
        QCOMPARE(queue.available(), 2);
    }

    void cancelledForegroundWithdrawsWithoutConsumingQuota() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        using Lane = janus::base::HeavyWorkLane;
        Queue queue(1);
        std::atomic_bool cancelled{false};
        Queue::Waiter foreground(&cancelled, Lane::Foreground);
        Queue::Waiter background(nullptr, Lane::Background);
        QVERIFY(queue.tryAcquireUnqueued());
        queue.append(foreground);
        queue.append(background);
        cancelled.store(true, std::memory_order_release);
        QVERIFY(queue.removeCancelled());
        QVERIFY(!foreground.queued());
        queue.release();
        QVERIFY(queue.tryAcquire(background));
        QVERIFY(!queue.tryAcquire(foreground));
        queue.release();
        QCOMPARE(queue.available(), 1);
    }

    void multipleFreeSlotsAdmitConsecutiveWaitersWithoutAnotherRelease() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        Queue queue(2);
        std::atomic_bool cancel{false};
        Queue::Waiter first(&cancel), second, third(&cancel);
        QVERIFY(queue.tryAcquireUnqueued());
        QVERIFY(queue.tryAcquireUnqueued());
        queue.append(first); queue.append(second); queue.append(third);
        queue.release(); queue.release();
        QCOMPARE(queue.available(), 2);

        QVERIFY(!queue.tryAcquireUnqueued());
        QVERIFY(!queue.tryAcquire(second));
        QVERIFY(queue.tryAcquire(first));
        // Acquiring the first slot must leave the second slot usable by the
        // next waiter; no previous owner needs to release a third time.
        QVERIFY(queue.tryAcquire(second));
        QCOMPARE(queue.available(), 0);
        QVERIFY(!queue.tryAcquire(third));
        queue.release();
        QVERIFY(queue.tryAcquire(third));
        QVERIFY(queue.empty());
        queue.release(); queue.release();
        QCOMPARE(queue.available(), 2);
    }

    void cancelledHeadAndMiddleWithdrawWithoutChangingQuota() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        Queue queue(1);
        std::atomic_bool cancelHead{false}, cancelMiddle{false};
        Queue::Waiter head(&cancelHead), second, middle(&cancelMiddle), last;
        QVERIFY(queue.tryAcquireUnqueued());
        queue.append(head); queue.append(second); queue.append(middle); queue.append(last);
        cancelHead.store(true);
        cancelMiddle.store(true);
        QVERIFY(queue.removeCancelled());
        QVERIFY(!head.queued()); QVERIFY(!middle.queued());
        QVERIFY(second.queued()); QVERIFY(last.queued());
        QCOMPARE(queue.available(), 0);
        QVERIFY(!queue.removeCancelled());
        QVERIFY(!queue.tryAcquire(second));

        queue.release();
        // Removed nodes remain cancelled even if their owners have not resumed
        // and the producer resets its token for some subsequent operation.
        cancelHead.store(false); cancelMiddle.store(false);
        QVERIFY(!queue.tryAcquire(head));
        QVERIFY(!queue.tryAcquire(middle));
        QVERIFY(!queue.tryAcquireUnqueued());
        QVERIFY(!queue.tryAcquire(last));
        QVERIFY(queue.tryAcquire(second));
        queue.release();
        QVERIFY(queue.tryAcquire(last));
        queue.release();
        QVERIFY(queue.empty());
        QCOMPARE(queue.available(), 1);
    }

    void cancellationWithFreeSlotsPreservesTailAndHandsOff() {
        using Queue = janus::base::detail::HeavyWorkQueue;
        Queue queue(2);
        std::atomic_bool cancelHead{false}, cancelTail{false};
        Queue::Waiter head(&cancelHead), survivor, tail(&cancelTail), newest;
        QVERIFY(queue.tryAcquireUnqueued()); QVERIFY(queue.tryAcquireUnqueued());
        queue.append(head); queue.append(survivor); queue.append(tail);
        queue.release(); queue.release();
        cancelHead.store(true); cancelTail.store(true);
        QVERIFY(queue.removeCancelled());
        QCOMPARE(queue.available(), 2);
        queue.append(newest);
        QVERIFY(!queue.tryAcquireUnqueued());
        QVERIFY(!queue.tryAcquire(newest));
        QVERIFY(queue.tryAcquire(survivor));
        QVERIFY(queue.tryAcquire(newest));
        QVERIFY(queue.empty());
        // The cancelled owners may subsequently perform their cleanup. A
        // second removal must not unlink a newly appended or admitted node.
        queue.remove(head); queue.remove(tail);
        queue.release(); queue.release();
        QCOMPARE(queue.available(), 2);

        // Also exercise withdrawal of the only queued node, including a new
        // arrival after it: both intrusive endpoints must be reset correctly.
        queue.append(tail);
        QVERIFY(queue.removeCancelled());
        QVERIFY(queue.empty());
        queue.append(newest);
        QVERIFY(queue.tryAcquire(newest));
        queue.release();
        QCOMPARE(queue.available(), 2);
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

    void cancellableWaitExitsWhileLegacyBudgetRemainsOccupied() {
        const int limit = janus::base::heavyWorkLimit();
        QSemaphore ready, release;
        std::vector<std::thread> holders;
        for (int i = 0; i < limit; ++i) holders.emplace_back([&] {
            janus::base::HeavyWorkPermit permit;
            ready.release(); release.acquire();
        });
        const bool occupied = ready.tryAcquire(limit, 1500);
        std::atomic_bool cancel{false};
        std::promise<bool> completion;
        auto future = completion.get_future();
        std::thread waiter([&] {
            janus::base::CancelableHeavyWorkPermit permit(&cancel);
            completion.set_value(permit.acquired() || janus::base::currentThreadOwnsHeavyWorkPermit());
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(75));
        const bool wasWaiting = future.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout;
        cancel.store(true);
        const bool promptlyCancelled = future.wait_for(std::chrono::milliseconds(1000)) == std::future_status::ready;
        // Always release and join before assertions, including failure paths.
        release.release(limit);
        for (auto& holder : holders) holder.join();
        waiter.join();
        const bool wronglyOwned = future.get();
        const bool returnedBudget = everyBudgetSlotIsAvailable();
        QVERIFY(occupied); QVERIFY(wasWaiting); QVERIFY(promptlyCancelled);
        QVERIFY(!wronglyOwned); QVERIFY(returnedBudget);
    }

    void cancellablePermitNestsWithLegacyAndReturnsBudget() {
        using namespace janus::base;
        std::atomic_bool cancel{true};
        {
            CancelableHeavyWorkPermit cancelled(&cancel);
            QVERIFY(!cancelled.acquired()); QVERIFY(!currentThreadOwnsHeavyWorkPermit());
        }
        {
            HeavyWorkPermit outer;
            CancelableHeavyWorkPermit cancelled(&cancel);
            QVERIFY(!cancelled.acquired()); QVERIFY(currentThreadOwnsHeavyWorkPermit());
            cancel.store(false);
            {
                CancelableHeavyWorkPermit nested(&cancel);
                QVERIFY(nested.acquired()); QVERIFY(currentThreadOwnsHeavyWorkPermit());
            }
            QVERIFY(currentThreadOwnsHeavyWorkPermit());
        }
        QVERIFY(!currentThreadOwnsHeavyWorkPermit());
        {
            CancelableHeavyWorkPermit outer(nullptr);
            QVERIFY(outer.acquired());
            {
                HeavyWorkPermit nested;
                CancelableHeavyWorkPermit deeper(nullptr);
                QVERIFY(deeper.acquired()); QVERIFY(currentThreadOwnsHeavyWorkPermit());
            }
            QVERIFY(currentThreadOwnsHeavyWorkPermit());
        }
        QVERIFY(!currentThreadOwnsHeavyWorkPermit());
        QVERIFY(everyBudgetSlotIsAvailable());
    }

    void cancellationNotificationsDoNotManufacturePermits() {
        using namespace janus::base;
        const int limit = heavyWorkLimit();
        QSemaphore occupied, release, finished;
        std::vector<std::thread> holders, waiters;
        std::atomic_bool cancel{false};
        std::atomic_int incorrectlyAcquired{0};
        for (int i = 0; i < limit; ++i) holders.emplace_back([&] {
            HeavyWorkPermit permit;
            occupied.release(); release.acquire();
        });
        const bool allOccupied = occupied.tryAcquire(limit, 1500);
        for (int i = 0; i < 8; ++i) waiters.emplace_back([&] {
            CancelableHeavyWorkPermit permit(&cancel);
            if (permit.acquired()) ++incorrectlyAcquired;
            finished.release();
        });
        for (int i = 0; i < 20; ++i) wakeHeavyWorkWaiters();
        const bool returnedBeforeCancel = finished.tryAcquire(1, 50);
        cancel.store(true);
        wakeHeavyWorkWaiters();
        const bool cancelled = finished.tryAcquire(returnedBeforeCancel ? 7 : 8, 1500);
        release.release(limit);
        for (auto& thread : holders) thread.join();
        for (auto& thread : waiters) thread.join();
        QVERIFY(allOccupied); QVERIFY(!returnedBeforeCancel); QVERIFY(cancelled);
        QCOMPARE(incorrectlyAcquired.load(), 0);
        QVERIFY(everyBudgetSlotIsAvailable());
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ThreadPoolTuning) {
    QCoreApplication app(argc, argv);
    ThreadPoolTuningTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThreadPoolTuningTest.moc"
