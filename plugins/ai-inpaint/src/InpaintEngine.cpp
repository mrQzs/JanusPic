#include "InpaintEngine.h"
#include "janus/ai/Inpainting.h"
#include "janus/core/ImageAttributes.h"
#include "janus/core/Precision.h"
#include <QCoreApplication>
#include <algorithm>
#include <cstring>
#include <new>

namespace inpaint {
namespace {
bool cancelled(const std::atomic_bool* flag) { return flag && flag->load(std::memory_order_relaxed); }
int reflected(int value, int size) {
    if (size <= 1) return 0;
    // Symmetric reflection includes the boundary pixel, matching upstream
    // LaMa's numpy.pad(mode="symmetric") preprocessing.
    value %= 2 * size;
    return value < size ? value : 2 * size - 1 - value;
}
QString noContext() { return qtTrId("请缩小消除选区，为模型保留周围背景。"); }
}

Plan plan(const QImage& source, const QImage& mask) {
    Plan result;
    if (source.isNull()) { result.error = qtTrId("当前没有可处理的图片。"); return result; }
    const qint64 pixels = qint64(source.width()) * source.height();
    const qint64 workingBytes = pixels * (janus::core::isDeepColor(source) ? 8 : 4);
    // ROI copy precedes format conversion. Float128 input therefore needs an
    // additional original-format ROI, while 8/16-bit composition needs two
    // working-format images (upsampled patch and detached final output).
    result.estimatedHostBytes = source.sizeInBytes()
        + std::max(2 * workingBytes, source.sizeInBytes() + workingBytes)
        + pixels + 128LL * 1024 * 1024;
    if (pixels > 24LL * 1024 * 1024 || source.width() > 32768 || source.height() > 32768
        || result.estimatedHostBytes > 768LL * 1024 * 1024) {
        result.error = qtTrId("消除图片超出内存或尺寸限制，请先裁切图片。"); return result;
    }
    if (mask.size() != source.size() || mask.format() != QImage::Format_Grayscale8) {
        result.error = qtTrId("消除蒙版与原图尺寸或格式不符。"); return result;
    }
    int left = source.width(), top = source.height(), right = -1, bottom = -1;
    bool hasKnown = false;
    for (int y = 0; y < mask.height(); ++y) {
        const uchar* row = mask.constScanLine(y);
        for (int x = 0; x < mask.width(); ++x) {
            if (!row[x]) { hasKnown = true; continue; }
            left = std::min(left, x); right = std::max(right, x);
            top = std::min(top, y); bottom = std::max(bottom, y);
        }
    }
    if (right < left) { result.error = qtTrId("请先涂抹需要消除的区域。"); return result; }
    if (!hasKnown) { result.error = noContext(); return result; }
    const QRect bounds(QPoint(left, top), QPoint(right, bottom));
    const int context = qBound(64, std::max(bounds.width(), bounds.height()) / 4, 256);
    result.workRect = bounds.adjusted(-context, -context, context, context).intersected(source.rect());
    result.scaledSize = result.workRect.size();
    if (std::max(result.scaledSize.width(), result.scaledSize.height()) > 512)
        result.scaledSize.scale(512, 512, Qt::KeepAspectRatio);
    // QSize::scale may round a very thin region to zero.
    result.scaledSize.setWidth(std::max(1, result.scaledSize.width()));
    result.scaledSize.setHeight(std::max(1, result.scaledSize.height()));
    return result;
}

janus::ai::Status status() { return janus::ai::status(janus::ai::ModelId::Inpainting); }
QString downloadDescription() { return janus::ai::downloadDescription(janus::ai::ModelId::Inpainting); }
janus::ai::Result install(const std::atomic_bool* cancel, janus::ai::InstallProgress* progress) {
    try { return janus::ai::install(janus::ai::ModelId::Inpainting, cancel, {}, progress); }
    catch (const std::bad_alloc&) { return {qtTrId("安装模型时内存不足。")}; }
}

detail::Prepared detail::prepare(const QImage& source, const QImage& mask, const std::atomic_bool* cancel) {
    Prepared prepared;
    prepared.plan = plan(source, mask);
    if (!prepared.plan.allowed() || cancelled(cancel)) return prepared;
    const QRect roi = prepared.plan.workRect;
    const QSize size = prepared.plan.scaledSize;
    QImage crop = janus::core::toWorkingFormat(source.copy(roi));
    // The network predicts straight RGB. Do not let geometric resampling use
    // source alpha as a colour weight; alpha is copied from the original only
    // after restoring the predicted patch to source coordinates.
    for (int y = 0; y < crop.height(); ++y) {
        if (cancelled(cancel)) return prepared;
        if (crop.format() == QImage::Format_RGBA64) {
            auto* row = reinterpret_cast<QRgba64*>(crop.scanLine(y));
            for (int x = 0; x < crop.width(); ++x) row[x].setAlpha(65535);
        } else {
            auto* row = reinterpret_cast<QRgb*>(crop.scanLine(y));
            for (int x = 0; x < crop.width(); ++x) row[x] |= 0xff000000u;
        }
    }
    if (crop.size() != size) crop = crop.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    prepared.image = QImage(512, 512, crop.format());
    prepared.mask = QImage(512, 512, QImage::Format_Grayscale8);
    if (crop.isNull() || prepared.image.isNull() || prepared.mask.isNull()) {
        prepared.plan.error = qtTrId("模型处理时内存不足。"); return prepared;
    }
    QImage smallMask(size, QImage::Format_Grayscale8);
    if (smallMask.isNull()) { prepared.plan.error = qtTrId("模型处理时内存不足。"); return prepared; }
    bool hasKnown = false, hasUnknown = false;
    for (int y = 0; y < size.height(); ++y) {
        if (cancelled(cancel)) return prepared;
        auto* destination = smallMask.scanLine(y);
        const int y0 = y * roi.height() / size.height();
        const int y1 = ((y + 1) * roi.height() + size.height() - 1) / size.height();
        for (int x = 0; x < size.width(); ++x) {
            const int x0 = x * roi.width() / size.width();
            const int x1 = ((x + 1) * roi.width() + size.width() - 1) / size.width();
            bool painted = false;
            // Conservative footprint maximum preserves thin strokes when the
            // ROI shrinks. The original soft coverage is retained for composition.
            for (int sy = y0; sy < y1 && !painted; ++sy) {
                const auto* row = mask.constScanLine(roi.y() + sy);
                for (int sx = x0; sx < x1; ++sx)
                    if (row[roi.x() + sx]) { painted = true; break; }
            }
            destination[x] = painted ? 255 : 0;
            hasKnown |= !painted; hasUnknown |= painted;
        }
    }
    if (!hasKnown || !hasUnknown) { prepared.plan.error = noContext(); return prepared; }
    const int bytes = crop.depth() / 8;
    for (int y = 0; y < 512; ++y) {
        if (cancelled(cancel)) return prepared;
        const int sy = reflected(y, size.height());
        auto* imageRow = prepared.image.scanLine(y);
        auto* maskRow = prepared.mask.scanLine(y);
        for (int x = 0; x < 512; ++x) {
            const int sx = reflected(x, size.width());
            std::memcpy(imageRow + x * bytes, crop.constScanLine(sy) + sx * bytes, bytes);
            maskRow[x] = smallMask.constScanLine(sy)[sx];
        }
    }
    return prepared;
}

Result detail::composite(const QImage& source, const QImage& mask, const Plan& planned,
                         const QImage& prediction, const std::atomic_bool* cancel) {
    if (cancelled(cancel)) return {{}, {}, true};
    if (!planned.allowed()) return {{}, planned.error};
    if (prediction.size() != QSize(512, 512)
        || prediction.format() != janus::core::workingFormatFor(source)
        || mask.format() != QImage::Format_Grayscale8 || mask.size() != source.size()
        || planned.workRect.isEmpty() || !source.rect().contains(planned.workRect)
        || planned.scaledSize.isEmpty() || planned.scaledSize.width() > 512 || planned.scaledSize.height() > 512)
        return {{}, qtTrId("消除处理返回了无效图片，原图未被修改。")};
    QImage patch = prediction.copy(QRect(QPoint(), planned.scaledSize));
    if (patch.size() != planned.workRect.size())
        patch = patch.scaled(planned.workRect.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage output = janus::core::toWorkingFormat(source);
    // A converted image is already unique. Detach only an alias of source,
    // avoiding a second full-size copy for premultiplied/deep input formats.
    output.detach();
    if (patch.isNull() || output.isNull()) return {{}, qtTrId("模型处理时内存不足。")};
    const auto& roi = planned.workRect;
    auto blend = [](int original, int predicted, int coverage) {
        return (original * (255 - coverage) + predicted * coverage + 127) / 255;
    };
    for (int y = 0; y < roi.height(); ++y) {
        if (cancelled(cancel)) return {{}, {}, true};
        const auto* coverage = mask.constScanLine(roi.y() + y) + roi.x();
        if (output.format() == QImage::Format_RGBA64) {
            auto* row = reinterpret_cast<QRgba64*>(output.scanLine(roi.y() + y)) + roi.x();
            const auto* predicted = reinterpret_cast<const QRgba64*>(patch.constScanLine(y));
            for (int x = 0; x < roi.width(); ++x) {
                const int a = coverage[x]; if (!a) continue;
                const auto original = row[x], value = predicted[x];
                row[x] = QRgba64::fromRgba64(blend(original.red(), value.red(), a),
                    blend(original.green(), value.green(), a), blend(original.blue(), value.blue(), a), original.alpha());
            }
        } else {
            auto* row = reinterpret_cast<QRgb*>(output.scanLine(roi.y() + y)) + roi.x();
            const auto* predicted = reinterpret_cast<const QRgb*>(patch.constScanLine(y));
            for (int x = 0; x < roi.width(); ++x) {
                const int a = coverage[x]; if (!a) continue;
                const QRgb original = row[x], value = predicted[x];
                row[x] = qRgba(blend(qRed(original), qRed(value), a), blend(qGreen(original), qGreen(value), a),
                    blend(qBlue(original), qBlue(value), a), qAlpha(original));
            }
        }
    }
    // QImage copy/conversion retains metadata; explicitly preserve colour/DPR
    // metadata even when a future working-format converter changes implementation.
    janus::core::copyImageAttributes(source, output);
    return {output, {}, false};
}

Result apply(const QImage& source, const QImage& mask, const std::atomic_bool* cancel) {
    if (cancelled(cancel)) return {{}, {}, true};
    try {
        auto prepared = detail::prepare(source, mask, cancel);
        if (cancelled(cancel)) return {{}, {}, true};
        if (!prepared.plan.allowed()) return {{}, prepared.plan.error};
        const auto inferred = janus::ai::inpaintImage(prepared.image, prepared.mask, cancel);
        if (inferred.cancelled || cancelled(cancel)) return {{}, {}, true};
        if (!inferred.error.isEmpty()) return {{}, inferred.error};
        return detail::composite(source, mask, prepared.plan, inferred.image, cancel);
    } catch (const std::bad_alloc&) { return {{}, qtTrId("模型处理时内存不足。")}; }
}
} // namespace inpaint
