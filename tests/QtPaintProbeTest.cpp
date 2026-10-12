#include "ComparePaintProbe.h"
#include "CompareWindow.h"
#include "BrowseFailureSnapshot.h"
#include "CompareFailureSnapshot.h"
#include "GuiPerfWait.h"
#include "GuiWindowStackProbe.h"

#include <QFile>
#include <QAbstractEventDispatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include <thread>

namespace {
constexpr auto kSwitch = "JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS";
constexpr auto kQueueSwitch = "JANUS_PERF_COMPARE_QT_QUEUE_DIAGNOSTICS";
constexpr auto kOwnerSwitch = "JANUS_PERF_COMPARE_OWNER_DIAGNOSTICS";
constexpr auto kWindowStateSwitch = GuiWindowStateProbe::Environment;
class RestoreSwitch final {
public:
    explicit RestoreSwitch(const char* key = kSwitch)
        : m_key(key), m_present(qEnvironmentVariableIsSet(key)), m_value(qgetenv(key)) {}
    ~RestoreSwitch() { if (m_present) qputenv(m_key, m_value); else qunsetenv(m_key); }
private:
    const char* m_key;
    bool m_present;
    QByteArray m_value;
};
janus::base::PerfOptions options(const QString& output) {
    janus::base::PerfOptions value;
    value.outputDirectory = output;
    value.sampleProcess = false;
    return value;
}
QJsonArray events(const janus::base::PerfReport& report) {
    QFile file(report.tracePath);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object().value("traceEvents").toArray();
}
int eventCount(const QJsonArray& values, const QString& name) {
    int count = 0;
    for (const auto& value : values) if (value.toObject().value("name") == name) ++count;
    return count;
}
int eventPhaseCount(const QJsonArray& values, const QString& name, const QString& phase) {
    int count = 0;
    for (const auto& value : values) {
        const auto record = value.toObject();
        if (record.value("name") == name && record.value("ph") == phase) ++count;
    }
    return count;
}
class NestedDeleteFilter final : public QObject {
public:
    bool entered = false, nested = false;
protected:
    bool eventFilter(QObject* receiver, QEvent* event) override {
        if (event->type() != QEvent::EnabledChange || entered) return false;
        entered = true;
        QEvent inner(QEvent::EnabledChange);
        QCoreApplication::sendEvent(receiver, &inner);
        nested = true;
        // Event filters may delete their receiver when they return true. The
        // outer QApplication::notify must not inspect it after returning.
        delete receiver;
        return true;
    }
};
class PaintCountingWidget final : public QWidget {
public:
    int paints = 0;
protected:
    void paintEvent(QPaintEvent* event) override { ++paints; QWidget::paintEvent(event); }
};
class SnapshotEventCounter final : public QObject {
public:
    int count = 0;
protected:
    bool eventFilter(QObject*, QEvent*) override { ++count; return false; }
};
class DropUpdateFilter final : public QObject {
public:
    int dropped = 0;
protected:
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() != QEvent::UpdateRequest) return false;
        ++dropped;
        return true; // Deliberate test-only fault; never installed by the observer.
    }
};
class NestedOwnerDeleteFilter final : public QObject {
public:
    bool entered = false, nested = false;
protected:
    bool eventFilter(QObject* receiver, QEvent* event) override {
        if (event->type() != QEvent::WindowStateChange || entered) return false;
        entered = true;
        QWindowStateChangeEvent inner(Qt::WindowNoState);
        QCoreApplication::sendEvent(receiver, &inner);
        nested = true;
        delete receiver;
        return true;
    }
};
class CustomEventReceiver final : public QObject {
public:
    bool received = false;
protected:
    void customEvent(QEvent*) override { received = true; }
    bool event(QEvent* event) override {
        if (event->type() == QEvent::WindowStateChange) {
            received = true;
            return true;
        }
        return QObject::event(event);
    }
};
class WindowStateEventReceiver final : public QWidget {
public:
    int ordinary = 0, critical = 0;
    int destroyedConnections() const { return receivers(SIGNAL(destroyed(QObject*))); }
protected:
    bool event(QEvent* event) override {
        if (event->type() == QEvent::Expose) { ++ordinary; return true; }
        if (event->type() == QEvent::Close || event->type() == QEvent::WindowStateChange) {
            ++critical; return true;
        }
        return QWidget::event(event);
    }
};
#if defined(Q_OS_WIN) && defined(_M_X64)
constexpr UINT stackFixtureMessage = WM_APP + 0x53;
class StackNativeReceiver final : public QWidget {
public:
    explicit StackNativeReceiver(GuiWindowStackProbe& probe) : m_probe(probe) {}
    int received = 0;
    bool captureAccepted = false;
protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override {
        const auto* msg = static_cast<const MSG*>(message);
        if (msg && msg->message == stackFixtureMessage) {
            GuiWindowStackProbe::Observation observation;
            observation.eventType = msg->message; observation.hwnd = quintptr(msg->hwnd);
            observation.rootWidget = quintptr(this); observation.rootRole = 99;
            observation.wParam = quintptr(msg->wParam); observation.lParam = quintptr(msg->lParam);
            ++received; captureAccepted = m_probe.capture(observation);
        }
        return QWidget::nativeEvent(type, message, result); // Never consume fixture MSG.
    }
private:
    GuiWindowStackProbe& m_probe;
};
// The post-call write prevents a tail call; these functions stay on the
// synchronous call chain but have returned before a queued message is read.
Q_NEVER_INLINE void stackKnownSynchronousCaller(HWND hwnd, volatile LONG* returned) {
    SendMessageW(hwnd, stackFixtureMessage, 1, 0);
    *returned = 1;
}
Q_NEVER_INLINE BOOL stackKnownQueuedCaller(HWND hwnd, volatile LONG* returned) {
    const BOOL result = PostMessageW(hwnd, stackFixtureMessage, 2, 0);
    *returned = 1;
    return result;
}
struct StackFunctionRange { quintptr begin = 0, end = 0; };
StackFunctionRange stackFunctionRange(quintptr function) {
    DWORD64 base = 0;
    const auto* entry = RtlLookupFunctionEntry(DWORD64(function), &base, nullptr);
    return entry ? StackFunctionRange{quintptr(base + entry->BeginAddress), quintptr(base + entry->EndAddress)}
                 : StackFunctionRange{};
}
bool stackContains(const GuiWindowStackProbe::Record& record, StackFunctionRange range) {
    for (size_t i = 0; i < record.frameCount; ++i)
        if (record.frames[i].pc >= range.begin && record.frames[i].pc < range.end) return true;
    return false;
}
#endif
} // namespace

class QtPaintProbeTest final : public QObject {
    Q_OBJECT
private slots:
    void stackObserverDefaultOffAndWrongThreadDoNotCapture() {
        RestoreSwitch restore(GuiWindowStackProbe::Environment);
        GuiWindowStackProbe probe(qApp);
        qputenv(GuiWindowStackProbe::Environment, "1");
        QVERIFY(!probe.enable()); // Environment alone cannot start a session.
        QVERIFY(!probe.diagnostics().value("storageAllocated").toBool());
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        for (const auto& value : {QByteArray(), QByteArray("0"), QByteArray("true"), QByteArray(" 1")}) {
            qputenv(GuiWindowStackProbe::Environment, value);
            QVERIFY(!probe.enable()); QVERIFY(!probe.capture({}));
            QVERIFY(!probe.diagnostics().value("storageAllocated").toBool());
        }
        qputenv(GuiWindowStackProbe::Environment, "1");
        bool enabled = true, captured = true;
        std::thread worker([&] { enabled = probe.enable(); captured = probe.capture({}); });
        worker.join(); QVERIFY(!enabled); QVERIFY(!captured);
        QCOMPARE(probe.recordCount(), size_t(0));
        QVERIFY(!probe.diagnostics().value("storageAllocated").toBool());
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(eventCount(events(report), "ui.window_stack.enabled"), 0);
        QCOMPARE(eventCount(events(report), "ui.window_stack.capture"), 0);
    }

    void stackObserverHasIndependentSessionBudgetsAndExactRecords() {
        if (!GuiWindowStackProbe::supported()) QSKIP("Current-thread Windows stack API is unavailable");
        RestoreSwitch restore(GuiWindowStackProbe::Environment); qputenv(GuiWindowStackProbe::Environment, "1");
        GuiWindowStackProbe probe(qApp);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        QVERIFY(probe.enable());
        GuiWindowStackProbe::Observation observation;
        for (size_t i = 0; i < GuiWindowStackProbe::StateBudget; ++i) QVERIFY(probe.capture(observation));
        QVERIFY(!probe.capture(observation));
        observation.bucket = GuiWindowStackProbe::Bucket::Close;
        {
            const auto close = probe.scopedClose(0x1234);
            for (size_t i = 0; i < GuiWindowStackProbe::CloseBudget; ++i) QVERIFY(probe.capture(observation));
            QVERIFY(!probe.capture(observation));
        }
        QCOMPARE(probe.recordCount(), GuiWindowStackProbe::StateBudget + GuiWindowStackProbe::CloseBudget);
        const auto diagnostic = probe.diagnostics();
        QVERIFY(diagnostic.value("stateTruncated").toBool()); QVERIFY(diagnostic.value("closeTruncated").toBool());
        QVERIFY(diagnostic.value("storageBytes").toInteger() <= 256 * 1024);
        QCOMPARE(diagnostic.value("stateEligible").toInteger(), qint64(GuiWindowStackProbe::StateBudget + 1));
        QCOMPARE(diagnostic.value("closeEligible").toInteger(), qint64(GuiWindowStackProbe::CloseBudget + 1));
        const auto records = diagnostic.value("records").toArray();
        QCOMPARE(records.size(), qsizetype(probe.recordCount()));
        for (qsizetype i = 0; i < records.size(); ++i) {
            const auto record = records[i].toObject();
            QCOMPARE(record.value("serial").toInteger(), qint64(i + 1));
            const auto* raw = probe.record(size_t(i)); QVERIFY(raw);
            const auto frames = record.value("frames").toArray();
            QCOMPARE(frames.size(), qsizetype(raw->frameCount));
            QVERIFY(raw->startedNs <= raw->stackEndedNs && raw->stackEndedNs <= raw->endedNs);
            for (qsizetype f = 0; f < frames.size(); ++f) {
                bool okay = false;
                const auto pc = frames[f].toObject().value("pc").toString().toULongLong(&okay, 16);
                QVERIFY(okay); QCOMPARE(pc, quint64(raw->frames[size_t(f)].pc));
            }
        }
        probe.disable(); QVERIFY(probe.enable());
        QVERIFY(!probe.capture(observation)); // Same-session re-enable must not grant new quota.
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_stack.enabled"), 1);
        QCOMPARE(eventCount(trace, "ui.window_stack.capture"), int(probe.recordCount()));
        QCOMPARE(eventCount(trace, "ui.window_stack.state_truncated"), 1);
        QCOMPARE(eventCount(trace, "ui.window_stack.close_truncated"), 1);
        QTemporaryDir nextDirectory;
        janus::base::PerfSession next(options(nextDirectory.path())); QVERIFY(next.started());
        QVERIFY(probe.enable()); QCOMPARE(probe.recordCount(), size_t(0));
        observation.bucket = GuiWindowStackProbe::Bucket::State;
        QVERIFY(probe.capture(observation)); QCOMPARE(probe.recordCount(), size_t(1));
        QVERIFY(next.stop().complete);
    }

