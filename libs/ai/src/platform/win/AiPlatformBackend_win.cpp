#include "../../AiPlatformBackend.h"

#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <windows.h>
#include <dxgi.h>

#include <vector>

namespace janus::ai::platform {
namespace {

class WinGpuAdapterEnumerator final : public janus::spi::IGpuAdapterEnumerator {
public:
    std::vector<janus::spi::GpuAdapterDesc> enumerate() const override {
        std::vector<janus::spi::GpuAdapterDesc> out;
        for (const GpuAdapter& a : enumerateGpuAdapters()) {
            janus::spi::GpuAdapterDesc d;
            d.index = a.index;
            d.name = a.name.toStdString();
            d.dedicatedMemoryBytes = static_cast<uint64_t>(qMax<qint64>(0, a.dedicatedBytes));
            d.isSoftware = false;
            d.preferredEp = "dml";
            out.push_back(std::move(d));
        }
        return out;
    }
};

class WinExecutionProviderFactory final : public janus::spi::IAiExecutionProviderFactory {
public:
    std::string platformTriplet() const override { return "windows-x64"; }
    std::string onnxRuntimeLibraryName() const override { return "onnxruntime.dll"; }
    std::vector<std::string> availableProviders() const override { return {"dml", "cpu"}; }
    bool configureSessionOptions(void*, std::string_view providerId, int32_t, std::string& outError) const override {
        if (providerId == "cpu" || providerId == "dml") return true;
        outError = "Unsupported execution provider on Windows";
        return false;
    }
};

class WinProcessSandbox final : public janus::spi::IProcessSandbox {
public:
    int64_t spawnManagedWorker(const janus::spi::SandboxLaunchSpec& spec) override {
        if (spec.executablePath.empty()) return -1;
        QProcess process;
        process.setProgram(QString::fromStdString(spec.executablePath));
        QStringList args;
        for (const auto& a : spec.arguments) args << QString::fromStdString(a);
        process.setArguments(args);
        if (spec.hideConsoleWindow) {
            process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
                arguments->flags |= CREATE_NO_WINDOW;
            });
        }
        qint64 pid = 0;
        if (!process.startDetached(&pid) || pid <= 0) return -1;
        return pid;
    }
    bool terminateWorker(int64_t pid) override {
        if (pid <= 0) return false;
        HANDLE proc = OpenProcess(PROCESS_TERMINATE, FALSE, DWORD(pid));
        if (!proc) return false;
        const bool ok = TerminateProcess(proc, 1) != FALSE;
        CloseHandle(proc);
        return ok;
    }
    uint64_t peakMemoryBytes(int64_t) const override { return 0; }
};

}  // namespace

struct WorkerSandboxHandle::Impl final {
    HANDLE job = nullptr;
    bool collected = false;
};

WorkerSandboxHandle::WorkerSandboxHandle() = default;
WorkerSandboxHandle::~WorkerSandboxHandle() {
    collectAndDetach(janus::base::perfEnabled());
}

void WorkerSandboxHandle::configureProcess(QProcess& process, quint64) {
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
    });
}

bool WorkerSandboxHandle::attach(qint64 pid, quint64 memoryLimitBytes) {
    if (!m_impl) m_impl = std::make_unique<Impl>();
    m_impl->job = CreateJobObjectW(nullptr, nullptr);
    if (!m_impl->job) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limit.BasicLimitInformation.ActiveProcessLimit = 1;
    limit.ProcessMemoryLimit = SIZE_T(memoryLimitBytes);
    if (!SetInformationJobObject(m_impl->job, JobObjectExtendedLimitInformation,
                                 &limit, sizeof(limit)))
        return false;
    HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(pid));
    if (!child) return false;
    const bool assigned = AssignProcessToJobObject(m_impl->job, child) != FALSE;
    CloseHandle(child);
    return assigned;
}

void WorkerSandboxHandle::sampleRunning() {}

