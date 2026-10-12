#include "WorkerClient.h"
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

QJsonObject workerRequest(ModelId model, const QString& root, int protocol,
                          const QString& inputPath, const QString& outputPath) {
    const auto& spec = modelSpec(model);
    QString runtimeHash;
    for (const auto& file : runtimeSpec().files)
        if (file.fileName == QStringLiteral("onnxruntime.dll")) runtimeHash = file.sha256;
    return {
        {QStringLiteral("protocol"), protocol}, {QStringLiteral("modelId"), spec.id},
        {QStringLiteral("modelPath"), modelPath(model, root)},
        {QStringLiteral("runtimePath"), runtimePath(root)},
        {QStringLiteral("modelSha256"), spec.asset.sha256},
        {QStringLiteral("runtimeSha256"), runtimeHash},
        {QStringLiteral("inputPath"), inputPath}, {QStringLiteral("outputPath"), outputPath},
        {QStringLiteral("threads"), qBound(1, janus::base::nestedWorkerLimit(), 4)}};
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