    void stackObserverMapsCaptureTimeImagesWithoutOnlineSymbols() {
#ifndef Q_OS_WIN
        QSKIP("Windows image/stack API is unavailable");
#else
        RestoreSwitch restore(GuiWindowStackProbe::Environment); qputenv(GuiWindowStackProbe::Environment, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        GuiWindowStackProbe probe(qApp); QVERIFY(probe.enable());
        SetLastError(0x12345678);
        const bool accepted = probe.capture({}); const DWORD lastError = GetLastError();
        QVERIFY(accepted); QCOMPARE(lastError, DWORD(0x12345678));
        const auto* record = probe.record(0); QVERIFY(record && record->frameCount > 0);
        const auto output = probe.diagnostics(); const auto modules = output.value("modules").toArray();
        QVERIFY(!modules.isEmpty()); bool mapped = false;
        for (size_t i = 0; i < record->frameCount; ++i) {
            const auto& frame = record->frames[i];
            if (!frame.module) { QVERIFY(frame.mapping == GuiWindowStackProbe::Mapping::Unknown); continue; }
            mapped = true; QVERIFY(frame.module <= modules.size());
            const auto module = modules[frame.module - 1].toObject();
            const auto base = module.value("base").toString().toULongLong(nullptr, 16);
            const auto size = module.value("imageSize").toString().toULongLong();
            QCOMPARE(quint64(frame.pc), base + frame.rva); QVERIFY(frame.rva < size);
            QVERIFY(!module.value("path").toString().isEmpty());
            QVERIFY(module.value("firstQuerySteadyNs").toString().toLongLong() >= record->stackEndedNs);
            QVERIFY(module.value("lastQuerySteadyNs").toString().toLongLong() <= record->endedNs);
        }
        QVERIFY(mapped); QVERIFY(!output.contains("symbols"));
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
#endif
    }

    void stackObserverOldCloseScopesCannotSurviveSameSessionToggle() {
        if (!GuiWindowStackProbe::supported()) QSKIP("Current-thread Windows stack API is unavailable");
        RestoreSwitch restore(GuiWindowStackProbe::Environment); qputenv(GuiWindowStackProbe::Environment, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        GuiWindowStackProbe probe(qApp); QVERIFY(probe.enable());
        {
            const auto outer = probe.scopedClose(0x1111);
            {
                const auto inner = probe.scopedClose(0x2222);
                QVERIFY(probe.observesClose(0x2222));
                probe.disable(); QVERIFY(probe.enable());
                QVERIFY(!probe.closeObservationActive());
            }
            QVERIFY(!probe.closeObservationActive()); // Old inner must not restore outer.
            { const auto current = probe.scopedClose(0x3333); QVERIFY(probe.observesClose(0x3333)); }
            QVERIFY(!probe.closeObservationActive());
        }
        QVERIFY(!probe.closeObservationActive());
        QVERIFY(probe.capture({}));
        QCOMPARE(probe.record(0)->closeSerial, quint64(0));
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(eventCount(events(report), "ui.window_stack.enabled"), 1);
    }

    void stackObserverRequiresIndependentRootSwitchAndReservesClose() {
        if (!GuiWindowStackProbe::supported()) QSKIP("Current-thread Windows stack API is unavailable");
        RestoreSwitch stackRestore(GuiWindowStackProbe::Environment); qputenv(GuiWindowStackProbe::Environment, "1");
        RestoreSwitch rootRestore(kWindowStateSwitch); qunsetenv(kWindowStateSwitch);
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        GuiWindowStackProbe stack(qApp); QVERIFY(stack.enable());
        GuiWindowStateProbe roots(qApp, &stack); QVERIFY(!roots.enable());
        QWidget root; QVERIFY(!roots.registerRoot(&root, 1));
        QWindowStateChangeEvent change(Qt::WindowNoState);
        { const auto notification = roots.notification(&root, &change); }
        QCOMPARE(stack.recordCount(), size_t(0));
        qputenv(kWindowStateSwitch, "1"); QVERIFY(roots.enable()); QVERIFY(roots.registerRoot(&root, 1));
        QVERIFY(!root.windowHandle()); QCOMPARE(root.internalWinId(), WId(0));
        { const auto notification = roots.notification(&root, &change); }
        QCOMPARE(stack.recordCount(), size_t(1));
        QEvent hide(QEvent::Hide);
        { const auto close = stack.scopedClose(quintptr(&root)); const auto notification = roots.notification(&root, &hide); }
        QCOMPARE(stack.recordCount(), size_t(2));
        const auto* close = stack.record(1); QVERIFY(close);
        QVERIFY(close->observation.bucket == GuiWindowStackProbe::Bucket::Close);
        QCOMPARE(close->closeRoot, quintptr(&root)); QVERIFY(close->closeSerial > 0);
        QCOMPARE(close->observation.rootSerial, quint64(1)); QVERIFY(close->observation.snapshotSerial > 0);
        stack.disable();
        { const auto notification = roots.notification(&root, &hide); }
        QCOMPARE(stack.recordCount(), size_t(2));
        QVERIFY(!root.windowHandle()); QCOMPARE(root.internalWinId(), WId(0));
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
    }

    void stackObserverNativeSynchronousCallerAndQueuedBoundary() {
#if !defined(Q_OS_WIN) || !defined(_M_X64)
        QSKIP("Known native caller fixture requires Windows x64 unwind metadata");
#else
        if (QGuiApplication::platformName() != "windows") QSKIP("Native Windows fixture requires qwindows");
        RestoreSwitch restore(GuiWindowStackProbe::Environment); qputenv(GuiWindowStackProbe::Environment, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        GuiWindowStackProbe probe(qApp); QVERIFY(probe.enable());
        StackNativeReceiver root(probe); root.resize(120, 80); root.show();
        QVERIFY(QTest::qWaitForWindowExposed(&root));
        const HWND hwnd = reinterpret_cast<HWND>(root.internalWinId()); QVERIFY(hwnd);
        const auto syncRange = stackFunctionRange(quintptr(&stackKnownSynchronousCaller));
        const auto queuedRange = stackFunctionRange(quintptr(&stackKnownQueuedCaller));
        QVERIFY(syncRange.begin && syncRange.end > syncRange.begin);
        QVERIFY(queuedRange.begin && queuedRange.end > queuedRange.begin);
        volatile LONG syncReturned = 0, queuedReturned = 0;
        stackKnownSynchronousCaller(hwnd, &syncReturned);
        QCOMPARE(LONG(syncReturned), LONG(1)); QCOMPARE(root.received, 1); QVERIFY(root.captureAccepted);
        const auto* synchronous = probe.record(0); QVERIFY(synchronous && synchronous->frameCount > 0);
        QVERIFY2(stackContains(*synchronous, syncRange), "Known synchronous caller was not recovered; retain fixture failure, do not claim caller attribution");
        QVERIFY(!stackContains(*synchronous, queuedRange));
        QVERIFY(stackKnownQueuedCaller(hwnd, &queuedReturned));
        QCOMPARE(LONG(queuedReturned), LONG(1)); QCOMPARE(root.received, 1); // Posted caller has returned.
        QTRY_COMPARE(root.received, 2);
        const auto* queued = probe.record(1); QVERIFY(queued && queued->frameCount > 0);
        QVERIFY(!stackContains(*queued, syncRange)); QVERIFY(!stackContains(*queued, queuedRange));
        QVERIFY(root.isVisible()); QCOMPARE(root.internalWinId(), reinterpret_cast<WId>(hwnd));
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0)); QCOMPARE(eventCount(events(report), "ui.window_stack.capture"), 2);
#endif
    }

    void rootStateObserverDefaultOffHasNoConnectionsTimersOrFiles() {
        RestoreSwitch restore(kWindowStateSwitch);
        qputenv(kWindowStateSwitch, "1");
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        WindowStateEventReceiver root;
        const int connections = root.destroyedConnections();
        const int timers = app->findChildren<QTimer*>().size();
        QVERIFY(!app->enableGuiWindowStateProbe()); // A switch alone cannot start tracing.
        QVERIFY(!app->registerGuiWindowStateRoot(&root, 1));
        QCOMPARE(root.destroyedConnections(), connections);
        QCOMPARE(app->findChildren<QTimer*>().size(), timers);
        QCOMPARE(root.internalWinId(), WId(0)); QVERIFY(!root.windowHandle());
        QVERIFY(QDir(directory.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());
        for (const auto& value : {QByteArray(), QByteArray("0"), QByteArray("true"), QByteArray(" 1")}) {
            qputenv(kWindowStateSwitch, value);
            QTemporaryDir output;
            janus::base::PerfSession session(options(output.path())); QVERIFY(session.started());
            QVERIFY(!app->enableGuiWindowStateProbe());
            QVERIFY(!app->registerGuiWindowStateRoot(&root, 1));
            QCOMPARE(root.destroyedConnections(), connections);
            QCOMPARE(app->findChildren<QTimer*>().size(), timers);
            const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
            QCOMPARE(eventCount(events(report), "ui.window_state.enabled"), 0);
        }
    }

    void rootStateObserverCoversGapsWithoutAnyComparisonObserver() {
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        RestoreSwitch privateOff; qunsetenv(kSwitch);
        RestoreSwitch ownerOff(kOwnerSwitch); qunsetenv(kOwnerSwitch);
        RestoreSwitch lifecycleOff("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS"); qunsetenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(!app->enableComparePaintProbe());
        QVERIFY(app->guiWindowStateDiagnosticsActive());
        auto* root = new QWidget;
        QPointer<QWidget> guard = root;
        const auto cleanup = qScopeGuard([&] { if (guard) delete guard.data(); });
        QVERIFY(app->registerGuiWindowStateRoot(root, 1));
        QCOMPARE(root->internalWinId(), WId(0)); QVERIFY(!root->windowHandle());
        // The fixture creates/shows its own window. There is no CompareWindow
        // in either interval, and no observer-triggered show/activate/repaint.
        root->show();
        auto* handle = root->windowHandle(); QVERIFY(handle);
        QWindowStateChangeEvent state(Qt::WindowMaximized);
        QCoreApplication::sendEvent(root, &state);
        QCoreApplication::sendEvent(handle, &state);
        root->hide();
        root->show(); root->hide();
        delete root;
        QVERIFY(guard.isNull());
        const auto observation = app->guiWindowStateDiagnostics();
        QCOMPARE(observation.value("acceptedRegistrations").toInteger(), qint64(1));
        QCOMPARE(observation.value("liveRoots").toInt(), 0);
        QCOMPARE(observation.value("rootsDestroyed").toInteger(), qint64(1));
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.compare.qt.enabled"), 0);
        QCOMPARE(eventCount(trace, "ui.compare.owner.enabled"), 0);
        QCOMPARE(eventCount(trace, "ui.window_state.enabled"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.registered"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.root_destroyed"), 1);
        QVERIFY(eventCount(trace, "ui.window_state.qt_before") >= 6);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_after"), eventCount(trace, "ui.window_state.qt_before"));
        bool windowReceiver = false, oldState = false;
        for (const auto& value : trace) {
            const auto record = value.toObject();
            const auto scalar = record.value("args").toObject().value("value").toInteger();
            windowReceiver |= record.value("name") == "ui.window_state.receiver_kind" && scalar == 2;
            oldState |= record.value("name") == "ui.window_state.event_old_window_state" && scalar == Qt::WindowMaximized;
        }
        QVERIFY(windowReceiver); QVERIFY(oldState);
        QCOMPARE(eventCount(trace, "ui.window_state.observation_failed"), 0);
    }

    void rootStateObserverSurvivesNestedReceiverDeletion() {
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(app->enableGuiWindowStateProbe());
        QPointer<QWidget> root = new QWidget;
        const auto cleanup = qScopeGuard([&] { if (root) delete root.data(); });
        QVERIFY(app->registerGuiWindowStateRoot(root, 1));
        NestedOwnerDeleteFilter filter;
        root->installEventFilter(&filter);
        QWindowStateChangeEvent state(Qt::WindowNoState);
        QCoreApplication::sendEvent(root, &state);
        QVERIFY(filter.entered && filter.nested && root.isNull());
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_before"), 2);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_after"), 2);
        QCOMPARE(eventCount(trace, "ui.window_state.root_destroyed"), 1);
        bool nestedDepth = false, receiverDeleted = false;
        for (const auto& value : trace) {
            const auto record = value.toObject();
            const auto scalar = record.value("args").toObject().value("value").toInteger();
            nestedDepth |= record.value("name") == "ui.window_state.notify_depth" && scalar == 2;
            receiverDeleted |= record.value("name") == "ui.window_state.receiver_deleted" && scalar == 1;
        }
        QVERIFY(nestedDepth); QVERIFY(receiverDeleted);
        QCOMPARE(eventCount(trace, "ui.window_state.observation_failed"), 0);
    }