void WorkerSandboxHandle::collectAndDetach(bool perfEnabled) {
    if (!m_impl || !m_impl->job || m_impl->collected) return;
    m_impl->collected = true;
    if (perfEnabled) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        if (QueryInformationJobObject(m_impl->job, JobObjectExtendedLimitInformation,
                                      &limits, sizeof(limits), nullptr)) {
            janus::base::perfCounter("ai.job.peak_process_commit_bytes", qint64(limits.PeakProcessMemoryUsed));
            janus::base::perfCounter("ai.job.peak_job_commit_bytes", qint64(limits.PeakJobMemoryUsed));
        } else {
            janus::base::perfInstant("ai.job.memory_unavailable");
        }
        JOBOBJECT_BASIC_AND_IO_ACCOUNTING_INFORMATION accounting{};
        if (QueryInformationJobObject(m_impl->job, JobObjectBasicAndIoAccountingInformation,
                                      &accounting, sizeof(accounting), nullptr)) {
            janus::base::perfCounter("ai.job.logical_read_bytes", qint64(accounting.IoInfo.ReadTransferCount));
            janus::base::perfCounter("ai.job.logical_write_bytes", qint64(accounting.IoInfo.WriteTransferCount));
            janus::base::perfCounter("ai.job.cpu_user_100ns", accounting.BasicInfo.TotalUserTime.QuadPart);
            janus::base::perfCounter("ai.job.cpu_kernel_100ns", accounting.BasicInfo.TotalKernelTime.QuadPart);
        } else {
            janus::base::perfInstant("ai.job.io_unavailable");
        }
    }
    CloseHandle(m_impl->job);
    m_impl->job = nullptr;
}

std::shared_ptr<janus::spi::IGpuAdapterEnumerator> createDefaultGpuAdapterEnumerator() {
    return std::make_shared<WinGpuAdapterEnumerator>();
}

std::shared_ptr<janus::spi::IAiExecutionProviderFactory> createDefaultExecutionProviderFactory() {
    return std::make_shared<WinExecutionProviderFactory>();
}

std::shared_ptr<janus::spi::IProcessSandbox> createDefaultProcessSandbox() {
    return std::make_shared<WinProcessSandbox>();
}

QString platformTriplet() {
    return QStringLiteral("windows-x64");
}

QString sharedLibraryFileName(const QString& baseName) {
    return baseName + QStringLiteral(".dll");
}

QString workerExecutableName() {
    return QStringLiteral("JanusAiWorker.exe");
}

QString workerExecutablePath() {
    const QString overridePath = qEnvironmentVariable("JANUS_AI_WORKER_PATH").trimmed();
    if (!overridePath.isEmpty()) return overridePath;
    return QCoreApplication::applicationDirPath() + QLatin1Char('/') + workerExecutableName();
}

QString defaultGpuProvider() {
    return QStringLiteral("dml");
}

QVector<GpuAdapter> enumerateGpuAdapters() {
    QVector<GpuAdapter> adapters;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return adapters;
    IDXGIAdapter1* adapter = nullptr;
    QSet<QString> seen;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        const bool described = SUCCEEDED(adapter->GetDesc1(&desc));
        // 远程桌面 / 串流软件的虚拟显示器会让同一块显卡在列表里重复出现(型号、子系统号都一样),只留第一个。
        const QString identity = QStringLiteral("%1:%2:%3:%4").arg(desc.VendorId).arg(desc.DeviceId)
                                     .arg(desc.SubSysId).arg(desc.Revision);
        if (described && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            && desc.VendorId != 0x1414   // 0x1414 = Microsoft Basic Render
            && !seen.contains(identity)) {
            seen.insert(identity);
            GpuAdapter a;
            a.index = int(i);
            a.name = QString::fromWCharArray(desc.Description).trimmed();
            a.dedicatedBytes = qint64(desc.DedicatedVideoMemory);
            a.sharedBytes = qint64(desc.SharedSystemMemory);
            a.integrated = a.dedicatedBytes < 512LL * 1024 * 1024;
            LARGE_INTEGER umd{};
            if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd)))
                a.driverVersion = QStringLiteral("%1.%2.%3.%4").arg(HIWORD(umd.HighPart)).arg(LOWORD(umd.HighPart))
                                      .arg(HIWORD(umd.LowPart)).arg(LOWORD(umd.LowPart));
            adapters.push_back(a);
        }
        adapter->Release();
    }
    factory->Release();
    return adapters;
}

bool supportsChildWorkerProcess() { return true; }
void purgeInProcessRuntimeHeap() {}

}  // namespace janus::ai::platform
