#include "janus/base/FutureResult.h"
#include "janus/base/Logger.h"

#include <QException>
#include <QFuture>
#include <QFutureWatcher>
#include <QImage>
#include <QPromise>
#include <QSignalSpy>
#include <QThread>
#include <QtConcurrentRun>
#include <QtTest>

#include <atomic>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace {

struct RecordingLogger final : public janus::base::ILogger {
    struct Entry {
        Level level;
        QString category;
        QString message;
    };
    std::vector<Entry> entries;
    void log(Level level, const QString& category, const QString& message) override {
        entries.push_back({level, category, message});
    }
};

class DirectQException final : public QException {
public:
    explicit DirectQException(QByteArray message) : m_message(std::move(message)) {}
    const char* what() const noexcept override { return m_message.constData(); }
    void raise() const override { throw *this; }
    DirectQException* clone() const override { return new DirectQException(*this); }

private:
    QByteArray m_message;
};

}  // namespace

class FutureResultTest : public QObject {
    Q_OBJECT
private slots:
    void okResultReturnsValueWithoutLogging();
    void canceledFutureReturnsCanceledWithoutWarning();
    void stdRuntimeErrorUnwrapsMessageAndLogs();
    void directQExceptionCapturesWhatAndLogs();
    void unknownNonStdExceptionLogsUnknownWithoutCrashing();
    void emptyFinishedPromiseReturnsFailedAndLogs();
    void doubleTakeFutureResultReturnsFailedWithoutCrashing();
    void concurrentCancelWhileWaitingDoesNotCrash();
    void defaultConstructedFutureReturnsCanceledWithoutWarning();
    void copiedFutureDoubleTakeReturnsFailedOnSecondCall();
    void setExceptionAndCancelReturnsFailedWithExceptionDetail();
    void moveOnlyUniquePtrHappyPathAndDoubleTake();
    void concurrentCancelStressInt200Iterations();
    void concurrentCancelStressQImage200Iterations();
    void concurrentCancelStressMoveOnly200Iterations();
};

void FutureResultTest::okResultReturnsValueWithoutLogging() {
    RecordingLogger logger;
    QFuture<int> future = QtConcurrent::run([] { return 123; });
    future.waitForFinished();

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("Compute"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Ok);
    QVERIFY(outcome.value.has_value());
    QCOMPARE(*outcome.value, 123);
    QVERIFY(outcome.errorDetail.isEmpty());
    QVERIFY(logger.entries.empty());
}

void FutureResultTest::canceledFutureReturnsCanceledWithoutWarning() {
    RecordingLogger logger;
    QPromise<int> promise;
    promise.start();
    QFuture<int> future = promise.future();
    future.cancel();
    promise.finish();

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("CanceledOp"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Canceled);
    QVERIFY(!outcome.value.has_value());
    QVERIFY(outcome.errorDetail.isEmpty());
    QVERIFY(logger.entries.empty());
}

void FutureResultTest::stdRuntimeErrorUnwrapsMessageAndLogs() {
    RecordingLogger logger;
    QFuture<int> future = QtConcurrent::run([]() -> int {
        throw std::runtime_error("boom from worker");
    });
    QFutureWatcher<int> watcher;
    QSignalSpy finishedSpy(&watcher, &QFutureWatcher<int>::finished);
    watcher.setFuture(future);
    if (!future.isFinished()) {
        QVERIFY(finishedSpy.wait(5000));
    }

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("Enhance"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!outcome.value.has_value());
    QCOMPARE(outcome.errorDetail, QStringLiteral("boom from worker"));
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QCOMPARE(logger.entries[0].category, QStringLiteral("janus.test.future"));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("Enhance")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("boom from worker")));
}

void FutureResultTest::directQExceptionCapturesWhatAndLogs() {
    RecordingLogger logger;
    QPromise<int> promise;
    promise.start();
    promise.setException(DirectQException(QByteArrayLiteral("direct qexception detail")));
    promise.finish();
    QFuture<int> future = promise.future();

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("Geometry"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!outcome.value.has_value());
    QCOMPARE(outcome.errorDetail, QStringLiteral("direct qexception detail"));
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("direct qexception detail")));
}

