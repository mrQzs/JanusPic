#include "../../AiPlatformBackend.h"

#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <algorithm>
#include <cerrno>
#include <libproc.h>
#include <mach/mach_time.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

namespace janus::ai::platform {
namespace {

class MacGpuAdapterEnumerator final : public janus::spi::IGpuAdapterEnumerator {
public:
    std::vector<janus::spi::GpuAdapterDesc> enumerate() const override {
        std::vector<janus::spi::GpuAdapterDesc> out;
        for (const GpuAdapter& a : enumerateGpuAdapters()) {
            janus::spi::GpuAdapterDesc d;
            d.index = a.index;
            d.name = a.name.toStdString();
            d.dedicatedMemoryBytes = static_cast<uint64_t>(qMax<qint64>(0, a.dedicatedBytes));
            d.isSoftware = false;
            d.preferredEp = "coreml";
            out.push_back(std::move(d));
        }
        return out;
    }
};

class MacExecutionProviderFactory final : public janus::spi::IAiExecutionProviderFactory {
public:
    std::string platformTriplet() const override {
        return janus::ai::platform::platformTriplet().toStdString();
    }
    std::string onnxRuntimeLibraryName() const override { return "libonnxruntime.dylib"; }
    std::vector<std::string> availableProviders() const override { return {"coreml", "cpu"}; }
    bool configureSessionOptions(void*, std::string_view providerId, int32_t, std::string& outError) const override {
        if (providerId == "cpu" || providerId == "coreml") return true;
        outError = "Unsupported execution provider on macOS";
        return false;
    }
};

class MacProcessSandbox final : public janus::spi::IProcessSandbox {
public:
    int64_t spawnManagedWorker(const janus::spi::SandboxLaunchSpec& spec) override {
        if (spec.executablePath.empty()) return -1;
        QProcess process;
        process.setProgram(QString::fromStdString(spec.executablePath));
        QStringList args;
        for (const auto& a : spec.arguments) args << QString::fromStdString(a);
        process.setArguments(args);
        const quint64 memoryLimitBytes = spec.memoryLimitBytes;
        const bool allowUnconstrained =
            qEnvironmentVariableIntValue("JANUS_AI_ALLOW_UNCONSTRAINED_WORKER") == 1;
        if (!allowUnconstrained && memoryLimitBytes > 0) {
            process.setChildProcessModifier([memoryLimitBytes]() {
                struct rlimit rl{};
                if (::getrlimit(RLIMIT_DATA, &rl) == 0) {
                    rlim_t target = static_cast<rlim_t>(memoryLimitBytes);
                    if (rl.rlim_max != RLIM_INFINITY && target > rl.rlim_max) {
                        target = rl.rlim_max;
                    }
                    rl.rlim_cur = target;
                    ::setrlimit(RLIMIT_DATA, &rl);
                }
            });
        }
        qint64 pid = 0;
        if (!process.startDetached(&pid) || pid <= 0) return -1;
        return pid;
    }
    bool terminateWorker(int64_t pid) override {
        if (pid <= 0) return false;
        return ::kill(static_cast<pid_t>(pid), SIGKILL) == 0;
    }
    uint64_t peakMemoryBytes(int64_t pid) const override {
        if (pid <= 0) return 0;
        rusage_info_v4 ru{};
        if (::proc_pid_rusage(static_cast<pid_t>(pid), RUSAGE_INFO_V4,
                              reinterpret_cast<rusage_info_t*>(&ru)) == 0) {
            return ru.ri_phys_footprint;
        }
        return 0;
    }
};

const mach_timebase_info_data_t& machTimebase() noexcept {
    static const mach_timebase_info_data_t tb = [] {
        mach_timebase_info_data_t info{};
        ::mach_timebase_info(&info);
        if (info.denom == 0) {
            info.numer = 1;
            info.denom = 1;
        }
        return info;
    }();
    return tb;
}

}  // namespace

struct WorkerSandboxHandle::Impl final {
    qint64 pid = 0;
    bool attached = false;
    bool collected = false;
    bool sampledChild = false;
    bool memoryObserved = false;
    bool ioObserved = false;
    quint64 peakPhysFootprint = 0;
    quint64 readBytes = 0;
    quint64 writeBytes = 0;
    quint64 user100ns = 0;
    quint64 kernel100ns = 0;
    struct rusage baselineChildren{};
    bool hasBaselineChildren = false;
};

WorkerSandboxHandle::WorkerSandboxHandle() = default;
WorkerSandboxHandle::~WorkerSandboxHandle() {
    collectAndDetach(janus::base::perfEnabled());
}

void WorkerSandboxHandle::configureProcess(QProcess& process, quint64 memoryLimitBytes) {
    if (!m_impl) m_impl = std::make_unique<Impl>();
    m_impl->hasBaselineChildren = (::getrusage(RUSAGE_CHILDREN, &m_impl->baselineChildren) == 0);
    const bool allowUnconstrained = qEnvironmentVariableIntValue("JANUS_AI_ALLOW_UNCONSTRAINED_WORKER") == 1;
    process.setChildProcessModifier([memoryLimitBytes, allowUnconstrained]() {
        if (allowUnconstrained || memoryLimitBytes == 0) return;
        struct rlimit rl{};
        if (::getrlimit(RLIMIT_DATA, &rl) == 0) {
            rlim_t target = static_cast<rlim_t>(memoryLimitBytes);
            if (rl.rlim_max != RLIM_INFINITY && target > rl.rlim_max) {
                target = rl.rlim_max;
            }
            rl.rlim_cur = target;
            ::setrlimit(RLIMIT_DATA, &rl);
        }
    });
}

bool WorkerSandboxHandle::attach(qint64 pid, quint64) {
    if (!m_impl) m_impl = std::make_unique<Impl>();
    if (pid <= 0) return false;
    m_impl->pid = pid;
    m_impl->attached = true;
    sampleRunning();
    return true;
}

void WorkerSandboxHandle::sampleRunning() {
    if (!m_impl || !m_impl->attached || m_impl->pid <= 0) return;
    rusage_info_v4 ru{};
    if (::proc_pid_rusage(static_cast<pid_t>(m_impl->pid), RUSAGE_INFO_V4,
                          reinterpret_cast<rusage_info_t*>(&ru)) == 0) {
        m_impl->sampledChild = true;
        m_impl->memoryObserved = true;
        m_impl->ioObserved = true;
        m_impl->peakPhysFootprint = std::max<quint64>(m_impl->peakPhysFootprint, ru.ri_phys_footprint);
        m_impl->readBytes = std::max<quint64>(m_impl->readBytes, ru.ri_diskio_bytesread);
        m_impl->writeBytes = std::max<quint64>(m_impl->writeBytes, ru.ri_diskio_byteswritten);
        const auto& tb = machTimebase();
        const quint64 uNs = static_cast<quint64>(
            (static_cast<unsigned __int128>(ru.ri_user_time) * tb.numer) / tb.denom);
        const quint64 kNs = static_cast<quint64>(
            (static_cast<unsigned __int128>(ru.ri_system_time) * tb.numer) / tb.denom);
        m_impl->user100ns = std::max<quint64>(m_impl->user100ns, uNs / 100ULL);
        m_impl->kernel100ns = std::max<quint64>(m_impl->kernel100ns, kNs / 100ULL);
    }
}

void WorkerSandboxHandle::collectAndDetach(bool perfEnabled) {
    if (!m_impl || !m_impl->attached || m_impl->collected) return;
    sampleRunning();
    m_impl->collected = true;
    if (!perfEnabled) return;

    if (!m_impl->sampledChild) {
        struct rusage after{};
        if (::getrusage(RUSAGE_CHILDREN, &after) == 0) {
            m_impl->memoryObserved = true;
            m_impl->peakPhysFootprint = static_cast<quint64>(qMax<long>(0, after.ru_maxrss));
            if (m_impl->hasBaselineChildren) {
                const qint64 uSec = qMax<qint64>(0, after.ru_utime.tv_sec - m_impl->baselineChildren.ru_utime.tv_sec);
                const qint64 uUsec = after.ru_utime.tv_usec - m_impl->baselineChildren.ru_utime.tv_usec;
                const qint64 sSec = qMax<qint64>(0, after.ru_stime.tv_sec - m_impl->baselineChildren.ru_stime.tv_sec);
                const qint64 sUsec = after.ru_stime.tv_usec - m_impl->baselineChildren.ru_stime.tv_usec;
                m_impl->user100ns = static_cast<quint64>(qMax<qint64>(0, uSec * 10000000LL + uUsec * 10LL));
                m_impl->kernel100ns = static_cast<quint64>(qMax<qint64>(0, sSec * 10000000LL + sUsec * 10LL));
            }
        }
    }

    if (m_impl->memoryObserved) {
        janus::base::perfCounter("ai.job.peak_process_commit_bytes", qint64(m_impl->peakPhysFootprint));
        janus::base::perfCounter("ai.job.peak_job_commit_bytes", qint64(m_impl->peakPhysFootprint));
    } else {
        janus::base::perfInstant("ai.job.memory_unavailable");
    }

    if (m_impl->ioObserved) {
        janus::base::perfCounter("ai.job.logical_read_bytes", qint64(m_impl->readBytes));
        janus::base::perfCounter("ai.job.logical_write_bytes", qint64(m_impl->writeBytes));
    } else {
        janus::base::perfCounter("ai.job.logical_read_bytes", 0);
        janus::base::perfCounter("ai.job.logical_write_bytes", 0);
    }
    janus::base::perfCounter("ai.job.cpu_user_100ns", qint64(m_impl->user100ns));
    janus::base::perfCounter("ai.job.cpu_kernel_100ns", qint64(m_impl->kernel100ns));
}

std::shared_ptr<janus::spi::IGpuAdapterEnumerator> createDefaultGpuAdapterEnumerator() {
    return std::make_shared<MacGpuAdapterEnumerator>();
}

std::shared_ptr<janus::spi::IAiExecutionProviderFactory> createDefaultExecutionProviderFactory() {
    return std::make_shared<MacExecutionProviderFactory>();
}

std::shared_ptr<janus::spi::IProcessSandbox> createDefaultProcessSandbox() {
    return std::make_shared<MacProcessSandbox>();
}

QString platformTriplet() {
#if defined(__aarch64__) || defined(__arm64__)
    return QStringLiteral("darwin-arm64");
#else
    return QStringLiteral("darwin-x64");
#endif
}

QString sharedLibraryFileName(const QString& baseName) {
    return QStringLiteral("lib") + baseName + QStringLiteral(".dylib");
}

QString workerExecutableName() {
    return QStringLiteral("JanusAiWorker");
}

QString workerExecutablePath() {
    const QString overridePath = qEnvironmentVariable("JANUS_AI_WORKER_PATH").trimmed();
    if (!overridePath.isEmpty()) return overridePath;
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString bundleHelper = QDir::cleanPath(appDir + QStringLiteral("/../Helpers/") + workerExecutableName());
    if (QFileInfo::exists(bundleHelper)) return bundleHelper;
    return appDir + QLatin1Char('/') + workerExecutableName();
}

QString defaultGpuProvider() {
    return QStringLiteral("coreml");
}

QVector<GpuAdapter> enumerateGpuAdapters() {
    QVector<GpuAdapter> adapters;
    @autoreleasepool {
        NSArray<id<MTLDevice>>* devices = MTLCopyAllDevices();
        if (!devices) return adapters;
        for (NSUInteger i = 0; i < devices.count; ++i) {
            id<MTLDevice> dev = devices[i];
            if (!dev) continue;
            GpuAdapter a;
            a.index = int(i);
            a.name = QString::fromNSString(dev.name).trimmed();
            a.dedicatedBytes = qint64(dev.recommendedMaxWorkingSetSize);
            a.sharedBytes = dev.hasUnifiedMemory ? a.dedicatedBytes : 0;
#if defined(__aarch64__) || defined(__arm64__)
            // Apple Silicon unified-memory GPU + ANE is the primary CoreML accelerator.
            a.integrated = a.dedicatedBytes < 512LL * 1024 * 1024;
#else
            a.integrated = dev.isLowPower || a.dedicatedBytes < 512LL * 1024 * 1024;
#endif
            a.driverVersion = QStringLiteral("Metal");
            adapters.push_back(a);
        }
        [devices release];
    }
    return adapters;
}

bool supportsChildWorkerProcess() { return true; }
void purgeInProcessRuntimeHeap() {}

}  // namespace janus::ai::platform
