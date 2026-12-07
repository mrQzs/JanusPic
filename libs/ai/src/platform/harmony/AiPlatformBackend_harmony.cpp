#include "../../AiPlatformBackend.h"

#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cstdint>
#include <dlfcn.h>
#include <malloc.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>

namespace janus::ai::platform {
namespace {

// Note: HarmonyOS device/emulator is unavailable in this environment (harmony_device_verified = false).
class HarmonyGpuAdapterEnumerator final : public janus::spi::IGpuAdapterEnumerator {
public:
    std::vector<janus::spi::GpuAdapterDesc> enumerate() const override {
        std::vector<janus::spi::GpuAdapterDesc> out;
        for (const GpuAdapter& a : enumerateGpuAdapters()) {
            janus::spi::GpuAdapterDesc d;
            d.index = a.index;
            d.name = a.name.toStdString();
            d.dedicatedMemoryBytes = static_cast<uint64_t>(qMax<qint64>(0, a.dedicatedBytes));
            d.isSoftware = false;
            d.preferredEp = "nnrt";
            out.push_back(std::move(d));
        }
        return out;
    }
};

class HarmonyExecutionProviderFactory final : public janus::spi::IAiExecutionProviderFactory {
public:
    std::string platformTriplet() const override { return "harmony-arm64"; }
    std::string onnxRuntimeLibraryName() const override { return "libonnxruntime.so"; }
    std::vector<std::string> availableProviders() const override { return {"nnrt", "cpu"}; }
    bool configureSessionOptions(void*, std::string_view providerId, int32_t, std::string& outError) const override {
        if (providerId == "cpu" || providerId == "nnrt") return true;
        outError = "Unsupported execution provider on HarmonyOS";
        return false;
    }
};

class HarmonyProcessSandbox final : public janus::spi::IProcessSandbox {
public:
    int64_t spawnManagedWorker(const janus::spi::SandboxLaunchSpec& spec) override {
        if (!supportsChildWorkerProcess() || spec.executablePath.empty()) return -1;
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
                    if (rl.rlim_max != RLIM_INFINITY && target > rl.rlim_max) target = rl.rlim_max;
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
    uint64_t peakMemoryBytes(int64_t) const override { return 0; }
};

}  // namespace

struct WorkerSandboxHandle::Impl final {
    qint64 pid = 0;
    bool attached = false;
    bool collected = false;
    quint64 peakVmHwmBytes = 0;
    bool memoryObserved = false;
};

WorkerSandboxHandle::WorkerSandboxHandle() = default;
WorkerSandboxHandle::~WorkerSandboxHandle() {
    collectAndDetach(janus::base::perfEnabled());
}

void WorkerSandboxHandle::configureProcess(QProcess& process, quint64 memoryLimitBytes) {
    if (!m_impl) m_impl = std::make_unique<Impl>();
    const pid_t expectedParentPid = ::getpid();
    const bool allowUnconstrained = qEnvironmentVariableIntValue("JANUS_AI_ALLOW_UNCONSTRAINED_WORKER") == 1;
    process.setChildProcessModifier([expectedParentPid, memoryLimitBytes, allowUnconstrained]() {
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (::getppid() != expectedParentPid) ::_exit(1);
        if (allowUnconstrained || memoryLimitBytes == 0) return;
        struct rlimit rl{};
        if (::getrlimit(RLIMIT_DATA, &rl) == 0) {
            rlim_t target = static_cast<rlim_t>(memoryLimitBytes);
            if (rl.rlim_max != RLIM_INFINITY && target > rl.rlim_max) target = rl.rlim_max;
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
    QFile status(QStringLiteral("/proc/%1/status").arg(m_impl->pid));
    if (status.open(QIODevice::ReadOnly)) {
        while (!status.atEnd()) {
            const QByteArray line = status.readLine();
            if (line.startsWith("VmHWM:")) {
                const QList<QByteArray> parts = line.mid(6).trimmed().split(' ');
                if (!parts.isEmpty()) {
                    m_impl->memoryObserved = true;
                    m_impl->peakVmHwmBytes = std::max<quint64>(
                        m_impl->peakVmHwmBytes, parts.first().toULongLong() * 1024ULL);
                }
                break;
            }
        }
    }
}

void WorkerSandboxHandle::collectAndDetach(bool perfEnabled) {
    if (!m_impl || !m_impl->attached || m_impl->collected) return;
    sampleRunning();
    m_impl->collected = true;
    if (!perfEnabled) return;
    if (m_impl->memoryObserved) {
        janus::base::perfCounter("ai.job.peak_process_commit_bytes", qint64(m_impl->peakVmHwmBytes));
        janus::base::perfCounter("ai.job.peak_job_commit_bytes", qint64(m_impl->peakVmHwmBytes));
    } else {
        janus::base::perfInstant("ai.job.memory_unavailable");
    }
}

std::shared_ptr<janus::spi::IGpuAdapterEnumerator> createDefaultGpuAdapterEnumerator() {
    return std::make_shared<HarmonyGpuAdapterEnumerator>();
}

std::shared_ptr<janus::spi::IAiExecutionProviderFactory> createDefaultExecutionProviderFactory() {
    return std::make_shared<HarmonyExecutionProviderFactory>();
}

std::shared_ptr<janus::spi::IProcessSandbox> createDefaultProcessSandbox() {
    return std::make_shared<HarmonyProcessSandbox>();
}

QString platformTriplet() {
    return QStringLiteral("harmony-arm64");
}

QString sharedLibraryFileName(const QString& baseName) {
    return QStringLiteral("lib") + baseName + QStringLiteral(".so");
}

QString workerExecutableName() {
    return QStringLiteral("JanusAiWorker");
}

QString workerExecutablePath() {
    const QString overridePath = qEnvironmentVariable("JANUS_AI_WORKER_PATH").trimmed();
    if (!overridePath.isEmpty()) return overridePath;
    return QCoreApplication::applicationDirPath() + QLatin1Char('/') + workerExecutableName();
}

QString defaultGpuProvider() {
    return QStringLiteral("nnrt");
}

QVector<GpuAdapter> enumerateGpuAdapters() {
    QVector<GpuAdapter> out;
    void* nnrt = ::dlopen("libneural_network_runtime.so", RTLD_LAZY | RTLD_LOCAL);
    if (!nnrt) return out;
    using PfnGetAll = int (*)(const size_t**, uint32_t*);
    using PfnGetName = int (*)(size_t, const char**);
    auto getAll = reinterpret_cast<PfnGetAll>(::dlsym(nnrt, "OH_NNDevice_GetAllDevicesID"));
    auto getName = reinterpret_cast<PfnGetName>(::dlsym(nnrt, "OH_NNDevice_GetName"));
    if (getAll) {
        const size_t* ids = nullptr;
        uint32_t count = 0;
        if (getAll(&ids, &count) == 0 && ids && count > 0 && count <= 16) {
            for (uint32_t i = 0; i < count; ++i) {
                const char* devName = nullptr;
                QString name = QStringLiteral("Harmony NNRt #%1").arg(i);
                if (getName && getName(ids[i], &devName) == 0 && devName) {
                    name = QString::fromUtf8(devName);
                }
                GpuAdapter a;
                a.index = int(i);
                a.name = name;
                a.integrated = false;
                a.driverVersion = QStringLiteral("NNRt");
                out.push_back(a);
            }
        }
    }
    ::dlclose(nnrt);
    return out;
}

bool supportsChildWorkerProcess() {
    if (qEnvironmentVariableIntValue("JANUS_OHOS_FORCE_IN_PROCESS") == 1) return false;
    return QFileInfo::exists(workerExecutablePath());
}

void purgeInProcessRuntimeHeap() {
#ifdef M_PURGE
    ::mallopt(M_PURGE, 0);
#endif
}

}  // namespace janus::ai::platform
