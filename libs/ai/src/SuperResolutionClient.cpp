#include "janus/ai/SuperResolution.h"
#include "WorkerClient.h"
#include "WorkerProcess.h"
#include "PerfImageIo.h"
#include "janus/base/PerfTrace.h"
#include <QFileInfo>

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>
#include <utility>

namespace janus::ai {

UpscaleResult upscaleImage(const QImage& source, int scale,
                          const std::atomic_bool* cancel,
                          UpscaleProgressCallback progress, const QString& root) {
    janus::base::PerfScope trace("ai.upscale", janus::base::perfNewContext(), source.sizeInBytes());
    trace.outcome("failed");
    UpscaleResult result;
    auto fail = [&](const QString& error) { result.error = error; return result; };
    auto abort = [&] { trace.outcome("cancelled"); result.cancelled = true; result.image = {}; return result; };
    if (detail::cancelled(cancel)) return abort();
    if (scale != 2 && scale != 4) return fail(qtTrId("超分倍率必须为 2 或 4。"));
    if (source.format() != QImage::Format_ARGB32 && source.format() != QImage::Format_RGBA64)
        return fail(qtTrId("超分输入必须为 8 位或 16 位 RGBA 图片。"));
    const qint64 width = source.width();
    const qint64 height = source.height();
    if (source.isNull() || width <= 0 || height <= 0 || width * height > 8LL * 1024 * 1024)
        return fail(qtTrId("图片尺寸超出超分处理限制。"));
    const qint64 outWidth = width * scale;
    const qint64 outHeight = height * scale;
    const int bitDepth = source.format() == QImage::Format_RGBA64 ? 16 : 8;
    const qint64 outBytes = outWidth * outHeight * (bitDepth == 16 ? 8 : 4);
    if (outWidth > 32768 || outHeight > 32768
        || outWidth * outHeight > 32LL * 1024 * 1024
        || 2 * source.sizeInBytes() + 2 * outBytes + 64LL * 1024 * 1024 > 768LL * 1024 * 1024)
        return fail(qtTrId("图片尺寸超出超分处理限制。"));
    if (detail::isMainThread()) return fail(qtTrId("模型处理必须在后台执行。"));
    QElapsedTimer deadline;
    deadline.start();
    detail::InferenceAccess access(root);
    static_cast<Result&>(result) = access.acquire(ModelId::SuperResolution, cancel, deadline, 900000,
        qtTrId("超分处理超时，图片未被修改。"));
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    QTemporaryDir temporary(QDir::tempPath() + QStringLiteral("/janus-upscale-XXXXXX"));
    if (!temporary.isValid()) return fail(qtTrId("无法创建模型处理临时目录。"));
    const QString inputPath = temporary.filePath(QStringLiteral("input.png"));
    const QString outputPath = temporary.filePath(QStringLiteral("upscaled.png"));
    if (detail::cancelled(cancel)) return abort();
    {
        janus::base::PerfScope stage("ai.input_png_encode_write", {}, source.sizeInBytes());
        if (!detail::saveInputPng(source, inputPath)) { stage.outcome("failed"); return fail(qtTrId("无法准备模型输入图片。")); }
        if (janus::base::perfEnabled()) janus::base::perfCounter("ai.input_file_bytes", QFileInfo(inputPath).size());
    }
    auto request = detail::workerRequest(ModelId::SuperResolution, root, 2, inputPath, outputPath);
    request.insert(QStringLiteral("operation"), QStringLiteral("super-resolution"));
    request.insert(QStringLiteral("scale"), scale);
    request.insert(QStringLiteral("bitDepth"), bitDepth);
    const int expectedTotal = int((width + 255) / 256 * ((height + 255) / 256));
    detail::WorkerRunOptions options{ModelId::SuperResolution, detail::WorkerProtocol::SuperResolution,
        900000, qtTrId("超分处理超时，图片未被修改。"), &deadline, expectedTotal};
    if (progress) options.progress = [callback = std::move(progress)](int completed, int total) {
        callback({completed, total});
    };
    static_cast<Result&>(result) = detail::runWorker(request, temporary.path(), options, cancel);
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    static_cast<Result&>(result) = detail::readRgbaOutput(outputPath, QSize(int(outWidth), int(outHeight)),
        source.format(), outBytes + 4LL * 1024 * 1024, qtTrId("模型返回的超分图片无效。"), result.image);
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    if (detail::cancelled(cancel)) return abort();
    trace.outcome("ok");
    return result;
}

} // namespace janus::ai
