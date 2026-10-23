#include "UpscaleEngine.h"
#include "janus/ai/SuperResolution.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/Precision.h"
#include <QCoreApplication>
#include <new>
#include <utility>

namespace upscale {
namespace {
bool cancelled(const std::atomic_bool* flag) {
    return flag && flag->load(std::memory_order_relaxed);
}
}

Plan plan(const QImage& source, const Options& options) {
    Plan result;
    if (source.isNull()) {
        result.error = qtTrId("当前没有可处理的图片。");
        return result;
    }
    if (options.scale != 2 && options.scale != 4) {
        result.error = qtTrId("超分仅支持 2× 或 4× 输出。");
        return result;
    }
    const qint64 width = qint64(source.width()) * options.scale;
    const qint64 height = qint64(source.height()) * options.scale;
    constexpr qint64 maxPixels = 32LL * 1024 * 1024;
    if (width > 32768 || height > 32768 || width * height > maxPixels) {
        result.error = qtTrId("超分输出不能超过 32 Mi 像素或单边 32768 像素，请先裁切图片或选择较小倍率。");
        return result;
    }
    result.outputSize = QSize(int(width), int(height));
    const qint64 bytesPerPixel = janus::core::isDeepColor(source) ? 8 : 4;
    const qint64 normalizedBytes = qint64(source.width()) * source.height() * bytesPerPixel;
    // Include source normalization, decoded output and a possible host commit
    // copy. The 4x neural tensor stays tile-sized inside the worker even for
    // 2x output, so there is no full-image 4x intermediate in this estimate.
    result.estimatedHostBytes = source.sizeInBytes() + normalizedBytes
        + 2 * width * height * bytesPerPixel + 64LL * 1024 * 1024;
    if (result.estimatedHostBytes > 768LL * 1024 * 1024)
        result.error = qtTrId("此图片的超分内存需求超出限制，请先裁切图片或选择较小倍率。");
    return result;
}

janus::ai::Status status() { return janus::ai::status(janus::ai::ModelId::SuperResolution); }
QString downloadDescription() { return janus::ai::downloadDescription(janus::ai::ModelId::SuperResolution); }
janus::ai::Result install(const std::atomic_bool* cancel, janus::ai::InstallProgress* progress) {
    try { return janus::ai::install(janus::ai::ModelId::SuperResolution, cancel, {}, progress); }
    catch (const std::bad_alloc&) { return {qtTrId("安装模型时内存不足。")}; }
}

Result apply(const QImage& source, const Options& options,
             const std::atomic_bool* cancel, Progress* progress) {
    if (cancelled(cancel)) return {{}, {}, true};
    const auto planned = plan(source, options);
    if (!planned.allowed()) return {{}, planned.error};
    if (progress) {
        progress->completedTiles.store(0, std::memory_order_relaxed);
        progress->totalTiles.store(0, std::memory_order_relaxed);
    }
    try {
        const QImage working = janus::core::toWorkingFormat(source);
        if (working.isNull()) return {{}, qtTrId("模型处理时内存不足。")};
        auto inferred = janus::ai::upscaleImage(working, options.scale, cancel,
            [progress](janus::ai::UpscaleProgress value) {
                if (!progress) return;
                progress->totalTiles.store(value.totalTiles, std::memory_order_relaxed);
                progress->completedTiles.store(value.completedTiles, std::memory_order_relaxed);
            });
        if (inferred.cancelled || cancelled(cancel)) return {{}, {}, true};
        if (!inferred.error.isEmpty()) return {{}, inferred.error};
        if (inferred.image.isNull() || inferred.image.size() != planned.outputSize
            || inferred.image.format() != working.format())
            return {{}, qtTrId("超分处理返回了无效图片，原图未被修改。")};
        QImage output = std::move(inferred.image);
        janus::core::copyImageAttributes(source, output);
        return {output, {}, false};
    } catch (const std::bad_alloc&) {
        return {{}, qtTrId("模型处理时内存不足。")};
    }
}

} // namespace upscale
