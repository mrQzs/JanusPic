#include "WorkerClient.h"
#include "AiPlatformBackend.h"
#include "PerfImageIo.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImageReader>
#include <QThread>
#include <utility>
namespace janus::ai::detail {

bool cancelled(const std::atomic_bool* flag) {
    return flag && flag->load(std::memory_order_relaxed);
}

bool isMainThread() {
    return QCoreApplication::instance()
        && QThread::currentThread() == QCoreApplication::instance()->thread();
}

void setTraceOutcome(janus::base::PerfScope& trace, const Result& result) noexcept {
    trace.outcome(result.cancelled ? "cancelled" : result.succeeded() ? "ok" : "failed");
}

InferenceAccess::InferenceAccess(const QString& root)
    : m_root(root), m_store(root.isEmpty() ? modelRoot() : QDir(root).absolutePath()),
      m_lock(QDir(m_store).filePath(QStringLiteral("inference.lock"))) {
    m_lock.setStaleLockTime(0);
}

Result InferenceAccess::acquire(ModelId model, const std::atomic_bool* cancel,
                               const QElapsedTimer& deadline, qint64 timeoutMs,
                               const QString& timeoutError) {
    janus::base::PerfScope trace("ai.lock_and_verify");
    trace.outcome("failed");
    if (!QDir().mkpath(m_store)) return {qtTrId("无法创建模型目录。")};
    {
    janus::base::PerfScope lockTrace("ai.inference_lock_wait");
    lockTrace.outcome("failed");
    while (!m_lock.tryLock(0)) {
        if (cancelled(cancel)) {
            trace.outcome("cancelled"); lockTrace.outcome("cancelled"); return {{}, true};
        }
        if (m_lock.error() != QLockFile::LockFailedError) return {qtTrId("无法写入模型目录。")};
        if (deadline.elapsed() > timeoutMs) {
            trace.outcome("timeout"); lockTrace.outcome("timeout"); return {timeoutError};
        }
        QThread::msleep(50);
    }
    lockTrace.outcome("ok");
    }
    janus::base::PerfScope verifyTrace("ai.host_asset_verify");
    verifyTrace.outcome("failed");
    const auto result = verify(model, cancel, m_root);
    setTraceOutcome(verifyTrace, result);
    setTraceOutcome(trace, result);
    return result;
}

namespace {
QString hashOf(const RuntimeSpec& spec, const QString& fileName) {
    for (const auto& file : spec.files)
        if (file.fileName == fileName) return file.sha256;
    return {};
}
}  // namespace

QJsonObject workerRequest(ModelId model, const QString& root, int protocol,
                          const QString& inputPath, const QString& outputPath) {
    const auto& spec = modelSpec(model);
    QJsonObject request{
        {QStringLiteral("protocol"), protocol}, {QStringLiteral("modelId"), spec.id},
        {QStringLiteral("modelPath"), modelPath(model, root)},
        {QStringLiteral("runtimePath"), runtimePath(root)},
        {QStringLiteral("modelSha256"), spec.asset.sha256},
        {QStringLiteral("runtimeSha256"), hashOf(runtimeSpec(), platform::sharedLibraryFileName(QStringLiteral("onnxruntime")))},
        {QStringLiteral("inputPath"), inputPath}, {QStringLiteral("outputPath"), outputPath},
        {QStringLiteral("threads"), qBound(1, janus::base::nestedWorkerLimit(), 4)}};
    // B7-T3:加速运行时就绪且偏好允许时启用 GPU/NPU EP;原来的 CPU 运行库留在
    // cpu* 字段里(worker 不读),加速出错时宿主据此用 CPU 重做一次。
    const ExecutionPlan plan = executionPlan(root);
    const QString provider = platform::defaultGpuProvider();
    const QString storeDir = root.isEmpty() ? modelRoot() : QDir(root).absolutePath();
    if (protocol != 4) {
        request.insert(QStringLiteral("ortGraphCacheDir"),
                       QDir(storeDir).filePath(QStringLiteral("ort-cache-") + runtimeSpec().version));
    }
    if (plan.gpu && provider != QLatin1String("cpu")) {
        const QString ortLib = platform::sharedLibraryFileName(QStringLiteral("onnxruntime"));
        request.insert(QStringLiteral("cpuRuntimePath"), request.value(QStringLiteral("runtimePath")));
        request.insert(QStringLiteral("cpuRuntimeSha256"), request.value(QStringLiteral("runtimeSha256")));
        if (!gpuRuntimeSpec().files.isEmpty()) {
            const QString gpuDir = gpuRuntimeDirectory(root);
            request.insert(QStringLiteral("runtimePath"), gpuDir + QLatin1Char('/') + ortLib);
            request.insert(QStringLiteral("runtimeSha256"), hashOf(gpuRuntimeSpec(), ortLib));
            request.insert(QStringLiteral("providerLibraryPath"), gpuDir + QStringLiteral("/DirectML.dll"));
            request.insert(QStringLiteral("providerLibrarySha256"), hashOf(gpuRuntimeSpec(), QStringLiteral("DirectML.dll")));
        }
        if (provider == QLatin1String("coreml")) {
            request.insert(QStringLiteral("modelCacheDir"),
                           QDir(storeDir).filePath(QStringLiteral("coreml-cache-") + runtimeSpec().version));
            request.remove(QStringLiteral("ortGraphCacheDir"));
        }
        request.insert(QStringLiteral("provider"), provider); request.insert(QStringLiteral("deviceId"), plan.adapter.index); request.insert(QStringLiteral("deviceName"), plan.adapter.name);
    } return request;
}

Result readRgbaOutput(const QString& path, const QSize& size, QImage::Format format,
                      qint64 maximumBytes, const QString& invalidError, QImage& output) {
    janus::base::PerfScope trace("ai.output_png_validate_decode");
    trace.outcome("failed");
    const int bitDepth = format == QImage::Format_RGBA64 ? 16 : 8;
    PerfImageFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > maximumBytes)
        return {invalidError};
    const QByteArray header = file.peek(29);
    if (header.size() != 29 || header.left(8) != QByteArray::fromHex("89504e470d0a1a0a")
        || header.mid(12, 4) != "IHDR" || static_cast<unsigned char>(header[24]) != bitDepth
        || static_cast<unsigned char>(header[25]) != 6)
        return {invalidError};
    QImageReader reader(&file, "PNG");
    reader.setAutoTransform(false);
    reader.setDecideFormatFromContent(false);
    if (reader.size() != size) return {invalidError};
    QImage image = reader.read();
    janus::base::perfCounter("ai.output_file_bytes", file.size());
    if (image.isNull() || image.size() != size || (bitDepth == 16 && image.depth() != 64))
        return {invalidError};
    image = image.convertToFormat(format);
    if (image.isNull()) return {qtTrId("模型处理时内存不足。")};
    output = std::move(image);
    trace.outcome("ok");
    return {};
}

} // namespace janus::ai::detail