    void rootStateObserverSkipsWorkerDispatchAndCanDisconnectWhileEnabled() {
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(app->enableGuiWindowStateProbe());
        WindowStateEventReceiver root;
        const int originalConnections = root.destroyedConnections();
        QVERIFY(app->registerGuiWindowStateRoot(&root, 1));
        QVERIFY(root.destroyedConnections() > originalConnections);
        bool delivered = false, workerEnabled = true, workerRegistered = true;
        std::thread worker([&] {
            CustomEventReceiver receiver;
            workerEnabled = app->enableGuiWindowStateProbe();
            workerRegistered = app->registerGuiWindowStateRoot(&root, 1);
            QWindowStateChangeEvent state(Qt::WindowNoState);
            janus::base::perfInstant("test.window_state.worker_event");
            QCoreApplication::sendEvent(&receiver, &state);
            delivered = receiver.received;
        });
        worker.join();
        QVERIFY(delivered); QVERIFY(!workerEnabled); QVERIFY(!workerRegistered);
        qputenv(kWindowStateSwitch, "0");
        QVERIFY(!app->enableGuiWindowStateProbe());
        QCOMPARE(root.destroyedConnections(), originalConnections);
        QCOMPARE(root.internalWinId(), WId(0)); QVERIFY(!root.windowHandle());
        QWindowStateChangeEvent state(Qt::WindowNoState);
        QCoreApplication::sendEvent(&root, &state);
        QCOMPARE(root.critical, 1);
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_before"), 0);
        QCOMPARE(eventCount(trace, "ui.window_state.disabled"), 1);
        QJsonValue workerTid;
        for (const auto& value : trace) {
            const auto row = value.toObject();
            if (row.value("name") == "test.window_state.worker_event") workerTid = row.value("tid");
        }
        QVERIFY(!workerTid.isUndefined());
        for (const auto& value : trace) {
            const auto row = value.toObject();
            if (row.value("name").toString().startsWith("ui.window_state.")) QVERIFY(row.value("tid") != workerTid);
        }
    }

    void rootStateOrdinaryQuotaPreservesCriticalCloseAndDispatch() {
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(app->enableGuiWindowStateProbe());
        WindowStateEventReceiver root;
        QVERIFY(app->registerGuiWindowStateRoot(&root, 2));
        for (quint64 i = 0; i < GuiWindowStateProbe::MaximumQtNotifications + 2; ++i) {
            QEvent ordinary(QEvent::Expose);
            QCoreApplication::sendEvent(&root, &ordinary);
            // Exercise observer quota, not the independently tested 4 MiB
            // trace ring. No processEvents or synthetic dispatch is added.
            if (i % 16 == 15) QTest::qSleep(10);
        }
        QCloseEvent close;
        QCoreApplication::sendEvent(&root, &close);
        QCOMPARE(root.ordinary, int(GuiWindowStateProbe::MaximumQtNotifications + 2));
        QCOMPARE(root.critical, 1);
        const auto diagnostics = app->guiWindowStateDiagnostics();
        QVERIFY(diagnostics.value("qtTruncated").toBool());
        QVERIFY(!diagnostics.value("qtCriticalTruncated").toBool());
        QCOMPARE(diagnostics.value("qtCriticalAccepted").toInteger(), qint64(1));
        app->unregisterGuiWindowStateRoot(&root);
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_truncated"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_critical_truncated"), 0);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_before"), int(GuiWindowStateProbe::MaximumQtNotifications + 1));
        QCOMPARE(eventCount(trace, "ui.window_state.qt_after"), int(GuiWindowStateProbe::MaximumQtNotifications + 1));
        QCOMPARE(eventCount(trace, "ui.window_state.unregistered"), 1);
        QCOMPARE(root.internalWinId(), WId(0));
    }

    void rootStateNotificationCannotCrossCaptureSessions() {
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        QTemporaryDir firstDirectory, secondDirectory;
        GuiWindowStateProbe probe(qApp);
        QWidget root;
        janus::base::PerfSession first(options(firstDirectory.path())); QVERIFY(first.started());
        QVERIFY(probe.enable()); QVERIFY(probe.registerRoot(&root, 1));
        std::unique_ptr<janus::base::PerfSession> second;
        QWindowStateChangeEvent state(Qt::WindowNoState);
        {
            const auto pending = probe.notification(&root, &state);
            const auto report = first.stop(); QVERIFY2(report.complete, qPrintable(report.error));
            second = std::make_unique<janus::base::PerfSession>(options(secondDirectory.path()));
            QVERIFY(second->started());
            QVERIFY(probe.enable()); QVERIFY(probe.registerRoot(&root, 1));
        } // Old capture's pending after-frame must not enter the new session.
        {
            const auto current = probe.notification(&root, &state);
        }
        probe.unregisterRoot(&root);
        const auto report = second->stop(); QVERIFY2(report.complete, qPrintable(report.error));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_before"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.qt_after"), 1);
        for (const auto& value : trace) {
            const auto row = value.toObject();
            if (row.value("name") == "ui.window_state.notify_depth")
                QVERIFY(row.value("args").toObject().value("value").toInteger() >= 0);
        }
        QCOMPARE(eventCount(trace, "ui.window_state.observation_failed"), 0);
    }

    void rootStateRegistrationSlotsReuseWithoutExtendingLifetimeOrBudget() {
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        GuiWindowStateProbe probe(qApp); QVERIFY(probe.enable());
        std::array<QPointer<QWidget>, GuiWindowStateProbe::MaximumRoots> roots;
        const auto cleanup = qScopeGuard([&] { for (auto& root : roots) if (root) delete root.data(); });
        for (auto& root : roots) {
            root = new QWidget;
            QVERIFY(probe.registerRoot(root, 1));
            QCOMPARE(root->internalWinId(), WId(0)); QVERIFY(!root->windowHandle());
        }
        QWidget extra;
        QVERIFY(!probe.registerRoot(&extra, 1)); // All eight simultaneous slots occupied.
        for (auto& root : roots) { delete root.data(); QVERIFY(root.isNull()); }
        // Destruction frees inventory slots, never the per-session registration quota.
        for (quint64 i = GuiWindowStateProbe::MaximumRoots; i < GuiWindowStateProbe::MaximumRegistrations; ++i) {
            roots[0] = new QWidget;
            QVERIFY(probe.registerRoot(roots[0], 2));
            delete roots[0].data(); QVERIFY(roots[0].isNull());
        }
        qputenv(kWindowStateSwitch, "0"); QVERIFY(!probe.enable());
        qputenv(kWindowStateSwitch, "1"); QVERIFY(probe.enable());
        // Re-enabling in this capture cannot refill budgets, reuse serials or
        // emit an unbounded stream of enabled markers.
        QVERIFY(!probe.registerRoot(&extra, 1));
        QVERIFY(!probe.registerRoot(&extra, 1));
        const auto diagnostics = probe.diagnostics();
        QCOMPARE(diagnostics.value("liveRoots").toInt(), 0);
        QCOMPARE(diagnostics.value("acceptedRegistrations").toInteger(), qint64(GuiWindowStateProbe::MaximumRegistrations));
        QCOMPARE(diagnostics.value("rootsDestroyed").toInteger(), qint64(GuiWindowStateProbe::MaximumRegistrations));
        QVERIFY(diagnostics.value("inventoryFull").toBool());
        QVERIFY(diagnostics.value("registrationsTruncated").toBool());
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_state.registered"), int(GuiWindowStateProbe::MaximumRegistrations));
        QCOMPARE(eventCount(trace, "ui.window_state.root_destroyed"), int(GuiWindowStateProbe::MaximumRegistrations));
        QCOMPARE(eventCount(trace, "ui.window_state.inventory_full"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.registrations_truncated"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.enabled"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.observation_failed"), 0);
    }

#ifdef Q_OS_WIN
    void rootStateNativeFixtureMinimizeRestoreIsObservedWithoutComparison() {
        if (QGuiApplication::platformName() != "windows")
            QSKIP("Native state transition test requires a separate windows-platform run.");
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        RestoreSwitch privateOff; qunsetenv(kSwitch);
        RestoreSwitch ownerOff(kOwnerSwitch); qunsetenv(kOwnerSwitch);
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(app->enableGuiWindowStateProbe());
        QWidget root;
        QVERIFY(app->registerGuiWindowStateRoot(&root, 1));
        QCOMPARE(root.internalWinId(), WId(0)); QVERIFY(!root.windowHandle());
        // Explicit fixture actions only. The observer never minimizes,
        // restores or activates; this is not a historical-failure reproduction.
        root.showMinimized();
        QTRY_VERIFY_WITH_TIMEOUT(root.isMinimized() && root.internalWinId()
            && IsIconic(reinterpret_cast<HWND>(root.internalWinId())), 2000);
        root.showNormal();
        QTRY_VERIFY_WITH_TIMEOUT(!root.isMinimized()
            && !IsIconic(reinterpret_cast<HWND>(root.internalWinId())), 2000);
        root.close();
        app->unregisterGuiWindowStateRoot(&root);
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto trace = events(report);
        bool minimized = false, iconic = false, restored = false, generation = false;
        for (const auto& value : trace) {
            const auto row = value.toObject();
            const auto scalar = row.value("args").toObject().value("value").toInteger();
            minimized |= row.value("name") == "ui.window_state.widget_state" && scalar >= 0 && (scalar & Qt::WindowMinimized);
            iconic |= row.value("name") == "ui.window_state.native_iconic" && scalar == 1;
            restored |= iconic && row.value("name") == "ui.window_state.native_iconic" && scalar == 0;
            generation |= row.value("name") == "ui.window_state.hwnd_generation" && scalar > 0;
        }
        QVERIFY(minimized); QVERIFY(iconic); QVERIFY(restored); QVERIFY(generation);
        QCOMPARE(eventCount(trace, "ui.compare.qt.enabled"), 0);
        QCOMPARE(eventCount(trace, "ui.window_state.observation_failed"), 0);
    }

    void rootStateNativeFilterDoesNotConsumeOrChangeExistingWindow() {
        if (QGuiApplication::platformName() != "windows")
            QSKIP("Native root-state test requires a separate windows-platform run.");
        RestoreSwitch restore(kWindowStateSwitch); qputenv(kWindowStateSwitch, "1");
        QWidget root, unrelated;
        root.winId(); unrelated.winId(); // Fixture, never observer, creates HWNDs.
        const auto before = gui_failure_snapshot::nativeWindowState(root);
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path())); QVERIFY(session.started());
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(app->enableGuiWindowStateProbe());
        QVERIFY(app->registerGuiWindowStateRoot(&root, 1));
        auto* dispatcher = QAbstractEventDispatcher::instance(); QVERIFY(dispatcher);
        MSG message{}; message.hwnd = reinterpret_cast<HWND>(root.internalWinId());
        message.message = WM_WINDOWPOSCHANGED;
        qintptr result = 8472;
        for (quint64 i = 0; i < GuiWindowStateProbe::MaximumNativeMessages + 2; ++i) {
            QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
            if (i % 16 == 15) QTest::qSleep(10);
        }
        message.message = WM_SYSCOMMAND; message.wParam = SC_MINIMIZE;
        QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
        message.hwnd = reinterpret_cast<HWND>(unrelated.internalWinId());
        QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
        QCOMPARE(result, qintptr(8472));
        QCOMPARE(gui_failure_snapshot::nativeWindowState(root), before);
        const auto diagnostics = app->guiWindowStateDiagnostics();
        QVERIFY(diagnostics.value("nativeTruncated").toBool());
        QVERIFY(!diagnostics.value("nativeCriticalTruncated").toBool());
        QCOMPARE(diagnostics.value("nativeCriticalAccepted").toInteger(), qint64(1));
        app->unregisterGuiWindowStateRoot(&root);
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.window_state.native_truncated"), 1);
        QCOMPARE(eventCount(trace, "ui.window_state.native"), int(GuiWindowStateProbe::MaximumNativeMessages + 1));
        QCOMPARE(eventCount(trace, "ui.window_state.observation_failed"), 0);
    }
