#include "PerfTraceCore.h"
#include "PerfProcessSampler.h"
#include "PerfTraceExport.h"
#include "PerfTraceBatch.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <QSaveFile>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace janus::base::perf_detail {
namespace {
constexpr qint64 MaxBuffer = 4 * 1024 * 1024;
constexpr qint64 MaxOutput = 64 * 1024 * 1024;
constexpr qint64 CompletionBudget = 1024;
constexpr size_t MaxChildren = 16;
enum class Kind { Scope, ScopeBegin, Counter, Instant, Sample };
struct Event {
    Kind kind = Kind::Instant;
    char name[80]{};
    char outcome[32]{};
    PerfContext context;
    qint64 timestamp = 0, duration = 0, value = 0;
    quint64 thread = 0, batch = 0;
    bool finalSample = false;
    ProcessSample sample;
};
struct TrackedProcess {
    std::shared_ptr<ProcessProbe> probe;
    PerfContext context;
};
struct Session {
    ~Session() {
        // Diagnostics must not terminate the application if a caller forgets
        // explicit shutdown. Normal stop() has already joined this thread.
        if (thread.joinable()) {
            { std::lock_guard lock(queueMutex); stopping = true; }
            wake.notify_one();
            thread.join();
        }
    }
    PerfOptions options;
    PerfReport report;
    quint64 id = 0, environmentParent = 0;
    qint64 pid = 0;
    QFile raw;
    qint64 rawBudget = 0;
    QByteArray pendingBatch;
    quint64 pendingRecords = 0;
    std::vector<Event> ring;
    size_t readIndex = 0, count = 0;
    size_t wakeThreshold = 1;
    quint64 enqueuedEvents = 0, enqueueNotifications = 0;
    std::mutex queueMutex, childrenMutex;
    std::condition_variable wake;
    bool stopping = false;
    std::atomic_bool accepting{true};
    std::atomic<quint64> dropped{0};
    std::atomic_bool overflow{false};
    std::map<PerfChildToken, TrackedProcess> children;
    std::unique_ptr<ProcessProbe> host;
    std::thread thread;
};
struct ActiveContext { PerfContext context; quint64 session = 0; };
thread_local ActiveContext current;
std::atomic_bool isEnabled{false};
std::atomic<quint64> activeId{0}, nextSession{1}, nextOperation{1}, nextChild{1};
std::shared_ptr<Session> active;
std::mutex lifecycleMutex;

std::shared_ptr<Session> getSession() noexcept { return std::atomic_load_explicit(&active, std::memory_order_acquire); }
PerfContext sessionContext(const Session& session) noexcept {
    return current.session == session.id ? current.context : PerfContext{};
}
PerfContext makeContext(const Session& session, PerfContext parent) noexcept {
    if (!parent.operationId) parent = sessionContext(session);
    if (!parent.operationId) parent.operationId = session.environmentParent;
    return {(quint64(session.pid) << 32) | (nextOperation.fetch_add(1, std::memory_order_relaxed) & 0xffffffffULL), parent.operationId};
}
void copyName(char* destination, size_t size, const char* value) noexcept {
    if (!value) value = "unnamed";
    size_t i = 0;
    for (; i + 1 < size && value[i]; ++i) destination[i] = value[i];
    destination[i] = '\0';
}
void enqueue(const std::shared_ptr<Session>& session, const Event& event) noexcept {
    if (!session) return;
    try {
        if (!session->accepting.load(std::memory_order_relaxed)) { ++session->dropped; return; }
        bool notify = false;
        {
            std::lock_guard lock(session->queueMutex);
            if (session->stopping) return;
            if (session->count == session->ring.size()) {
                ++session->dropped;
                session->overflow = true;
                return;
            }
            session->ring[(session->readIndex + session->count) % session->ring.size()] = event;
            ++session->count;
            ++session->enqueuedEvents;
            notify = session->count == session->wakeThreshold;
            if (notify) ++session->enqueueNotifications;
        }
        // Sparse events are drained at the original sampling/flush deadline.
        // Wake a batch outside the mutex, so the writer can acquire it at once.
        if (notify) session->wake.notify_one();
    } catch (...) { ++session->dropped; session->overflow = true; }
}
QJsonValue integer(quint64 value) { return QJsonValue(qint64(value)); }
QJsonValue available(bool present, quint64 value) { return present ? integer(value) : QJsonValue(QJsonValue::Null); }
QJsonObject contextFields(PerfContext context) {
    return {{"operationId", QString::number(context.operationId)}, {"parentId", QString::number(context.parentId)}};
}
QJsonObject sampleJson(const Event& event) {
    const auto& s = event.sample;
    auto object = contextFields(event.context);
    object.insert("kind", "sample"); object.insert("timestampNs", event.timestamp);
    object.insert("capturedNs", s.capturedNs); object.insert("batch", integer(event.batch));
    object.insert("pid", s.pid); object.insert("creationTime100ns", QString::number(s.creationTime100ns));
    object.insert("final", event.finalSample); object.insert("exited", s.exited);
    object.insert("memoryAvailable", s.memoryAvailable); object.insert("cpuAvailable", s.cpuAvailable);
    object.insert("ioAvailable", s.ioAvailable);
    object.insert("memoryError", int(s.memoryError)); object.insert("cpuError", int(s.cpuError));
    object.insert("ioError", int(s.ioError));
    object.insert("privateBytes", available(s.memoryAvailable, s.privateBytes));
    object.insert("workingSetBytes", available(s.memoryAvailable, s.workingSetBytes));
    object.insert("lifetimePeakPrivateBytes", available(s.memoryAvailable, s.peakPrivateBytes));
    object.insert("lifetimePeakWorkingSetBytes", available(s.memoryAvailable, s.peakWorkingSetBytes));
    object.insert("user100ns", available(s.cpuAvailable, s.user100ns));
    object.insert("kernel100ns", available(s.cpuAvailable, s.kernel100ns));
    object.insert("ioReadBytes", available(s.ioAvailable, s.readBytes));
    object.insert("ioWriteBytes", available(s.ioAvailable, s.writeBytes));
    object.insert("ioOtherBytes", available(s.ioAvailable, s.otherBytes));
    object.insert("ioReadOperations", available(s.ioAvailable, s.readOperations));
    object.insert("ioWriteOperations", available(s.ioAvailable, s.writeOperations));
    object.insert("ioOtherOperations", available(s.ioAvailable, s.otherOperations));
    return object;
}
bool writeLine(Session& session, const QByteArray& bytes, bool reserved, quint64 records) {
    if (!session.raw.isOpen()) return false;
    const qint64 limit = session.rawBudget - (reserved ? 0 : 2048);
    if (session.raw.pos() + bytes.size() > limit) {
        session.overflow = true;
        session.accepting = false;
        session.dropped += records;
        return false;
    }
    if (session.raw.write(bytes) != bytes.size()) {
        session.report.error = QStringLiteral("trace_write_failed");
        session.accepting = false;
        return false;
    }
    return true;
}
bool flushBatch(Session& session) {
    if (session.pendingBatch.isEmpty()) return true;
    const auto bytes = encodeTraceBatch(session.pendingBatch);
    const auto count = session.pendingRecords;
    session.pendingBatch.resize(0);
    session.pendingRecords = 0;
    if (bytes.isEmpty() || bytes.size() > TraceLineLimit) {
        session.report.error = QStringLiteral("trace_compression_failed");
        session.accepting = false;
        session.dropped += count;
        return false;
    }
    return writeLine(session, bytes, false, count);
}
bool writeJson(Session& session, const QJsonObject& object, bool reserved = false) {
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    if (reserved || object.value("kind") == "header") return writeLine(session, bytes, reserved, 0);
    if (!session.accepting.load()) { ++session.dropped; return false; }
    if (bytes.size() > TraceRecordLimit) { ++session.dropped; session.overflow = true; return false; }
    if (session.pendingBatch.size() + bytes.size() > TraceBatchLimit && !flushBatch(session)) {
        ++session.dropped; return false;
    }
    session.pendingBatch.append(bytes);
    ++session.pendingRecords;
    return true;
}
void writeEvent(Session& session, const Event& event) {
    if (event.kind == Kind::Sample) { writeJson(session, sampleJson(event)); return; }
    auto object = contextFields(event.context);
    object.insert("kind", event.kind == Kind::Scope ? "scope" : event.kind == Kind::ScopeBegin ? "scope_begin"
        : event.kind == Kind::Counter ? "counter" : "instant");
    object.insert("name", QString::fromUtf8(event.name)); object.insert("pid", session.pid);
    object.insert("tid", integer(event.thread)); object.insert("timestampNs", event.timestamp);
    object.insert("value", event.value);
    if (event.kind == Kind::Scope) {
        object.insert("durationNs", event.duration); object.insert("bytes", event.value);
        object.insert("outcome", QString::fromUtf8(event.outcome));
    }
    writeJson(session, object);
}
void sampleProcesses(Session& session, quint64 batch, bool final = false) {
    std::array<TrackedProcess, MaxChildren> children;
    size_t count = 0;
    {
        std::lock_guard lock(session.childrenMutex);
        for (const auto& [token, child] : session.children) {
            Q_UNUSED(token);
            children[count++] = child;
        }
    }
    const auto timestamp = clockNs();
    bool allAvailable = true;
    quint64 privateSum = 0;
    auto record = [&](const ProcessProbe& probe, PerfContext context) {
        Event e;
        e.kind = Kind::Sample; e.context = context; e.timestamp = timestamp;
        e.batch = batch; e.finalSample = final; e.sample = probe.sample();
        allAvailable = allAvailable && e.sample.memoryAvailable;
        if (e.sample.memoryAvailable) privateSum += e.sample.privateBytes;
        writeEvent(session, e);
    };
    record(*session.host, {});
    for (size_t i = 0; i < count; ++i) record(*children[i].probe, children[i].context);
    // Only private commit is added. Working sets share pages and are never
    // presented as unique RAM. Sequential probe skew is exposed in capturedNs.
    writeJson(session, {{"kind", "process_group"}, {"timestampNs", timestamp},
        {"pid", session.pid}, {"batch", integer(batch)}, {"processCount", int(count + 1)},
        {"available", allAvailable}, {"privateSumBytes", available(allAvailable, privateSum)},
        {"metric", "sampled_private_sum_not_unique_ram"}});
}
void writerMain(Session& session) noexcept {
    try {
        auto deadline = std::chrono::steady_clock::now();
        auto flushAt = deadline;
        quint64 batch = 0;
        while (true) {
            for (int i = 0; i < 256; ++i) {
                Event event;
                {
                    std::lock_guard lock(session.queueMutex);
                    if (!session.count) break;
                    event = session.ring[session.readIndex];
                    session.readIndex = (session.readIndex + 1) % session.ring.size();
                    --session.count;
                }
                if (session.accepting.load()) writeEvent(session, event); else ++session.dropped;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                if (session.options.sampleProcess && session.accepting.load()) sampleProcesses(session, ++batch);
                deadline = now + std::chrono::milliseconds(session.options.sampleIntervalMs);
            }
            if (now >= flushAt) {
                flushBatch(session);
                if (!session.raw.flush()) { session.report.error = QStringLiteral("trace_flush_failed"); session.accepting = false; }
                flushAt = now + std::chrono::milliseconds(100);
            }
            std::unique_lock lock(session.queueMutex);
            if (session.stopping && session.count == 0) break;
            if (!session.stopping && session.count < session.wakeThreshold)
                session.wake.wait_until(lock, std::min(deadline, flushAt), [&] {
                    return session.stopping || session.count >= session.wakeThreshold;
                });
        }
        if (session.options.sampleProcess && session.accepting.load()) sampleProcesses(session, ++batch, true);
        flushBatch(session);
        QJsonObject footer{{"kind", "footer"}, {"timestampNs", clockNs()}, {"complete", session.report.error.isEmpty()},
            {"overflow", session.overflow.load()}, {"droppedEvents", integer(session.dropped.load())},
            {"enqueuedEvents", integer(session.enqueuedEvents)},
            {"enqueueNotifications", integer(session.enqueueNotifications)},
            {"queueWakeThreshold", integer(session.wakeThreshold)},
            {"diagnosticRawBytes", 0}, {"exportsAfterProcessSampling", true}};
        // Include this footer in its own byte count (the decimal width settles).
        for (int i = 0; i < 4; ++i)
            footer.insert("diagnosticRawBytes", session.raw.pos() + QJsonDocument(footer).toJson(QJsonDocument::Compact).size() + 1);
        writeJson(session, footer, true);
        if (!session.raw.flush()) session.report.error = QStringLiteral("trace_flush_failed");
    } catch (...) {
        session.accepting = false;
        try { session.report.error = QStringLiteral("trace_collection_failed"); } catch (...) {}
    }
}
void writeCompletion(PerfReport& report, qint64 maxOutputBytes) {
    const auto bytes = QJsonDocument(QJsonObject{{"schema", 1}, {"complete", report.complete},
        {"error", report.error}, {"overflow", report.overflow},
        {"droppedEvents", integer(report.droppedEvents)}, {"rawBytes", report.rawBytes},
        {"traceBytes", report.traceBytes}, {"summaryBytes", report.summaryBytes}}).toJson(QJsonDocument::Compact) + '\n';
    const auto path = QDir(QFileInfo(report.rawPath).absolutePath()).filePath(QStringLiteral("completion.json"));
    QSaveFile receipt(path);
    // A run directory is unique. Never replace an existing completion marker,
    // and never fall back to a non-atomic write when creating the final proof.
    receipt.setDirectWriteFallback(false);
    if (bytes.size() > CompletionBudget
        || report.rawBytes + report.traceBytes + report.summaryBytes + bytes.size() > maxOutputBytes
        || QFileInfo::exists(path) || !receipt.open(QIODevice::WriteOnly)
        || receipt.write(bytes) != bytes.size() || !receipt.commit()) {
        report.complete = false;
        if (report.error.isEmpty()) report.error = QStringLiteral("trace_completion_write_failed");
    }
}
} // namespace

