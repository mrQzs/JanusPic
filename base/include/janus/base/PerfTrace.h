#pragma once

#include <QString>
#include <QtGlobal>

#ifdef JANUS_PERF_STATIC
#define JANUS_PERF_API
#else
#include "janus/base/janus_base_export.h"
#define JANUS_PERF_API JANUS_BASE_API
#endif

namespace janus::base {

// Operation IDs correlate phases across threads and processes. Create one at
// the request boundary and pass it by value across asynchronous boundaries.
struct PerfContext {
    quint64 operationId = 0;
    quint64 parentId = 0;
};

struct PerfOptions {
    QString outputDirectory;
    QString role = QStringLiteral("host");
    int sampleIntervalMs = 100; // Tests use 10; manual capture defaults to 100.
    qint64 bufferBytes = 4 * 1024 * 1024;
    qint64 maxOutputBytes = 64 * 1024 * 1024; // Three exports + completion.json, per process/run.
    bool sampleProcess = true;
    // Optional export-only gzip members; event admission/sampling are unchanged.
    bool compressedTimeline = false;
};

struct PerfReport {
    // stop() writes completion.json beside these files only after final export
    // flushes. Its atomic receipt is <=1KiB and included in maxOutputBytes.
    // Schema 2 NDJSON: plain header/footer and <=64KiB qcompress-zlib batches.
    // Generated diagnostics only; no untrusted raw-trace import is supported.
    QString rawPath;
    QString tracePath;     // Perfetto-compatible trace.json or trace.json.gz.
    QString summaryPath;   // CSV, phase totals and process metrics.
    QString error;
    quint64 droppedEvents = 0;
    qint64 rawBytes = 0;
    qint64 traceBytes = 0;
    qint64 summaryBytes = 0;
    bool overflow = false;
    bool complete = false;
};

using PerfChildToken = quint64;

JANUS_PERF_API bool perfEnabled() noexcept;
// Process-local capture token, or 0 while disabled. Tokens are never reused.
JANUS_PERF_API quint64 perfSessionId() noexcept;
JANUS_PERF_API QString perfOutputDirectory() noexcept;
JANUS_PERF_API PerfContext perfCurrentContext() noexcept;
// Empty parent inherits the currently active scope, then the environment parent.
JANUS_PERF_API PerfContext perfNewContext(PerfContext parent = {}) noexcept;
// Invalid options or diagnostic I/O failure never throw or affect business work.
// A second start does not replace an active session and returns false.
JANUS_PERF_API bool perfStart(const PerfOptions& options) noexcept;
// Opt-in JANUS_PERF_DIR; optional JANUS_PERF_PARENT_ID (decimal),
// JANUS_PERF_MODE=test (10ms), JANUS_PERF_SAMPLE_MS (10..1000).
// JANUS_PERF_COMPRESS_TIMELINE=1 enables bounded gzip timeline export.
// JANUS_PERF_DISABLE=1 always disables environment startup. Default is off.
JANUS_PERF_API bool perfStartFromEnvironment(const char* role = "host") noexcept;
JANUS_PERF_API PerfReport perfStop() noexcept;

// Names/outcomes must be static strings, never paths or user/image data.
JANUS_PERF_API void perfInstant(const char* name, PerfContext context = {}, qint64 value = 0) noexcept;
JANUS_PERF_API void perfCounter(const char* name, qint64 value, PerfContext context = {}) noexcept;
// Delayed statistics must remain in the capture that started them. A zero or
// stale token drops the event; validation and enqueue use one session snapshot.
JANUS_PERF_API void perfCounterForSession(const char* name, qint64 value,
                                        PerfContext context, quint64 expectedSession) noexcept;

// Register immediately after spawn, before GO. A retained OS handle prevents
// PID reuse. Unregister performs a final sample and closes the handle. Failure
// is recorded as unavailable rather than as zero. Token 0 is a safe no-op.
JANUS_PERF_API PerfChildToken perfRegisterChild(qint64 pid, PerfContext context = {}) noexcept;
JANUS_PERF_API void perfUnregisterChild(PerfChildToken token) noexcept;

class JANUS_PERF_API PerfScope final {
public:
    // Construct and destroy on the same thread; pass context across threads.
    explicit PerfScope(const char* name, PerfContext context = {}, qint64 bytes = 0) noexcept;
    ~PerfScope() noexcept;
    void outcome(const char* staticOutcome) noexcept { m_outcome = staticOutcome; }
    void setOutcome(const char* staticOutcome) noexcept { outcome(staticOutcome); }
    PerfContext context() const noexcept { return m_context; }
    PerfScope(const PerfScope&) = delete;
    PerfScope& operator=(const PerfScope&) = delete;
private:
    const char* m_name = nullptr;
    const char* m_outcome = "ok";
    PerfContext m_context;
    PerfContext m_previous;
    qint64 m_bytes = 0;
    qint64 m_started = 0;
    quint64 m_session = 0;
    quint64 m_thread = 0;
    quint64 m_previousSession = 0;
    int m_uncaught = 0;
};

class JANUS_PERF_API PerfSession final {
public:
    explicit PerfSession(const PerfOptions& options) noexcept;
    explicit PerfSession(const char* role) noexcept;
    ~PerfSession() noexcept;
    bool started() const noexcept { return m_started; }
    PerfReport stop() noexcept;
    PerfSession(const PerfSession&) = delete;
    PerfSession& operator=(const PerfSession&) = delete;
private:
    bool m_started = false;
    quint64 m_session = 0;
};

} // namespace janus::base

#undef JANUS_PERF_API