#endif

    void dwellWaitModeParsingIsExact() {
        for (const QString& name : {QStringLiteral("qwait"), QStringLiteral("event-loop")}) {
            const auto parsed = gui_perf_wait::parseMode(name);
            QVERIFY(parsed.has_value());
            QCOMPARE(gui_perf_wait::modeName(*parsed), name);
        }
        for (const QString& invalid : {QString(), QStringLiteral("eventloop"), QStringLiteral("QWAIT"),
                 QStringLiteral(" qwait"), QStringLiteral("qwait ")})
            QVERIFY(!gui_perf_wait::parseMode(invalid));
        QVERIFY(!gui_perf_wait::dwell(gui_perf_wait::Mode::EventLoop, -1).complete());
        QVERIFY(!gui_perf_wait::dwell(gui_perf_wait::Mode::EventLoop, 1, 0).complete());
        // Natural dispatch is serialized here, but must never silently fall
        // back to this helper's nested event loop.
        QCOMPARE(gui_perf_wait::modeName(gui_perf_wait::Mode::ApplicationExec), QStringLiteral("application-exec"));
        QVERIFY(!gui_perf_wait::parseMode(QStringLiteral("application-exec")));
        QVERIFY(!gui_perf_wait::dwell(gui_perf_wait::Mode::ApplicationExec, 0).complete());
    }
    void dwellWaitKeeps500msAndProcessesEvents_data() {
        QTest::addColumn<QString>("mode");
        QTest::newRow("qwait-control") << QStringLiteral("qwait");
        QTest::newRow("event-loop") << QStringLiteral("event-loop");
    }
    void dwellWaitKeeps500msAndProcessesEvents() {
        QFETCH(QString, mode);
        const auto parsed = gui_perf_wait::parseMode(mode);
        QVERIFY(parsed.has_value());
        QObject lifetime;
        CustomEventReceiver receiver;
        QCoreApplication::postEvent(&receiver, new QEvent(QEvent::Type(QEvent::User + 71)));
        QPointer<QObject> before = new QObject, during = new QObject;
        const auto cleanup = qScopeGuard([&] { delete before.data(); delete during.data(); });
        before->deleteLater();
        bool timerProcessed = false;
        QTimer::singleShot(1, &lifetime, [&] { timerProcessed = true; during->deleteLater(); });
        const auto waited = gui_perf_wait::dwell(*parsed, 500, 5000);
        QVERIFY(waited.complete());
        QCOMPARE(waited.mode, *parsed);
        QCOMPARE(waited.requestedMs, 500);
        QVERIFY(waited.elapsedNs() >= 500000000);
        QVERIFY(timerProcessed && receiver.received);
        QVERIFY(before.isNull() && during.isNull());
    }
    void dwellEventLoopTimeoutCannotBecomeSuccess() {
        const auto waited = gui_perf_wait::dwell(gui_perf_wait::Mode::EventLoop, 200, 10);
        QCOMPARE(waited.outcome, gui_perf_wait::Outcome::TimedOut);
        QVERIFY(!waited.complete());
        QVERIFY(waited.elapsedNs() >= 10000000);
    }
    void dwellHeartbeatClassificationKeepsBoundaryGapsSeparate() {
        using namespace gui_perf_wait;
        const QList<DwellWindow> windows{{100, 600}, {800, 1300}};
        const auto inside = classifyInterval(120, 150, windows);
        QCOMPARE(inside.kind, IntervalKind::Inside); QCOMPARE(inside.ordinal, 1);
        QCOMPARE(classifyInterval(50, 150, windows).kind, IntervalKind::Boundary);
        QCOMPARE(classifyInterval(590, 610, windows).kind, IntervalKind::Boundary);
        QCOMPARE(classifyInterval(550, 850, windows).kind, IntervalKind::Boundary);
        QCOMPARE(classifyInterval(600, 800, windows).kind, IntervalKind::Outside);
        QCOMPARE(classifyInterval(850, 900, windows).ordinal, 2);
        QCOMPARE(classifyInterval(-1, 100, windows).kind, IntervalKind::Invalid);
        QCOMPARE(classifyInterval(101, 100, windows).kind, IntervalKind::Invalid);
    }
    void compareFailureSnapshotPreservesStateWithoutCreatingHandles() {
        QWidget parent;
        QWidget comparison(&parent, Qt::Window);
        comparison.setObjectName("compareWindow");
        comparison.resize(820, 610);
        comparison.setUpdatesEnabled(false);
        comparison.setProperty("perfPaintCount", qulonglong(4));
        comparison.setProperty("perfPaintedPaneCount", 2);
        comparison.setProperty("perfHeldBytes", 4096);
        comparison.setProperty("perfHeldCount", 2);
        QObject loader(&comparison);
        loader.setProperty("perfInFlight", 1);
        const auto geometry = comparison.geometry();
        SnapshotEventCounter counter;
        parent.installEventFilter(&counter); comparison.installEventFilter(&counter);
        const auto snapshot = compare_failure_snapshot::capture(parent, &comparison, 4, 4, 60000);
        QCOMPARE(counter.count, 0);
        QCOMPARE(comparison.geometry(), geometry);
        QCOMPARE(comparison.parentWidget(), &parent);
        QVERIFY(!comparison.isVisible() && !comparison.updatesEnabled());
        QCOMPARE(parent.internalWinId(), WId(0)); QCOMPARE(comparison.internalWinId(), WId(0));
        QVERIFY(!parent.windowHandle() && !comparison.windowHandle());
        QCOMPARE(snapshot.value("expectedPaneCount").toInt(), 4);
        const auto props = snapshot.value("properties").toObject();
        QCOMPARE(props.value("perfHeldBytes").toInteger(), qint64(4096));
        QCOMPARE(props.value("perfHeldCount").toInteger(), qint64(2));
        QCOMPARE(snapshot.value("loaders").toArray().size(), 1);
    }
    void compareFailureSnapshotKeepsMissingComparisonUnknown() {
        QWidget parent;
        const auto snapshot = compare_failure_snapshot::capture(parent, nullptr, 2, 0, 60000);
        QVERIFY(snapshot.value("comparison").isNull());
        QVERIFY(snapshot.value("comparisonNative").isNull());
        QVERIFY(snapshot.value("properties").isNull());
        QVERIFY(snapshot.value("loaders").isNull());
        QCOMPARE(parent.internalWinId(), WId(0));
        QVERIFY(!parent.windowHandle());
    }
    void browseFailureSnapshotPreservesStateAndDoesNotCreateHandles() {
        QWidget browser;
        QAbstractScrollArea grid(&browser);
        browser.resize(800, 600); grid.setGeometry(10, 20, 500, 400);
        grid.setUpdatesEnabled(false);
        grid.verticalScrollBar()->setRange(0, 100);
        grid.verticalScrollBar()->setValue(45);
        grid.setProperty("perfPaintCount", qulonglong(7));
        grid.setProperty("perfVisibleComplete", false);
        grid.setProperty("perfCacheBudgetBytes", 64 * 1024 * 1024);
        QObject loader(&browser);
        loader.setProperty("perfInFlight", 0);
        const auto browserGeometry = browser.geometry(), gridGeometry = grid.geometry();
        const auto viewportGeometry = grid.viewport()->geometry();
        const auto children = browser.findChildren<QObject*>();
        SnapshotEventCounter events;
        browser.installEventFilter(&events); grid.installEventFilter(&events); grid.viewport()->installEventFilter(&events);
        const auto snapshot = browse_failure_snapshot::capture(browser, grid, 7, 50, "browse_scroll_return", 60000.0);
        QCOMPARE(events.count, 0);
        QCOMPARE(browser.geometry(), browserGeometry); QCOMPARE(grid.geometry(), gridGeometry);
        QCOMPARE(grid.viewport()->geometry(), viewportGeometry);
        QCOMPARE(browser.findChildren<QObject*>(), children);
        QCOMPARE(grid.parentWidget(), &browser);
        QVERIFY(!browser.isVisible() && !grid.isVisible() && !grid.viewport()->isVisible());
        QVERIFY(!grid.updatesEnabled());
        QCOMPARE(grid.verticalScrollBar()->value(), 45);
        QCOMPARE(grid.property("perfPaintCount").toULongLong(), qulonglong(7));
        QCOMPARE(loader.property("perfInFlight").toInt(), 0);
        for (const auto* widget : {&browser, static_cast<QWidget*>(&grid), grid.viewport()}) {
            QCOMPARE(widget->internalWinId(), WId(0));
            QVERIFY(!widget->windowHandle());
        }
        QCOMPARE(snapshot.value("scroll").toObject().value("target").toInt(), 50);
        QCOMPARE(snapshot.value("scroll").toObject().value("actual").toInt(), 45);
        QCOMPARE(snapshot.value("beforePaintCount").toInteger(), qint64(7));
        QCOMPARE(snapshot.value("afterPaintCount").toInteger(), qint64(7));
        QCOMPARE(snapshot.value("gridProperties").toObject().value("perfCacheBudgetBytes").toInt(), 64 * 1024 * 1024);
        QCOMPARE(snapshot.value("capturePhase").toString(), "after_failed_wait_before_browser_destruction");
    }
    void browseFailureSnapshotEvaluatesAllPredicatesIndependently() {
        QWidget browser;
        QAbstractScrollArea grid(&browser);
        QObject first(&browser), second(&browser);
        grid.setProperty("perfPaintCount", qulonglong(9));
        grid.setProperty("perfVisibleComplete", true);
        first.setProperty("perfInFlight", 3); second.setProperty("perfInFlight", 2);
        auto snapshot = browse_failure_snapshot::capture(browser, grid, 9, 0, "browse_scroll_forward", 60000.0);
        auto predicates = snapshot.value("predicates").toObject();
        QVERIFY(!predicates.value("A_paintCountAdvanced").toBool());
        QVERIFY(!predicates.value("B_noPositiveChildInFlight").toBool());
        QVERIFY(predicates.value("C_visibleComplete").toBool());
        QVERIFY(!predicates.value("waitPredicate").toBool());
        QCOMPARE(snapshot.value("inFlightObjects").toArray().size(), 2);
        grid.setProperty("perfPaintCount", qulonglong(10)); grid.setProperty("perfVisibleComplete", false);
        first.setProperty("perfInFlight", 0); second.setProperty("perfInFlight", 0);
        snapshot = browse_failure_snapshot::capture(browser, grid, 9, 0, "browse_scroll_forward", 60000.0);
        predicates = snapshot.value("predicates").toObject();
        QVERIFY(predicates.value("A_paintCountAdvanced").toBool());
        QVERIFY(predicates.value("B_noPositiveChildInFlight").toBool());
        QVERIFY(!predicates.value("C_visibleComplete").toBool());
        QVERIFY(!predicates.value("waitPredicate").toBool());
    }
    void browseFailureSnapshotLeavesUnavailableStateNull() {
        QWidget browser;
        QAbstractScrollArea grid(&browser);
        const auto snapshot = browse_failure_snapshot::capture(browser, grid, 0, 0, "browse_scroll_return", 60000.0);
        const auto predicates = snapshot.value("predicates").toObject();
        QVERIFY(predicates.value("A_paintCountAdvanced").isNull());
        QVERIFY(predicates.value("C_visibleComplete").isNull());
        // B exactly matches the original scan: absent properties are not
        // positive. Their raw values/count of reporting objects stay unknown/0.
        QVERIFY(predicates.value("B_noPositiveChildInFlight").toBool());
        QVERIFY(!predicates.value("waitPredicate").toBool());
        QVERIFY(snapshot.value("afterPaintCount").isNull());
        QVERIFY(snapshot.value("gridProperties").toObject().value("perfCachePixelBytes").isNull());
        QVERIFY(snapshot.value("inFlightObjects").toArray().isEmpty());
        QVERIFY(snapshot.value("browser").toObject().value("existingQWindow").isNull());
        QVERIFY(snapshot.value("browserNative").toObject().value("window").isNull());
        QVERIFY(snapshot.value("browserNative").toObject().value("owner").isNull());
    }
