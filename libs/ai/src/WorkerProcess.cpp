#include "WorkerProcess.h"
#include "WorkerClient.h"
#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace janus::ai::detail {
namespace {
// Lives longer than QProcess: even exceptional exits first reap the child,
// then collect its final counters and bounded diagnostic sidecar files.
struct WorkerDiagnostics {
    janus::base::PerfChildToken token = 0;
    QString sourceDirectory, destinationDirectory;
    ~WorkerDiagnostics() {
        janus::base::perfUnregisterChild(token);
        if (sourceDirectory.isEmpty() || destinationDirectory.isEmpty()) return;
        try {
            janus::base::PerfScope preserve("ai.worker_trace_preserve");
            const auto copiedBytes = preserveWorkerDiagnostics(sourceDirectory, destinationDirectory);
            if (copiedBytes < 0) {
                preserve.outcome("failed");
                janus::base::perfInstant("ai.worker_trace_incomplete");
            } else janus::base::perfCounter("ai.diagnostic_sidecar_copy_bytes", copiedBytes);
        } catch (...) { /* Diagnostics must never change the inference result. */ }
    }
};
#ifdef Q_OS_WIN
class WorkerJob final {
public:
    ~WorkerJob() {
        if (!m_handle) return;
        if (janus::base::perfEnabled()) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            if (QueryInformationJobObject(m_handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits), nullptr)) {
                janus::base::perfCounter("ai.job.peak_process_commit_bytes", qint64(limits.PeakProcessMemoryUsed));
                janus::base::perfCounter("ai.job.peak_job_commit_bytes", qint64(limits.PeakJobMemoryUsed));
            } else janus::base::perfInstant("ai.job.memory_unavailable");
            JOBOBJECT_BASIC_AND_IO_ACCOUNTING_INFORMATION accounting{};
            if (QueryInformationJobObject(m_handle, JobObjectBasicAndIoAccountingInformation, &accounting, sizeof(accounting), nullptr)) {
                janus::base::perfCounter("ai.job.logical_read_bytes", qint64(accounting.IoInfo.ReadTransferCount));
                janus::base::perfCounter("ai.job.logical_write_bytes", qint64(accounting.IoInfo.WriteTransferCount));
                janus::base::perfCounter("ai.job.cpu_user_100ns", accounting.BasicInfo.TotalUserTime.QuadPart);
                janus::base::perfCounter("ai.job.cpu_kernel_100ns", accounting.BasicInfo.TotalKernelTime.QuadPart);
            } else janus::base::perfInstant("ai.job.io_unavailable");
        }
        CloseHandle(m_handle);
    }
    bool bind(qint64 pid, ModelId model) {
        m_handle = CreateJobObjectW(nullptr, nullptr);
        if (!m_handle) return false;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
            | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
        limit.BasicLimitInformation.ActiveProcessLimit = 1;
        // Audited CPU peak for BiRefNet Lite is ~6 GiB. Other models keep 4 GiB.
        const quint64 gib = model == ModelId::GeneralMatting ? 8 : 4;
        limit.ProcessMemoryLimit = SIZE_T(gib * 1024 * 1024 * 1024);
        if (!SetInformationJobObject(m_handle, JobObjectExtendedLimitInformation,
                                     &limit, sizeof(limit))) return false;
        HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(pid));
        if (!child) return false;
        const bool assigned = AssignProcessToJobObject(m_handle, child) != FALSE;
        CloseHandle(child);
        return assigned;
    }
private:
    HANDLE m_handle = nullptr;
};
#endif
} // namespace

