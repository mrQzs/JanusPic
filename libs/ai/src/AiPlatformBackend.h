#pragma once

#include "janus/ai/ModelStore.h"
#include "janus/spi/InfraPlatformSpi.h"

#include <QProcess>
#include <QString>
#include <QVector>

#include <cstdint>
#include <memory>

namespace janus::ai::platform {

std::shared_ptr<janus::spi::IGpuAdapterEnumerator> createDefaultGpuAdapterEnumerator();
std::shared_ptr<janus::spi::IAiExecutionProviderFactory> createDefaultExecutionProviderFactory();
std::shared_ptr<janus::spi::IProcessSandbox> createDefaultProcessSandbox();

QString platformTriplet();
QString sharedLibraryFileName(const QString& baseName);
QString workerExecutableName();
QString workerExecutablePath();
QString defaultGpuProvider();
QVector<GpuAdapter> enumerateGpuAdapters();

// In-process fallback hook for strictly sandboxed targets (e.g., HarmonyOS Stage
// without child-process fork/exec permission).
bool supportsChildWorkerProcess();
void purgeInProcessRuntimeHeap();

class WorkerSandboxHandle final {
public:
    WorkerSandboxHandle();
    ~WorkerSandboxHandle();

    WorkerSandboxHandle(const WorkerSandboxHandle&) = delete;
    WorkerSandboxHandle& operator=(const WorkerSandboxHandle&) = delete;

    void configureProcess(QProcess& process, quint64 memoryLimitBytes);
    bool attach(qint64 pid, quint64 memoryLimitBytes);
    void sampleRunning();
    void collectAndDetach(bool perfEnabled);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace janus::ai::platform
