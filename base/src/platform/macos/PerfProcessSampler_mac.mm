#include "PerfProcessSampler.h"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <libproc.h>
#include <limits>
#include <mach/mach_time.h>
#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>

namespace janus::base::perf_detail {

const char* clockSourceName() noexcept {
    return "steady_clock";
}

bool processSamplingSupported() noexcept {
    return true;
}

qint64 clockNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

quint64 threadId() noexcept {
    uint64_t tid = 0;
    ::pthread_threadid_np(nullptr, &tid);
    return static_cast<quint64>(tid);
}

ProcessProbe::ProcessProbe(qint64 pid) noexcept : m_pid(pid) {
    if (pid <= 0 || pid > std::numeric_limits<pid_t>::max()) {
        m_openError = EINVAL;
        return;
    }
    struct proc_taskinfo ti{};
    errno = 0;
    const int rc = ::proc_pidinfo(static_cast<pid_t>(pid), PROC_PIDTASKINFO, 0, &ti, sizeof(ti));
    if (rc <= 0) {
        m_openError = errno ? quint32(errno) : ESRCH;
        return;
    }
    m_handle = reinterpret_cast<void*>(static_cast<uintptr_t>(1));
}

ProcessProbe::~ProcessProbe() = default;

ProcessSample ProcessProbe::sample() const noexcept {
    ProcessSample result;
    result.pid = m_pid;
    result.capturedNs = clockNs();
    result.memoryError = result.cpuError = result.ioError = m_openError;
    if (!m_handle) return result;

    static const mach_timebase_info_data_t timebase = [] {
        mach_timebase_info_data_t tb{};
        ::mach_timebase_info(&tb);
        if (tb.denom == 0) {
            tb.numer = 1;
            tb.denom = 1;
        }
        return tb;
    }();

    struct proc_taskinfo ti{};
    errno = 0;
    const int rc = ::proc_pidinfo(static_cast<pid_t>(m_pid), PROC_PIDTASKINFO, 0, &ti, sizeof(ti));
    if (rc == static_cast<int>(sizeof(ti))) {
        result.memoryAvailable = true;
        result.memoryError = 0;
        result.workingSetBytes = ti.pti_resident_size;
        result.privateBytes = ti.pti_resident_size;
        result.peakWorkingSetBytes = ti.pti_resident_size;
        result.peakPrivateBytes = ti.pti_resident_size;

        result.cpuAvailable = true;
        result.cpuError = 0;
        const quint64 userNs = static_cast<quint64>(
            (static_cast<unsigned __int128>(ti.pti_total_user) * timebase.numer) / timebase.denom);
        const quint64 sysNs = static_cast<quint64>(
            (static_cast<unsigned __int128>(ti.pti_total_system) * timebase.numer) / timebase.denom);
        result.user100ns = userNs / 100ULL;
        result.kernel100ns = sysNs / 100ULL;
    } else {
        const quint32 err = errno ? quint32(errno) : ESRCH;
        result.memoryError = err;
        result.cpuError = err;
        if (err == ESRCH) result.exited = true;
    }

    rusage_info_v2 ru{};
    errno = 0;
    if (::proc_pid_rusage(static_cast<pid_t>(m_pid), RUSAGE_INFO_V2,
                          reinterpret_cast<rusage_info_t*>(&ru)) == 0) {
        if (ru.ri_phys_footprint > 0) {
            result.privateBytes = ru.ri_phys_footprint;
            result.peakPrivateBytes = ru.ri_phys_footprint;
        }
        result.ioAvailable = true;
        result.ioError = 0;
        result.readBytes = ru.ri_diskio_bytesread;
        result.writeBytes = ru.ri_diskio_byteswritten;
    } else {
        result.ioError = errno ? quint32(errno) : EPERM;
    }

    return result;
}

}  // namespace janus::base::perf_detail
