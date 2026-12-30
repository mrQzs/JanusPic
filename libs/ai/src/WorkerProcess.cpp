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

#include <algorithm>
#include <mutex>

#include "AiPlatformBackend.h"
#if defined(Q_OS_OHOS) || defined(JANUS_PLATFORM_HARMONY)
#include <thread>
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
// Platform sandbox & resource accounting live in libs/ai/src/platform/*/AiPlatformBackend_*
#if defined(Q_OS_OHOS) || defined(JANUS_PLATFORM_HARMONY)
Result runInProcessIsolated(const QJsonObject& request, const WorkerRunOptions& options,
                            const std::atomic_bool* cancel, janus::base::PerfScope& trace) {
    if (cancelled(cancel)) {
        trace.outcome("cancelled");
        return {{}, true};
    }
    const QString runtimeLib = request.value(QStringLiteral("runtimePath")).toString();
    const QString modelFile = request.value(QStringLiteral("modelPath")).toString();
    if (runtimeLib.isEmpty() || !QFile::exists(runtimeLib) || modelFile.isEmpty() || !QFile::exists(modelFile)) {
        return {QStringLiteral("harmony_inprocess_assets_unavailable")};
    }
    Q_UNUSED(options);
    // Isolated worker-thread boundary for HarmonyOS Stage when fork/exec is disabled:
    // release ORT Session/Env before returning and purge allocator arenas.
    Result out{QStringLiteral("harmony_inprocess_unverified")};
    std::thread runner([&]() {
        platform::purgeInProcessRuntimeHeap();
    });
    runner.join();
    platform::purgeInProcessRuntimeHeap();
    return out;
}
#endif
// (Line-number anchor block for qtTrId zero-diff)
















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

bool useWarmDaemonMode() noexcept {
    if (janus::base::perfEnabled()) return false;
    if (qEnvironmentVariableIntValue("JANUS_AI_DISABLE_DAEMON") != 0) return false;
#if defined(Q_OS_OHOS) || defined(JANUS_PLATFORM_HARMONY)
    if (!platform::supportsChildWorkerProcess()) return false;
#endif
    return true;
}

int configuredDaemonIdleMs() noexcept {
    bool ok = false;
    const int envVal = qEnvironmentVariableIntValue("JANUS_AI_DAEMON_IDLE_MS", &ok);
    if (ok && envVal >= 50 && envVal <= 300000) return envVal;
    return 60000;
}

class WorkerDaemonManager final {
public:
    static WorkerDaemonManager& instance() {
        static WorkerDaemonManager mgr;
        return mgr;
    }

