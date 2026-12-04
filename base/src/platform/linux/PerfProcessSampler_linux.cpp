#include "PerfProcessSampler.h"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace janus::base::perf_detail {
namespace {

int toDirFd(void* handle) noexcept {
    const auto v = reinterpret_cast<intptr_t>(handle);
    return v > 0 ? static_cast<int>(v - 1) : -1;
}

bool readProcFileAt(int dirFd, const char* name, char* buf, size_t cap,
                    size_t& outLen, quint32& outErr) noexcept {
    outLen = 0;
    const int fd = ::openat(dirFd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        outErr = errno ? quint32(errno) : EIO;
        return false;
    }
    size_t total = 0;
    while (total + 1 < cap) {
        const ssize_t n = ::read(fd, buf + total, cap - 1 - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            outErr = errno ? quint32(errno) : EIO;
            ::close(fd);
            return false;
        }
        if (n == 0) break;
        total += static_cast<size_t>(n);
    }
    ::close(fd);
    buf[total] = '\0';
    outLen = total;
    outErr = 0;
    return true;
}

}  // namespace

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
#ifdef SYS_gettid
    return static_cast<quint64>(::syscall(SYS_gettid));
#else
    return static_cast<quint64>(::gettid());
#endif
}

ProcessProbe::ProcessProbe(qint64 pid) noexcept : m_pid(pid) {
    if (pid <= 0) {
        m_openError = EINVAL;
        return;
    }
    char path[64]{};
    std::snprintf(path, sizeof(path), "/proc/%lld", static_cast<long long>(pid));
    const int fd = ::open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        m_openError = errno ? quint32(errno) : ENOENT;
        return;
    }
    m_handle = reinterpret_cast<void*>(static_cast<intptr_t>(fd) + 1);
}

ProcessProbe::~ProcessProbe() {
    const int fd = toDirFd(m_handle);
    if (fd >= 0) {
        ::close(fd);
        m_handle = nullptr;
    }
}

ProcessSample ProcessProbe::sample() const noexcept {
    ProcessSample result;
    result.pid = m_pid;
    result.capturedNs = clockNs();
    result.memoryError = result.cpuError = result.ioError = m_openError;
    const int dirFd = toDirFd(m_handle);
    if (dirFd < 0) return result;

    static const quint64 pageSize = [] {
        const long ps = ::sysconf(_SC_PAGESIZE);
        return ps > 0 ? quint64(ps) : quint64(4096);
    }();
    static const quint64 clkTck = [] {
        const long hz = ::sysconf(_SC_CLK_TCK);
        return hz > 0 ? quint64(hz) : quint64(100);
    }();

    char buf[4096]{};
    size_t len = 0;
    quint32 err = 0;

    if (readProcFileAt(dirFd, "statm", buf, sizeof(buf), len, err)) {
        unsigned long long sizePages = 0, rssPages = 0, sharedPages = 0;
        if (std::sscanf(buf, "%llu %llu %llu", &sizePages, &rssPages, &sharedPages) >= 2) {
            result.memoryAvailable = true;
            result.memoryError = 0;
            result.workingSetBytes = rssPages * pageSize;
            result.privateBytes = (rssPages >= sharedPages ? (rssPages - sharedPages) : 0ULL) * pageSize;
            result.peakWorkingSetBytes = result.workingSetBytes;
            result.peakPrivateBytes = result.privateBytes;
        } else {
            result.memoryError = EPROTO;
        }
    } else {
        result.memoryError = err;
        if (err == ENOENT || err == ESRCH) result.exited = true;
    }

    if (readProcFileAt(dirFd, "stat", buf, sizeof(buf), len, err)) {
        const char* rparen = std::strrchr(buf, ')');
        if (rparen && rparen[1] == ' ') {
            char state = 0;
            unsigned long long utime = 0, stime = 0, starttime = 0;
            long long dummy = 0;
            unsigned long long udummy = 0;
            const int matched = std::sscanf(
                rparen + 2,
                "%c %lld %lld %lld %lld %lld %llu %llu %llu %llu %llu %llu %llu %lld %lld %lld %lld %lld %lld %llu",
                &state, &dummy, &dummy, &dummy, &dummy, &dummy,
                &udummy, &udummy, &udummy, &udummy, &udummy,
                &utime, &stime,
                &dummy, &dummy, &dummy, &dummy, &dummy, &dummy,
                &starttime);
            if (matched >= 13) {
                result.cpuAvailable = true;
                result.cpuError = 0;
                const quint64 factor = 10000000ULL / clkTck;
                result.user100ns = utime * factor;
                result.kernel100ns = stime * factor;
                if (matched >= 20) {
                    result.creationTime100ns = starttime * factor;
                }
                if (state == 'Z' || state == 'X') {
                    result.exited = true;
                }
            } else {
                result.cpuError = EPROTO;
            }
        } else {
            result.cpuError = EPROTO;
        }
    } else {
        result.cpuError = err;
        if (err == ENOENT || err == ESRCH) result.exited = true;
    }

    if (readProcFileAt(dirFd, "io", buf, sizeof(buf), len, err)) {
        bool anyIo = false;
        char* savePtr = nullptr;
        for (char* line = ::strtok_r(buf, "\n", &savePtr); line; line = ::strtok_r(nullptr, "\n", &savePtr)) {
            unsigned long long val = 0;
            if (std::sscanf(line, "rchar: %llu", &val) == 1) {
                result.readBytes = val;
                anyIo = true;
            } else if (std::sscanf(line, "wchar: %llu", &val) == 1) {
                result.writeBytes = val;
                anyIo = true;
            } else if (std::sscanf(line, "syscr: %llu", &val) == 1) {
                result.readOperations = val;
                anyIo = true;
            } else if (std::sscanf(line, "syscw: %llu", &val) == 1) {
                result.writeOperations = val;
                anyIo = true;
            }
        }
        result.ioAvailable = anyIo;
        result.ioError = anyIo ? 0 : EPROTO;
    } else {
        result.ioError = err;
        if (err == ENOENT || err == ESRCH) result.exited = true;
    }

    return result;
}

}  // namespace janus::base::perf_detail
