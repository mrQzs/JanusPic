#include <janus/base/PerfTrace.h>
#include "PerfTraceExport.h"
#include "PerfTraceBatch.h"
#include "PerfTraceGzip.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>
#include <future>
#include <array>
#include <atomic>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace janus::base;

namespace {
QByteArray contents(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return file.readAll();
}
QList<QJsonObject> records(const QString& path) {
    QList<QJsonObject> result;
    for (const auto& line : contents(path).split('\n')) {
        if (line.isEmpty()) continue;
        const auto document = QJsonDocument::fromJson(line);
        if (!document.isObject()) continue;
        const auto record = document.object();
        if (record.value("kind") != "batch") { result.push_back(record); continue; }
        QByteArray payload;
        if (!perf_detail::decodeTraceBatch(record, payload)) return {};
        for (const auto& nested : payload.split('\n')) {
            if (nested.isEmpty()) continue;
            const auto event = QJsonDocument::fromJson(nested);
            if (!event.isObject() || event.object().value("kind") == "batch") return {};
            result.push_back(event.object());
        }
    }
    return result;
}
bool hasRecord(const QString& path, const char* key, const QJsonValue& value) {
    for (const auto& record : records(path)) if (record.value(QLatin1String(key)) == value) return true;
    return false;
}
PerfOptions options(const QString& directory, bool sampling = false) {
    PerfOptions value;
    value.outputDirectory = directory;
    value.role = QStringLiteral("test");
    value.sampleIntervalMs = 10;
    value.sampleProcess = sampling;
    return value;
}
QString activeRaw(const QString& directory) {
    const auto paths = QDir(directory).entryList({QStringLiteral("perf-*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    return paths.isEmpty() ? QString{} : QDir(directory).filePath(paths.last() + QStringLiteral("/raw.ndjson"));
}
QString completionPath(const QString& raw) {
    return QDir(QFileInfo(raw).absolutePath()).filePath(QStringLiteral("completion.json"));
}
class Environment final {
public:
    explicit Environment(const char* key) : m_key(key), m_present(qEnvironmentVariableIsSet(key)), m_old(qgetenv(key)) {}
    ~Environment() { if (m_present) qputenv(m_key.constData(), m_old); else qunsetenv(m_key.constData()); }
private:
    QByteArray m_key;
    bool m_present;
    QByteArray m_old;
};
class Child final {
public:
    ~Child() { if (process.state() != QProcess::NotRunning) { process.kill(); process.waitForFinished(3000); } }
    bool start() {
        process.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--perf-test-child")});
        return process.waitForStarted(3000);
    }
    QProcess process;
};
class RaceTasks final {
public:
    RaceTasks() { tasks.reserve(5); }
    ~RaceTasks() {
        release();
        for (auto& task : tasks) if (task.valid()) task.wait();
    }
    template<class Function> void add(Function function) {
        tasks.push_back(std::async(std::launch::async, [gate = ready, function = std::move(function)]() mutable {
            gate.wait();
            function();
        }));
    }
    void finish() {
        release();
        for (auto& task : tasks) task.get();
    }
private:
    void release() { if (!released) { released = true; start.set_value(); } }
    std::promise<void> start;
    std::shared_future<void> ready = start.get_future().share();
    std::vector<std::future<void>> tasks;
    bool released = false;
};

quint32 testAdler32(QByteArrayView bytes) {
    quint32 a = 1, b = 0;
    for (const char byte : bytes) { a = (a + quint8(byte)) % 65521U; b = (b + a) % 65521U; }
    return (b << 16) | a;
}

// Test-only verifier with known plaintext. Member boundaries use the complete
// deterministic ten-byte header in generated fixtures, then verify ISIZE,
// CRC32 and the reconstructed zlib stream. This is not a gzip import API.
bool verifyGzipWithExpected(const QByteArray& gzip, const QByteArray& expected, int* members = nullptr) {
    const QByteArray header("\x1f\x8b\x08\x00\x00\x00\x00\x00\x04\xff", 10);
    qsizetype cursor = 0, decoded = 0;
    int count = 0;
    while (cursor < gzip.size()) {
        if (gzip.mid(cursor, header.size()) != header) return false;
        auto end = gzip.indexOf(header, cursor + header.size());
        if (end < 0) end = gzip.size();
        if (end - cursor < 18) return false;
        const quint32 crc = qFromLittleEndian<quint32>(gzip.constData() + end - 8);
        const quint32 length = qFromLittleEndian<quint32>(gzip.constData() + end - 4);
        if (!length || length > perf_detail::TraceGzipChunkLimit || decoded + length > expected.size()) return false;
        const auto plaintext = expected.mid(decoded, length);
        if (perf_detail::traceCrc32(plaintext) != crc) return false;
        QByteArray zlib(6, '\0');
        qToBigEndian<quint32>(length, zlib.data());
        zlib[4] = '\x78'; zlib[5] = '\x01';
        zlib.append(gzip.constData() + cursor + 10, end - cursor - 18);
        char checksum[4]; qToBigEndian<quint32>(testAdler32(plaintext), checksum);
        zlib.append(checksum, 4);
        if (qUncompress(zlib) != plaintext) return false;
        cursor = end;
        decoded += length;
        ++count;
    }
    if (members) *members = count;
    return decoded == expected.size() && count > 0;
}
} // namespace

class PerfTraceTest : public QObject {
    Q_OBJECT
private slots:
    void init() { perfStop(); }
    void cleanup() { perfStop(); }

    void disabledIsInert() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(!perfEnabled());
        QCOMPARE(perfSessionId(), quint64(0));
        QVERIFY(perfOutputDirectory().isEmpty());
        {
            PerfScope scope("disabled");
            scope.setOutcome("failed");
            perfCounter("bytes", 123);
            perfInstant("instant");
            QCOMPARE(scope.context().operationId, quint64(0));
        }
        QCOMPARE(perfNewContext().operationId, quint64(0));
        QCOMPARE(perfRegisterChild(QCoreApplication::applicationPid()), quint64(0));
        perfUnregisterChild(0);
        perfCounterForSession("disabled_delayed", 1, {}, 0);
        QVERIFY(!perfStop().complete);
        QVERIFY(QDir(directory.path()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty());
    }

    void scopesRestoreContextAndExport() {
        QTemporaryDir directory;
        PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        QCOMPARE(perfOutputDirectory(), directory.path());
        QVERIFY(!perfStart(options(directory.path())));
        PerfContext parent, child;
        {
            PerfScope outer("decode", {}, 4096);
            parent = outer.context();
            QVERIFY(parent.operationId != 0);
            QCOMPARE(perfCurrentContext().operationId, parent.operationId);
            child = perfNewContext();
            QCOMPARE(child.parentId, parent.operationId);
            {
                PerfScope inner("normalize", child, 2048);
                QCOMPARE(perfCurrentContext().operationId, child.operationId);
                perfCounter("pixels", 512);
                inner.setOutcome("cancelled");
            }
            QCOMPARE(perfCurrentContext().operationId, parent.operationId);
            perfInstant("publish", {}, 1);
        }
        QCOMPARE(perfCurrentContext().operationId, quint64(0));
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QVERIFY(!report.overflow);
        QVERIFY(!perfEnabled());
        const auto raw = records(report.rawPath);
        QVERIFY(raw.size() >= 5);
        QCOMPARE(raw.first().value("kind").toString(), QStringLiteral("header"));
        QCOMPARE(raw.first().value("schema").toInt(), 2);
        QCOMPARE(raw.first().value("encoding").toString(), QStringLiteral("ndjson+qcompress-zlib-batches"));
        QCOMPARE(raw.last().value("kind").toString(), QStringLiteral("footer"));
        QCOMPARE(raw.last().value("diagnosticRawBytes").toInteger(), report.rawBytes);
        QCOMPARE(QFileInfo(report.rawPath).size(), report.rawBytes);
        QCOMPARE(QFileInfo(report.tracePath).size(), report.traceBytes);
        QCOMPARE(QFileInfo(report.summaryPath).size(), report.summaryBytes);
        bool foundChild = false, foundCounter = false;
        for (const auto& record : raw) {
            if (record.value("name") == "normalize" && record.value("kind") == "scope") {
                foundChild = true;
                QCOMPARE(record.value("operationId").toString(), QString::number(child.operationId));
                QCOMPARE(record.value("parentId").toString(), QString::number(parent.operationId));
                QCOMPARE(record.value("outcome").toString(), QStringLiteral("cancelled"));
                QVERIFY(record.value("durationNs").toInteger() >= 0);
            }
            if (record.value("name") == "pixels") {
                foundCounter = true;
                QCOMPARE(record.value("operationId").toString(), QString::number(child.operationId));
            }
        }
        QVERIFY(foundChild && foundCounter);
        const auto trace = QJsonDocument::fromJson(contents(report.tracePath));
        QVERIFY(trace.isObject());
        QVERIFY(trace.object().value("traceEvents").toArray().size() >= 4);
        QVERIFY(contents(report.summaryPath).contains("\"normalize\""));
        QVERIFY(contents(report.summaryPath).contains("\"cancelled\""));
        QVERIFY(contents(report.summaryPath).contains("raw_bytes_included_in_process_io"));
        QVERIFY(!contents(report.rawPath).contains(directory.path().toUtf8()));
    }

    void exceptionIsNotSuccess() {
        QTemporaryDir directory;
        PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        try { PerfScope scope("throwing"); throw std::runtime_error("test"); } catch (const std::runtime_error&) {}
        const auto report = session.stop();
        bool found = false;
        for (const auto& record : records(report.rawPath)) if (record.value("kind") == "scope") {
            QCOMPARE(record.value("outcome").toString(), QStringLiteral("exception")); found = true;
        }
        QVERIFY(found);
        QVERIFY(contents(report.summaryPath).contains("\"exception\""));
    }

    void asynchronousContextIsExplicitAndThreadSafe() {
        QTemporaryDir directory;
        PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        PerfScope scope("request");
        const auto parent = scope.context();
        std::vector<std::future<bool>> tasks;
        for (int i = 0; i < 4; ++i) {
            const auto child = perfNewContext(parent);
            tasks.push_back(std::async(std::launch::async, [child] {
                if (perfCurrentContext().operationId != 0) return false;
                PerfScope worker("worker", child);
                for (int n = 0; n < 100; ++n) perfCounter("work", n);
                return perfCurrentContext().operationId == child.operationId;
            }));
        }
        for (auto& task : tasks) QVERIFY(task.get());
        const auto report = session.stop();
        QVERIFY(report.complete);
        QCOMPARE(report.droppedEvents, quint64(0));
        int workers = 0, counters = 0;
        for (const auto& record : records(report.rawPath)) {
            if (record.value("kind") == "scope" && record.value("name") == "worker") ++workers;
            if (record.value("kind") == "counter") ++counters;
        }
        QCOMPARE(workers, 4);
        QCOMPARE(counters, 400);
        const auto footer = records(report.rawPath).last();
        // Four concurrent producers retain all events. The still-live request
        // scope contributes its begin marker, in addition to 8 worker markers.
        QCOMPARE(footer.value("enqueuedEvents").toInteger(), qint64(409));
        QCOMPARE(footer.value("queueWakeThreshold").toInteger(), qint64(64));
        QVERIFY(footer.value("enqueueNotifications").toInteger() < 409);
    }

    void sparseEventsReachDiskWithoutThresholdNotification_data() {
        QTest::addColumn<int>("intervalMs");
        QTest::newRow("test-10ms") << 10;
        QTest::newRow("manual-100ms") << 100;
    }
    void sparseEventsReachDiskWithoutThresholdNotification() {
        QFETCH(int, intervalMs);
        QTemporaryDir directory;
        auto settings = options(directory.path());
        settings.sampleIntervalMs = intervalMs;
        PerfSession capture(settings);
        QVERIFY(capture.started());
        perfInstant("sparse_event");
        // No following producer or stop() may be needed to release a small
        // queue: the original sampling/flush deadlines must still drain it.
        QTRY_VERIFY_WITH_TIMEOUT(hasRecord(activeRaw(directory.path()), "name", "sparse_event"), 3000);
        const auto report = capture.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto footer = records(report.rawPath).last();
        QCOMPARE(footer.value("enqueuedEvents").toInteger(), qint64(1));
        QCOMPARE(footer.value("enqueueNotifications").toInteger(), qint64(0));
        QCOMPARE(footer.value("queueWakeThreshold").toInteger(), qint64(64));
    }

    void stopDrainsABatchBelowTheWakeThreshold() {
        QTemporaryDir directory;
        auto settings = options(directory.path());
        settings.sampleIntervalMs = 100;
        PerfSession capture(settings);
        QVERIFY(capture.started());
        for (int i = 0; i < 7; ++i) perfCounter("last_small_batch", i);
        const auto report = capture.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QCOMPARE(report.droppedEvents, quint64(0));
        const auto raw = records(report.rawPath);
        int count = 0;
        for (const auto& record : raw) if (record.value("name") == "last_small_batch")
            QCOMPARE(record.value("value").toInt(), count++);
        QCOMPARE(count, 7);
        QCOMPARE(raw.last().value("enqueuedEvents").toInteger(), qint64(7));
        QCOMPARE(raw.last().value("enqueueNotifications").toInteger(), qint64(0));
    }

    void previousSessionCannotStopOrWriteIntoNextSession() {
        QTemporaryDir directory;
        auto first = std::make_unique<PerfSession>(options(directory.path()));
        QVERIFY(first->started());
        auto oldScope = std::make_unique<PerfScope>("old_scope");
        const auto firstReport = perfStop();
        const auto preserved = contents(firstReport.rawPath);
        PerfSession second(options(directory.path()));
        QVERIFY(second.started());
        first.reset();
        QVERIFY(perfEnabled());
        oldScope.reset();
        perfInstant("second");
        const auto report = second.stop();
        QVERIFY(report.complete);
        QVERIFY(firstReport.rawPath != report.rawPath);
        QCOMPARE(contents(firstReport.rawPath), preserved);
        QVERIFY(!hasRecord(report.rawPath, "name", "old_scope"));
    }

    void delayedCountersStayBoundToTheirCapture() {
        QTemporaryDir directory;
        PerfSession first(options(directory.path()));
        QVERIFY(first.started());
        const auto firstId = perfSessionId();
        const auto firstContext = perfNewContext();
        QVERIFY(firstId != 0);
        perfCounterForSession("first_delayed", 10, firstContext, firstId);
        const auto firstReport = first.stop();
        QCOMPARE(perfSessionId(), quint64(0));
        QVERIFY(hasRecord(firstReport.rawPath, "name", "first_delayed"));
        PerfSession second(options(directory.path()));
        QVERIFY(second.started());
        QVERIFY(perfSessionId() != firstId);
        perfCounterForSession("stale_delayed", 20, firstContext, firstId);
        perfCounterForSession("zero_token", 30, firstContext, 0);
        perfCounterForSession("second_delayed", 40, perfNewContext(), perfSessionId());
        const auto secondReport = second.stop();
        QVERIFY(secondReport.complete);
        QVERIFY(!hasRecord(secondReport.rawPath, "name", "stale_delayed"));
        QVERIFY(!hasRecord(secondReport.rawPath, "name", "zero_token"));
        QVERIFY(hasRecord(secondReport.rawPath, "name", "second_delayed"));
    }

    void completionReceiptMatchesFinalFilesAndBudget() {
        QTemporaryDir directory;
        const auto settings = options(directory.path());
        PerfSession capture(settings);
        QVERIFY(capture.started());
        const auto path = completionPath(activeRaw(directory.path()));
        QVERIFY(!QFileInfo::exists(path));
        perfCounter("receipt_counter", 17);
        const auto report = capture.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        const auto bytes = contents(path);
        QVERIFY(!bytes.isEmpty() && bytes.size() <= 1024);
        const auto document = QJsonDocument::fromJson(bytes);
        QVERIFY(document.isObject());
        const auto receipt = document.object();
        QCOMPARE(receipt.value("schema").toInt(), 1);
        QCOMPARE(receipt.value("complete").toBool(), report.complete);
        QCOMPARE(receipt.value("error").toString(), report.error);
        QCOMPARE(receipt.value("overflow").toBool(), report.overflow);
        QCOMPARE(receipt.value("droppedEvents").toInteger(), qint64(report.droppedEvents));
        QCOMPARE(receipt.value("rawBytes").toInteger(), QFileInfo(report.rawPath).size());
        QCOMPARE(receipt.value("traceBytes").toInteger(), QFileInfo(report.tracePath).size());
        QCOMPARE(receipt.value("summaryBytes").toInteger(), QFileInfo(report.summaryPath).size());
        QVERIFY(report.rawBytes + report.traceBytes + report.summaryBytes + bytes.size() <= settings.maxOutputBytes);
    }

    void completionReceiptReportsExportFailure() {
        QTemporaryDir directory;
        PerfSession capture(options(directory.path()));
        QVERIFY(capture.started());
        const auto raw = activeRaw(directory.path());
        const auto output = QFileInfo(raw).absoluteDir();
        QVERIFY(QDir().mkpath(output.filePath(QStringLiteral("summary.csv"))));
        perfCounter("before_failed_export", 1);
        const auto report = capture.stop();
        QVERIFY(!report.complete);
        QCOMPARE(report.error, QStringLiteral("trace_export_open_failed"));
        const auto receipt = QJsonDocument::fromJson(contents(completionPath(raw))).object();
        QVERIFY(!receipt.isEmpty());
        QVERIFY(!receipt.value("complete").toBool(true));
        QCOMPARE(receipt.value("error").toString(), report.error);
    }

    void completionWriteFailureDoesNotClaimSuccessOrOverwrite() {
        QTemporaryDir directory;
        PerfSession capture(options(directory.path()));
        QVERIFY(capture.started());
        const auto path = completionPath(activeRaw(directory.path()));
        const QByteArray preserved("existing unrelated content");
        QFile blocker(path); QVERIFY(blocker.open(QIODevice::WriteOnly));
        QCOMPARE(blocker.write(preserved), preserved.size()); blocker.close();
        const auto report = capture.stop();
        QVERIFY(!report.complete);
        QCOMPARE(report.error, QStringLiteral("trace_completion_write_failed"));
        QCOMPARE(contents(path), preserved);
        QVERIFY(!perfEnabled());
    }

    void unfinishedScopeHasBeginMarkerWithoutSuccessfulSummary() {
        QTemporaryDir directory;
        PerfSession capture(options(directory.path()));
        QVERIFY(capture.started());
        auto unfinished = std::make_unique<PerfScope>("unfinished_inference");
        const auto report = capture.stop();
        unfinished.reset();
        bool begin = false, complete = false;
        for (const auto& record : records(report.rawPath)) {
            if (record.value("name") != "unfinished_inference") continue;
            begin |= record.value("kind") == "scope_begin";
            complete |= record.value("kind") == "scope";
        }
        QVERIFY(begin);
        QVERIFY(!complete);
        QVERIFY(!contents(report.summaryPath).contains("unfinished_inference"));
        QVERIFY(contents(report.tracePath).contains("\"stageState\":\"begin\""));
    }

    void concurrentCaptureRotationKeepsEventTimestampsWithinSession() {
        struct Producers {
            std::atomic_bool running{true};
            std::vector<std::future<void>> tasks;
            ~Producers() { running.store(false); for (auto& task : tasks) task.wait(); }
        } producers;
        for (int i = 0; i < 2; ++i) producers.tasks.push_back(std::async(std::launch::async, [&] {
            while (producers.running.load()) { perfInstant("rotation"); std::this_thread::yield(); }
        }));
        for (int iteration = 0; iteration < 4; ++iteration) {
            QTemporaryDir directory;
            PerfSession capture(options(directory.path()));
            QVERIFY(capture.started());
            QTRY_VERIFY_WITH_TIMEOUT(hasRecord(activeRaw(directory.path()), "name", "rotation"), 3000);
            const auto report = capture.stop();
            const auto raw = records(report.rawPath);
            QVERIFY(!raw.isEmpty());
            const auto started = raw.first().value("timestampNs").toInteger();
            const auto finished = raw.last().value("timestampNs").toInteger();
            for (const auto& record : raw) if (record.value("name") == "rotation") {
                const auto time = record.value("timestampNs").toInteger();
                QVERIFY(time >= started);
                QVERIFY(time <= finished);
            }
        }
    }

    void boundedOverflowIsExplicitAndFilesRemainValid() {
        QTemporaryDir directory;
        auto settings = options(directory.path());
        settings.bufferBytes = 4096;
        settings.maxOutputBytes = 65536;
        PerfSession session(settings);
        QVERIFY(session.started());
        for (int i = 0; i < 50000; ++i) perfCounter("burst", i);
        const auto report = session.stop();
        QVERIFY(report.overflow);
        QVERIFY(report.droppedEvents > 0);
        const auto completion = contents(completionPath(report.rawPath));
        QVERIFY(!completion.isEmpty() && completion.size() <= 1024);
        QVERIFY(QJsonDocument::fromJson(completion).object().value("overflow").toBool());
        QVERIFY(report.rawBytes + report.traceBytes + report.summaryBytes + completion.size() <= settings.maxOutputBytes);
        QVERIFY(QJsonDocument::fromJson(contents(report.tracePath)).isObject());
        QVERIFY(records(report.rawPath).last().value("overflow").toBool());
        QVERIFY(contents(report.summaryPath).contains("\"overflow\""));
    }

    void compressedBatchesPreserveRecordsAndBoundPayloads() {
        QTemporaryDir directory;
        PerfSession session(options(directory.path()));
        QVERIFY(session.started());
        constexpr int eventCount = 2000;
        for (int i = 0; i < eventCount; ++i) perfCounter("compressed_sequence", i);
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QVERIFY(!report.overflow);
        QCOMPARE(report.droppedEvents, quint64(0));
        qint64 expandedBytes = 0;
        int batchCount = 0;
        const auto physical = contents(report.rawPath).split('\n');
        QCOMPARE(QJsonDocument::fromJson(physical.first()).object().value("kind").toString(), QStringLiteral("header"));
        QCOMPARE(QJsonDocument::fromJson(physical.at(physical.size() - 2)).object().value("kind").toString(), QStringLiteral("footer"));
        for (int i = 1; i + 2 < physical.size(); ++i) {
            QVERIFY(physical[i].size() + 1 <= perf_detail::TraceLineLimit);
            const auto batch = QJsonDocument::fromJson(physical[i]).object();
            QCOMPARE(batch.value("kind").toString(), QStringLiteral("batch"));
            QByteArray payload;
            QVERIFY(perf_detail::decodeTraceBatch(batch, payload));
            QVERIFY(payload.size() <= perf_detail::TraceBatchLimit);
            QVERIFY(payload.endsWith('\n'));
            expandedBytes += payload.size();
            ++batchCount;
        }
        QVERIFY(batchCount > 1);
        QVERIFY(report.rawBytes < expandedBytes / 2);
        int count = 0;
        for (const auto& record : records(report.rawPath)) if (record.value("kind") == "counter") {
            QCOMPARE(record.value("name").toString(), QStringLiteral("compressed_sequence"));
            QCOMPARE(record.value("value").toInt(), count++);
        }
        QCOMPARE(count, eventCount);
        const auto trace = QJsonDocument::fromJson(contents(report.tracePath));
        QCOMPARE(trace.object().value("traceEvents").toArray().size(), eventCount + 1);
    }

    void gzipMemberRoundTripChecksTrailerAndExactBound() {
        QCOMPARE(perf_detail::traceCrc32(QByteArrayView("123456789")), quint32(0xcbf43926U));
        QCOMPARE(perf_detail::traceCrc32(QByteArrayView()), quint32(0));
        QByteArray bytes(perf_detail::TraceGzipChunkLimit, '\0');
        quint32 state = 0x13579bdf;
        for (auto& byte : bytes) {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            byte = char(state & 0xff);
        }
        const auto member = perf_detail::encodeTraceGzipMember(bytes);
        QVERIFY(!member.isEmpty());
        QVERIFY(verifyGzipWithExpected(member, bytes));
        QVERIFY(perf_detail::encodeTraceGzipMember(bytes + 'x').isEmpty());
        QVERIFY(perf_detail::encodeTraceGzipMember({}).isEmpty());
        auto corrupt = member;
        corrupt[corrupt.size() - 8] = char(quint8(corrupt.at(corrupt.size() - 8)) ^ 1);
        QVERIFY(!verifyGzipWithExpected(corrupt, bytes));
        corrupt = member;
        qToLittleEndian<quint32>(quint32(perf_detail::TraceGzipChunkLimit + 1), corrupt.data() + corrupt.size() - 4);
        QVERIFY(!verifyGzipWithExpected(corrupt, bytes));
        QVERIFY(!verifyGzipWithExpected(member.chopped(1), bytes));
        corrupt = member; corrupt[0] = 'x';
        QVERIFY(!verifyGzipWithExpected(corrupt, bytes));
    }

    void gzipWriterReservesValidTailWhenBudgetIsExhausted() {
        QByteArray output;
        QBuffer file(&output); QVERIFY(file.open(QIODevice::WriteOnly));
        constexpr qint64 budget = 8192;
        perf_detail::TraceGzipWriter writer(file, budget);
        QByteArray expected("[");
        QVERIFY(writer.append(expected));
        quint32 state = 0x2468ace1;
        bool rejected = false;
        for (int i = 0; i < 1000; ++i) {
            QByteArray value;
            for (int character = 0; character < 256; ++character) {
                state ^= state << 13; state ^= state >> 17; state ^= state << 5;
                value += char('a' + state % 26);
            }
            auto fragment = QJsonDocument(QJsonObject{{"value", QString::fromLatin1(value)}}).toJson(QJsonDocument::Compact);
            if (i) fragment.prepend(',');
            if (!writer.append(fragment)) { rejected = true; break; }
            expected += fragment;
        }
        QVERIFY(rejected);
        QVERIFY(writer.overflowed());
        QVERIFY(!writer.failed());
        QVERIFY(writer.append(QByteArrayView("]"), 0));
        expected += ']';
        QVERIFY(writer.flush());
        QVERIFY(output.size() <= budget);
        int members = 0;
        QVERIFY(verifyGzipWithExpected(output, expected, &members));
        QVERIFY(members > 1);
        QVERIFY(QJsonDocument::fromJson(expected).isArray());

        QByteArray unused;
        QBuffer tooSmall(&unused); QVERIFY(tooSmall.open(QIODevice::WriteOnly));
        perf_detail::TraceGzipWriter tiny(tooSmall, 1);
        QVERIFY(!tiny.append(QByteArrayView("[]")));
        QVERIFY(tiny.overflowed());
        QVERIFY(unused.isEmpty());
        perf_detail::TraceGzipWriter invalid(tooSmall, 1000000);
        QVERIFY(!invalid.append(QByteArray(perf_detail::TraceGzipChunkLimit + 1, 'x')));
        QVERIFY(invalid.failed());
        QVERIFY(unused.isEmpty());
    }

    void gzipExportMatchesEveryUncompressedTimelineByte() {
        QTemporaryDir directory;
        PerfReport plain;
        plain.rawPath = directory.filePath("raw.ndjson");
        plain.tracePath = directory.filePath("trace.json");
        plain.summaryPath = directory.filePath("summary.csv");
        plain.complete = true;
        QFile raw(plain.rawPath); QVERIFY(raw.open(QIODevice::WriteOnly));
        auto write = [&](const QJsonObject& record) {
            const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
            return raw.write(bytes) == bytes.size();
        };
        QVERIFY(write({{"kind", "header"}, {"schema", 2}, {"pid", 42}, {"role", "gzip-test"}}));
        constexpr int eventCount = 3000;
        for (int i = 0; i < eventCount; ++i)
            QVERIFY(write({{"kind", "counter"}, {"name", "ordered"}, {"pid", 42}, {"tid", 7},
                {"timestampNs", qint64(i) * 1000000}, {"value", i}, {"operationId", "123"}, {"parentId", "12"}}));
        QVERIFY(write({{"kind", "footer"}, {"complete", true}}));
        plain.rawBytes = raw.size(); raw.close();
        auto compressed = plain;
        compressed.tracePath = directory.filePath("trace.json.gz");
        compressed.summaryPath = directory.filePath("summary-gzip.csv");
        perf_detail::exportTrace(plain, 64LL * 1024 * 1024);
        perf_detail::exportTrace(compressed, 64LL * 1024 * 1024, true);
        QVERIFY2(plain.complete, qPrintable(plain.error));
        QVERIFY2(compressed.complete, qPrintable(compressed.error));
        QVERIFY(!plain.overflow && !compressed.overflow);
        const auto expected = contents(plain.tracePath);
        int members = 0;
        QVERIFY(verifyGzipWithExpected(contents(compressed.tracePath), expected, &members));
        QVERIFY(members > 1);
        QVERIFY(compressed.traceBytes < plain.traceBytes / 2);
        QCOMPARE(QJsonDocument::fromJson(expected).object().value("traceEvents").toArray().size(), eventCount + 1);
        QCOMPARE(compressed.traceBytes, QFileInfo(compressed.tracePath).size());
        QVERIFY(compressed.rawBytes + compressed.traceBytes + compressed.summaryBytes < 64LL * 1024 * 1024);
    }

    void gzipSessionIsOptInAndKeepsBoundedReceipt() {
        QTemporaryDir directory;
        auto settings = options(directory.path());
        settings.compressedTimeline = true;
        PerfSession session(settings); QVERIFY(session.started());
        for (int i = 0; i < 1000; ++i) perfCounter("gzip_session", i);
        const auto report = session.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QVERIFY(!report.overflow);
        QCOMPARE(report.droppedEvents, quint64(0));
        QVERIFY(report.tracePath.endsWith("/trace.json.gz"));
        const auto header = records(report.rawPath).first();
        QCOMPARE(header.value("timelineCompression").toString(), QStringLiteral("gzip-members"));
        QCOMPARE(header.value("rawBudgetBytes").toInteger(), settings.maxOutputBytes / 2);
        QCOMPARE(header.value("bufferBytes").toInteger(), qint64(4 * 1024 * 1024));
        const auto receipt = contents(completionPath(report.rawPath));
        QVERIFY(QJsonDocument::fromJson(receipt).object().value("complete").toBool());
        QVERIFY(report.rawBytes + report.traceBytes + report.summaryBytes + receipt.size() <= settings.maxOutputBytes);
        auto plain = report;
        plain.tracePath = directory.filePath("control-trace.json");
        plain.summaryPath = directory.filePath("control-summary.csv");
        perf_detail::exportTrace(plain, settings.maxOutputBytes);
        QVERIFY(verifyGzipWithExpected(contents(report.tracePath), contents(plain.tracePath)));
    }

    void gzipEnvironmentFlagIsExplicit() {
        Environment saveDir("JANUS_PERF_DIR"), saveDisable("JANUS_PERF_DISABLE"),
            saveCompression("JANUS_PERF_COMPRESS_TIMELINE");
        QTemporaryDir directory;
        qputenv("JANUS_PERF_DIR", directory.path().toUtf8());
        qunsetenv("JANUS_PERF_DISABLE");
        for (const auto value : {QByteArray("0"), QByteArray("1")}) {
            qputenv("JANUS_PERF_COMPRESS_TIMELINE", value);
            QVERIFY(perfStartFromEnvironment("gzip-environment"));
            perfInstant("flag");
            const auto report = perfStop();
            QVERIFY2(report.complete, qPrintable(report.error));
            QCOMPARE(report.tracePath.endsWith(".gz"), value == "1");
            QCOMPARE(records(report.rawPath).first().value("rawBudgetBytes").toInteger(),
                     qint64(64 * 1024 * 1024 / (value == "1" ? 2 : 4)));
        }
    }

    void batchCodecAcceptsItsExactLimit() {
        // Low-compressibility valid NDJSON tests the encoded-size allowance as
        // well as the exact uncompressed boundary, independently of the queue.
        QByteArray payload;
        quint32 state = 0x23456789;
        for (int row = 0; row < perf_detail::TraceBatchLimit / 64; ++row) {
            payload += "{\"v\":\"";
            for (int i = 0; i < 55; ++i) {
                state ^= state << 13; state ^= state >> 17; state ^= state << 5;
                payload += char('!' + (state % 90));
                // Quotes and backslashes require escaping; use printable
                // replacements so each row remains exactly 64 bytes long.
                if (payload.back() == '"' || payload.back() == '\\') payload.back() = '~';
            }
            payload += "\"}\n";
        }
        QCOMPARE(payload.size(), perf_detail::TraceBatchLimit);
        const auto encoded = perf_detail::encodeTraceBatch(payload);
        QVERIFY(!encoded.isEmpty());
        QVERIFY(encoded.size() <= perf_detail::TraceLineLimit);
        QByteArray decoded;
        QVERIFY(perf_detail::decodeTraceBatch(QJsonDocument::fromJson(encoded).object(), decoded));
        QCOMPARE(decoded, payload);
        QVERIFY(perf_detail::encodeTraceBatch(payload + '\n').isEmpty());
        QVERIFY(perf_detail::encodeTraceBatch(payload.chopped(1)).isEmpty());
        QVERIFY(perf_detail::encodeTraceBatch({}).isEmpty());
    }

    void exporterRejectsMalformedBatches_data() {
        QTest::addColumn<QByteArray>("badLine");
        auto envelope = [](const QByteArray& compressed) {
            return QJsonDocument(QJsonObject{{"kind", "batch"}, {"codec", "qcompress-zlib"},
                {"data", QString::fromLatin1(compressed.toBase64())}}).toJson(QJsonDocument::Compact) + '\n';
        };
        const auto valid = perf_detail::encodeTraceBatch("{\"kind\":\"instant\",\"name\":\"test\"}\n");
        auto object = QJsonDocument::fromJson(valid).object();
        object.insert("codec", "unknown");
        QTest::newRow("codec") << QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
        object.insert("codec", "qcompress-zlib"); object.insert("data", "***");
        QTest::newRow("base64") << QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
        auto compressed = qCompress("{}\n");
        qToBigEndian<quint32>(quint32(perf_detail::TraceBatchLimit + 1), compressed.data());
        QTest::newRow("declared-size-limit") << envelope(compressed);
        compressed = qCompress("{}\n");
        qToBigEndian<quint32>(4, compressed.data());
        QTest::newRow("declared-size-mismatch") << envelope(compressed);
        QTest::newRow("missing-newline") << envelope(qCompress("{}"));
        QTest::newRow("nested-batch") << perf_detail::encodeTraceBatch(valid);
        QTest::newRow("record-size-limit") << perf_detail::encodeTraceBatch(
            QByteArray("{\"value\":\"") + QByteArray(perf_detail::TraceRecordLimit, 'x') + "\"}\n");
        QTest::newRow("physical-line-limit") << QByteArray(perf_detail::TraceLineLimit, 'x') + '\n';
    }

    void exporterRejectsMalformedBatches() {
        QFETCH(QByteArray, badLine);
        QTemporaryDir directory;
        PerfReport report;
        report.rawPath = directory.filePath("raw.ndjson");
        report.tracePath = directory.filePath("trace.json");
        report.summaryPath = directory.filePath("summary.csv");
        report.complete = true;
        QFile raw(report.rawPath); QVERIFY(raw.open(QIODevice::WriteOnly));
        const QByteArray bytes = QByteArray("{\"kind\":\"header\",\"schema\":2}\n") + badLine
            + "{\"kind\":\"footer\",\"complete\":true}\n";
        QCOMPARE(raw.write(bytes), bytes.size());
        report.rawBytes = raw.size(); raw.close();
        perf_detail::exportTrace(report, 64LL * 1024 * 1024);
        QVERIFY(!report.complete);
        QVERIFY(!report.error.isEmpty());
        const auto trace = QJsonDocument::fromJson(contents(report.tracePath));
        QVERIFY(trace.isObject());
        QVERIFY(!trace.object().value("janus").toObject().value("complete").toBool());
        auto compressed = report;
        compressed.complete = true;
        compressed.error.clear();
        compressed.tracePath = directory.filePath("trace.json.gz");
        compressed.summaryPath = directory.filePath("summary-gzip.csv");
        perf_detail::exportTrace(compressed, 64LL * 1024 * 1024, true);
        QVERIFY(!compressed.complete);
        QVERIFY(!compressed.error.isEmpty());
        QVERIFY(verifyGzipWithExpected(contents(compressed.tracePath), contents(report.tracePath)));
    }

    void invalidOptionsAndOutputFailureStayDisabled() {
        QTemporaryDir directory;
        auto settings = options(directory.path());
        settings.bufferBytes = 4 * 1024 * 1024 + 1;
        QVERIFY(!perfStart(settings));
        settings = options(directory.path()); settings.sampleIntervalMs = 0;
        QVERIFY(!perfStart(settings));
        settings = options(QStringLiteral("relative"));
        QVERIFY(!perfStart(settings));
        QFile blocker(directory.filePath(QStringLiteral("file")));
        QVERIFY(blocker.open(QIODevice::WriteOnly)); blocker.close();
        settings = options(blocker.fileName());
        QVERIFY(!perfStart(settings));
        QVERIFY(!perfEnabled());
    }

    void environmentIsOptInAndPropagatesParent() {
        Environment saveDir("JANUS_PERF_DIR"), saveDisable("JANUS_PERF_DISABLE"),
            saveParent("JANUS_PERF_PARENT_ID"), saveMode("JANUS_PERF_MODE"), saveInterval("JANUS_PERF_SAMPLE_MS");
        QTemporaryDir directory;
        qunsetenv("JANUS_PERF_DIR"); qunsetenv("JANUS_PERF_DISABLE"); qunsetenv("JANUS_PERF_SAMPLE_MS");
        QVERIFY(!perfStartFromEnvironment("test"));
        qputenv("JANUS_PERF_DIR", directory.path().toUtf8());
        qputenv("JANUS_PERF_DISABLE", "1");
        QVERIFY(!perfStartFromEnvironment("test"));
        qunsetenv("JANUS_PERF_DISABLE");
        qputenv("JANUS_PERF_PARENT_ID", "123456789"); qputenv("JANUS_PERF_MODE", "test");
        QVERIFY(perfStartFromEnvironment("environment_test"));
        QCOMPARE(perfNewContext().parentId, quint64(123456789));
        const auto report = perfStop();
        QCOMPARE(records(report.rawPath).first().value("sampleIntervalMs").toInt(), 10);
    }

    void childUsesRetainedHandleAndFinalSample() {
        QTemporaryDir directory;
        PerfSession session(options(directory.path(), true));
        QVERIFY(session.started());
        Child child;
        QVERIFY(child.start());
        const qint64 pid = child.process.processId();
        const auto context = perfNewContext();
        const auto token = perfRegisterChild(pid, context);
        QVERIFY(token != 0);
        QTRY_VERIFY_WITH_TIMEOUT(hasRecord(activeRaw(directory.path()), "processCount", 2), 3000);
        child.process.kill();
        QVERIFY(child.process.waitForFinished(3000));
        perfUnregisterChild(token);
        perfUnregisterChild(token); // Idempotent stale-token handling.
        const auto report = session.stop();
        bool foundSample = false, foundFinal = false;
        for (const auto& record : records(report.rawPath)) {
            if (record.value("kind") != "sample" || record.value("pid").toInteger() != pid) continue;
            foundSample = true;
            QCOMPARE(record.value("operationId").toString(), QString::number(context.operationId));
            if (record.value("final").toBool()) foundFinal = true;
#ifdef Q_OS_WIN
            QVERIFY(record.value("cpuAvailable").toBool());
            QVERIFY(record.value("creationTime100ns").toString() != QStringLiteral("0"));
#endif
        }
        QVERIFY(foundSample && foundFinal);
        QVERIFY(contents(report.rawPath).contains("process_logical_io_includes_diagnostic_writes"));
        QVERIFY(!contents(report.rawPath).contains("workingSetSum"));
    }

    void unavailableProcessIsNotReportedAsZero() {
        QTemporaryDir directory;
        PerfSession session(options(directory.path(), true));
        QVERIFY(session.started());
        const auto token = perfRegisterChild(0x7fffffff);
        QVERIFY(token != 0);
        perfUnregisterChild(token);
        const auto report = session.stop();
        bool found = false;
        for (const auto& record : records(report.rawPath)) {
            if (record.value("kind") != "sample" || record.value("pid").toInteger() != 0x7fffffff) continue;
            found = true;
            QVERIFY(!record.value("memoryAvailable").toBool());
            QVERIFY(record.value("privateBytes").isNull());
            QVERIFY(record.value("ioReadBytes").isNull());
            QVERIFY(record.value("memoryError").toInt() != 0);
        }
        QVERIFY(found);
        QVERIFY(contents(report.summaryPath).contains("\"unavailable\""));
    }

    void concurrentChildLifecycleAndStopPreserveFinalSamples_data() {
        QTest::addColumn<bool>("registerRace");
        QTest::newRow("unregister-versus-stop") << false;
        QTest::newRow("register-versus-stop") << true;
    }
    void concurrentChildLifecycleAndStopPreserveFinalSamples() {
        QFETCH(bool, registerRace);
        Child child;
        QVERIFY(child.start());
        const auto pid = child.process.processId();
        // Reuse one actual process. Independent contexts distinguish every
        // registration even when the OS PID and retained handle identity agree.
        for (int iteration = 0; iteration < 16; ++iteration) {
            QTemporaryDir directory;
            PerfSession capture(options(directory.path(), true));
            QVERIFY(capture.started());
            std::array<PerfContext, 16> contexts{};
            std::array<PerfChildToken, 16> tokens{};
            for (std::size_t i = 0; i < contexts.size(); ++i) {
                contexts[i] = perfNewContext();
                if (!registerRace) {
                    tokens[i] = perfRegisterChild(pid, contexts[i]);
                    QVERIFY(tokens[i] != 0);
                }
            }
            PerfReport report;
            RaceTasks race;
            for (int producer = 0; producer < 4; ++producer) race.add([&, producer] {
                for (std::size_t i = std::size_t(producer); i < tokens.size(); i += 4) {
                    if (registerRace) tokens[i] = perfRegisterChild(pid, contexts[i]);
                    else perfUnregisterChild(tokens[i]);
                }
            });
            race.add([&] { report = perfStop(); });
            race.finish(); // Join every producer before asserting or cleanup.
            QVERIFY2(report.complete, qPrintable(report.error));
            QVERIFY(!report.overflow);
            QCOMPARE(report.droppedEvents, quint64(0));
            const auto raw = records(report.rawPath);
            for (std::size_t i = 0; i < tokens.size(); ++i) {
                int initial = 0, final = 0;
                for (const auto& record : raw) {
                    if (record.value("kind") != "sample" || record.value("pid").toInteger() != pid
                        || record.value("operationId").toString() != QString::number(contexts[i].operationId)) continue;
                    if (record.value("final").toBool()) ++final;
                    else ++initial;
                }
                if (tokens[i]) {
                    QVERIFY(initial >= 1);
                    QCOMPARE(final, 1);
                } else {
                    QCOMPARE(initial, 0);
                    QCOMPARE(final, 0);
                }
            }
        }
    }

    void summaryUsesSamplingTimeRatherThanRawRecordOrder() {
        QTemporaryDir directory;
        PerfReport report;
        report.rawPath = directory.filePath("raw.ndjson");
        report.tracePath = directory.filePath("trace.json");
        report.summaryPath = directory.filePath("summary.csv");
        report.complete = true;
        QFile raw(report.rawPath); QVERIFY(raw.open(QIODevice::WriteOnly));
        auto write = [&](const QJsonObject& record) {
            const auto bytes = QJsonDocument(record).toJson(QJsonDocument::Compact) + '\n';
            return raw.write(bytes) == bytes.size();
        };
        QVERIFY(write({{"kind", "header"}, {"pid", 42}, {"role", "reordering-test"}, {"timestampNs", 0}}));
        for (const auto [timestamp, value] : {std::pair{30, 40}, std::pair{10, 90}, std::pair{20, 10}})
            QVERIFY(write({{"kind", "counter"}, {"name", "varying"}, {"pid", 42}, {"tid", 1},
                {"timestampNs", timestamp}, {"value", value}}));
        // capturedNs is the individual probe time; timestampNs is the shared
        // batch timestamp and can predate another probe taken outside the batch.
        auto sample = [&](int batchTime, int capturedTime, QJsonValue value) {
            return write({{"kind", "sample"}, {"pid", 99}, {"creationTime100ns", "700"},
                {"timestampNs", batchTime}, {"capturedNs", capturedTime}, {"ioReadBytes", value},
                {"ioAvailable", !value.isNull()}, {"memoryAvailable", false}, {"cpuAvailable", false}});
        };
        QVERIFY(sample(10, 50, 500));
        QVERIFY(sample(30, 30, 300));
        QVERIFY(sample(20, 40, 400));
        QVERIFY(sample(60, 60, QJsonValue(QJsonValue::Null)));
        for (const auto [timestamp, value] : {std::pair{30, 600}, std::pair{10, 400}, std::pair{20, 800}})
            QVERIFY(write({{"kind", "process_group"}, {"pid", 42}, {"timestampNs", timestamp},
                {"available", true}, {"privateSumBytes", value}}));
        QVERIFY(write({{"kind", "footer"}, {"timestampNs", 100}, {"complete", true}}));
        report.rawBytes = raw.size(); raw.close();
        janus::base::perf_detail::exportTrace(report, 64LL * 1024 * 1024);
        QVERIFY2(report.complete, qPrintable(report.error));
        const auto csv = contents(report.summaryPath);
        // Fixture fields contain no commas or escaped quotes.
        auto row = [&](const QByteArray& category, const QByteArray& name) {
            const auto prefix = '"' + category + "\",\"" + name + "\",";
            for (const auto& line : csv.split('\n')) if (line.startsWith(prefix)) {
                QStringList values;
                for (const auto& cell : line.split(',')) values.append(QString::fromUtf8(cell.mid(1, cell.size() - 2)));
                return values;
            }
            return QStringList{};
        };
        const auto counter = row("counter", "varying");
        QCOMPARE(counter.size(), 18);
        QCOMPARE(counter.mid(10, 5), QStringList({"90", "40", "10", "90", "-50"}));
        const auto process = row("process", "ioReadBytes");
        QCOMPARE(process.size(), 18);
        QCOMPARE(process.mid(10, 5), QStringList({"300", "500", "300", "500", "200"}));
        QCOMPARE(process[16], QStringLiteral("partial"));
        QCOMPARE(process[17], QStringLiteral("1"));
        const auto group = row("process_group", "sampled_private_sum_not_unique_ram");
        QCOMPARE(group.size(), 18);
        QCOMPARE(group.mid(10, 5), QStringList({"400", "600", "400", "800", "200"}));
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("--perf-test-child"))) {
        QByteArray resident(4 * 1024 * 1024, 'x');
        QTimer::singleShot(30000, &app, &QCoreApplication::quit);
        const int result = app.exec();
        return resident.isEmpty() ? 1 : result;
    }
    PerfTraceTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "PerfTraceTest.moc"