void FutureResultTest::unknownNonStdExceptionLogsUnknownWithoutCrashing() {
    RecordingLogger logger;
    QFuture<int> future = QtConcurrent::run([]() -> int {
        throw 42;
    });
    QFutureWatcher<int> watcher;
    QSignalSpy finishedSpy(&watcher, &QFutureWatcher<int>::finished);
    watcher.setFuture(future);
    if (!future.isFinished()) {
        QVERIFY(finishedSpy.wait(5000));
    }

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("Resize"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!outcome.value.has_value());
    QVERIFY(outcome.errorDetail.isEmpty());
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("Resize")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("unknown exception")));
}

void FutureResultTest::emptyFinishedPromiseReturnsFailedAndLogs() {
    RecordingLogger logger;
    QPromise<int> promise;
    promise.start();
    promise.finish();
    QFuture<int> future = promise.future();

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("EmptyPromise"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!outcome.value.has_value());
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QCOMPARE(logger.entries[0].category, QStringLiteral("janus.test.future"));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("EmptyPromise")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("no result")));
}

void FutureResultTest::doubleTakeFutureResultReturnsFailedWithoutCrashing() {
    RecordingLogger logger;
    QPromise<int> promise;
    promise.start();
    promise.addResult(77);
    promise.finish();
    QFuture<int> future = promise.future();

    const auto first = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("DoubleTake"));
    QCOMPARE(first.status, janus::base::FutureTakeOutcome<int>::Status::Ok);
    QVERIFY(first.value.has_value());
    QCOMPARE(*first.value, 77);
    QVERIFY(logger.entries.empty());

    const auto second = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("DoubleTake"));
    QCOMPARE(second.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!second.value.has_value());
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("DoubleTake")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("no result")));
}

void FutureResultTest::concurrentCancelWhileWaitingDoesNotCrash() {
    {
        RecordingLogger logger;
        QPromise<int> promise;
        promise.start();
        QFuture<int> future = promise.future();

        std::atomic<bool> started{false};
        QThread* canceller = QThread::create([&future, &promise, &started] {
            while (!started.load(std::memory_order_acquire)) {
                QThread::yieldCurrentThread();
            }
            QThread::msleep(15);
            future.cancel();
            promise.addResult(99);
            promise.finish();
        });
        QVERIFY(canceller != nullptr);
        canceller->start();

        started.store(true, std::memory_order_release);
        const auto outcome = janus::base::takeFutureResult(
            future, &logger, "janus.test.future", QStringLiteral("ConcurrentCancelPromise"));
        QVERIFY(canceller->wait(5000));
        delete canceller;

        QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Canceled);
        QVERIFY(!outcome.value.has_value());
        QVERIFY(outcome.errorDetail.isEmpty());
        QVERIFY(logger.entries.empty());
    }

    {
        RecordingLogger logger;
        QFuture<int> future = QtConcurrent::run([]() -> int {
            QThread::msleep(30);
            return 7;
        });
        std::atomic<bool> started{false};
        QThread* canceller = QThread::create([&future, &started] {
            while (!started.load(std::memory_order_acquire)) {
                QThread::yieldCurrentThread();
            }
            QThread::msleep(5);
            future.cancel();
        });
        QVERIFY(canceller != nullptr);
        canceller->start();

        started.store(true, std::memory_order_release);
        const auto outcome = janus::base::takeFutureResult(
            future, &logger, "janus.test.future", QStringLiteral("ConcurrentCancelRun"));
        QVERIFY(canceller->wait(5000));
        delete canceller;

        QVERIFY(outcome.status == janus::base::FutureTakeOutcome<int>::Status::Canceled
                || outcome.status == janus::base::FutureTakeOutcome<int>::Status::Ok);
        QVERIFY(logger.entries.empty());
    }
}

