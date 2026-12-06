#include "BasePlatformHooks.h"
#include "PerfProcessSampler.h"

#include <QCoreApplication>

#if __has_include(<hilog/log.h>)
#include <hilog/log.h>
#endif

namespace janus::base::platform {
namespace {

class HarmonyProcessPerfSampler final : public janus::spi::IProcessPerfSampler {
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
    return std::make_shared<HarmonyProcessPerfSampler>();
}

void platformEmitLog(int level, const QString& category, const QString& message) {
#if __has_include(<hilog/log.h>)
    LogLevel hiLevel = LOG_INFO;
    switch (level) {
    case 0: hiLevel = LOG_DEBUG; break;
    case 1: hiLevel = LOG_INFO; break;
    case 2: hiLevel = LOG_WARN; break;
    case 3: hiLevel = LOG_ERROR; break;
    default: break;
    }
    const QByteArray catUtf8 = category.toUtf8();
    const QByteArray msgUtf8 = message.toUtf8();
    OH_LOG_Print(LOG_APP, hiLevel, 0xD001100,
                 catUtf8.isEmpty() ? "JanusPic" : catUtf8.constData(),
                 "%{public}s", msgUtf8.constData());
#else
    (void)level;
    (void)category;
    (void)message;
#endif
}

}  // namespace janus::base::platform
