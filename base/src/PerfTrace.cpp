#include "janus/base/PerfTrace.h"
#include "PerfTraceCore.h"
#include <cstring>
#include <exception>

namespace janus::base {
bool perfEnabled() noexcept { return perf_detail::enabled(); }
quint64 perfSessionId() noexcept { return perf_detail::enabled() ? perf_detail::sessionId() : 0; }
QString perfOutputDirectory() noexcept { return perf_detail::outputDirectory(); }
PerfContext perfCurrentContext() noexcept { return perf_detail::currentContext(); }
PerfContext perfNewContext(PerfContext parent) noexcept { return perf_detail::newContext(parent); }
bool perfStart(const PerfOptions& options) noexcept { return perf_detail::start(options); }
bool perfStartFromEnvironment(const char* role) noexcept { return perf_detail::startFromEnvironment(role); }
PerfReport perfStop() noexcept { return perf_detail::stop(); }
void perfInstant(const char* name, PerfContext context, qint64 value) noexcept {
    perf_detail::event(false, name, context, value);
}
void perfCounter(const char* name, qint64 value, PerfContext context) noexcept {
    perf_detail::event(true, name, context, value);
}
void perfCounterForSession(const char* name, qint64 value, PerfContext context, quint64 expectedSession) noexcept {
    if (expectedSession) perf_detail::event(true, name, context, value, expectedSession);
}
PerfChildToken perfRegisterChild(qint64 pid, PerfContext context) noexcept {
    return perf_detail::registerChild(pid, context);
}
void perfUnregisterChild(PerfChildToken token) noexcept { perf_detail::unregisterChild(token); }

PerfScope::PerfScope(const char* name, PerfContext context, qint64 bytes) noexcept {
    const auto state = perf_detail::beginScope(name, context, bytes);
    if (!state.session) return;
    m_name = name;
    m_context = state.context;
    m_previous = state.previous;
    m_previousSession = state.previousSession;
    m_bytes = bytes;
    m_started = state.started;
    m_session = state.session;
    m_thread = state.thread;
    m_uncaught = std::uncaught_exceptions();
}
PerfScope::~PerfScope() noexcept {
    if (m_session && std::uncaught_exceptions() > m_uncaught && m_outcome
        && std::strcmp(m_outcome, "ok") == 0) m_outcome = "exception";
    if (m_session) perf_detail::endScope(m_name, m_outcome,
        {m_context, m_previous, m_previousSession, m_session, m_thread, m_started}, m_bytes);
}
PerfSession::PerfSession(const PerfOptions& options) noexcept {
    m_started = perf_detail::start(options, &m_session);
}
PerfSession::PerfSession(const char* role) noexcept {
    m_started = perf_detail::startFromEnvironment(role, &m_session);
}
PerfSession::~PerfSession() noexcept { if (m_started) perf_detail::stop(m_session); }
PerfReport PerfSession::stop() noexcept {
    if (!m_started) return {};
    m_started = false;
    return perf_detail::stop(m_session);
}
} // namespace janus::base