qint64 preserveWorkerDiagnostics(const QString& sourceDirectory, const QString& destinationDirectory) {
    if (sourceDirectory.isEmpty() || destinationDirectory.isEmpty()) return -1;
    const QStringList allowed{QStringLiteral("raw.ndjson"), QStringLiteral("trace.json"),
        QStringLiteral("trace.json.gz"), QStringLiteral("summary.csv"), QStringLiteral("completion.json")};
    QDirIterator iterator(sourceDirectory, allowed, QDir::Files | QDir::NoSymLinks,
                          QDirIterator::Subdirectories);
    QFileInfoList files;
    QStringList names;
    QString sessionDirectory;
    qint64 total = 0;
    constexpr qint64 maxBytes = 64LL * 1024 * 1024;
    while (iterator.hasNext()) {
        iterator.next();
        const auto file = iterator.fileInfo();
        // A worker owns one capture. Reject mixed sessions, duplicate sidecars
        // or both encodings before publishing a misleading partial bundle.
        if (!allowed.contains(file.fileName()) || files.size() >= 4 || names.contains(file.fileName())
            || (!sessionDirectory.isEmpty() && sessionDirectory != file.absolutePath())
            || file.size() < 0 || file.size() > maxBytes - total) return -1;
        sessionDirectory = file.absolutePath();
        names.append(file.fileName());
        files.append(file);
        total += file.size();
    }
    if (names.contains(QStringLiteral("trace.json")) && names.contains(QStringLiteral("trace.json.gz"))) return -1;
    if (files.isEmpty()) return 0;
    const auto destination = QDir(destinationDirectory).filePath(QDir(sessionDirectory).dirName());
    if (!QDir().mkpath(destination)) return -1;
    for (const auto& file : files) {
        if (!QFile::copy(file.absoluteFilePath(), QDir(destination).filePath(file.fileName()))) {
            janus::base::perfInstant("ai.worker_trace_copy_failed");
            return -1;
        }
    }
    return total;
}

namespace {
Result runWorkerOnce(const QJsonObject& request, const QString& temporaryDirectory,
                     const WorkerRunOptions& options, const std::atomic_bool* cancel);
}  // namespace

Result runWorker(const QJsonObject& request, const QString& temporaryDirectory,
                 const WorkerRunOptions& options, const std::atomic_bool* cancel) {
    if (request.value(QStringLiteral("provider")).toString() != QLatin1String("dml"))
        return runWorkerOnce(request, temporaryDirectory, options, cancel);
    // B7-T3:先在显卡上跑;失败(驱动出错、设备被移除、显存不够…)就记下原因,换 CPU 运行库重做一次。
    const QString root = QFileInfo(QFileInfo(request.value(QStringLiteral("modelPath")).toString()).absolutePath())
                             .absolutePath();
    DeviceStatus status;
    status.valid = true;
    status.adapter = request.value(QStringLiteral("deviceId")).toInt();
    status.adapterName = request.value(QStringLiteral("deviceName")).toString();
    status.when = QDateTime::currentDateTime();
    const Result gpu = runWorkerOnce(request, temporaryDirectory, options, cancel);
    if (gpu.succeeded() || gpu.cancelled || gpu.error == options.timeoutError) {
        status.ok = gpu.succeeded();
        if (gpu.succeeded()) recordDeviceStatus(status, root);
        return gpu;
    }
    status.ok = false;
    status.error = gpu.detail.isEmpty() ? gpu.error : gpu.detail;
    recordDeviceStatus(status, root);
    QJsonObject cpu = request;
    cpu.insert(QStringLiteral("runtimePath"), request.value(QStringLiteral("cpuRuntimePath")));
    cpu.insert(QStringLiteral("runtimeSha256"), request.value(QStringLiteral("cpuRuntimeSha256")));
    for (const char* key : {"provider", "deviceId", "deviceName", "providerLibraryPath", "providerLibrarySha256",
                            "cpuRuntimePath", "cpuRuntimeSha256"})
        cpu.remove(QLatin1String(key));
    QFile::remove(request.value(QStringLiteral("outputPath")).toString());   // 显卡那次可能留了半截输出
    return runWorkerOnce(cpu, temporaryDirectory, options, cancel);
}

