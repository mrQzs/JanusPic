#include "janus/ai/Inpainting.h"
#include "WorkerClient.h"
#include "WorkerProcess.h"
#include "PerfImageIo.h"
#include "janus/base/PerfTrace.h"
#include <QFileInfo>

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>

namespace janus::ai {
namespace {
bool validMask(const QImage& mask) {
    if (mask.size() != QSize(512, 512) || mask.format() != QImage::Format_Grayscale8)
        return false;
    bool known = false, hole = false;
    for (int y = 0; y < mask.height(); ++y) {
        const auto* row = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (row[x] == 0) known = true;
            else if (row[x] == 255) hole = true;
            else return false;
        }
    }
    return known && hole;
}
} // namespace

InpaintResult inpaintImage(const QImage& source, const QImage& mask,
                          const std::atomic_bool* cancel, const QString& root) {
    janus::base::PerfScope trace("ai.inpaint", janus::base::perfNewContext(), source.sizeInBytes() + mask.sizeInBytes());
    trace.outcome("failed");
    InpaintResult result;
    auto fail = [&](const QString& error) { result.error = error; return result; };
    auto abort = [&] { trace.outcome("cancelled"); result.cancelled = true; result.image = {}; return result; };
    if (detail::cancelled(cancel)) return abort();
    if (source.size() != QSize(512, 512)
        || (source.format() != QImage::Format_ARGB32 && source.format() != QImage::Format_RGBA64))
        return fail(qtTrId("消除模型输入必须为 512 × 512 的 8 位或 16 位 RGBA 图片。"));
    if (!validMask(mask))
        return fail(qtTrId("消除蒙版必须为 512 × 512 的黑白图片，并同时包含选区和未选区域。"));
    if (detail::isMainThread()) return fail(qtTrId("模型处理必须在后台执行。"));
    QElapsedTimer deadline;
    deadline.start();
    detail::InferenceAccess access(root);
    static_cast<Result&>(result) = access.acquire(ModelId::Inpainting, cancel, deadline, 240000,
        qtTrId("消除处理超时，图片未被修改。"));
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    QTemporaryDir temporary(QDir::tempPath() + QStringLiteral("/janus-inpaint-XXXXXX"));
    if (!temporary.isValid()) return fail(qtTrId("无法创建模型处理临时目录。"));
    const QString inputPath = temporary.filePath(QStringLiteral("input.png"));
    const QString maskPath = temporary.filePath(QStringLiteral("mask.png"));
    const QString outputPath = temporary.filePath(QStringLiteral("inpainted.png"));
    if (detail::cancelled(cancel)) return abort();
    {
        janus::base::PerfScope stage("ai.input_png_encode_write", {}, source.sizeInBytes() + mask.sizeInBytes());
        if (!detail::saveInputPng(source, inputPath) || !detail::saveInputPng(mask, maskPath)) {
            stage.outcome("failed"); return fail(qtTrId("无法准备模型输入图片。"));
        }
        if (janus::base::perfEnabled()) janus::base::perfCounter("ai.input_file_bytes", QFileInfo(inputPath).size() + QFileInfo(maskPath).size());
    }
    auto request = detail::workerRequest(ModelId::Inpainting, root, 3, inputPath, outputPath);
    request.insert(QStringLiteral("operation"), QStringLiteral("inpaint"));
    request.insert(QStringLiteral("bitDepth"), source.format() == QImage::Format_RGBA64 ? 16 : 8);
    request.insert(QStringLiteral("maskPath"), maskPath);
    const detail::WorkerRunOptions options{ModelId::Inpainting, detail::WorkerProtocol::Inpainting,
        240000, qtTrId("消除处理超时，图片未被修改。"), &deadline};
    static_cast<Result&>(result) = detail::runWorker(request, temporary.path(), options, cancel);
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    static_cast<Result&>(result) = detail::readRgbaOutput(outputPath, source.size(), source.format(),
        8LL * 1024 * 1024, qtTrId("模型返回的消除图片无效。"), result.image);
    if (!result.succeeded()) { detail::setTraceOutcome(trace, result); return result; }
    if (detail::cancelled(cancel)) return abort();
    trace.outcome("ok");
    return result;
}

} // namespace janus::ai
