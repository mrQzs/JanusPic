#include "../libs/ai/worker/WorkerStartupProbe.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace janus;
using namespace janus::ai::detail;
namespace {
struct FakeClock {
    static inline bool enabled = true, failFrequency = false;
    static inline int tickCalls = 0, frequencyCalls = 0, failTick = -1;
    static inline std::array<qint64, 3> values{10000000000000001LL, 10000000000000123LL, 10000000000001003LL};
    static bool requested() noexcept { return enabled; }
    static bool ticks(qint64& value) noexcept {
        const auto index = tickCalls++;
        if (index == failTick || index >= 3) return false;
        value = values[index]; return true;
    }
    static bool frequency(qint64& value) noexcept { ++frequencyCalls; value = 10000000; return !failFrequency; }
    static void reset() { enabled = true; failFrequency = false; tickCalls = frequencyCalls = 0; failTick = -1; }
};
struct Env {
    QByteArray name, previous;
    bool present;
    Env(const char* name, const QByteArray& value)
        : name(name), previous(qgetenv(name)), present(qEnvironmentVariableIsSet(name)) { qputenv(name, value); }
    ~Env() { if (present) qputenv(name.constData(), previous); else qunsetenv(name.constData()); }
};
base::PerfOptions options(const QString& directory) {
    base::PerfOptions options;
    options.outputDirectory = directory; options.sampleProcess = false;
    return options;
}
QList<QJsonObject> events(const base::PerfReport& report) {
    QFile file(report.tracePath);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QList<QJsonObject> result;
    for (const auto& value : QJsonDocument::fromJson(file.readAll()).object()["traceEvents"].toArray()) {
        const auto event = value.toObject();
        if (event["name"].toString().startsWith("ai.worker_startup.")) result.append(event);
    }
    return result;
}
}

class WorkerStartupProbeTest final : public QObject {
    Q_OBJECT
private slots:
    void disabledProbeNeverCallsClockOrPublishes() {
        FakeClock::reset(); FakeClock::enabled = false;
        QTemporaryDir dir; QVERIFY(dir.isValid());
        base::PerfSession session(options(dir.path())); QVERIFY(session.started());
        WorkerStartupProbe<FakeClock> probe;
        probe.qcoreReady(); probe.perfReady(); probe.publish(base::perfNewContext(), true);
        QCOMPARE(FakeClock::tickCalls, 0); QCOMPARE(FakeClock::frequencyCalls, 0);
        const auto report = session.stop(); QVERIFY(report.complete);
        QVERIFY(events(report).isEmpty());
    }
    void exactNativeEnvironmentGate_data() {
        QTest::addColumn<QByteArray>("flag"); QTest::addColumn<QByteArray>("disable");
        QTest::addColumn<bool>("directory"); QTest::addColumn<bool>("expected");
        QTest::newRow("enabled") << QByteArray("1") << QByteArray("0") << true << true;
        QTest::newRow("off") << QByteArray("0") << QByteArray("0") << true << false;
        QTest::newRow("unset") << QByteArray() << QByteArray() << true << false;
        QTest::newRow("alias") << QByteArray("true") << QByteArray() << true << false;
        QTest::newRow("spaces") << QByteArray(" 1") << QByteArray() << true << false;
        QTest::newRow("long") << QByteArray(200, '1') << QByteArray() << true << false;
        QTest::newRow("no-perf") << QByteArray("1") << QByteArray() << false << false;
        QTest::newRow("disabled") << QByteArray("1") << QByteArray("1") << true << false;
        QTest::newRow("disabled-base0") << QByteArray("1") << QByteArray(" +0x01 ") << true << false;
        QTest::newRow("disabled-octal") << QByteArray("1") << QByteArray("01") << true << false;
        QTest::newRow("truncated-disable") << QByteArray("1") << QByteArray(150, '0') << true << false;
    }
    void exactNativeEnvironmentGate() {
        QFETCH(QByteArray, flag); QFETCH(QByteArray, disable); QFETCH(bool, directory); QFETCH(bool, expected);
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const Env f(kWorkerStartupEnvironment, flag), d("JANUS_PERF_DISABLE", disable);
        const Env p("JANUS_PERF_DIR", directory ? dir.path().toUtf8() : QByteArray{});
#ifdef Q_OS_WIN
        QCOMPARE(WorkerStartupPlatform::requested(), expected);
#else
        QVERIFY(!WorkerStartupPlatform::requested());
#endif
        QVERIFY(QDir(dir.path()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
    }
    void backfillKeepsExactTicksContextAndRequiresStartedSession() {
        FakeClock::reset();
        WorkerStartupProbe<FakeClock> probe;
        probe.qcoreReady(); probe.perfReady();
        QTemporaryDir dir; QVERIFY(dir.isValid());
        base::PerfSession session(options(dir.path())); QVERIFY(session.started());
        const auto context = base::perfNewContext({77, 0});
        probe.publish(context, false); // Failed startup cannot be bypassed by an existing capture.
        probe.publish(context, true); probe.publish(context, true);
        const auto report = session.stop(); QVERIFY(report.complete && !report.overflow && !report.droppedEvents);
        const auto recorded = events(report);
        QCOMPARE(recorded.size(), 10); // Exactly one publication.
        QHash<QString, qint64> counters;
        for (const auto& event : recorded) {
            const auto args = event["args"].toObject();
            QCOMPARE(args["operationId"].toString(), QString::number(context.operationId));
            QCOMPARE(args["parentId"].toString(), QStringLiteral("77"));
            counters.insert(event["name"].toString().mid(18), args["value"].toInteger());
        }
        QCOMPARE(counters["available"], 1); QCOMPARE(counters["qpc_frequency"], 10000000);
        const QStringList names{"main_entry", "qcore_ready", "perf_ready"};
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(counters[names[i] + "_ticks"], FakeClock::values[i]);
            QCOMPARE(counters[names[i] + "_ns"], qint64(static_cast<long double>(FakeClock::values[i]) * 1000000000.0L / 10000000));
        }
        QCOMPARE(FakeClock::tickCalls, 3); QCOMPARE(FakeClock::frequencyCalls, 1);
    }
    void failedClockCannotCreateSuccessfulZeroBoundaries() {
        FakeClock::reset(); FakeClock::failTick = 0;
        WorkerStartupProbe<FakeClock> probe;
        probe.qcoreReady(); probe.perfReady();
        QTemporaryDir dir; QVERIFY(dir.isValid());
        base::PerfSession session(options(dir.path())); QVERIFY(session.started());
        probe.publish(base::perfNewContext(), true);
        const auto report = session.stop(); QVERIFY(report.complete);
        const auto recorded = events(report); QCOMPARE(recorded.size(), 4);
        for (const auto& event : recorded) {
            QVERIFY(!event["name"].toString().endsWith("_ticks"));
            QVERIFY(!event["name"].toString().endsWith("_ns"));
            if (event["name"].toString().endsWith("available"))
                QCOMPARE(event["args"].toObject()["value"].toInteger(), 0);
        }
        QCOMPARE(FakeClock::tickCalls, 1); QCOMPARE(FakeClock::frequencyCalls, 0);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WorkerStartupProbe, WorkerStartupProbeTest)
#include "WorkerStartupProbeTest.moc"