#ifdef Q_OS_WIN
    void browseFailureSnapshotReadsExistingNativeOwnerWithoutMutation() {
        if (QGuiApplication::platformName() != "windows") QSKIP("Existing HWND snapshot requires Windows platform.");
        QWidget owner;
        QWidget browser(&owner, Qt::Window);
        QAbstractScrollArea grid(&browser);
        // Only the fixture creates handles. Observation may read these two;
        // the grid and viewport must remain alien widgets.
        owner.winId(); browser.winId();
        const auto browserId = browser.internalWinId(), ownerId = owner.internalWinId();
        const auto before = browse_failure_snapshot::browserNativeState(browser);
        const auto snapshot = browse_failure_snapshot::capture(browser, grid, 0, 0, "browse_scroll_forward", 60000.0);
        QCOMPARE(snapshot.value("browserNative").toObject(), before);
        QCOMPARE(browse_failure_snapshot::browserNativeState(browser), before);
        const auto nativeOwner = before.value("owner").toObject();
        QVERIFY(nativeOwner.value("sameProcess").toBool());
        QVERIFY(nativeOwner.value("valid").toBool());
        QCOMPARE(nativeOwner.value("hwnd").toString(), QString::number(ownerId));
        QCOMPARE(browser.internalWinId(), browserId); QCOMPARE(owner.internalWinId(), ownerId);
        QCOMPARE(grid.internalWinId(), WId(0)); QCOMPARE(grid.viewport()->internalWinId(), WId(0));
        QVERIFY(!grid.windowHandle() && !grid.viewport()->windowHandle());
        QCOMPARE(browser.parentWidget(), &owner);
        QVERIFY(!browser.isVisible() && !owner.isVisible());
    }