bool enabled() noexcept { return isEnabled.load(std::memory_order_relaxed); }
quint64 sessionId() noexcept { return activeId.load(std::memory_order_relaxed); }
QString outputDirectory() noexcept {
    if (!enabled()) return {};
    try { const auto s = getSession(); return s ? s->options.outputDirectory : QString{}; } catch (...) { return {}; }
}
PerfContext currentContext() noexcept {
    if (!enabled() || current.session != sessionId()) return {};
    return current.context;
}
PerfContext newContext(PerfContext parent) noexcept {
    if (!enabled()) return {};
    const auto session = getSession();
    return session ? makeContext(*session, parent) : PerfContext{};
}
bool start(const PerfOptions& options, quint64* ownedSession) noexcept {
    if (ownedSession) *ownedSession = 0;
    try {
        std::lock_guard lock(lifecycleMutex);
        if (getSession()) return false;
        if (options.outputDirectory.isEmpty() || !QDir::isAbsolutePath(options.outputDirectory)
            || options.bufferBytes < 4096 || options.bufferBytes > MaxBuffer
            || options.maxOutputBytes < 65536 || options.maxOutputBytes > MaxOutput
            || options.sampleIntervalMs < 10 || options.sampleIntervalMs > 1000) return false;
        auto session = std::make_shared<Session>();
        session->options = options;
        session->options.role = options.role.left(64);
        session->options.outputDirectory = QDir::cleanPath(options.outputDirectory);
        session->id = nextSession.fetch_add(1);
        session->pid = QCoreApplication::applicationPid();
        bool validParent = false;
        session->environmentParent = qgetenv("JANUS_PERF_PARENT_ID").toULongLong(&validParent, 10);
        if (!validParent) session->environmentParent = 0;
        session->ring.resize(size_t(options.bufferBytes / sizeof(Event)));
        session->wakeThreshold = std::min<size_t>(64, std::max<size_t>(1, session->ring.size() / 4));
        session->pendingBatch.reserve(TraceBatchLimit);
        session->rawBudget = options.maxOutputBytes / (options.compressedTimeline ? 2 : 4);
        const auto name = QStringLiteral("perf-%1-%2").arg(session->pid).arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        const QDir directory(QDir(options.outputDirectory).filePath(name));
        if (!QDir().mkpath(directory.absolutePath())) return false;
        session->report.rawPath = directory.filePath(QStringLiteral("raw.ndjson"));
        session->report.tracePath = directory.filePath(options.compressedTimeline
            ? QStringLiteral("trace.json.gz") : QStringLiteral("trace.json"));
        session->report.summaryPath = directory.filePath(QStringLiteral("summary.csv"));
        session->raw.setFileName(session->report.rawPath);
        if (!session->raw.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
        QJsonObject header{{"kind", "header"}, {"schema", 2}, {"pid", session->pid},
            {"encoding", "ndjson+qcompress-zlib-batches"}, {"batchMaxUncompressedBytes", TraceBatchLimit},
            {"role", session->options.role}, {"run", name}, {"timestampNs", clockNs()},
            {"parentId", QString::number(session->environmentParent)}, {"sampleIntervalMs", options.sampleIntervalMs},
            {"bufferBytes", options.bufferBytes}, {"maxOutputBytes", options.maxOutputBytes},
            {"rawBudgetBytes", session->rawBudget},
            {"timelineCompression", options.compressedTimeline ? "gzip-members" : "none"},
            {"ioSemantics", "process_logical_io_includes_diagnostic_writes_not_physical_disk"},
            {"exportsAfterProcessSampling", true},
            {"memorySemantics", "private_commit_and_shared_working_set_separate"}};
#ifdef Q_OS_WIN
        header.insert("clock", "qpc_same_machine"); header.insert("processSamplingSupported", true);
#else
        header.insert("clock", "steady_clock"); header.insert("processSamplingSupported", false);
#endif
        if (!writeJson(*session, header) || !session->raw.flush()) return false;
        if (options.sampleProcess) session->host = std::make_unique<ProcessProbe>(session->pid);
        session->thread = std::thread([pointer = session.get()] { writerMain(*pointer); });
        std::atomic_store_explicit(&active, session, std::memory_order_release);
        activeId.store(session->id, std::memory_order_relaxed);
        isEnabled.store(true, std::memory_order_release);
        if (ownedSession) *ownedSession = session->id;
        return true;
    } catch (...) { return false; }
}
bool startFromEnvironment(const char* role, quint64* ownedSession) noexcept {
    if (ownedSession) *ownedSession = 0;
    try {
        if (qEnvironmentVariableIntValue("JANUS_PERF_DISABLE") == 1) return false;
        const auto directory = qEnvironmentVariable("JANUS_PERF_DIR");
        if (directory.isEmpty()) return false;
        PerfOptions options;
        options.outputDirectory = directory;
        options.role = QString::fromLatin1(role ? role : "host");
        options.sampleIntervalMs = qgetenv("JANUS_PERF_MODE") == "test" ? 10 : 100;
        options.compressedTimeline = qgetenv("JANUS_PERF_COMPRESS_TIMELINE") == "1";
        bool valid = false;
        const int interval = qEnvironmentVariableIntValue("JANUS_PERF_SAMPLE_MS", &valid);
        if (valid) options.sampleIntervalMs = interval;
        return start(options, ownedSession);
    } catch (...) { return false; }
}
PerfReport stop(quint64 expectedSession) noexcept {
    try {
        std::lock_guard lifecycleLock(lifecycleMutex);
        const auto session = getSession();
        if (!session || (expectedSession && session->id != expectedSession)) return {};
        isEnabled.store(false, std::memory_order_release);
        activeId.store(0, std::memory_order_relaxed);
        std::atomic_store_explicit(&active, std::shared_ptr<Session>{}, std::memory_order_release);
        {
            // Close child transactions before the writer's final snapshot.
            // Lock order is children -> queue; neither lock covers OS probes,
            // writer join, or export.
            std::lock_guard childLock(session->childrenMutex);
            std::lock_guard lock(session->queueMutex);
            session->stopping = true;
        }
        session->wake.notify_one();
        if (session->thread.joinable()) session->thread.join();
        session->report.rawBytes = session->raw.size();
        session->raw.close();
        std::vector<Event>().swap(session->ring);
        session->report.overflow = session->overflow.load();
        session->report.droppedEvents = session->dropped.load();
        session->report.complete = session->report.error.isEmpty();
        exportTrace(session->report, session->options.maxOutputBytes - CompletionBudget,
                    session->options.compressedTimeline);
        writeCompletion(session->report, session->options.maxOutputBytes);
        return session->report;
    } catch (...) { return {}; }
}
ScopeState beginScope(const char* name, PerfContext context, qint64 bytes) noexcept {
    if (!enabled()) return {};
    const auto session = getSession();
    if (!session) return {};
    ScopeState state;
    state.session = session->id;
    state.previous = current.context; state.previousSession = current.session;
    state.context = context.operationId ? context : makeContext(*session, {});
    state.started = clockNs(); state.thread = threadId();
    current = {state.context, state.session};
    Event beginning;
    beginning.kind = Kind::ScopeBegin; copyName(beginning.name, sizeof(beginning.name), name);
    beginning.context = state.context; beginning.timestamp = state.started;
    beginning.thread = state.thread; beginning.value = bytes;
    enqueue(session, beginning);
    return state;
}
void endScope(const char* name, const char* outcome, const ScopeState& state, qint64 bytes) noexcept {
    if (current.session == state.session && threadId() == state.thread)
        current = {state.previous, state.previousSession};
    if (!enabled()) return;
    const auto session = getSession();
    if (!session || session->id != state.session) return;
    Event event;
    event.kind = Kind::Scope; copyName(event.name, sizeof(event.name), name);
    copyName(event.outcome, sizeof(event.outcome), outcome);
    event.context = state.context; event.timestamp = state.started;
    event.duration = std::max(qint64(0), clockNs() - state.started);
    event.thread = state.thread; event.value = bytes;
    enqueue(session, event);
}
void event(bool counter, const char* name, PerfContext context, qint64 value, quint64 expectedSession) noexcept {
    if (!enabled()) return;
    const auto session = getSession();
    if (!session || (expectedSession && session->id != expectedSession)) return;
    Event event;
    event.kind = counter ? Kind::Counter : Kind::Instant;
    copyName(event.name, sizeof(event.name), name);
    event.context = context.operationId ? context : sessionContext(*session);
    event.timestamp = clockNs(); event.thread = threadId(); event.value = value;
    enqueue(session, event);
}
PerfChildToken registerChild(qint64 pid, PerfContext context) noexcept {
    if (!enabled()) return 0;
    try {
        const auto session = getSession();
        if (!session || !session->options.sampleProcess || pid <= 0) return 0;
        TrackedProcess child{std::make_shared<ProcessProbe>(pid), context.operationId ? context : sessionContext(*session)};
        const auto token = nextChild.fetch_add(1);
        Event event;
        event.kind = Kind::Sample; event.context = child.context; event.timestamp = clockNs();
        event.sample = child.probe->sample();
        {
            std::lock_guard lock(session->childrenMutex);
            {
                std::lock_guard queueLock(session->queueMutex);
                if (session->stopping) return 0;
            }
            if (session->children.size() >= MaxChildren) { session->overflow = true; ++session->dropped; return 0; }
            session->children.emplace(token, child);
            // stop() cannot close the queue between registration and its
            // initial sample, or miss this child in its final snapshot.
            enqueue(session, event);
        }
        return token;
    } catch (...) { return 0; }
}
void unregisterChild(PerfChildToken token) noexcept {
    if (!token || !enabled()) return;
    try {
        const auto session = getSession();
        if (!session) return;
        TrackedProcess child;
        {
            std::lock_guard lock(session->childrenMutex);
            const auto found = session->children.find(token);
            if (found == session->children.end()) return;
            child = found->second;
        }
        Event event;
        event.kind = Kind::Sample; event.context = child.context; event.timestamp = clockNs();
        event.sample = child.probe->sample(); event.finalSample = true;
        {
            std::lock_guard lock(session->childrenMutex);
            const auto found = session->children.find(token);
            if (found == session->children.end()) return; // Another unregister won.
            {
                std::lock_guard queueLock(session->queueMutex);
                // Leave the child registered: stop's final sampler owns it.
                if (session->stopping) return;
            }
            enqueue(session, event);
            session->children.erase(found);
        }
    } catch (...) {}
}
} // namespace janus::base::perf_detail
