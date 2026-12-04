#pragma once

#include "janus/base/PerfTrace.h"
#include <array>
#include <cstdint>
#include <limits>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace janus::ai::detail {

inline constexpr const char* kWorkerStartupEnvironment = "JANUS_PERF_WORKER_STARTUP_DIAGNOSTICS";

#ifdef Q_OS_WIN
// Recognize the numeric value 1 accepted by the base-0 JANUS_PERF_DISABLE
// switch without invoking Qt, locale initialization, or allocating at main entry.
inline bool startupDisableIsOne(const wchar_t* value) noexcept {
    const auto space = [](wchar_t c) { return c == L' ' || (c >= L'\t' && c <= L'\r'); };
    while (space(*value)) ++value;
    if (*value == L'+') ++value;
    else if (*value == L'-') return false;
    unsigned base = 10;
    if (value[0] == L'0') {
        base = 8;
        if (value[1] == L'x' || value[1] == L'X') { base = 16; value += 2; }
        else if (value[1] == L'b' || value[1] == L'B') { base = 2; value += 2; }
    }
    unsigned number = 0;
    bool digitSeen = false;
    while (*value) {
        unsigned digit = 99;
        if (*value >= L'0' && *value <= L'9') digit = unsigned(*value - L'0');
        else if (*value >= L'a' && *value <= L'f') digit = unsigned(*value - L'a') + 10;
        else if (*value >= L'A' && *value <= L'F') digit = unsigned(*value - L'A') + 10;
        if (digit >= base) break;
        digitSeen = true;
        number = number > 1 || digit > 1 ? 2 : number * base + digit;
        ++value;
    }
    while (space(*value)) ++value;
    return digitSeen && !*value && number == 1;
}
#endif

struct WorkerStartupPlatform {
    static bool requested() noexcept {
#ifdef Q_OS_WIN
        wchar_t flag[3]{};
        if (GetEnvironmentVariableW(L"JANUS_PERF_WORKER_STARTUP_DIAGNOSTICS", flag, 3) != 1
            || flag[0] != L'1') return false;
        if (!GetEnvironmentVariableW(L"JANUS_PERF_DIR", nullptr, 0)) return false;
        wchar_t disabled[128]{};
        const auto length = GetEnvironmentVariableW(L"JANUS_PERF_DISABLE", disabled, 128);
        // A truncated setting is not evidence that diagnostics are enabled.
        return length < 128 && !startupDisableIsOne(disabled);
#else
        return false; // This probe promises the Windows cross-process QPC clock.
#endif
    }
    static bool ticks(qint64& value) noexcept {
#ifdef Q_OS_WIN
        LARGE_INTEGER counter{};
        if (!QueryPerformanceCounter(&counter) || counter.QuadPart < 0) return false;
        value = counter.QuadPart;
        return true;
#else
        (void)value; return false;
#endif
    }
    static bool frequency(qint64& value) noexcept {
#ifdef Q_OS_WIN
        LARGE_INTEGER frequency{};
        if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return false;
        value = frequency.QuadPart;
        return true;
#else
        (void)value; return false;
#endif
    }
};

// Before QCoreApplication/PerfSession this owns only fixed scalar/array state
// and calls WinAPI. Backfilled values are absolute boundary timestamps; their
// counter event timestamp is publication time, not the boundary itself.
template<class Platform = WorkerStartupPlatform>
class WorkerStartupProbe final {
public:
    WorkerStartupProbe() noexcept : m_requested(Platform::requested()) {
        if (!m_requested) return;
        capture(0);
        if (!m_error && !Platform::frequency(m_frequency)) m_error = 1;
    }
    void qcoreReady() noexcept { capture(1); }
    void perfReady() noexcept { capture(2); }
    bool requested() const noexcept { return m_requested; }
    void publish(base::PerfContext context, bool sessionStarted) noexcept {
        if (!m_requested || !sessionStarted || !base::perfEnabled() || m_published) return;
        m_published = true;
        std::array<qint64, 3> ns{};
        if (!m_error && m_frequency <= 0) m_error = 1;
        if (!m_error && m_captured != 7) m_error = 3;
        if (!m_error && (m_ticks[1] < m_ticks[0] || m_ticks[2] < m_ticks[1])) m_error = 4;
        for (int i = 0; !m_error && i < 3; ++i) {
            // Same conversion as PerfProcessSampler::clockNs; raw ticks and
            // frequency are also retained for independent precision checks.
            const auto value = static_cast<long double>(m_ticks[i]) * 1000000000.0L / m_frequency;
            if (value < 0 || value >= static_cast<long double>((std::numeric_limits<qint64>::max)()))
                m_error = 5;
            else ns[i] = qint64(value);
        }
        base::perfCounter("ai.worker_startup.schema", 1, context);
        base::perfCounter("ai.worker_startup.diagnostic_only", 1, context);
        base::perfCounter("ai.worker_startup.available", !m_error, context);
        if (m_error) {
            base::perfCounter("ai.worker_startup.error_code", m_error, context);
            return;
        }
        base::perfCounter("ai.worker_startup.qpc_frequency", m_frequency, context);
        base::perfCounter("ai.worker_startup.main_entry_ticks", m_ticks[0], context);
        base::perfCounter("ai.worker_startup.qcore_ready_ticks", m_ticks[1], context);
        base::perfCounter("ai.worker_startup.perf_ready_ticks", m_ticks[2], context);
        base::perfCounter("ai.worker_startup.main_entry_ns", ns[0], context);
        base::perfCounter("ai.worker_startup.qcore_ready_ns", ns[1], context);
        base::perfCounter("ai.worker_startup.perf_ready_ns", ns[2], context);
    }
private:
    void capture(int index) noexcept {
        if (!m_requested || m_error) return;
        if (!Platform::ticks(m_ticks[index]) || m_ticks[index] < 0) { m_error = 2; return; }
        m_captured |= 1 << index;
    }
    std::array<qint64, 3> m_ticks{};
    qint64 m_frequency = 0;
    int m_error = 0, m_captured = 0;
    bool m_requested = false, m_published = false;
};

} // namespace janus::ai::detail