void FutureResultTest::defaultConstructedFutureReturnsCanceledWithoutWarning() {
    RecordingLogger logger;
    QFuture<int> future;

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("DefaultConstructed"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Canceled);
    QVERIFY(!outcome.value.has_value());
    QVERIFY(outcome.errorDetail.isEmpty());
    QVERIFY(logger.entries.empty());
}

void FutureResultTest::copiedFutureDoubleTakeReturnsFailedOnSecondCall() {
    RecordingLogger logger;
    QPromise<int> promise;
    promise.start();
    promise.addResult(314);
    promise.finish();
    QFuture<int> f1 = promise.future();
    QFuture<int> f2 = f1;

    const auto first = janus::base::takeFutureResult(
        f1, &logger, "janus.test.future", QStringLiteral("CopiedDoubleTake"));
    QCOMPARE(first.status, janus::base::FutureTakeOutcome<int>::Status::Ok);
    QVERIFY(first.value.has_value());
    QCOMPARE(*first.value, 314);
    QVERIFY(logger.entries.empty());

    const auto second = janus::base::takeFutureResult(
        f2, &logger, "janus.test.future", QStringLiteral("CopiedDoubleTake"));
    QCOMPARE(second.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!second.value.has_value());
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("CopiedDoubleTake")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("no result")));
}

void FutureResultTest::setExceptionAndCancelReturnsFailedWithExceptionDetail() {
    RecordingLogger logger;
    QPromise<int> promise;
    promise.start();
    promise.setException(DirectQException(QByteArrayLiteral("exception before cancel")));
    QFuture<int> future = promise.future();
    future.cancel();
    promise.finish();

    const auto outcome = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("ExceptionAndCancel"));
    QCOMPARE(outcome.status, janus::base::FutureTakeOutcome<int>::Status::Failed);
    QVERIFY(!outcome.value.has_value());
    QCOMPARE(outcome.errorDetail, QStringLiteral("exception before cancel"));
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("ExceptionAndCancel")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("exception before cancel")));
}

void FutureResultTest::moveOnlyUniquePtrHappyPathAndDoubleTake() {
    RecordingLogger logger;
    QPromise<std::unique_ptr<int>> promise;
    promise.start();
    promise.addResult(std::make_unique<int>(9876));
    promise.finish();
    QFuture<std::unique_ptr<int>> future = promise.future();

    const auto first = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("MoveOnlyTake"));
    QCOMPARE(first.status, janus::base::FutureTakeOutcome<std::unique_ptr<int>>::Status::Ok);
    QVERIFY(first.value.has_value());
    QVERIFY(*first.value != nullptr);
    QCOMPARE(**first.value, 9876);
    QVERIFY(first.errorDetail.isEmpty());
    QVERIFY(logger.entries.empty());

    const auto second = janus::base::takeFutureResult(
        future, &logger, "janus.test.future", QStringLiteral("MoveOnlyDoubleTake"));
    QCOMPARE(second.status, janus::base::FutureTakeOutcome<std::unique_ptr<int>>::Status::Failed);
    QVERIFY(!second.value.has_value());
    QCOMPARE(logger.entries.size(), std::size_t(1));
    QCOMPARE(logger.entries[0].level, janus::base::ILogger::Level::Warn);
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("MoveOnlyDoubleTake")));
    QVERIFY(logger.entries[0].message.contains(QStringLiteral("no result")));
}

namespace {

void staggerDelay(int iter) {
    switch (iter % 5) {
    case 0:
        break;
    case 1:
        QThread::yieldCurrentThread();
        break;
    case 2:
        for (volatile int spin = 0; spin < 200; ++spin) {}
        break;
    case 3:
        for (volatile int spin = 0; spin < 2000; ++spin) {}
        break;
    default:
        QThread::usleep(100);
        break;
    }
}

}  // namespace

