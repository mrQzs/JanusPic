#include "GuiPerfNaturalNavigation.h"
#include <QApplication>
#include <QPaintEvent>
#include <QScopeGuard>
#include <QtTest>
#include <stdexcept>
#include <thread>

using namespace gui_perf_natural;

namespace {
QStringList paths() {
    QStringList result;
    for (int i = 0; i < 26; ++i) result.append(QStringLiteral("fixture-%1").arg(i));
    return result;
}
class PaintedPathWidget final : public QWidget {
public:
    QString pending = paths().first();
    bool inPaint = false;
    int paints = 0;
    PaintedPathWidget() { setProperty("perfPaintedPath", pending); resize(80, 60); }
protected:
    void paintEvent(QPaintEvent*) override {
        inPaint = true;
        setProperty("perfPaintedPath", pending);
        ++paints;
        inPaint = false;
    }
};

// One actual application event loop per test run, never a nested wait loop.
bool runApplication(int watchdogMs = 5000) {
    if (QThread::currentThread()->loopLevel() != 0) return false;
    bool expired = false;
    QTimer watchdog;
    watchdog.setSingleShot(true); watchdog.setTimerType(Qt::PreciseTimer);
    QObject::connect(&watchdog, &QTimer::timeout, qApp, [&] {
        expired = true;
        QCoreApplication::quit();
    });
    watchdog.start(watchdogMs);
    QCoreApplication::exec();
    watchdog.stop();
    return !expired;
}
void paintNow(PaintedPathWidget& widget) {
    QPaintEvent event(widget.rect());
    QCoreApplication::sendEvent(&widget, &event);
}
} // namespace

class GuiPerfNaturalNavigationTest final : public QObject {
    Q_OBJECT
private slots:
    void fiftyTargetsUseNaturalLoopAndProcessDeferredDeletion_data() {
        QTest::addColumn<int>("dwellMs");
        QTest::newRow("zero-delay-yield") << 0;
        QTest::newRow("one-ms-dwell") << 1;
    }
    void fiftyTargetsUseNaturalLoopAndProcessDeferredDeletion() {
        QFETCH(int, dwellMs);
        PaintedPathWidget window; window.show();
        const auto fixturePaths = paths();
        QList<Qt::Key> commands;
        int index = 0, finished = 0;
        bool observedInsidePaint = false, nestedDispatch = false;
        Report completed;
        QObject lifetime;
        QPointer<QObject> deferred = new QObject;
        QTimer::singleShot(0, &lifetime, [deferred] { if (deferred) deferred->deleteLater(); });
        Callbacks callbacks;
        callbacks.command = [&](QWidget* receiver, Qt::Key key) {
            if (receiver != &window) throw std::runtime_error("wrong receiver");
            nestedDispatch |= QThread::currentThread()->loopLevel() != 1;
            commands.append(key); index += key == Qt::Key_Right ? 1 : -1;
            window.pending = fixturePaths[index]; window.update();
        };
        callbacks.event = [&](Event event, const Sample&) {
            if (event == Event::TargetObserved) observedInsidePaint |= window.inPaint;
        };
        callbacks.finished = [&](const Report& report) {
            ++finished; completed = report; QCoreApplication::quit();
        };
        Navigation navigation(&window, fixturePaths, Options{dwellMs, 1000, 1000}, callbacks);
        QVERIFY(navigation.start());
        QVERIFY(commands.isEmpty()); // Even dwellMs=0 dispatches asynchronously.
        QVERIFY(runApplication());
        QVERIFY2(completed.complete(), qPrintable(completed.error));
        QCOMPARE(finished, 1); QCOMPARE(commands.size(), 50); QCOMPARE(index, 0);
        QCOMPARE(completed.samples.size(), 50);
        QVERIFY(!observedInsidePaint); QVERIFY(!nestedDispatch); QVERIFY(deferred.isNull());
        QVERIFY(completed.phaseEndedNs >= completed.phaseStartedNs);
        qint64 previousObserved = completed.phaseStartedNs;
        for (int i = 0; i < 50; ++i) {
            const auto& sample = completed.samples[i];
            QCOMPARE(sample.ordinal, i + 1);
            QCOMPARE(sample.targetIndex, i < 25 ? i + 1 : 49 - i);
            QCOMPARE(sample.forward, i < 25);
            QCOMPARE(commands[i], i < 25 ? Qt::Key_Right : Qt::Key_Left);
            QCOMPARE(sample.status, QStringLiteral("complete")); QVERIFY(sample.error.isEmpty());
            QVERIFY(sample.dwellStartedNs >= previousObserved);
            QVERIFY(sample.dwellEndedNs - sample.dwellStartedNs >= qint64(dwellMs) * 1000000);
            QVERIFY(sample.commandStartedNs >= sample.dwellEndedNs);
            QVERIFY(sample.commandReturnedNs >= sample.commandStartedNs);
            QVERIFY(sample.observedNs >= sample.commandReturnedNs);
            previousObserved = sample.observedNs;
        }
        QVERIFY(completed.paintEvents >= completed.queuedPaintChecks);
        QVERIFY(completed.queuedPaintChecks >= 50);
        QCOMPARE(completed.paintEvents, completed.queuedPaintChecks + completed.coalescedPaintEvents);
        QVERIFY(!navigation.start());
    }

