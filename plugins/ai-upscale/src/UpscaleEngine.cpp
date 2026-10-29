#include "UpscaleEngine.h"
#include "janus/ai/SuperResolution.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/Precision.h"
#include <QCoreApplication>
#include <cmath>
#include <new>
#include <utility>

namespace upscale {
namespace {
bool cancelled(const std::atomic_bool* flag) {
    return flag && flag->load(std::memory_order_relaxed);
}
}

namespace {
Plan planFor(QSize size, qint64 bytesPerPixel, qint64 sourceBytes, int scale) {
    Plan result;
    if (scale != 2 && scale != 4) {
        result.error = qtTrId("超分仅支持 2× 或 4× 输出。");
        return result;
    }
    const qint64 width = qint64(size.width()) * scale;
    const qint64 height = qint64(size.height()) * scale;
    constexpr qint64 maxPixels = 32LL * 1024 * 1024;
    if (width > 32768 || height > 32768 || width * height > maxPixels) {
        result.error = qtTrId("超分输出不能超过 32 Mi 像素或单边 32768 像素，请先裁切图片或选择较小倍率。");
        return result;
    }
    result.outputSize = QSize(int(width), int(height));
    const qint64 normalizedBytes = qint64(size.width()) * size.height() * bytesPerPixel;
    // Include source normalization, decoded output and a possible host commit
    // copy. The 4x neural tensor stays tile-sized inside the worker even for
    // 2x output, so there is no full-image 4x intermediate in this estimate.
    result.estimatedHostBytes = sourceBytes + normalizedBytes
        + 2 * width * height * bytesPerPixel + 64LL * 1024 * 1024;
    if (result.estimatedHostBytes > 768LL * 1024 * 1024)
        result.error = qtTrId("此图片的超分内存需求超出限制，请先裁切图片或选择较小倍率。");
    return result;
}
qint64 bytesPerPixelOf(const QImage& source) { return janus::core::isDeepColor(source) ? 8 : 4; }
bool fits(QSize size, qint64 bytesPerPixel, int scale) {
    return planFor(size, bytesPerPixel, qint64(size.width()) * size.height() * bytesPerPixel, scale).allowed();
}
// 按比例找最大的宽:宽 w 对应高 round(w / aspect),w 越大越可能超限(单调)。
QSize largestFitting(double aspect, int maxWidth, qint64 bytesPerPixel, int scale) {
    const auto sizeFor = [aspect](int w) { return QSize(w, qMax(1, int(std::lround(w / aspect)))); };
    if (maxWidth < 1 || !fits(sizeFor(1), bytesPerPixel, scale)) return {};
    int lo = 1, hi = maxWidth;
    while (lo < hi) {
        const int mid = lo + (hi - lo + 1) / 2;
        if (fits(sizeFor(mid), bytesPerPixel, scale)) lo = mid;
        else hi = mid - 1;
    }
    return sizeFor(lo);
}
}  // namespace

Plan plan(const QImage& source, const Options& options) {
    if (source.isNull()) {
        Plan result;
        result.error = qtTrId("当前没有可处理的图片。");
        return result;
    }
    return planFor(source.size(), bytesPerPixelOf(source), source.sizeInBytes(), options.scale);
}

QSize fitSourceSize(const QImage& source, int scale) {
    if (source.isNull()) return {};
    return largestFitting(double(source.width()) / source.height(), source.width(), bytesPerPixelOf(source), scale);
}

QSize maxRegionSize(const QImage& source, int scale) {
    if (source.isNull()) return {};
    return largestFitting(1.0, qMin(source.width(), source.height()), bytesPerPixelOf(source), scale);
}

QRect fitRegion(const QImage& source, const QRect& region, int scale) {
    const QRect clipped = region.intersected(source.rect());
    if (clipped.isEmpty()) return {};
    const qint64 bpp = bytesPerPixelOf(source);
    if (fits(clipped.size(), bpp, scale)) return clipped;
    const QSize fitted = largestFitting(double(clipped.width()) / clipped.height(), clipped.width(), bpp, scale);
    if (fitted.isEmpty()) return {};
    QRect out(QPoint(0, 0), fitted);
    out.moveCenter(clipped.center());
    return out.intersected(source.rect());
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