void FutureResultTest::concurrentCancelStressInt200Iterations() {
    constexpr int kIterations = 200;
    for (int i = 0; i < kIterations; ++i) {
        RecordingLogger logger;
        QFuture<int> future = QtConcurrent::run([i]() -> int {
            if (i % 7 == 0) {
                QThread::usleep(50);
            }
            return 42;
        });

        std::atomic<bool> go{false};
        std::thread canceller([&future, &go, i] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            staggerDelay(i);
            future.cancel();
        });

        go.store(true, std::memory_order_release);
        const auto outcome = janus::base::takeFutureResult(
            future, &logger, "janus.test.future", QStringLiteral("StressInt"));
        canceller.join();

        QVERIFY(outcome.status == janus::base::FutureTakeOutcome<int>::Status::Ok
                || outcome.status == janus::base::FutureTakeOutcome<int>::Status::Canceled);
        if (outcome.status == janus::base::FutureTakeOutcome<int>::Status::Ok) {
            QVERIFY(outcome.value.has_value());
            QCOMPARE(*outcome.value, 42);
        } else {
            QVERIFY(!outcome.value.has_value());
        }
        QVERIFY(outcome.errorDetail.isEmpty());
        QVERIFY(logger.entries.empty());
    }
}

void FutureResultTest::concurrentCancelStressQImage200Iterations() {
    constexpr int kIterations = 200;
    for (int i = 0; i < kIterations; ++i) {
        RecordingLogger logger;
        QFuture<QImage> future = QtConcurrent::run([i]() -> QImage {
            if (i % 7 == 0) {
                QThread::usleep(50);
            }
            QImage img(4, 4, QImage::Format_RGBA8888);
            img.fill(QColor(10, 20, 30, 255));
            return img;
        });

        std::atomic<bool> go{false};
        std::thread canceller([&future, &go, i] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            staggerDelay(i);
            future.cancel();
        });

        go.store(true, std::memory_order_release);
        const auto outcome = janus::base::takeFutureResult(
            future, &logger, "janus.test.future", QStringLiteral("StressQImage"));
        canceller.join();

        QVERIFY(outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Ok
                || outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Canceled);
        if (outcome.status == janus::base::FutureTakeOutcome<QImage>::Status::Ok) {
            QVERIFY(outcome.value.has_value());
            QCOMPARE(outcome.value->size(), QSize(4, 4));
            QCOMPARE(outcome.value->pixelColor(0, 0), QColor(10, 20, 30, 255));
        } else {
            QVERIFY(!outcome.value.has_value());
        }
        QVERIFY(outcome.errorDetail.isEmpty());
        QVERIFY(logger.entries.empty());
    }
}

void FutureResultTest::concurrentCancelStressMoveOnly200Iterations() {
    constexpr int kIterations = 200;
    for (int i = 0; i < kIterations; ++i) {
        RecordingLogger logger;
        QFuture<std::unique_ptr<int>> future = QtConcurrent::run([i]() -> std::unique_ptr<int> {
            if (i % 7 == 0) {
                QThread::usleep(50);
            }
            return std::make_unique<int>(42);
        });

        std::atomic<bool> go{false};
        std::thread canceller([&future, &go, i] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            staggerDelay(i);
            future.cancel();
        });

        go.store(true, std::memory_order_release);
        const auto outcome = janus::base::takeFutureResult(
            future, &logger, "janus.test.future", QStringLiteral("StressMoveOnly"));
        canceller.join();

        QVERIFY(outcome.status == janus::base::FutureTakeOutcome<std::unique_ptr<int>>::Status::Ok
                || outcome.status == janus::base::FutureTakeOutcome<std::unique_ptr<int>>::Status::Canceled);
        if (outcome.status == janus::base::FutureTakeOutcome<std::unique_ptr<int>>::Status::Ok) {
            QVERIFY(outcome.value.has_value());
            QVERIFY(*outcome.value != nullptr);
            QCOMPARE(**outcome.value, 42);
        } else {
            QVERIFY(!outcome.value.has_value());
        }
        QVERIFY(outcome.errorDetail.isEmpty());
        QVERIFY(logger.entries.empty());
    }
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(FutureResult, FutureResultTest)
#include "FutureResultTest.moc"