#endif
    void lifecycleCloseScopeSelectsCurrentDescendantsWithoutCreatingHandles() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path())); QVERIFY(session.started());
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime); QVERIFY(probe.enable());
        QWidget root, unrelated;
        auto* child = new QWidget(&root);
        class HideCounter final : public QObject {
        public:
            int count = 0;
        protected:
            bool eventFilter(QObject*, QEvent* event) override {
                if (event->type() == QEvent::Hide) ++count;
                return false;
            }
        } delivered;
        child->installEventFilter(&delivered);
        const auto observe = [&](QWidget* widget) {
            QEvent event(QEvent::Hide);
            const auto notification = probe.notification(widget, &event);
            QCoreApplication::sendEvent(widget, &event);
        };
        observe(child); // No explicit close scope.
        {
            const auto closing = probe.scopedCloseObservation(&root);
            observe(child); // The only admitted observation.
            observe(&unrelated);
            child->setParent(nullptr);
            observe(child); // Current tree membership, not stale registration.
        }
        observe(child);
        QCOMPARE(delivered.count, 4); // All explicit events still dispatch.
        for (auto* widget : {&root, &unrelated, child}) {
            QCOMPARE(widget->internalWinId(), WId(0));
            QVERIFY(!widget->windowHandle());
        }
        delete child;
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto recorded = events(report);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.close_notify", "X"), 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.close_observation_serial"), 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.observation_failed"), 0);
    }

    void lifecycleCloseScopeRequiresExactSwitchAndRestoresNestedRoot() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path())); QVERIFY(session.started());
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime); QVERIFY(probe.enable());
        QWidget first, second;
        const auto observe = [&](QWidget* widget) {
            QEvent event(QEvent::HideToParent);
            const auto notification = probe.notification(widget, &event);
        };
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "true");
        { const auto invalid = probe.scopedCloseObservation(&first); observe(&first); }
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        {
            const auto outer = probe.scopedCloseObservation(&first);
            observe(&first);
            {
                const auto inner = probe.scopedCloseObservation(&second);
                observe(&first); // Excluded while a different explicit root is current.
                observe(&second);
            }
            observe(&first);
            observe(&second);
        }
        observe(&first);
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        const auto recorded = events(report);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.close_notify", "X"), 3);
        QList<qint64> serials;
        for (const auto& value : recorded) {
            const auto record = value.toObject();
            if (record.value("name") == "ui.lifecycle.close_observation_serial")
                serials.append(record.value("args").toObject().value("value").toInteger());
        }
        QCOMPARE(serials, QList<qint64>({1, 2, 1}));
    }

    void lifecycleCloseObservationSurvivesReceiverDeletionAndReenable() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path())); QVERIFY(session.started());
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime); QVERIFY(probe.enable());
        auto* root = new QWidget;
        auto* child = new QWidget(root);
        QWidget replacement;
        {
            const auto oldScope = probe.scopedCloseObservation(root);
            QEvent event(QEvent::Hide);
            {
                const auto notification = probe.notification(child, &event);
                delete root; // Receiver, active root and parent all disappear.
            }
            qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "0");
            QVERIFY(!probe.enable());
            qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
            QVERIFY(probe.enable());
            const auto newScope = probe.scopedCloseObservation(&replacement);
            { const auto notification = probe.notification(&replacement, &event); }
        }
        QEvent after(QEvent::Hide);
        { const auto notification = probe.notification(&replacement, &after); }
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto recorded = events(report);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.close_notify", "X"), 2);
        int deletedReceivers = 0;
        for (const auto& value : recorded) {
            const auto record = value.toObject();
            if (record.value("name") == "ui.lifecycle.receiver_deleted"
                    && record.value("args").toObject().value("value").toInteger() == 1)
                ++deletedReceivers;
        }
        QCOMPARE(deletedReceivers, 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.observation_failed"), 0);
    }

    void lifecycleCloseBudgetIsSharedAcrossScopesAndSameSessionReenable() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path())); QVERIFY(session.started());
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime); QVERIFY(probe.enable());
        QWidget root;
        const auto observe = [&] {
            QEvent event(QEvent::HideToParent);
            const auto notification = probe.notification(&root, &event);
        };
        for (int round = 0; round != 2; ++round) {
            const auto closing = probe.scopedCloseObservation(&root);
            for (quint64 i = 0; i < GuiLifecycleProbe::MaximumCloseObservations / 2; ++i)
                observe();
        }
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "0"); QVERIFY(!probe.enable());
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1"); QVERIFY(probe.enable());
        { const auto closing = probe.scopedCloseObservation(&root); observe(); observe(); }
        const auto report = session.stop(); QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto recorded = events(report);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.close_notify", "X"),
                 int(GuiLifecycleProbe::MaximumCloseObservations));
        QCOMPARE(eventCount(recorded, "ui.lifecycle.close_notifications_truncated"), 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.critical_truncated"), 0);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.observation_failed"), 0);
    }

    void lifecycleProbeRequiresExactSwitchAndActiveSession() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        QObject lifetime;
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        GuiLifecycleProbe disabled(&lifetime);
        QVERIFY(!disabled.enable());
        for (const auto& value : {QByteArray(), QByteArray("true"), QByteArray("01")}) {
            QTemporaryDir output;
            janus::base::PerfSession session(options(output.path()));
            QVERIFY(session.started());
            qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", value);
            GuiLifecycleProbe probe(&lifetime);
            QVERIFY(!probe.enable());
            QVERIFY(!probe.active());
            const auto report = session.stop();
            QCOMPARE(eventCount(events(report), "ui.lifecycle.enabled"), 0);
        }
    }
    void lifecycleHeartbeatObservationPreservesTimerAndDispatch() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path()));
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime);
        QVERIFY(probe.enable());
        QTimer timer;
        timer.setObjectName("perfHeartbeat");
        timer.setTimerType(Qt::CoarseTimer);
        timer.start(16);
        QSignalSpy spy(&timer, &QTimer::timeout);
        const auto originalId = timer.timerId();
        QTimerEvent event(originalId);
        {
            const auto observation = probe.notification(&timer, &event);
            QCoreApplication::sendEvent(&timer, &event);
        }
        QCOMPARE(spy.count(), 1);
        QCOMPARE(timer.interval(), 16);
        QCOMPARE(timer.timerType(), Qt::CoarseTimer);
        QCOMPARE(timer.timerId(), originalId);
        const auto report = session.stop();
        QVERIFY(report.complete);
        const auto recorded = events(report);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.heartbeat_notify", "i"), 1);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.heartbeat_notify", "X"), 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.event_spontaneous"), 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.event_old_window_state"), 1);
        for (const auto& value : recorded) {
            const auto record = value.toObject();
            const auto scalar = record.value("args").toObject().value("value").toInteger();
            if (record.value("name") == "ui.lifecycle.event_spontaneous") QCOMPARE(scalar, qint64(0));
            if (record.value("name") == "ui.lifecycle.event_old_window_state") QCOMPARE(scalar, qint64(-1));
        }
    }
    void lifecycleDisabledReenableStopsExistingObservationAndCanResume() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path()));
        QVERIFY(session.started());
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime);
        QVERIFY(probe.enable());
        auto* dispatcher = QAbstractEventDispatcher::instance(); QVERIFY(dispatcher);
        QVERIFY(QMetaObject::invokeMethod(dispatcher, "awake", Qt::DirectConnection));
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "0");
        QVERIFY(!probe.enable());
        QVERIFY(!probe.active());
        QVERIFY(QMetaObject::invokeMethod(dispatcher, "awake", Qt::DirectConnection));
        QTimer timer;
        timer.setObjectName("perfHeartbeat");
        timer.start(16);
        QSignalSpy spy(&timer, &QTimer::timeout);
        QTimerEvent event(timer.timerId());
        {
            const auto observation = probe.notification(&timer, &event);
            QCoreApplication::sendEvent(&timer, &event);
        }
        QCOMPARE(spy.count(), 1);
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QVERIFY(probe.enable());
        QVERIFY(QMetaObject::invokeMethod(dispatcher, "awake", Qt::DirectConnection));
        const auto report = session.stop();
        QVERIFY(report.complete);
        const auto recorded = events(report);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.enabled"), 2);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.dispatcher_awake"), 2);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.heartbeat_notify"), 0);
    }
    void lifecycleObservationAllowsReceiverDeletion() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path()));
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime);
        QVERIFY(probe.enable());
        auto* timer = new QTimer;
        timer->setObjectName("perfHeartbeat");
        QTimerEvent event(1);
        {
            const auto observation = probe.notification(timer, &event);
            delete timer;
        }
        const auto report = session.stop();
        QVERIFY(report.complete);
        const auto recorded = events(report);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.heartbeat_notify", "i"), 1);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.heartbeat_notify", "X"), 1);
        bool deletion = false;
        for (const auto& value : recorded) {
            const auto entry = value.toObject();
            if (entry.value("name") == "ui.lifecycle.receiver_deleted")
                deletion |= entry.value("args").toObject().value("value").toInt() == 1;
        }
        QVERIFY(deletion);
    }
    void lifecycleObservationStopsAtBoundWithoutBlockingDispatch() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir output;
        janus::base::PerfSession session(options(output.path()));
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime);
        QVERIFY(probe.enable());
        auto* dispatcher = QAbstractEventDispatcher::instance();
        QVERIFY(dispatcher);
        for (quint64 i = 0; i < GuiLifecycleProbe::MaximumDispatcherObservations + 2; ++i) {
            QVERIFY(QMetaObject::invokeMethod(dispatcher, "awake", Qt::DirectConnection));
            // Test the observer's lifetime quota, not the independent 4MiB
            // trace ring's burst-overflow behavior (covered by PerfTrace).
            // Sleep lets its writer drain without dispatching Qt events or
            // generating extra dispatcher wakeups. Production limits stay 4MiB.
            if ((i + 1) % 128 == 0) QTest::qSleep(10);
        }
        // Exhausting dispatcher observations must neither consume a timer
        // notification nor prevent the still-reserved notification observation.
        QTimer timer;
        timer.setObjectName("perfHeartbeat");
        timer.setTimerType(Qt::CoarseTimer);
        timer.start(16);
        const auto originalId = timer.timerId();
        QSignalSpy spy(&timer, &QTimer::timeout);
        QTimerEvent event(originalId);
        {
            const auto observation = probe.notification(&timer, &event);
            QCoreApplication::sendEvent(&timer, &event);
        }
        QCOMPARE(spy.count(), 1);
        QCOMPARE(timer.timerId(), originalId);
        QCOMPARE(timer.timerType(), Qt::CoarseTimer);
        QCOMPARE(timer.interval(), 16);
        const auto report = session.stop();
        QVERIFY(report.complete);
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto recorded = events(report);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.dispatcher_awake"), int(GuiLifecycleProbe::MaximumDispatcherObservations));
        QCOMPARE(eventCount(recorded, "ui.lifecycle.dispatcher_truncated"), 1);
        QCOMPARE(eventCount(recorded, "ui.lifecycle.notifications_truncated"), 0);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.heartbeat_notify", "i"), 1);
        QCOMPARE(eventPhaseCount(recorded, "ui.lifecycle.heartbeat_notify", "X"), 1);
    }
    void lifecycleNotificationCannotCrossCaptureSessions() {
        RestoreSwitch restore("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS");
        qputenv("JANUS_PERF_GUI_LIFECYCLE_DIAGNOSTICS", "1");
        QTemporaryDir firstOutput, secondOutput;
        janus::base::PerfSession first(options(firstOutput.path()));
        QObject lifetime;
        GuiLifecycleProbe probe(&lifetime);
        QVERIFY(probe.enable());
        QTimer timer;
        timer.setObjectName("perfHeartbeat");
        QTimerEvent event(1);
        std::unique_ptr<janus::base::PerfSession> second;
        {
            const auto observation = probe.notification(&timer, &event);
            first.stop();
            second = std::make_unique<janus::base::PerfSession>(options(secondOutput.path()));
            QVERIFY(second->started());
            QVERIFY(probe.enable());
        }
        const auto report = second->stop();
        QVERIFY(report.complete);
        QCOMPARE(eventCount(events(report), "ui.lifecycle.receiver_deleted"), 0);
        QCOMPARE(eventCount(events(report), "ui.lifecycle.heartbeat_notify"), 0);
    }
    void ownerSwitchIsExactAndCannotEnablePrivateObserver() {
        RestoreSwitch restorePrivate;
        RestoreSwitch restoreOwner(kOwnerSwitch);
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        qputenv(kOwnerSwitch, "1");
        qputenv(kSwitch, "1");
        QVERIFY(!janus::base::perfEnabled());
        QVERIFY(!app->enableComparePaintProbe());
        qunsetenv(kSwitch);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        {
            janus::base::PerfSession session(options(directory.path()));
            QVERIFY(session.started());
            QVERIFY(!app->enableComparePaintProbe());
            const auto report = session.stop();
            QVERIFY2(report.complete, qPrintable(report.error));
            QCOMPARE(eventCount(events(report), "ui.compare.owner.enabled"), 0);
        }
        qputenv(kSwitch, "1");
        for (const QByteArray& value : {QByteArray(), QByteArray("0"), QByteArray("01"),
                 QByteArray("+1"), QByteArray(" 1"), QByteArray("1 "), QByteArray("1")}) {
            qputenv(kOwnerSwitch, value);
            janus::base::PerfSession session(options(directory.path()));
            QVERIFY(session.started());
            QVERIFY(app->enableComparePaintProbe());
            const auto report = session.stop();
            QVERIFY2(report.complete, qPrintable(report.error));
            QCOMPARE(eventCount(events(report), "ui.compare.owner.enabled"), value == "1" ? 1 : 0);
        }
    }

    void ownerInspectionDoesNotCreateNativeWindowOrAlterQtParent() {
        using namespace compare_paint_owner_probe;
        QWidget parent;
        QWidget widget(&parent, Qt::Window);
        const auto first = inspect(&widget);
        const auto second = inspect(&widget);
        QCOMPARE(first, second);
        QCOMPARE(first[ParentPresent], qint64(1));
        QCOMPARE(first[ParentHwnd], qint64(0));
        QCOMPARE(first[ParentWindowHwnd], qint64(0));
        QCOMPARE(first[OwnerHwnd], qint64(-1));
        QCOMPARE(first[OwnerVisible], qint64(-1));
        QCOMPARE(first[OwnerIconic], qint64(-1));
        QCOMPARE(widget.parentWidget(), &parent);
        QCOMPARE(parent.internalWinId(), WId(0));
        QCOMPARE(widget.internalWinId(), WId(0));
        QVERIFY(!parent.windowHandle() && !widget.windowHandle());
    }

    void ownerWatchdogUsesExistingTimerWithoutCreatingNativeWindow() {
        RestoreSwitch restorePrivate; qputenv(kSwitch, "1");
        RestoreSwitch restoreOwner(kOwnerSwitch); qputenv(kOwnerSwitch, "1");
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        {
            QWidget parent;
            janus::ui::CompareWindow window(nullptr, {}, 0, nullptr, &parent);
            bool sampled = false;
            QTimer::singleShot(150, this, [&] { sampled = true; });
            QTRY_VERIFY(sampled);
            QCOMPARE(window.internalWinId(), WId(0));
            QCOMPARE(parent.internalWinId(), WId(0));
            QVERIFY(!window.windowHandle() && !parent.windowHandle());
        }
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0)); QVERIFY(!report.overflow);
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.compare.owner.enabled"), 1);
        QVERIFY(eventCount(trace, "ui.compare.owner.watchdog") > 0);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        for (const auto& value : trace) {
            const auto record = value.toObject();
            if (record.value("name") == "ui.compare.owner.compare_hwnd")
                QCOMPARE(record.value("args").toObject().value("value").toInteger(), qint64(0));
        }
        qint64 spontaneous = -9, oldState = -9;
        for (const auto& value : trace) {
            const auto record = value.toObject();
            const auto name = record.value("name").toString();
            const auto scalar = record.value("args").toObject().value("value").toInteger();
            if (name == "ui.compare.owner.event_spontaneous") spontaneous = scalar;
            if (name == "ui.compare.owner.event_old_window_state") oldState = scalar;
            if (name == "ui.compare.owner.watchdog") {
                QCOMPARE(spontaneous, qint64(-1)); QCOMPARE(oldState, qint64(-1));
            }
        }
    }

    void ownerNotifyCanRecursivelyDeleteParentAndCompare() {
        RestoreSwitch restorePrivate; qputenv(kSwitch, "1");
        RestoreSwitch restoreOwner(kOwnerSwitch); qputenv(kOwnerSwitch, "1");
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        QPointer<QWidget> parent = new QWidget;
        const auto cleanup = qScopeGuard([&] { if (parent) delete parent.data(); });
        QPointer<janus::ui::CompareWindow> window = new janus::ui::CompareWindow(nullptr, {}, 0, nullptr, parent);
        NestedOwnerDeleteFilter filter;
        parent->installEventFilter(&filter);
        QWindowStateChangeEvent event(Qt::WindowNoState);
        QCoreApplication::sendEvent(parent, &event);
        QVERIFY(filter.entered && filter.nested);
        QVERIFY(parent.isNull() && window.isNull());
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0)); QVERIFY(!report.overflow);
        const auto trace = events(report);
        QVERIFY(eventCount(trace, "ui.compare.owner.qt_before") >= 2);
        QVERIFY(eventCount(trace, "ui.compare.owner.qt_after") >= 1);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        qint64 spontaneous = -9, oldState = -9;
        int stateRecords = 0;
        for (const auto& value : trace) {
            const auto record = value.toObject();
            const auto name = record.value("name").toString();
            const auto scalar = record.value("args").toObject().value("value").toInteger();
            if (name == "ui.compare.owner.event_spontaneous") spontaneous = scalar;
            if (name == "ui.compare.owner.event_old_window_state") oldState = scalar;
            if ((name == "ui.compare.owner.qt_before" || name == "ui.compare.owner.qt_after")
                    && scalar == QEvent::WindowStateChange) {
                ++stateRecords;
                QCOMPARE(spontaneous, qint64(0)); QCOMPARE(oldState, qint64(Qt::WindowNoState));
            }
        }
        QVERIFY(stateRecords >= 3);
    }

    void ownerObserverDoesNotInspectWidgetsFromWorkerNotifications() {
        RestoreSwitch restorePrivate; qputenv(kSwitch, "1");
        RestoreSwitch restoreOwner(kOwnerSwitch); qputenv(kOwnerSwitch, "1");
        QTemporaryDir directory;
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        QWidget parent;
        janus::ui::CompareWindow window(nullptr, {}, 0, nullptr, &parent);
        bool received = false;
        std::thread worker([&] {
            CustomEventReceiver receiver; // Only QObject, created and used on this worker.
            QWindowStateChangeEvent event(Qt::WindowNoState);
            janus::base::perfInstant("test.owner.worker_event");
            QCoreApplication::sendEvent(&receiver, &event);
            received = receiver.received;
        });
        worker.join();
        QVERIFY(received);
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "test.owner.worker_event"), 1);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        QJsonValue workerTid;
        for (const auto& value : trace) {
            const auto record = value.toObject();
            if (record.value("name") == "test.owner.worker_event") workerTid = record.value("tid");
        }
        QVERIFY(!workerTid.isNull() && !workerTid.isUndefined());
        for (const auto& value : trace) {
            const auto record = value.toObject();
            if (record.value("name").toString().startsWith("ui.compare.owner."))
                QVERIFY(record.value("tid") != workerTid);
        }
        QCOMPARE(parent.internalWinId(), WId(0)); QCOMPARE(window.internalWinId(), WId(0));
    }