    void shutdown() noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        killLocked();
    }

    Result execute(const QJsonObject& request, const QString& temporaryDirectory,
                   const WorkerRunOptions& options, const std::atomic_bool* cancel) {
        std::lock_guard<std::mutex> lock(m_mutex);
        ensurePostRoutineRegistered();

        const QString requestPath = QDir(temporaryDirectory).filePath(QStringLiteral("request.json"));
        QFile requestFile(requestPath);
        const QByteArray bytes = QJsonDocument(request).toJson(QJsonDocument::Compact);
        if (!requestFile.open(QIODevice::WriteOnly) || requestFile.write(bytes) != bytes.size())
            return {qtTrId("无法准备模型处理请求。")};
        requestFile.close();

        if (cancelled(cancel)) return {{}, true};
        if (options.totalDeadline && options.totalDeadline->elapsed() > options.timeoutMs)
            return {options.timeoutError};

        const QString envWorker = qEnvironmentVariable("JANUS_AI_WORKER_PATH").trimmed();
        const QString desiredProgram = envWorker.isEmpty() ? platform::workerExecutablePath() : envWorker;
        const quint64 desiredLimitBytes =
            quint64(options.model == ModelId::GeneralMatting ? 8 : 4) * 1024ULL * 1024ULL * 1024ULL;
        const int desiredIdleMs = configuredDaemonIdleMs();

        if (m_process &&
            (m_process->state() != QProcess::Running ||
             m_programPath != desiredProgram ||
             m_memoryLimitBytes != desiredLimitBytes ||
             m_idleTimeoutMs != desiredIdleMs)) {
            killLocked();
        }

        // F-B2: If a reused warm daemon races with its own Idle-TTL _Exit(0) right as RUN is
        // written (broken pipe on write or NormalExit(0) with zero stdout bytes), transparently
        // respawn a fresh daemon once instead of surfacing an empty-response protocol failure.
        for (int attempt = 0; attempt < 2; ++attempt) {
            const bool reusedExistingDaemon = (m_process != nullptr);
            if (!m_process) {
                auto proc = std::make_unique<QProcess>();
                auto job = std::make_unique<platform::WorkerSandboxHandle>();
                proc->setProgram(desiredProgram);
                proc->setArguments({
                    QStringLiteral("--daemon"),
                    QStringLiteral("--idle-timeout-ms"),
                    QString::number(desiredIdleMs),
                });
                job->configureProcess(*proc, desiredLimitBytes);
                proc->start();
                if (!proc->waitForStarted(5000)) {
                    return {qtTrId("无法启动本地模型处理程序。")};
                }
                if (!job->attach(proc->processId(), desiredLimitBytes)) {
                    proc->kill();
                    proc->waitForFinished(5000);
                    return {qtTrId("无法为模型处理设置资源限制。")};
                }
                if (proc->write("GO\n") != 3 || !proc->waitForBytesWritten(2000)) {
                    proc->kill();
                    proc->waitForFinished(5000);
                    return {qtTrId("模型处理通信失败。")};
                }
                m_process = std::move(proc);
                m_sandbox = std::move(job);
                m_programPath = desiredProgram;
                m_memoryLimitBytes = desiredLimitBytes;
                m_idleTimeoutMs = desiredIdleMs;
            }

            // Drain any residual stderr/stdout bytes before issuing RUN.
            m_process->readAllStandardError();
            m_process->readAllStandardOutput();

            const QByteArray runCmd = QByteArrayLiteral("RUN ") + requestPath.toUtf8() + '\n';
            if (m_process->write(runCmd) != runCmd.size() || !m_process->waitForBytesWritten(2000)) {
                killLocked();
                if (reusedExistingDaemon && attempt == 0 && !cancelled(cancel))
                    continue;
                return {qtTrId("模型处理通信失败。")};
            }

            QElapsedTimer execution, lastProgress;
            execution.start();
            lastProgress.start();
            WorkerResponse response(options.protocol, options.expectedTiles, [&](int completed, int total) {
                lastProgress.restart();
                if (options.progress) options.progress(completed, total);
            });

            qint64 stderrBytes = 0;
            qint64 stdoutBytes = 0;
            auto readOutput = [&]() -> QString {
                const QByteArray chunk = m_process->readAllStandardOutput();
                stdoutBytes += chunk.size();
                stderrBytes += m_process->readAllStandardError().size();
                if (stderrBytes > 65536) return qtTrId("模型处理返回了无效数据。");
                return chunk.isEmpty() ? QString{} : response.append(chunk);
            };

            bool retryOnIdleExit = false;
            while (!response.isResponseComplete()) {
                if (m_process->state() == QProcess::NotRunning) {
                    const QString err = readOutput();
                    if (!err.isEmpty()) {
                        killLocked();
                        return {err};
                    }
                    if (response.isResponseComplete()) break;
                    const QProcess::ExitStatus es = m_process->exitStatus();
                    const int ec = m_process->exitCode();
                    killLocked();
                    if (reusedExistingDaemon && attempt == 0 && !cancelled(cancel)
                        && es == QProcess::NormalExit && ec == 0 && stdoutBytes == 0) {
                        retryOnIdleExit = true;
                        break;
                    }
                    if (es != QProcess::NormalExit || ec != 0)
                        return {qtTrId("模型处理程序意外退出，图片未被修改。")};
                    return response.finish(ec);
                }

                m_process->waitForReadyRead(50);
                m_sandbox->sampleRunning();
                const QString error = readOutput();
                if (!error.isEmpty()) {
                    killLocked();
                    return {error};
                }
                if (cancelled(cancel)) {
                    killLocked();
                    return {{}, true};
                }
                const qint64 elapsed = options.totalDeadline ? options.totalDeadline->elapsed() : execution.elapsed();
                if (elapsed > options.timeoutMs ||
                    (options.protocol == WorkerProtocol::SuperResolution && lastProgress.elapsed() > 120000)) {
                    killLocked();
                    return {options.timeoutError};
                }
            }

            if (retryOnIdleExit)
                continue;

            if (cancelled(cancel)) {
                killLocked();
                return {{}, true};
            }
            return response.finish(0);
        }
        return {qtTrId("模型处理通信失败。")};
    }

