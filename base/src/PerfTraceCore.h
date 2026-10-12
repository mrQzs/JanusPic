#pragma once

#include "janus/base/PerfTrace.h"

namespace janus::base::perf_detail {
struct ScopeState {
    PerfContext context;
    PerfContext previous;
    quint64 previousSession = 0;
    quint64 session = 0;
    quint64 thread = 0;
    qint64 started = 0;
};
bool enabled() noexcept;
QString outputDirectory() noexcept;
PerfContext currentContext() noexcept;
PerfContext newContext(PerfContext parent) noexcept;
quint64 sessionId() noexcept;
bool start(const PerfOptions& options, quint64* ownedSession = nullptr) noexcept;
bool startFromEnvironment(const char* role, quint64* ownedSession = nullptr) noexcept;
PerfReport stop(quint64 expectedSession = 0) noexcept;
ScopeState beginScope(const char* name, PerfContext context, qint64 bytes) noexcept;
void endScope(const char* name, const char* outcome, const ScopeState& state, qint64 bytes) noexcept;
void event(bool counter, const char* name, PerfContext context, qint64 value, quint64 expectedSession = 0) noexcept;
PerfChildToken registerChild(qint64 pid, PerfContext context) noexcept;
void unregisterChild(PerfChildToken token) noexcept;
} // namespace janus::base::perf_detail