#ifdef Q_OS_WIN
    void ownerReceiverMatchingExcludesUnrelatedAndForeignIdentity() {
        using namespace compare_paint_owner_probe;
        Values values; values.fill(-1);
        values[CompareHwnd] = 100; values[CompareValid] = 1;
        values[OwnerHwnd] = 200; values[OwnerValid] = 1; values[OwnerSameProcess] = 1;
        QCOMPARE(nativeReceiverKind(values, reinterpret_cast<HWND>(quintptr(100))), 1);
        QCOMPARE(nativeReceiverKind(values, reinterpret_cast<HWND>(quintptr(200))), 2);
        QCOMPARE(nativeReceiverKind(values, reinterpret_cast<HWND>(quintptr(300))), 0);
        values[OwnerSameProcess] = 0;
        QCOMPARE(nativeReceiverKind(values, reinterpret_cast<HWND>(quintptr(200))), 0);
        QVERIFY(trackedMessage(WM_SYSCOMMAND)); QVERIFY(trackedMessage(WM_SIZE));
        QVERIFY(trackedMessage(WM_SHOWWINDOW)); QVERIFY(trackedMessage(WM_PAINT));
        QVERIFY(trackedMessage(WM_SETREDRAW)); QVERIFY(trackedMessage(WM_SYNCPAINT));
        QVERIFY(trackedMessage(WM_ERASEBKGND)); QVERIFY(trackedMessage(WM_NCPAINT));
        QVERIFY(trackedMessage(WM_WINDOWPOSCHANGING)); QVERIFY(trackedMessage(WM_DPICHANGED));
        QVERIFY(!trackedMessage(WM_MOUSEMOVE));
    }

    void nativeOwnerIdentityMatchesQtParentAndFilterDoesNotConsumeMessages() {
        if (QGuiApplication::platformName() != "windows")
            QSKIP("Native HWND/owner test requires the windows platform; run the diagnostic test executable natively.");
        using namespace compare_paint_owner_probe;
        RestoreSwitch restorePrivate; qputenv(kSwitch, "1");
        RestoreSwitch restoreOwner(kOwnerSwitch); qputenv(kOwnerSwitch, "1");
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        QWidget unrelated;
        QWidget parent;
        janus::ui::CompareWindow window(nullptr, {}, 0, nullptr, &parent);
        // The fixture explicitly creates its handles. The observer must only
        // read them and must never dispatch these synthetic messages to Win32.
        unrelated.winId(); parent.winId(); window.winId();
        const auto values = inspect(&window);
        QCOMPARE(values[CompareValid], qint64(1));
        QCOMPARE(values[OwnerSameProcess], qint64(1));
        QCOMPARE(values[OwnerHwnd], qint64(parent.internalWinId()));
        QCOMPARE(values[OwnerPid], qint64(GetCurrentProcessId()));
        QCOMPARE(values[OwnerValid], qint64(1));
        QCOMPARE(values[OwnerPlacementAvailable], qint64(1));
        QCOMPARE(values[OwnerQtWidgetExists], qint64(1));
        QCOMPARE(values[OwnerMatchesQtParentWindow], qint64(1));
        auto* dispatcher = QAbstractEventDispatcher::instance(); QVERIFY(dispatcher);
        MSG message{};
        message.hwnd = reinterpret_cast<HWND>(parent.internalWinId());
        message.message = WM_SYSCOMMAND; message.wParam = SC_MINIMIZE;
        qintptr result = 9127;
        QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
        QCOMPARE(result, qintptr(9127));
        QCOMPARE(inspect(&window), values); // No minimization or state mutation.
        message.hwnd = reinterpret_cast<HWND>(unrelated.internalWinId());
        QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
        message.hwnd = reinterpret_cast<HWND>(window.internalWinId());
        message.message = WM_SHOWWINDOW; message.wParam = 0; message.lParam = SW_PARENTCLOSING;
        QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
        message.hwnd = reinterpret_cast<HWND>(parent.internalWinId());
        message.message = WM_PAINT; message.wParam = 0; message.lParam = 0;
        QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
        for (const UINT type : {WM_SETREDRAW, WM_SYNCPAINT, WM_ERASEBKGND, WM_NCPAINT,
                                WM_WINDOWPOSCHANGING, WM_DPICHANGED}) {
            message.message = type; result = 9127;
            QVERIFY(!dispatcher->filterNativeEvent("windows_generic_MSG", &message, &result));
            QCOMPARE(result, qintptr(9127));
        }
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0)); QVERIFY(!report.overflow);
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        int commands = 0, parentHide = 0, parentPaint = 0;
        bool queueObserved = false, updateRegionObserved = false;
        qint64 hwnd = 0, kind = 0, spontaneous = -9, oldState = -9;
        for (const auto& value : trace) {
            const auto record = value.toObject();
            const auto name = record.value("name").toString();
            const auto scalar = record.value("args").toObject().value("value").toInteger();
            if (name == "ui.compare.owner.message_hwnd") hwnd = scalar;
            if (name == "ui.compare.owner.receiver_kind") kind = scalar;
            if (name == "ui.compare.owner.event_spontaneous") spontaneous = scalar;
            if (name == "ui.compare.owner.event_old_window_state") oldState = scalar;
            if (name == "ui.compare.owner.native") {
                QCOMPARE(spontaneous, qint64(-1)); QCOMPARE(oldState, qint64(-1));
            }
            if (name == "ui.compare.owner.native" && scalar == WM_SYSCOMMAND) {
                ++commands; QCOMPARE(hwnd, qint64(parent.internalWinId())); QCOMPARE(kind, qint64(2));
            }
            if (name == "ui.compare.owner.native" && scalar == WM_SHOWWINDOW) {
                ++parentHide; QCOMPARE(hwnd, qint64(window.internalWinId())); QCOMPARE(kind, qint64(1));
            }
            if (name == "ui.compare.owner.native" && scalar == WM_PAINT) {
                ++parentPaint; QCOMPARE(hwnd, qint64(parent.internalWinId())); QCOMPARE(kind, qint64(2));
            }
            queueObserved |= name == "ui.compare.owner.gui_queue_current";
            updateRegionObserved |= name == "ui.compare.owner.native_has_update";
        }
        QCOMPARE(commands, 1); QCOMPARE(parentHide, 1); QCOMPARE(parentPaint, 1);
        QVERIFY(queueObserved); QVERIFY(updateRegionObserved);
    }