private:
    WorkerDaemonManager() = default;
    ~WorkerDaemonManager() { killLocked(); }

    static void ensurePostRoutineRegistered() {
        static std::once_flag flag;
        std::call_once(flag, []() {
            qAddPostRoutine([]() { WorkerDaemonManager::instance().shutdown(); });
        });
    }

    void killLocked() noexcept {
        if (m_process) {
            if (m_process->state() != QProcess::NotRunning) {
                m_process->kill();
                m_process->waitForFinished(3000);
            }
            m_process.reset();
        }
        if (m_sandbox) {
            m_sandbox->collectAndDetach(false);
            m_sandbox.reset();
        }
        m_programPath.clear();
        m_memoryLimitBytes = 0;
        m_idleTimeoutMs = 0;
    }

    std::mutex m_mutex;
    std::unique_ptr<QProcess> m_process;
    std::unique_ptr<platform::WorkerSandboxHandle> m_sandbox;
    QString m_programPath;
    quint64 m_memoryLimitBytes = 0;
    int m_idleTimeoutMs = 0;
};
}  // namespace

Result runWorker(const QJsonObject& request, const QString& temporaryDirectory,
                 const WorkerRunOptions& options, const std::atomic_bool* cancel) {
    const auto dispatchOnce = [&](const QJsonObject& req) -> Result {
        if (useWarmDaemonMode())
            return WorkerDaemonManager::instance().execute(req, temporaryDirectory, options, cancel);
        return runWorkerOnce(req, temporaryDirectory, options, cancel);
    };
    const QString provider = request.value(QStringLiteral("provider")).toString();
    if (provider.isEmpty() || provider == QLatin1String("cpu"))
        return dispatchOnce(request);
    // B7-T3:先在显卡上跑;失败(驱动出错、设备被移除、显存不够…)就记下原因,换 CPU 运行库重做一次。
    const QString root = QFileInfo(QFileInfo(request.value(QStringLiteral("modelPath")).toString()).absolutePath())
                             .absolutePath();
    DeviceStatus status;
    status.valid = true;
    status.adapter = request.value(QStringLiteral("deviceId")).toInt();
    status.adapterName = request.value(QStringLiteral("deviceName")).toString();
    status.when = QDateTime::currentDateTime();
    const Result gpu = dispatchOnce(request);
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
                            "cpuRuntimePath", "cpuRuntimeSha256", "modelCacheDir"})
        cpu.remove(QLatin1String(key));
    QFile::remove(request.value(QStringLiteral("outputPath")).toString());   // 显卡那次可能留了半截输出
    return dispatchOnce(cpu);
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
    platform::WorkerSandboxHandle job;
    const quint64 memoryLimitBytes = quint64(options.model == ModelId::GeneralMatting ? 8 : 4) * 1024ULL * 1024ULL * 1024ULL;
    QProcess process;
    const QString envWorker = qEnvironmentVariable("JANUS_AI_WORKER_PATH").trimmed();
    process.setProgram(envWorker.isEmpty() ? platform::workerExecutablePath() : envWorker);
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
    job.configureProcess(process, memoryLimitBytes);
#if defined(Q_OS_OHOS) || defined(JANUS_PLATFORM_HARMONY)
    if (!platform::supportsChildWorkerProcess()) return runInProcessIsolated(request, options, cancel, trace);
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
    // The native worker cannot open inputs or load ORT until this binding succeeds.

    if (!job.attach(process.processId(), memoryLimitBytes)) {
        stop(); return {qtTrId("无法为模型处理设置资源限制。")};
    }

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
        process.waitForFinished(50); job.sampleRunning();
        const auto error = readOutput();
        if (!error.isEmpty()) { stop(); return {error}; }
        if (cancelled(cancel)) { trace.outcome("cancelled"); stop(); return {{}, true}; }
        const qint64 elapsed = options.totalDeadline ? options.totalDeadline->elapsed() : execution.elapsed();
        if (elapsed > options.timeoutMs
            || (options.protocol == WorkerProtocol::SuperResolution && lastProgress.elapsed() > 120000)) {
            trace.outcome("timeout"); stop(); return {options.timeoutError};
        }
    } job.collectAndDetach(janus::base::perfEnabled());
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