namespace {
Result runWorkerOnce(const QJsonObject& request, const QString& temporaryDirectory,
                     const WorkerRunOptions& options, const std::atomic_bool* cancel) {
    janus::base::PerfScope trace("ai.worker_request");
    trace.outcome("failed"); // Every early error keeps an explicit failure outcome.
    WorkerDiagnostics diagnostics;
    const QString requestPath = QDir(temporaryDirectory).filePath(QStringLiteral("request.json"));
    QFile requestFile(requestPath);
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact);
    if (!requestFile.open(QIODevice::WriteOnly) || requestFile.write(bytes) != bytes.size())
        return {qtTrId("无法准备模型处理请求。")};
    requestFile.close();
    if (cancelled(cancel)) { trace.outcome("cancelled"); return {{}, true}; }
    if (options.totalDeadline && options.totalDeadline->elapsed() > options.timeoutMs) {
        trace.outcome("timeout");
        return {options.timeoutError};
    }
#ifdef Q_OS_WIN
    WorkerJob job;
#endif
    QProcess process;
    process.setProgram(QCoreApplication::applicationDirPath() + QStringLiteral("/JanusAiWorker.exe"));
    process.setArguments({QStringLiteral("--request"), requestPath});
    process.setWorkingDirectory(temporaryDirectory);
    if (janus::base::perfEnabled()) {
        try {
            diagnostics.sourceDirectory = QDir(temporaryDirectory).filePath(QStringLiteral("perf"));
            diagnostics.destinationDirectory = QDir(janus::base::perfOutputDirectory()).filePath(
                QStringLiteral("worker-%1").arg(trace.context().operationId));
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert(QStringLiteral("JANUS_PERF_DIR"), diagnostics.sourceDirectory);
            environment.insert(QStringLiteral("JANUS_PERF_PARENT_ID"), QString::number(trace.context().operationId));
            process.setProcessEnvironment(environment);
        } catch (...) { diagnostics.sourceDirectory.clear(); }
    }
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
    });
#endif
    {
        janus::base::PerfScope startup("ai.process_start");
        process.start();
        if (!process.waitForStarted(5000)) { startup.outcome("failed"); return {qtTrId("无法启动本地模型处理程序。")}; }
    }
    diagnostics.token = janus::base::perfRegisterChild(process.processId(), trace.context());
    auto stop = [&] {
        janus::base::PerfScope shutdown("ai.kill_and_reap");
        process.kill();
        const bool finished = process.waitForFinished(5000);
        if (!finished && process.state() != QProcess::NotRunning) shutdown.outcome("timeout");
    };
#ifdef Q_OS_WIN
    // The native worker cannot open inputs or load ORT until this binding succeeds.
    if (!job.bind(process.processId(), options.model)) {
        stop(); return {qtTrId("无法为模型处理设置资源限制。")};
    }
#endif
    if (process.write("GO\n") != 3) { stop(); return {qtTrId("模型处理通信失败。")}; }
    process.closeWriteChannel();
    QElapsedTimer execution, lastProgress;
    execution.start();
    lastProgress.start();
    WorkerResponse response(options.protocol, options.expectedTiles, [&](int completed, int total) {
        lastProgress.restart();
        if (options.progress) options.progress(completed, total);
    });
    qint64 stderrBytes = 0;
    auto readOutput = [&]() -> QString {
        const auto chunk = process.readAllStandardOutput();
        stderrBytes += process.readAllStandardError().size();
        if (stderrBytes > 65536) return qtTrId("模型处理返回了无效数据。");
        return response.append(chunk);
    };
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(50);
        const auto error = readOutput();
        if (!error.isEmpty()) { stop(); return {error}; }
        if (cancelled(cancel)) { trace.outcome("cancelled"); stop(); return {{}, true}; }
        const qint64 elapsed = options.totalDeadline ? options.totalDeadline->elapsed() : execution.elapsed();
        if (elapsed > options.timeoutMs
            || (options.protocol == WorkerProtocol::SuperResolution && lastProgress.elapsed() > 120000)) {
            trace.outcome("timeout"); stop(); return {options.timeoutError};
        }
    }
    // Drain once after termination too: even a fast worker's final bytes must
    // pass the same output limits and parser as bytes observed while running.
    const auto error = readOutput();
    if (!error.isEmpty()) return {error};
    if (cancelled(cancel)) { trace.outcome("cancelled"); return {{}, true}; }
    if (process.exitStatus() != QProcess::NormalExit)
        return {qtTrId("模型处理程序意外退出，图片未被修改。")};
    auto result = response.finish(process.exitCode());
    setTraceOutcome(trace, result);
    return result;
}
}  // namespace

} // namespace janus::ai::detail
