#include "../../AiPlatformBackend.h"

#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <unistd.h>

namespace janus::ai::platform {
namespace {

enum VkPhysicalDeviceType {
    VK_PHYSICAL_DEVICE_TYPE_OTHER = 0,
    VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU = 1,
    VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU = 2,
    VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU = 3,
    VK_PHYSICAL_DEVICE_TYPE_CPU = 4
};

struct VkApplicationInfoStub {
    uint32_t sType = 0;
    const void* pNext = nullptr;
    const char* pApplicationName = nullptr;
    uint32_t applicationVersion = 0;
    const char* pEngineName = nullptr;
    uint32_t engineVersion = 0;
    uint32_t apiVersion = 0;
};

struct VkInstanceCreateInfoStub {
    uint32_t sType = 1;
    const void* pNext = nullptr;
    uint32_t flags = 0;
    const VkApplicationInfoStub* pApplicationInfo = nullptr;
    uint32_t enabledLayerCount = 0;
    const char* const* ppEnabledLayerNames = nullptr;
    uint32_t enabledExtensionCount = 0;
    const char* const* ppEnabledExtensionNames = nullptr;
};

struct VkPhysicalDeviceLimitsPad {
    uint8_t raw[504];
};

struct VkPhysicalDeviceSparsePad {
    uint32_t raw[5];
};

struct VkPhysicalDevicePropertiesStub {
    uint32_t apiVersion;
    uint32_t driverVersion;
    uint32_t vendorID;
    uint32_t deviceID;
    uint32_t deviceType;
    char deviceName[256];
    uint8_t pipelineCacheUUID[16];
    VkPhysicalDeviceLimitsPad limits;
    VkPhysicalDeviceSparsePad sparseProperties;
};

bool isSoftwareName(const QString& name) {
    const QString lower = name.toLower();
    return lower.contains(QLatin1String("llvmpipe"))
        || lower.contains(QLatin1String("lavapipe"))
        || lower.contains(QLatin1String("swiftshader"))
        || lower.contains(QLatin1String("softpipe"));
}

QVector<GpuAdapter> probeVulkanAdapters() {
    QVector<GpuAdapter> out;
    void* lib = ::dlopen("libvulkan.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return out;

    using PfnGetInstProc = void* (*)(void*, const char*);
    auto getProc = reinterpret_cast<PfnGetInstProc>(::dlsym(lib, "vkGetInstanceProcAddr"));
    if (!getProc) {
        ::dlclose(lib);
        return out;
    }
    using PfnCreateInstance = int32_t (*)(const VkInstanceCreateInfoStub*, const void*, void**);
    using PfnDestroyInstance = void (*)(void*, const void*);
    using PfnEnumDevices = int32_t (*)(void*, uint32_t*, void**);
    using PfnGetProps = void (*)(void*, VkPhysicalDevicePropertiesStub*);

    auto createInst = reinterpret_cast<PfnCreateInstance>(getProc(nullptr, "vkCreateInstance"));
    if (!createInst) {
        ::dlclose(lib);
        return out;
    }
    VkApplicationInfoStub appInfo{};
    appInfo.pApplicationName = "JanusPic";
    appInfo.apiVersion = (1u << 22);
    VkInstanceCreateInfoStub createInfo{};
    createInfo.pApplicationInfo = &appInfo;
    void* instance = nullptr;
    if (createInst(&createInfo, nullptr, &instance) != 0 || !instance) {
        ::dlclose(lib);
        return out;
    }
    auto destroyInst = reinterpret_cast<PfnDestroyInstance>(getProc(instance, "vkDestroyInstance"));
    auto enumDevs = reinterpret_cast<PfnEnumDevices>(getProc(instance, "vkEnumeratePhysicalDevices"));
    auto getProps = reinterpret_cast<PfnGetProps>(getProc(instance, "vkGetPhysicalDeviceProperties"));
    if (enumDevs && getProps) {
        uint32_t count = 0;
        if (enumDevs(instance, &count, nullptr) == 0 && count > 0 && count <= 32) {
            std::vector<void*> devs(count, nullptr);
            if (enumDevs(instance, &count, devs.data()) == 0) {
                for (uint32_t i = 0; i < count; ++i) {
                    VkPhysicalDevicePropertiesStub props{};
                    getProps(devs[i], &props);
                    const QString name = QString::fromUtf8(props.deviceName).trimmed();
                    if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU || isSoftwareName(name)) {
                        continue;
                    }
                    GpuAdapter a;
                    a.index = int(out.size());
                    a.name = name;
                    a.integrated = (props.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
                    a.driverVersion = QString::number(props.driverVersion);
                    out.push_back(a);
                }
            }
        }
    }
    if (destroyInst) destroyInst(instance, nullptr);
    ::dlclose(lib);
    return out;
}

QVector<GpuAdapter> probeDrmSysfsAdapters() {
    QVector<GpuAdapter> out;
    const QDir drmDir(QStringLiteral("/sys/class/drm"));
    if (!drmDir.exists()) return out;
    const QStringList cards = drmDir.entryList({QStringLiteral("card*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& card : cards) {
        if (card.contains(QLatin1Char('-'))) continue;
        const QString devDir = drmDir.filePath(card + QStringLiteral("/device"));
        QFile vf(devDir + QStringLiteral("/vendor"));
        QFile df(devDir + QStringLiteral("/device"));
        if (!vf.open(QIODevice::ReadOnly) || !df.open(QIODevice::ReadOnly)) continue;
        const QString vendor = QString::fromLatin1(vf.readAll()).trimmed();
        const QString device = QString::fromLatin1(df.readAll()).trimmed();
        if (vendor.isEmpty() || device.isEmpty()) continue;
        GpuAdapter a;
        a.index = int(out.size());
        a.name = QStringLiteral("DRM %1 (%2:%3)").arg(card, vendor, device);
        a.integrated = (vendor != QLatin1String("0x10de"));
        out.push_back(a);
    }
    return out;
}

class LinuxGpuAdapterEnumerator final : public janus::spi::IGpuAdapterEnumerator {
public:
    std::vector<janus::spi::GpuAdapterDesc> enumerate() const override {
        std::vector<janus::spi::GpuAdapterDesc> out;
        for (const GpuAdapter& a : enumerateGpuAdapters()) {
            janus::spi::GpuAdapterDesc d;
            d.index = a.index;
            d.name = a.name.toStdString();
            d.dedicatedMemoryBytes = static_cast<uint64_t>(qMax<qint64>(0, a.dedicatedBytes));
            d.isSoftware = false;
            const QString lower = a.name.toLower();
            if (lower.contains(QLatin1String("nvidia"))) d.preferredEp = "cuda";
            else if (lower.contains(QLatin1String("intel"))) d.preferredEp = "openvino";
            else d.preferredEp = "cpu";
            out.push_back(std::move(d));
        }
        return out;
    }
};

class LinuxExecutionProviderFactory final : public janus::spi::IAiExecutionProviderFactory {
public:
    std::string platformTriplet() const override {
        return janus::ai::platform::platformTriplet().toStdString();
    }
    std::string onnxRuntimeLibraryName() const override { return "libonnxruntime.so"; }
    std::vector<std::string> availableProviders() const override { return {"cuda", "openvino", "cpu"}; }
    bool configureSessionOptions(void*, std::string_view providerId, int32_t, std::string& outError) const override {
        if (providerId == "cpu" || providerId == "cuda" || providerId == "openvino") return true;
        outError = "Unsupported execution provider on Linux";
        return false;
    }
};

class LinuxProcessSandbox final : public janus::spi::IProcessSandbox {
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
        QFile f(QStringLiteral("/proc/%1/status").arg(pid));
        if (!f.open(QIODevice::ReadOnly)) return 0;
        while (!f.atEnd()) {
            const QByteArray line = f.readLine();
            if (line.startsWith("VmHWM:")) {
                const QList<QByteArray> parts = line.mid(6).trimmed().split(' ');
                if (!parts.isEmpty()) return parts.first().toULongLong() * 1024ULL;
            }
        }
        return 0;
    }
};

}  // namespace

struct WorkerSandboxHandle::Impl final {
    qint64 pid = 0;
    bool attached = false;
    bool collected = false;
    bool memoryObserved = false;
    bool ioObserved = false;
    bool cpuObserved = false;
    quint64 peakVmHwmBytes = 0;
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
    const pid_t expectedParentPid = ::getpid();
    const bool allowUnconstrained = qEnvironmentVariableIntValue("JANUS_AI_ALLOW_UNCONSTRAINED_WORKER") == 1;
    process.setChildProcessModifier([expectedParentPid, memoryLimitBytes, allowUnconstrained]() {
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (::getppid() != expectedParentPid) {
            ::_exit(1);
        }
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
    QFile ioFile(QStringLiteral("/proc/%1/io").arg(m_impl->pid));
    if (ioFile.open(QIODevice::ReadOnly)) {
        while (!ioFile.atEnd()) {
            const QByteArray line = ioFile.readLine();
            if (line.startsWith("read_bytes:")) {
                m_impl->ioObserved = true;
                m_impl->readBytes = std::max<quint64>(m_impl->readBytes, line.mid(11).trimmed().toULongLong());
            } else if (line.startsWith("write_bytes:")) {
                m_impl->ioObserved = true;
                m_impl->writeBytes = std::max<quint64>(m_impl->writeBytes, line.mid(12).trimmed().toULongLong());
            }
        }
    }
    QFile statFile(QStringLiteral("/proc/%1/stat").arg(m_impl->pid));
    if (statFile.open(QIODevice::ReadOnly)) {
        const QByteArray raw = statFile.readAll();
        const int rparen = raw.lastIndexOf(')');
        if (rparen >= 0) {
            const QList<QByteArray> fields = raw.mid(rparen + 2).trimmed().split(' ');
            if (fields.size() > 12) {
                static const long hz = ::sysconf(_SC_CLK_TCK) > 0 ? ::sysconf(_SC_CLK_TCK) : 100;
                const quint64 factor = 10000000ULL / static_cast<quint64>(hz);
                m_impl->cpuObserved = true;
                m_impl->user100ns = std::max<quint64>(m_impl->user100ns, fields.at(11).toULongLong() * factor);
                m_impl->kernel100ns = std::max<quint64>(m_impl->kernel100ns, fields.at(12).toULongLong() * factor);
            }
        }
    }
}

void WorkerSandboxHandle::collectAndDetach(bool perfEnabled) {
    if (!m_impl || !m_impl->attached || m_impl->collected) return;
    sampleRunning();
    m_impl->collected = true;
    if (!perfEnabled) return;

    if (!m_impl->memoryObserved || !m_impl->cpuObserved) {
        struct rusage after{};
        if (::getrusage(RUSAGE_CHILDREN, &after) == 0) {
            if (!m_impl->memoryObserved) {
                m_impl->memoryObserved = true;
                m_impl->peakVmHwmBytes = static_cast<quint64>(qMax<long>(0, after.ru_maxrss)) * 1024ULL;
            }
            if (!m_impl->cpuObserved && m_impl->hasBaselineChildren) {
                const qint64 uSec = qMax<qint64>(0, after.ru_utime.tv_sec - m_impl->baselineChildren.ru_utime.tv_sec);
                const qint64 uUsec = after.ru_utime.tv_usec - m_impl->baselineChildren.ru_utime.tv_usec;
                const qint64 sSec = qMax<qint64>(0, after.ru_stime.tv_sec - m_impl->baselineChildren.ru_stime.tv_sec);
                const qint64 sUsec = after.ru_stime.tv_usec - m_impl->baselineChildren.ru_stime.tv_usec;
                m_impl->cpuObserved = true;
                m_impl->user100ns = static_cast<quint64>(qMax<qint64>(0, uSec * 10000000LL + uUsec * 10LL));
                m_impl->kernel100ns = static_cast<quint64>(qMax<qint64>(0, sSec * 10000000LL + sUsec * 10LL));
            }
        }
    }

    if (m_impl->memoryObserved) {
        janus::base::perfCounter("ai.job.peak_process_commit_bytes", qint64(m_impl->peakVmHwmBytes));
        janus::base::perfCounter("ai.job.peak_job_commit_bytes", qint64(m_impl->peakVmHwmBytes));
    } else {
        janus::base::perfInstant("ai.job.memory_unavailable");
    }

    janus::base::perfCounter("ai.job.logical_read_bytes", qint64(m_impl->readBytes));
    janus::base::perfCounter("ai.job.logical_write_bytes", qint64(m_impl->writeBytes));
    janus::base::perfCounter("ai.job.cpu_user_100ns", qint64(m_impl->user100ns));
    janus::base::perfCounter("ai.job.cpu_kernel_100ns", qint64(m_impl->kernel100ns));
}

std::shared_ptr<janus::spi::IGpuAdapterEnumerator> createDefaultGpuAdapterEnumerator() {
    return std::make_shared<LinuxGpuAdapterEnumerator>();
}

std::shared_ptr<janus::spi::IAiExecutionProviderFactory> createDefaultExecutionProviderFactory() {
    return std::make_shared<LinuxExecutionProviderFactory>();
}

std::shared_ptr<janus::spi::IProcessSandbox> createDefaultProcessSandbox() {
    return std::make_shared<LinuxProcessSandbox>();
}

QString platformTriplet() {
#if defined(__aarch64__) || defined(__arm64__)
    return QStringLiteral("linux-arm64");
#else
    return QStringLiteral("linux-x64");
#endif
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
    const QVector<GpuAdapter> adapters = enumerateGpuAdapters();
    const GpuAdapter* bestDiscrete = nullptr;
    for (const GpuAdapter& a : adapters) {
        if (a.integrated) continue;
        if (!bestDiscrete || a.dedicatedBytes > bestDiscrete->dedicatedBytes) {
            bestDiscrete = &a;
        }
    }
    const auto mapAdapter = [](const GpuAdapter& a) -> QString {
        const QString lower = a.name.toLower();
        if (lower.contains(QLatin1String("nvidia"))) return QStringLiteral("cuda");
        if (lower.contains(QLatin1String("intel"))) return QStringLiteral("openvino");
        return {};
    };
    if (bestDiscrete) {
        const QString ep = mapAdapter(*bestDiscrete);
        if (!ep.isEmpty()) return ep;
    }
    for (const GpuAdapter& a : adapters) {
        const QString ep = mapAdapter(a);
        if (!ep.isEmpty()) return ep;
    }
    return QStringLiteral("cpu");
}

QVector<GpuAdapter> enumerateGpuAdapters() {
    QVector<GpuAdapter> adapters = probeVulkanAdapters();
    if (!adapters.isEmpty()) return adapters;
    return probeDrmSysfsAdapters();
}

bool supportsChildWorkerProcess() { return true; }
void purgeInProcessRuntimeHeap() {}

}  // namespace janus::ai::platform