    void defaultDwellDoesNotDispatchBefore500ms() {
        PaintedPathWidget window;
        Report completed;
        Navigation* instance = nullptr;
        int commands = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) { ++commands; instance->cancel(QStringLiteral("first command verified")); };
        callbacks.finished = [&](const Report& report) { completed = report; QCoreApplication::quit(); };
        Navigation navigation(&window, paths(), Options{}, callbacks); instance = &navigation;
        QVERIFY(navigation.start()); QVERIFY(runApplication(3000));
        QCOMPARE(completed.outcome, Outcome::Cancelled); QCOMPARE(commands, 1);
        QCOMPARE(completed.samples.size(), 1);
        const auto& sample = completed.samples.first();
        QVERIFY(sample.dwellEndedNs - sample.dwellStartedNs >= 500000000);
        QVERIFY(sample.commandStartedNs >= sample.dwellEndedNs);
        QCOMPARE(sample.observedNs, qint64(0));
    }

    void completedPhaseHandsOffCloseAndDeferredDeletionBeforeApplicationQuit() {
        QObject lifetime;
        QPointer<PaintedPathWidget> window = new PaintedPathWidget;
        const auto cleanup = qScopeGuard([&] { delete window.data(); });
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        const auto fixturePaths = paths();
        QStringList order;
        Report completed;
        int index = 0, finished = 0, automaticCloses = 0;
        qint64 closeStartedNs = 0, closeReturnedNs = 0, destroyedNs = 0, quitNs = 0;
        bool closeAccepted = false, aliveAfterClose = false;
        QObject::connect(window.data(), &QObject::destroyed, &lifetime, [&] {
            destroyedNs = steadyNowNs(); order.append(QStringLiteral("destroyed"));
            QTimer::singleShot(0, &lifetime, &QCoreApplication::quit);
        });
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, &lifetime, [&] {
            quitNs = steadyNowNs(); order.append(QStringLiteral("about-to-quit"));
            // Model product shutdown: quitting first would close the still-live
            // window before a post-exec teardown could use it.
            if (window) { ++automaticCloses; window->close(); }
        });
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key key) {
            index += key == Qt::Key_Right ? 1 : -1;
            window->pending = fixturePaths[index]; window->update();
        };
        callbacks.finished = [&](const Report& report) {
            ++finished; completed = report; order.append(QStringLiteral("complete"));
            // Handoff runs in the application loop after the measured phase,
            // while its original QWidget is still available. No nested loop.
            QTimer::singleShot(0, &lifetime, [&] {
                closeStartedNs = steadyNowNs(); order.append(QStringLiteral("close-start"));
                if (window) closeAccepted = window->close();
                closeReturnedNs = steadyNowNs(); order.append(QStringLiteral("close-return"));
                aliveAfterClose = !window.isNull();
            });
        };
        Navigation navigation(window, fixturePaths, Options{1, 1000, 1000}, callbacks);
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QVERIFY2(completed.complete(), qPrintable(completed.error));
        QCOMPARE(finished, 1); QCOMPARE(completed.samples.size(), 50); QCOMPARE(index, 0);
        QVERIFY(closeAccepted); QVERIFY(aliveAfterClose); QVERIFY(window.isNull());
        QCOMPARE(automaticCloses, 0);
        QCOMPARE(order, QStringList({QStringLiteral("complete"), QStringLiteral("close-start"),
            QStringLiteral("close-return"), QStringLiteral("destroyed"), QStringLiteral("about-to-quit")}));
        QVERIFY(completed.phaseEndedNs <= closeStartedNs);
        QVERIFY(closeStartedNs <= closeReturnedNs && closeReturnedNs <= destroyedNs && destroyedNs <= quitNs);
        // Destruction and aboutToQuit after success cannot overwrite the result
        // or extend its fixed measured-phase endpoint.
        QCOMPARE(navigation.report().outcome, Outcome::Complete);
        QCOMPARE(navigation.report().phaseEndedNs, completed.phaseEndedNs);
        QCOMPARE(navigation.report().samples.size(), 50);
    }

    void absentTargetTimesOutAndPreservesIncompleteAction_data() {
        QTest::addColumn<int>("dwellMs");
        QTest::newRow("zero-delay-yield") << 0;
        QTest::newRow("one-ms-dwell") << 1;
    }
    void absentTargetTimesOutAndPreservesIncompleteAction() {
        QFETCH(int, dwellMs);
        PaintedPathWidget window;
        Report completed;
        int commands = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) { ++commands; };
        callbacks.finished = [&](const Report& report) { completed = report; QCoreApplication::quit(); };
        Navigation navigation(&window, paths(), Options{dwellMs, 1000, 20}, callbacks);
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QCOMPARE(completed.outcome, Outcome::TimedOut); QCOMPARE(commands, 1);
        QCOMPARE(completed.samples.size(), 1);
        const auto& sample = completed.samples.first();
        QCOMPARE(sample.status, QStringLiteral("failed")); QVERIFY(!sample.error.isEmpty());
        QVERIFY(sample.dwellEndedNs > 0); QCOMPARE(sample.observedNs, qint64(0));
        QVERIFY(completed.phaseEndedNs - sample.commandStartedNs >= 20000000);
    }

    void cancelledZeroDelayYieldNeverBecomesACompletedAction() {
        PaintedPathWidget window;
        Report completed;
        Navigation* instance = nullptr;
        int commands = 0, observed = 0, finished = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) { ++commands; };
        callbacks.event = [&](Event event, const Sample&) {
            if (event == Event::DwellBegin) instance->cancel(QStringLiteral("cancel zero-delay yield"));
            if (event == Event::TargetObserved) ++observed;
        };
        callbacks.finished = [&](const Report& report) {
            completed = report; ++finished;
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        };
        Navigation navigation(&window, paths(), Options{0, 1000, 1000}, callbacks); instance = &navigation;
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QCOMPARE(completed.outcome, Outcome::Cancelled);
        QCOMPARE(commands, 0); QCOMPARE(observed, 0); QCOMPARE(finished, 1);
        QCOMPARE(completed.samples.size(), 1);
        const auto& sample = completed.samples.first();
        QCOMPARE(sample.status, QStringLiteral("failed")); QVERIFY(!sample.error.isEmpty());
        QCOMPARE(sample.dwellEndedNs, qint64(0));
        QCOMPARE(sample.commandStartedNs, qint64(0));
        QCOMPARE(sample.commandReturnedNs, qint64(0));
        QCOMPARE(sample.observedNs, qint64(0));
    }

    void destroyedWindowDuringDwellNeverReceivesCommand() {
        QPointer<PaintedPathWidget> window = new PaintedPathWidget;
        Report completed;
        int commands = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) { ++commands; };
        callbacks.finished = [&](const Report& report) { completed = report; QCoreApplication::quit(); };
        Navigation navigation(window, paths(), Options{50, 1000, 1000}, callbacks);
        QTimer::singleShot(5, &navigation, [&] { delete window.data(); });
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QVERIFY(window.isNull()); QCOMPARE(commands, 0);
        QCOMPARE(completed.outcome, Outcome::WindowDestroyed); QCOMPARE(completed.samples.size(), 1);
        QCOMPARE(completed.samples.first().dwellEndedNs, qint64(0));
        QCOMPARE(completed.samples.first().commandStartedNs, qint64(0));
    }

    void coalescedPaintCallbackCannotCompleteCancelledAction() {
        PaintedPathWidget window;
        Report completed;
        Navigation* instance = nullptr;
        int observed = 0, finished = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) {
            window.pending = paths()[1];
            paintNow(window); paintNow(window); paintNow(window);
            instance->cancel(QStringLiteral("cancel with queued paint check"));
        };
        callbacks.event = [&](Event event, const Sample&) { if (event == Event::TargetObserved) ++observed; };
        callbacks.finished = [&](const Report& report) {
            completed = report; ++finished;
            // Let the already queued stale check execute before quit.
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        };
        Navigation navigation(&window, paths(), Options{1, 1000, 1000}, callbacks); instance = &navigation;
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QCOMPARE(completed.outcome, Outcome::Cancelled); QCOMPARE(observed, 0); QCOMPARE(finished, 1);
        QCOMPARE(completed.paintEvents, quint64(3)); QCOMPARE(completed.queuedPaintChecks, quint64(1));
        QCOMPARE(completed.coalescedPaintEvents, quint64(2));
        QCOMPARE(navigation.report().samples.first().observedNs, qint64(0));
    }

    void overdueCommandCannotTurnLateCorrectPaintIntoSuccess() {
        PaintedPathWidget window;
        Report completed;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) {
            window.pending = paths()[1]; paintNow(window);
            QTest::qSleep(30); // Deliberate blocking handler; does not pump events.
        };
        callbacks.finished = [&](const Report& report) { completed = report; QCoreApplication::quit(); };
        Navigation navigation(&window, paths(), Options{1, 1000, 10}, callbacks);
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QCOMPARE(completed.outcome, Outcome::TimedOut); QCOMPARE(completed.samples.size(), 1);
        const auto& sample = completed.samples.first();
        QVERIFY(sample.commandReturnedNs - sample.commandStartedNs >= 10000000);
        QCOMPARE(sample.observedNs, qint64(0)); QCOMPARE(sample.status, QStringLiteral("failed"));
    }

    void applicationQuitPreservesFailedDwellAndCallsFinishedOnce() {
        PaintedPathWidget window;
        Report completed;
        int commands = 0, finished = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) { ++commands; };
        callbacks.finished = [&](const Report& report) { completed = report; ++finished; };
        Navigation navigation(&window, paths(), Options{100, 1000, 1000}, callbacks);
        QTimer::singleShot(5, &navigation, &QCoreApplication::quit);
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QCOMPARE(completed.outcome, Outcome::ApplicationQuit); QCOMPARE(commands, 0); QCOMPARE(finished, 1);
        QCOMPARE(completed.samples.size(), 1); QCOMPARE(completed.samples.first().dwellEndedNs, qint64(0));
        QVERIFY(completed.phaseEndedNs >= completed.phaseStartedNs);
    }

    void commandMayDeleteControllerWithPaintCheckQueued() {
        PaintedPathWidget window;
        int finished = 0;
        Navigation* navigation = nullptr;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) {
            window.pending = paths()[1]; paintNow(window);
            delete navigation; navigation = nullptr;
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        };
        callbacks.finished = [&](const Report&) { ++finished; };
        navigation = new Navigation(&window, paths(), Options{1, 1000, 1000}, callbacks);
        QVERIFY(navigation->start()); QVERIFY(runApplication());
        QVERIFY(!navigation); QCOMPARE(finished, 0);
    }

    void throwingCallbackFailsWithoutSuccessfulSample() {
        PaintedPathWidget window;
        Report completed;
        Callbacks callbacks;
        callbacks.command = [](QWidget*, Qt::Key) { throw std::runtime_error("injected"); };
        callbacks.finished = [&](const Report& report) { completed = report; QCoreApplication::quit(); };
        Navigation navigation(&window, paths(), Options{1, 1000, 1000}, callbacks);
        QVERIFY(navigation.start()); QVERIFY(runApplication());
        QCOMPARE(completed.outcome, Outcome::CallbackFailed); QCOMPARE(completed.samples.size(), 1);
        QCOMPARE(completed.samples.first().status, QStringLiteral("failed"));
        QCOMPARE(completed.samples.first().observedNs, qint64(0));
    }

    void foreignThreadStartDoesNotTouchGuiOrRunCallbacks() {
        PaintedPathWidget window;
        int callbacksRun = 0;
        Callbacks callbacks;
        callbacks.command = [&](QWidget*, Qt::Key) { ++callbacksRun; };
        callbacks.finished = [&](const Report&) { ++callbacksRun; };
        Navigation navigation(&window, paths(), Options{}, callbacks);
        bool accepted = true;
        std::thread worker([&] { accepted = navigation.start(); }); worker.join();
        QVERIFY(!accepted); QCOMPARE(callbacksRun, 0);
        QCOMPARE(navigation.report().outcome, Outcome::NotStarted);
        QCOMPARE(window.internalWinId(), WId(0));
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(GuiPerfNaturalNavigation) {
    QApplication application(argc, argv);
    application.setQuitOnLastWindowClosed(false);
    GuiPerfNaturalNavigationTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "GuiPerfNaturalNavigationTest.moc"
