#include "janus/ai/ModelStore.h"
#include "WorkerClient.h"
#include "WorkerProcess.h"
#include "PerfImageIo.h"
#include "janus/base/PerfTrace.h"

#include <QCoreApplication>
#include <QDir>
#include <QImageReader>
#include <QFileInfo>
#include <QTemporaryDir>

namespace janus::ai {

InferenceResult inferMatte(const QImage& source, ModelId id,
                          const std::atomic_bool* cancel, const QString& root) {
    janus::base::PerfScope trace("ai.matting", janus::base::perfNewContext(), source.sizeInBytes());
    trace.outcome("failed");
    InferenceResult result;
    auto fail = [&](const QString& error) { result.error = error; return result; };
    if (detail::cancelled(cancel)) { trace.outcome("cancelled"); result.cancelled = true; return result; }
    if (source.isNull() || qint64(source.width()) * source.height() > 64LL * 1024 * 1024)
        return fail(qtTrId("图片尺寸超出模型处理限制。"));
    if (detail::isMainThread()) return fail(qtTrId("模型处理必须在后台执行。"));
    QElapsedTimer queued;
    queued.start();
    detail::InferenceAccess access(root);
    static_cast<Result&>(result) = access.acquire(id, cancel, queued, 240000,
        qtTrId("模型处理超时，请使用较小的图片重试。"));
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    QTemporaryDir temporary(QDir::tempPath() + QStringLiteral("/janus-ai-XXXXXX"));
    if (!temporary.isValid()) return fail(qtTrId("无法创建模型处理临时目录。"));
    const QString inputPath = temporary.filePath(QStringLiteral("input.png"));
    const QString outputPath = temporary.filePath(QStringLiteral("matte.png"));
    QImage proxy = source;
    if (source.width() > 2048 || source.height() > 2048)
        proxy = source.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    proxy = proxy.convertToFormat(QImage::Format_RGB888);
    if (detail::cancelled(cancel)) { trace.outcome("cancelled"); result.cancelled = true; return result; }
    {
        janus::base::PerfScope stage("ai.input_png_encode_write", {}, proxy.sizeInBytes());
        if (!detail::saveInputPng(proxy, inputPath)) { stage.outcome("failed"); return fail(qtTrId("无法准备模型输入图片。")); }
        if (janus::base::perfEnabled()) janus::base::perfCounter("ai.input_file_bytes", QFileInfo(inputPath).size());
    }
    const auto request = detail::workerRequest(id, root, 1, inputPath, outputPath);
    const detail::WorkerRunOptions options{id, detail::WorkerProtocol::Matting, 240000,
        qtTrId("模型处理超时，请使用较小的图片重试。")};
    static_cast<Result&>(result) = detail::runWorker(request, temporary.path(), options, cancel);
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    detail::PerfImageFile file(outputPath);
    if (!file.open(QIODevice::ReadOnly)) return fail(qtTrId("无法读取模型蒙版。"));
    QImageReader reader(&file, "PNG");
    const QSize size = reader.size();
    if (!size.isValid() || size.width() > 2048 || size.height() > 2048)
        return fail(qtTrId("模型返回的蒙版尺寸无效。"));
    {
        janus::base::PerfScope stage("ai.matte_png_decode");
        result.matte = reader.read();
        if (result.matte.isNull()) stage.outcome("failed");
    }
    if (result.matte.isNull()) return fail(qtTrId("无法读取模型蒙版。"));
    result.matte = result.matte.convertToFormat(QImage::Format_Grayscale16);
    trace.outcome("ok");
    return result;
}

} // namespace janus::ai
