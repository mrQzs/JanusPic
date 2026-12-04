#pragma once

#include <QtGlobal>

namespace janus::base::perf_detail {
struct ProcessSample {
    qint64 pid = 0;
    qint64 capturedNs = 0;
    quint64 creationTime100ns = 0;
    quint64 privateBytes = 0, workingSetBytes = 0;
    quint64 peakPrivateBytes = 0, peakWorkingSetBytes = 0;
    quint64 user100ns = 0, kernel100ns = 0;
    quint64 readBytes = 0, writeBytes = 0, otherBytes = 0;
    quint64 readOperations = 0, writeOperations = 0, otherOperations = 0;
    quint32 memoryError = 0, cpuError = 0, ioError = 0;
    bool memoryAvailable = false, cpuAvailable = false, ioAvailable = false;
    bool exited = false;
};

// A probe retains the original process handle, never reopens a PID on polling.
class ProcessProbe final {
public:
    explicit ProcessProbe(qint64 pid) noexcept;
    ~ProcessProbe();
    ProcessSample sample() const noexcept;
    ProcessProbe(const ProcessProbe&) = delete;
    ProcessProbe& operator=(const ProcessProbe&) = delete;
private:
    qint64 m_pid = 0;
    void* m_handle = nullptr;
    quint32 m_openError = 0;
};
qint64 clockNs() noexcept;
quint64 threadId() noexcept;
const char* clockSourceName() noexcept;
bool processSamplingSupported() noexcept;
} // namespace janus::base::perf_detail
