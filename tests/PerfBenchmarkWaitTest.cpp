#include "PerfBenchmarkWait.h"
#include "DocumentSession.h"
#include "SuiteRunner.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"

#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QHash>
#include <QImage>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QtTest>

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>

using namespace janus;

namespace {

qint64 steadyNowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

bool waitAtomic(const std::atomic_bool& flag, int timeoutMs = 5000) {
    const qint64 deadlineNs = steadyNowNs() + qint64(timeoutMs) * 1000000;
    while (!flag.load(std::memory_order_acquire)) {
        if (steadyNowNs() >= deadlineNs)
            return false;
        std::this_thread::yield();
    }
    return true;
}

class MemoryConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

}  // namespace

class PerfBenchmarkWaitTest final : public QObject {
    Q_OBJECT

private slots:
    void rejectsInvalidBoundariesWithoutSpinning() {
        QVERIFY(!perf_wait::waitFor(std::function<bool()>{}, 100));
        QVERIFY(!perf_wait::waitFor([] { return true; }, std::function<bool()>{}, 100));
        QVERIFY(!perf_wait::waitFor([] { return false; }, -1));

        bool predicateCalled = false;
        QVERIFY(!perf_wait::waitFor([&] {
            predicateCalled = true;
            return true;
        }, -1));
        QVERIFY(!predicateCalled);

        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);
        QObject observer;
        int aboutToBlockCount = 0;
        QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &observer,
                         [&] { ++aboutToBlockCount; });

        int zeroTimeoutChecks = 0;
        QVERIFY(!perf_wait::waitFor([&] {
            ++zeroTimeoutChecks;
            return false;
        }, 0));
        QCOMPARE(aboutToBlockCount, 0);
        QCOMPARE(zeroTimeoutChecks, 2);

        QObject receiver;
        bool postedRan = false;
        QPointer<QObject> doomed = new QObject;
        QMetaObject::invokeMethod(&receiver, [&] {
            postedRan = true;
            if (doomed)
                doomed->deleteLater();
        }, Qt::QueuedConnection);
        QVERIFY(perf_wait::waitFor([&] { return postedRan; }, 0));
        QCOMPARE(aboutToBlockCount, 0);
        QVERIFY(postedRan);
        QVERIFY(doomed.isNull());
    }

    void alreadyReadyReturnsWithoutSpinningEventLoop() {
        QObject receiver;
        bool queuedRan = false;
        QMetaObject::invokeMethod(&receiver, [&] { queuedRan = true; }, Qt::QueuedConnection);

        QVERIFY(perf_wait::waitFor([] { return true; }, 1000));
        QVERIFY(!queuedRan);

        QCoreApplication::processEvents(QEventLoop::AllEvents);
        QVERIFY(queuedRan);
    }

    void crossThreadQueuedWakeupUsesSingleEventDispatcherBlock() {
        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);

        for (int trial = 0; trial < 5; ++trial) {
            QObject receiver;
            QObject observer;
            bool ready = false;
            int readyChecks = 0;
            int aboutToBlockCount = 0;
            std::atomic_bool mainAboutToBlock{false};

            QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &observer, [&] {
                ++aboutToBlockCount;
                mainAboutToBlock.store(true, std::memory_order_release);
            });

            std::thread worker([&] {
                if (waitAtomic(mainAboutToBlock)) {
                    QMetaObject::invokeMethod(&receiver, [&] { ready = true; },
                                              Qt::QueuedConnection);
                }
            });

            const bool ok = perf_wait::waitFor([&] {
                ++readyChecks;
                return ready;
            }, 5000);
            worker.join();

            QVERIFY(ok);
            // A polling sleep loop would never enter aboutToBlock (count == 0),
            // and a missed wakeup would block again or wait for the 5s deadline.
            QCOMPARE(aboutToBlockCount, 1);
            QVERIFY2(readyChecks <= 6,
                     qPrintable(QStringLiteral("unexpected spin checks=%1").arg(readyChecks)));
        }
    }

    void nonEventCompletionTailCompletesAfterFinalQueuedEvent() {
        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);

        // Case 1: Final Qt event flips canBlockForEvents from true to false,
        // while the worker thread finishes unwinding later without posting any Qt event.
        {
            QObject receiver;
            QObject observer;
            bool eventDelivered = false;
            int aboutToBlockCount = 0;
            std::atomic_bool mainAboutToBlock{false};
            std::atomic_bool mainObservedDelivery{false};
            std::atomic_bool workerUnwound{false};

            QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &observer, [&] {
                ++aboutToBlockCount;
                mainAboutToBlock.store(true, std::memory_order_release);
            });

            std::thread worker([&] {
                if (!waitAtomic(mainAboutToBlock))
                    return;
                QMetaObject::invokeMethod(&receiver, [&] { eventDelivered = true; },
                                          Qt::QueuedConnection);
                if (!waitAtomic(mainObservedDelivery))
                    return;
                workerUnwound.store(true, std::memory_order_release);
            });

            const bool ok = perf_wait::waitFor(
                [&] {
                    if (eventDelivered)
                        mainObservedDelivery.store(true, std::memory_order_release);
                    return eventDelivered && workerUnwound.load(std::memory_order_acquire);
                },
                [&] { return !eventDelivered; },
                5000);
            worker.join();

            QVERIFY(ok);
            // Blocked once while awaiting the queued delivery, then yielded
            // without ever re-entering WaitForMoreEvents after canBlock became false.
            QCOMPARE(aboutToBlockCount, 1);
        }

        // Case 2: canBlockForEvents transitions to false right inside aboutToBlock.
        {
            std::atomic_bool interruptedInAboutToBlock{false};
            std::atomic_bool ready{false};
            int canBlockCalls = 0;
            std::thread worker([&] {
                if (waitAtomic(interruptedInAboutToBlock))
                    ready.store(true, std::memory_order_release);
            });

            const bool ok = perf_wait::waitFor(
                [&] { return ready.load(std::memory_order_acquire); },
                [&] {
                    ++canBlockCalls;
                    if (canBlockCalls == 2)
                        interruptedInAboutToBlock.store(true, std::memory_order_release);
                    return canBlockCalls == 1;
                },
                5000);
            worker.join();
            QVERIFY(ok);
            QVERIFY(canBlockCalls >= 2);
        }
    }

    void nestedReEntrantWaitCompletesInnerBeforeOuter() {
        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);

        QObject receiver;
        bool outerReady = false;
        bool innerReady = false;
        bool innerResult = false;
        int innerChecks = 0;
        int outerOnlyAboutToBlockCount = 0;
        int innerAboutToBlockCount = 0;
        bool inInnerWait = false;
        std::atomic_bool outerEnteredWait{false};
        std::atomic_bool innerEnteredWait{false};
        QStringList sequence;
        std::thread outerWorker;
        std::thread innerWorker;

        QObject outerObserver;
        QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &outerObserver, [&] {
            if (!inInnerWait) {
                ++outerOnlyAboutToBlockCount;
                outerEnteredWait.store(true, std::memory_order_release);
            }
        });

        outerWorker = std::thread([&] {
            if (!waitAtomic(outerEnteredWait))
                return;
            QMetaObject::invokeMethod(&receiver, [&] {
                // Outer is now genuinely connected to dispatcher->aboutToBlock.
                // Flip outerReady true BEFORE entering inner waitFor to verify
                // outer's live aboutToBlock connection does not interrupt inner.
                outerReady = true;
                inInnerWait = true;
                sequence.append(QStringLiteral("inner-start"));

                QObject innerObserver;
                QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock,
                                 &innerObserver, [&] {
                                     ++innerAboutToBlockCount;
                                     innerEnteredWait.store(true, std::memory_order_release);
                                 });

                innerWorker = std::thread([&] {
                    if (waitAtomic(innerEnteredWait)) {
                        QMetaObject::invokeMethod(&receiver, [&] {
                            sequence.append(QStringLiteral("inner-ready"));
                            innerReady = true;
                        }, Qt::QueuedConnection);
                    }
                });
                innerResult = perf_wait::waitFor([&] {
                    ++innerChecks;
                    return innerReady;
                }, 5000);
                inInnerWait = false;
                sequence.append(QStringLiteral("inner-end"));
            }, Qt::QueuedConnection);
        });

        const bool outerResult = perf_wait::waitFor([&] { return outerReady; }, 5000);
        sequence.append(QStringLiteral("outer-end"));
        if (outerWorker.joinable())
            outerWorker.join();
        if (innerWorker.joinable())
            innerWorker.join();

        QVERIFY(innerResult);
        QVERIFY(outerResult);
        QCOMPARE(outerOnlyAboutToBlockCount, 1);
        QCOMPARE(innerAboutToBlockCount, 1);
        QCOMPARE(sequence, QStringList({QStringLiteral("inner-start"),
                                        QStringLiteral("inner-ready"),
                                        QStringLiteral("inner-end"),
                                        QStringLiteral("outer-end")}));
        QVERIFY2(innerChecks <= 6,
                 qPrintable(QStringLiteral("inner wait busy-spun (%1 checks)").arg(innerChecks)));
    }

    void nestedQEventLoopInsideWaitCallbackDoesNotBusySpin() {
        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);

        // Case 1: Timer callback dispatched directly inside WaitForMoreEvents
        // (test both <=20ms PreciseTimer and >20ms native WM_TIMER / GTimerSource).
        for (const int triggerMs : {5, 25}) {
            bool outerReady = false;
            bool innerCompleted = false;
            int innerAboutToBlockCount = 0;

            QTimer trigger;
            trigger.setSingleShot(true);
            QObject::connect(&trigger, &QTimer::timeout, &trigger, [&] {
                outerReady = true;
                QEventLoop innerLoop;
                QObject innerObserver;
                QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock,
                                 &innerObserver, [&] { ++innerAboutToBlockCount; });
                QTimer::singleShot(15, &innerLoop, [&] {
                    innerCompleted = true;
                    innerLoop.quit();
                });
                innerLoop.exec();
            });
            trigger.start(triggerMs);

            QVERIFY(perf_wait::waitFor([&] { return outerReady; }, 5000));
            QVERIFY(innerCompleted);
            QVERIFY2(innerAboutToBlockCount >= 1 && innerAboutToBlockCount <= 3,
                     qPrintable(QStringLiteral("nested QEventLoop inside %1ms timer callback spun %2 times")
                                    .arg(triggerMs)
                                    .arg(innerAboutToBlockCount)));
        }

        // Case 2: Cross-thread QueuedConnection callback (dispatched inside
        // WaitForMoreEvents on Glib/CoreFoundation, post-wakeup AllEvents on Win32/UNIX).
        {
            QObject receiver;
            QObject outerObserver;
            std::atomic_bool outerBlocked{false};
            bool outerReady = false;
            bool innerCompleted = false;
            int innerAboutToBlockCount = 0;

            QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &outerObserver,
                             [&] { outerBlocked.store(true, std::memory_order_release); });

            std::thread worker([&] {
                if (!waitAtomic(outerBlocked))
                    return;
                QMetaObject::invokeMethod(&receiver, [&] {
                    outerReady = true;
                    QEventLoop innerLoop;
                    QObject innerObserver;
                    QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock,
                                     &innerObserver, [&] { ++innerAboutToBlockCount; });
                    QTimer::singleShot(15, &innerLoop, [&] {
                        innerCompleted = true;
                        innerLoop.quit();
                    });
                    innerLoop.exec();
                }, Qt::QueuedConnection);
            });

            QVERIFY(perf_wait::waitFor([&] { return outerReady; }, 5000));
            worker.join();
            QVERIFY(innerCompleted);
            QVERIFY2(innerAboutToBlockCount >= 1 && innerAboutToBlockCount <= 3,
                     qPrintable(QStringLiteral("nested QEventLoop inside queued callback spun %1 times")
                                    .arg(innerAboutToBlockCount)));
        }
    }

    void interruptExitsLeaveDispatcherCleanForNextBlockingWait() {
        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);

        const auto verifyNextWaitForMoreEventsBlocksCleanly = [&](const char* phase) {
            QObject receiver;
            QObject observer;
            std::atomic_bool blocked{false};
            std::atomic_bool wokeFromWorker{false};
            int aboutToBlockCount = 0;

            QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &observer, [&] {
                ++aboutToBlockCount;
                blocked.store(true, std::memory_order_release);
            });

            std::thread worker([&] {
                if (waitAtomic(blocked, 1000)) {
                    wokeFromWorker.store(true, std::memory_order_release);
                    QMetaObject::invokeMethod(&receiver, [] {}, Qt::QueuedConnection);
                }
            });

            dispatcher->processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents);
            dispatcher->processEvents(QEventLoop::AllEvents);
            worker.join();

            QVERIFY2(aboutToBlockCount == 1 && wokeFromWorker.load(std::memory_order_acquire),
                     qPrintable(QStringLiteral("%1 left stale wakeup in dispatcher (aboutToBlockCount=%2)")
                                    .arg(QLatin1String(phase))
                                    .arg(aboutToBlockCount)));
        };

        // 1) Deadline timer exits (<=20ms PreciseTimer and >20ms CoarseTimer/WM_TIMER).
        QVERIFY(!perf_wait::waitFor([] { return false; }, 15));
        verifyNextWaitForMoreEventsBlocksCleanly("15ms timeout interrupt");
        QVERIFY(!perf_wait::waitFor([] { return false; }, 30));
        verifyNextWaitForMoreEventsBlocksCleanly("30ms timeout interrupt");

        // 2) aboutToBlock ready-flip interrupt exit (4th check runs inside aboutToBlock,
        // followed by while-condition and return checks -> 6 total).
        int readyCalls = 0;
        QVERIFY(perf_wait::waitFor([&] { return ++readyCalls >= 4; }, 500));
        QCOMPARE(readyCalls, 6);
        verifyNextWaitForMoreEventsBlocksCleanly("aboutToBlock ready interrupt");

        // 3) aboutToBlock canBlockForEvents->false interrupt exit.
        std::atomic_bool tailReady{false};
        std::atomic_bool sawCanBlockFalse{false};
        int canBlockCalls = 0;
        std::thread tailWorker([&] {
            if (waitAtomic(sawCanBlockFalse))
                tailReady.store(true, std::memory_order_release);
        });
        QVERIFY(perf_wait::waitFor(
            [&] { return tailReady.load(std::memory_order_acquire); },
            [&] {
                if (++canBlockCalls == 2)
                    sawCanBlockFalse.store(true, std::memory_order_release);
                return canBlockCalls == 1;
            },
            500));
        tailWorker.join();
        verifyNextWaitForMoreEventsBlocksCleanly("aboutToBlock canBlock->false interrupt");

        // 4) aboutToBlock exception interrupt exit.
        int throwCalls = 0;
        QVERIFY_THROWS_EXCEPTION(
            std::runtime_error,
            perf_wait::waitFor([&] {
                if (++throwCalls == 4)
                    throw std::runtime_error("boom in aboutToBlock");
                return false;
            }, 500));
        verifyNextWaitForMoreEventsBlocksCleanly("aboutToBlock exception interrupt");
    }

    void timeoutsFailClosedAfterMonotonicDeadline() {
        const qint64 blockStartNs = steadyNowNs();
        QVERIFY(!perf_wait::waitFor([] { return false; }, 30));
        const qint64 blockElapsedNs = steadyNowNs() - blockStartNs;
        QVERIFY2(blockElapsedNs >= 30LL * 1000000,
                 qPrintable(QStringLiteral("premature block timeout: %1 ns").arg(blockElapsedNs)));

        const qint64 yieldStartNs = steadyNowNs();
        QVERIFY(!perf_wait::waitFor([] { return false; }, [] { return false; }, 25));
        const qint64 yieldElapsedNs = steadyNowNs() - yieldStartNs;
        QVERIFY2(yieldElapsedNs >= 25LL * 1000000,
                 qPrintable(QStringLiteral("premature yield timeout: %1 ns").arg(yieldElapsedNs)));
    }

    void throwingPredicatesPropagateAcrossDispatcherAndLeaveCleanState() {
        // Throw from ready() inside QAbstractEventDispatcher::aboutToBlock (4th call:
        // 1st at entry, 2nd after non-blocking drain, 3rd on while condition, 4th in aboutToBlock).
        {
            int calls = 0;
            QVERIFY_THROWS_EXCEPTION(
                std::runtime_error,
                perf_wait::waitFor([&] {
                    if (++calls == 4)
                        throw std::runtime_error("ready threw inside aboutToBlock");
                    return false;
                }, 500));
            QCOMPARE(calls, 4);
        }

        // Throw from canBlockForEvents() inside aboutToBlock (2nd call: 1st in while, 2nd in aboutToBlock).
        {
            int calls = 0;
            QVERIFY_THROWS_EXCEPTION(
                std::runtime_error,
                perf_wait::waitFor(
                    [] { return false; },
                    [&] {
                        if (++calls == 2)
                            throw std::runtime_error("canBlock threw inside aboutToBlock");
                        return true;
                    },
                    500));
            QCOMPARE(calls, 2);
        }

        // Throw from canBlockForEvents() on outer loop check.
        QVERIFY_THROWS_EXCEPTION(
            std::invalid_argument,
            perf_wait::waitFor(
                [] { return false; },
                []() -> bool { throw std::invalid_argument("canBlock threw in loop"); },
                500));

        // Verify thread-local activeWaiter and dispatcher state remain usable afterwards.
        auto* dispatcher = QAbstractEventDispatcher::instance(QThread::currentThread());
        QVERIFY(dispatcher != nullptr);
        QObject receiver;
        QObject observer;
        std::atomic_bool mainBlocked{false};
        QObject::connect(dispatcher, &QAbstractEventDispatcher::aboutToBlock, &observer,
                         [&] { mainBlocked.store(true, std::memory_order_release); });
        bool recovered = false;
        std::thread worker([&] {
            if (waitAtomic(mainBlocked)) {
                QMetaObject::invokeMethod(&receiver, [&] { recovered = true; },
                                          Qt::QueuedConnection);
            }
        });
        QVERIFY(perf_wait::waitFor([&] { return recovered; }, 5000));
        worker.join();
    }

    void foreignNonQtThreadWithoutDispatcherSupportsWaitAndTimeout() {
        std::atomic_bool enteredAsyncWait{false};
        std::atomic_bool flag{false};
        bool zeroFalse = true;
        bool zeroTrue = false;
        bool timedOut = true;
        qint64 timeoutNs = 0;
        bool asyncCompleted = false;

        std::thread rawThread([&] {
            zeroFalse = perf_wait::waitFor([] { return false; }, 0);
            zeroTrue = perf_wait::waitFor([] { return true; }, 0);
            const qint64 t0 = steadyNowNs();
            timedOut = perf_wait::waitFor([] { return false; }, 20);
            timeoutNs = steadyNowNs() - t0;
            asyncCompleted = perf_wait::waitFor(
                [&] {
                    enteredAsyncWait.store(true, std::memory_order_release);
                    return flag.load(std::memory_order_acquire);
                },
                5000);
        });

        QVERIFY(waitAtomic(enteredAsyncWait));
        flag.store(true, std::memory_order_release);
        rawThread.join();

        QVERIFY(!zeroFalse);
        QVERIFY(zeroTrue);
        QVERIFY(!timedOut);
        QVERIFY(timeoutNs >= 20LL * 1000000);
        QVERIFY(asyncCompleted);
    }

    void realDocumentSessionOpenPrefetchAndDrainIntegration() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        QStringList files;
        for (int i = 0; i < 3; ++i) {
            QImage img(128, 96, QImage::Format_ARGB32);
            img.fill(qRgba(20 * i, 100 + 30 * i, 200 - 40 * i, 255));
            const QString filePath = tempDir.filePath(QStringLiteral("img-%1.png").arg(i));
            QVERIFY(img.save(filePath, "PNG"));
            files.append(filePath);
        }

        MemoryConfig config;
        core::CoreContext context(&base::Logger::instance(), &config);
        context.registerBuiltinImageSources();
        core::IDocumentSession* doc = context.document();
        auto* diag = static_cast<core::DocumentSession*>(doc);
        doc->setCacheBudget(64LL * 1024 * 1024, 32LL * 1024 * 1024);
        doc->setDecodeThreads(2);

        const auto drain = [&] {
            return perf_wait::waitFor(
                [diag] { return diag->idleForDiagnostics(); },
                [diag] {
                    return diag->queuedDecodesForTest() > 0
                        || diag->submittedDecodesForTest() > 0
                        || diag->verifyInFlightForTest() > 0;
                },
                5000);
        };
        const auto waitFrame = [&](const QString& target) {
            return perf_wait::waitFor(
                [doc, &target] {
                    return doc->currentPath() == target && !doc->currentImage().isNull();
                },
                5000);
        };

        // Cold open -> event-driven frame ready -> drain.
        QVERIFY(doc->open(files[0]));
        QVERIFY(waitFrame(files[0]));
        QVERIFY(drain());
        QCOMPARE(diag->statsForTest().cacheMiss, qint64(1));

        // Close + warm hit open (schedules background stamp verification) -> drain.
        doc->close();
        QVERIFY(drain());
        QVERIFY(doc->open(files[0]));
        QVERIFY(waitFrame(files[0]));
        QCOMPARE(diag->statsForTest().cacheHit, qint64(1));
        QVERIFY(drain());
        QCOMPARE(diag->verifyInFlightForTest(), 0);
        QVERIFY(diag->idleForDiagnostics());

        // Neighbor prefetch + immediate promotion -> frame ready -> close + drain.
        doc->prefetch({files[1], files[2]});
        QVERIFY(doc->open(files[1]));
        QVERIFY(waitFrame(files[1]));
        doc->close();
        QVERIFY(drain());
        QVERIFY(diag->idleForDiagnostics());
    }
};

JANUS_TEST_GUILESS_MAIN(PerfBenchmarkWait, PerfBenchmarkWaitTest)

#include "PerfBenchmarkWaitTest.moc"
