#include "BasePlatformHooks.h"
#include "PerfProcessSampler.h"

#include <QCoreApplication>

namespace janus::base::platform {
namespace {

class LinuxProcessPerfSampler final : public janus::spi::IProcessPerfSampler {
public:
    janus::spi::ProcessPerfSample sampleCurrentProcess() const override {
        const perf_detail::ProcessProbe probe(QCoreApplication::applicationPid());
        const perf_detail::ProcessSample s = probe.sample();
        janus::spi::ProcessPerfSample out;
        out.workingSetBytes = s.workingSetBytes;
        out.privateBytes = s.privateBytes;
        out.cpuUserNs = s.user100ns * 100ULL;
        out.cpuKernelNs = s.kernel100ns * 100ULL;
        out.ioReadBytes = s.readBytes;
        out.ioWriteBytes = s.writeBytes;
        out.supported = s.memoryAvailable || s.cpuAvailable || s.ioAvailable;
        return out;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IProcessPerfSampler> createDefaultProcessPerfSampler() {
    return std::make_shared<LinuxProcessPerfSampler>();
}

void platformEmitLog(int /*level*/, const QString& /*category*/, const QString& /*message*/) {
}

}  // namespace janus::base::platform