#endif

    void queueSwitchIsExactAndCannotEnablePrivateObserver() {
        RestoreSwitch restorePrivate;
        RestoreSwitch restoreQueue(kQueueSwitch);
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        qputenv(kQueueSwitch, "1");
        qunsetenv(kSwitch);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        {
            janus::base::PerfSession session(options(directory.path()));
            QVERIFY(session.started());
            QVERIFY(!app->enableComparePaintProbe());
            const auto report = session.stop();
            QVERIFY2(report.complete, qPrintable(report.error));
            QCOMPARE(eventCount(events(report), "ui.compare.queue.enabled"), 0);
        }
        qputenv(kSwitch, "1");
        for (const QByteArray& value : {QByteArray(), QByteArray("0"), QByteArray("01"),
                 QByteArray("+1"), QByteArray(" 1"), QByteArray("1 "), QByteArray("1")}) {
            qputenv(kQueueSwitch, value);
            janus::base::PerfSession session(options(directory.path()));
            QVERIFY(session.started());
            QVERIFY(app->enableComparePaintProbe());
            const auto report = session.stop();
            QVERIFY2(report.complete, qPrintable(report.error));
            QCOMPARE(eventCount(events(report), "ui.compare.queue.enabled"), value == "1" ? 1 : 0);
        }
    }

    void queueInspectionDoesNotConsumeOrCreateNativeWindow() {
        using namespace compare_paint_queue_probe;
        QWidget widget;
        QObject unrelated;
        QCOMPARE(widget.internalWinId(), WId(0));
        QVERIFY(!widget.windowHandle());
        QCoreApplication::postEvent(&widget, new QEvent(QEvent::User));
        QCoreApplication::postEvent(&widget, new QEvent(QEvent::UpdateRequest), Qt::LowEventPriority);
        QCoreApplication::postEvent(&widget, new QUpdateLaterEvent(widget.rect()));
        QCoreApplication::postEvent(&unrelated, new QEvent(QEvent::UpdateRequest));
        const auto postedBefore = QObjectPrivate::get(&widget)->postedEvents.loadAcquire();
        const auto first = inspect(&widget);
        const auto second = inspect(&widget);
        QCOMPARE(first[Available], qint64(1));
        QCOMPARE(first[MutexBusy], qint64(0));
        QCOMPARE(first[Truncated], qint64(0));
        QCOMPARE(first[WidgetUpdateRequests], qint64(1));
        QCOMPARE(first[WidgetUpdateLater], qint64(1));
        QCOMPARE(first[WindowUpdateRequests], qint64(0));
        QCOMPARE(second[WidgetUpdateRequests], first[WidgetUpdateRequests]);
        QCOMPARE(second[WidgetUpdateLater], first[WidgetUpdateLater]);
        QCOMPARE(QObjectPrivate::get(&widget)->postedEvents.loadAcquire(), postedBefore);
        QCOMPARE(widget.internalWinId(), WId(0));
        QVERIFY(!widget.windowHandle());
        // QObject destruction removes its still-pending events normally.
    }

    void queueInspectionReportsBusyAndTruncationWithoutInventingZero() {
        using namespace compare_paint_queue_probe;
        QWidget widget;
        auto& queue = QObjectPrivate::get(&widget)->threadData.loadAcquire()->postEventList;
        Values busy;
        {
            QMutexLocker lock(&queue.mutex);
            busy = inspect(&widget);
        }
        QCOMPARE(busy[Available], qint64(0));
        QCOMPARE(busy[MutexBusy], qint64(1));
        QCOMPARE(busy[WidgetUpdateRequests], qint64(-1));
        QObject unrelated;
        for (qsizetype i = 0; i <= MaximumScannedSlots; ++i)
            QCoreApplication::postEvent(&unrelated, new QEvent(QEvent::User));
        const auto truncated = inspect(&widget);
        QCOMPARE(truncated[Available], qint64(1));
        QCOMPARE(truncated[Truncated], qint64(1));
        QCOMPARE(truncated[ScannedSlots], qint64(MaximumScannedSlots));
        QVERIFY(truncated[ListSlots] > MaximumScannedSlots);
    }

    void swallowedUpdateIsDistinguishedFromAnUpdateStillQueued() {
        using namespace compare_paint_queue_probe;
        PaintCountingWidget widget;
        widget.resize(200, 120);
        widget.show();
        QVERIFY(QTest::qWaitForWindowExposed(&widget));
        QTRY_VERIFY(widget.paints > 0);
        auto* manager = QWidgetPrivate::get(&widget)->maybeRepaintManager();
        QVERIFY(manager);
        QTRY_VERIFY(!manager->isDirty() && inspect(&widget)[WidgetUpdateRequests] == 0);
        DropUpdateFilter filter;
        widget.installEventFilter(&filter);
        const int painted = widget.paints;
        widget.update();
        const auto queued = inspect(&widget);
        QCOMPARE(queued[WidgetUpdateRequests], qint64(1));
        QVERIFY(manager->isDirty());
        QCoreApplication::sendPostedEvents(&widget, QEvent::UpdateRequest);
        QCOMPARE(filter.dropped, 1);
        const auto swallowed = inspect(&widget);
        QCOMPARE(swallowed[Available], qint64(1));
        QCOMPARE(swallowed[Truncated], qint64(0));
        QCOMPARE(swallowed[WidgetUpdateRequests], qint64(0));
        QCOMPARE(swallowed[SyncDiscardCondition], qint64(0));
        QVERIFY(manager->isDirty());
        QCOMPARE(widget.paints, painted);
        // Qt merges another update into existing dirty state. This proves the
        // probe distinguishes a forced missing dispatch, not its historical cause.
        widget.update();
        QCOMPARE(inspect(&widget)[WidgetUpdateRequests], qint64(0));
        QCOMPARE(widget.paints, painted);
    }

    void queueWatchdogIsBoundedAndDoesNotCreateNativeWindow() {
        RestoreSwitch restorePrivate; qputenv(kSwitch, "1");
        RestoreSwitch restoreQueue(kQueueSwitch); qputenv(kQueueSwitch, "1");
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        {
            janus::ui::CompareWindow window(nullptr, {}, 0);
            bool sampled = false;
            QTimer::singleShot(150, this, [&] { sampled = true; });
            QTRY_VERIFY(sampled);
            QCOMPARE(window.internalWinId(), WId(0));
            QVERIFY(!window.windowHandle());
        }
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        QVERIFY(!report.overflow);
        const auto trace = events(report);
        QCOMPARE(eventCount(trace, "ui.compare.queue.enabled"), 1);
        QVERIFY(eventCount(trace, "ui.compare.queue.sample") > 0);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        for (const auto& value : trace) {
            const auto record = value.toObject();
            if (record.value("name") == "ui.compare.queue.native_valid")
                QCOMPARE(record.value("args").toObject().value("value").toInteger(), qint64(0));
        }
    }

    void exactSwitchRequiresActiveCapture() {
        RestoreSwitch restore;
        auto* app = static_cast<ComparePaintProbeApplication*>(qApp);
        QVERIFY(!janus::base::perfEnabled());
        qputenv(kSwitch, "1");
        QVERIFY(!app->enableComparePaintProbe());
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        for (const QByteArray& value : {QByteArray(), QByteArray("0"), QByteArray("01"),
                 QByteArray("+1"), QByteArray(" 1"), QByteArray("1 "), QByteArray("\t1\n")}) {
            qputenv(kSwitch, value);
            QVERIFY(!app->enableComparePaintProbe());
        }
        {
            janus::ui::CompareWindow window(nullptr, {}, 0);
            QEvent event(QEvent::EnabledChange);
            QCoreApplication::sendEvent(&window, &event);
        }
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        QVERIFY(!report.overflow);
        for (const auto& value : events(report))
            QVERIFY(!value.toObject().value("name").toString().startsWith("ui.compare.qt."));
    }

    void watchdogDoesNotCreateHandleAndDeferredDeleteIsObservedSafely() {
        RestoreSwitch restore; qputenv(kSwitch, "1");
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        QPointer<janus::ui::CompareWindow> window = new janus::ui::CompareWindow(nullptr, {}, 0);
        const auto cleanup = qScopeGuard([&] { if (window) delete window.data(); });
        QCOMPARE(window->internalWinId(), WId(0));
        QVERIFY(!window->windowHandle());
        bool observedPeriodPassed = false;
        QTimer::singleShot(150, this, [&] { observedPeriodPassed = true; });
        QTRY_VERIFY(observedPeriodPassed);
        QCOMPARE(window->internalWinId(), WId(0));
        QVERIFY(!window->windowHandle());
        window->deleteLater();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(window.isNull());
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        QVERIFY(!report.overflow);
        const auto trace = events(report);
        QVERIFY(eventCount(trace, "ui.compare.qt.watchdog") > 0);
        QCOMPARE(eventCount(trace, "ui.compare.qt.widget_deleted_during_notify"), 1);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        for (const auto& value : trace) {
            const auto event = value.toObject();
            if (event.value("name") == "ui.compare.qt.native_id")
                QCOMPARE(event.value("args").toObject().value("value").toInteger(), qint64(0));
        }
    }

    void reentrantNotifyMayDeleteReceiverWithoutPostAccess() {
        RestoreSwitch restore; qputenv(kSwitch, "1");
        QTemporaryDir directory; QVERIFY(directory.isValid());
        janus::base::PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QVERIFY(static_cast<ComparePaintProbeApplication*>(qApp)->enableComparePaintProbe());
        QPointer<janus::ui::CompareWindow> window = new janus::ui::CompareWindow(nullptr, {}, 0);
        const auto cleanup = qScopeGuard([&] { if (window) delete window.data(); });
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        NestedDeleteFilter filter;
        window->installEventFilter(&filter);
        QEvent outerEvent(QEvent::EnabledChange);
        QCoreApplication::sendEvent(window, &outerEvent);
        QVERIFY(filter.entered && filter.nested);
        QVERIFY(window.isNull());
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        QVERIFY(!report.overflow);
        const auto trace = events(report);
        QVERIFY(eventCount(trace, "ui.compare.qt.window_before") > 0);
        QVERIFY(eventCount(trace, "ui.compare.qt.window_after") > 0);
        QCOMPARE(eventCount(trace, "ui.compare.qt.widget_deleted_during_notify"), 1);
        QCOMPARE(eventCount(trace, "ui.compare.qt.observation_failed"), 0);
        bool nestedDepth = false;
        for (const auto& value : trace) {
            const auto event = value.toObject();
            if (event.value("name") == "ui.compare.qt.notify_depth"
                && event.value("args").toObject().value("value").toInteger() >= 2) nestedDepth = true;
        }
        QVERIFY(nestedDepth);
    }
};

int main(int argc, char** argv) {
    ComparePaintProbeApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QtPaintProbeTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "QtPaintProbeTest.moc"
