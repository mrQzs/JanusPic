#include "PerfProcessSampler.h"

#include <QThread>
#include <chrono>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif

namespace janus::base::perf_detail {
qint64 clockNs() noexcept {
#ifdef Q_OS_WIN
    static const qint64 frequency = [] { LARGE_INTEGER f{}; QueryPerformanceFrequency(&f); return f.QuadPart; }();
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return frequency ? qint64(static_cast<long double>(value.QuadPart) * 1000000000.0L / frequency) : 0;
#else
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
#endif
}
quint64 threadId() noexcept {
#ifdef Q_OS_WIN
    return GetCurrentThreadId();
#else
    return quint64(reinterpret_cast<quintptr>(QThread::currentThreadId()));
#endif
}
ProcessProbe::ProcessProbe(qint64 pid) noexcept : m_pid(pid) {
#ifdef Q_OS_WIN
    if (pid <= 0 || quint64(pid) > 0xffffffffULL) { m_openError = ERROR_INVALID_PARAMETER; return; }
    m_handle = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, DWORD(pid));
    if (!m_handle) m_handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(pid));
    if (!m_handle) m_openError = GetLastError();
#else
    m_openError = 1; // Unsupported platform, not an observed zero measurement.
#endif
}
ProcessProbe::~ProcessProbe() {
#ifdef Q_OS_WIN
    if (m_handle) CloseHandle(m_handle);
#endif
}
ProcessSample ProcessProbe::sample() const noexcept {
    ProcessSample result;
    result.pid = m_pid;
    result.capturedNs = clockNs();
    result.memoryError = result.cpuError = result.ioError = m_openError;
#ifdef Q_OS_WIN
    if (!m_handle) return result;
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    result.memoryAvailable = GetProcessMemoryInfo(m_handle,
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)) != FALSE;
    if (result.memoryAvailable) {
        result.privateBytes = memory.PrivateUsage;
        result.workingSetBytes = memory.WorkingSetSize;
        result.peakPrivateBytes = memory.PeakPagefileUsage;
        result.peakWorkingSetBytes = memory.PeakWorkingSetSize;
    } else result.memoryError = GetLastError();
    FILETIME created{}, exited{}, kernel{}, user{};
    auto ticks = [](FILETIME t) { return (quint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    result.cpuAvailable = GetProcessTimes(m_handle, &created, &exited, &kernel, &user) != FALSE;
    if (result.cpuAvailable) {
        result.creationTime100ns = ticks(created);
        result.kernel100ns = ticks(kernel);
        result.user100ns = ticks(user);
    } else result.cpuError = GetLastError();
    IO_COUNTERS io{};
    result.ioAvailable = GetProcessIoCounters(m_handle, &io) != FALSE;
    if (result.ioAvailable) {
        result.readBytes = io.ReadTransferCount; result.writeBytes = io.WriteTransferCount;
        result.otherBytes = io.OtherTransferCount; result.readOperations = io.ReadOperationCount;
        result.writeOperations = io.WriteOperationCount; result.otherOperations = io.OtherOperationCount;
    } else result.ioError = GetLastError();
    result.exited = WaitForSingleObject(m_handle, 0) == WAIT_OBJECT_0;
#endif
    return result;
}
} // namespace janus::base::perf_detail
