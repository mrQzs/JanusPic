#include "MattingModelEngine.h"
#include "janus/ai/ModelStore.h"
#include "janus/core/Precision.h"

#include <QCoreApplication>
#include <QColorSpace>
#include <QRgba64>
#include <algorithm>
#include <cmath>
#include <vector>

namespace matting::model {
namespace {
bool cancelled(const std::atomic_bool* flag) {
    return flag && flag->load(std::memory_order_relaxed);
}
janus::ai::ModelId modelId(Mode mode) {
    return mode == Mode::Portrait ? janus::ai::ModelId::PortraitMatting
                                 : janus::ai::ModelId::GeneralMatting;
}

// Separable sliding box means keep the refinement linear in model resolution,
// without a full-source integral image or another large float image.
bool boxMean(const std::vector<float>& input, std::vector<float>& output,
             int width, int height, int radius, const std::atomic_bool* cancel) {
    std::vector<float> horizontal(input.size());
    output.resize(input.size());
    for (int y = 0; y < height; ++y) {
        double sum = 0;
        int right = -1, left = 0;
        for (int x = 0; x < width; ++x) {
            const int newRight = std::min(width - 1, x + radius);
            while (right < newRight) sum += input[size_t(y) * width + ++right];
            const int newLeft = std::max(0, x - radius);
            while (left < newLeft) sum -= input[size_t(y) * width + left++];
            horizontal[size_t(y) * width + x] = float(sum / (right - left + 1));
        }
        if (cancelled(cancel)) return false;
    }
    std::vector<double> sums(size_t(width), 0.0);
    int bottom = -1, top = 0;
    for (int y = 0; y < height; ++y) {
        while (bottom < std::min(height - 1, y + radius)) {
            ++bottom;
            for (int x = 0; x < width; ++x) sums[size_t(x)] += horizontal[size_t(bottom) * width + x];
        }
        while (top < std::max(0, y - radius)) {
            for (int x = 0; x < width; ++x) sums[size_t(x)] -= horizontal[size_t(top) * width + x];
            ++top;
        }
        for (int x = 0; x < width; ++x) output[size_t(y) * width + x] = float(sums[size_t(x)] / (bottom - top + 1));
        if (cancelled(cancel)) return false;
    }
    return true;
}
float luma(float r, float g, float b) { return .2126f * r + .7152f * g + .0722f * b; }
float interpolate(const std::vector<float>& plane, int width, int height,
                  float x, float y) {
    x = std::clamp(x, 0.0f, float(width - 1));
    y = std::clamp(y, 0.0f, float(height - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
    const float fx = x - x0, fy = y - y0;
    const float a = plane[size_t(y0) * width + x0] * (1 - fx) + plane[size_t(y0) * width + x1] * fx;
    const float b = plane[size_t(y1) * width + x0] * (1 - fx) + plane[size_t(y1) * width + x1] * fx;
    return a * (1 - fy) + b * fy;
}
}

Status status(Mode mode) {
    if (mode == Mode::Classic) return {true, {}};
    const auto value = janus::ai::status(modelId(mode));
    return {value.available, value.message};
}
QString downloadDescription(Mode mode) {
    return mode == Mode::Classic ? QString{} : janus::ai::downloadDescription(modelId(mode));
}
qint64 modelBytes(Mode mode) {
    return mode == Mode::Classic ? 0 : janus::ai::modelSpec(modelId(mode)).asset.size;
}
qint64 runtimeBytes() { return janus::ai::runtimeSpec().archive.size; }
QString modelName(Mode mode) {
    return mode == Mode::Classic ? QString() : janus::ai::modelSpec(modelId(mode)).name;
}
qint64 pendingDownloadBytes(Mode mode) {
    return mode == Mode::Classic ? 0 : janus::ai::pendingDownloadBytes(modelId(mode));
}
InstallResult install(Mode mode, const std::atomic_bool* cancel,
                      janus::ai::InstallProgress* progress) {
    if (mode == Mode::Classic) return {};
    try {
        const auto value = janus::ai::install(modelId(mode), cancel, {}, progress);
        return {value.error, value.cancelled, value.failure};
    } catch (const std::bad_alloc&) { return {qtTrId("安装模型时内存不足。")}; }
}

QImage compositeMatte(const QImage& source, const QImage& matte, const Options& options,
                      const std::atomic_bool* cancel) {
    if (!canProcess(source) || matte.isNull() || matte.width() > 2048 || matte.height() > 2048
        || cancelled(cancel)) return {};
    try {
        const int width = matte.width(), height = matte.height();
        const size_t count = size_t(width) * height;
        const QImage mask = matte.convertToFormat(QImage::Format_Grayscale16);
        const QImage guide = source.scaled(width, height, Qt::IgnoreAspectRatio,
            Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB888);
        if (mask.isNull() || guide.isNull()) return {};
        std::vector<float> intensity(count), alpha(count), product(count), square(count);
        for (int y = 0; y < height; ++y) {
            const auto* imageRow = guide.constScanLine(y);
            const auto* maskRow = reinterpret_cast<const quint16*>(mask.constScanLine(y));
            for (int x = 0; x < width; ++x) {
                const size_t i = size_t(y) * width + x;
                intensity[i] = luma(imageRow[x * 3] / 255.f, imageRow[x * 3 + 1] / 255.f, imageRow[x * 3 + 2] / 255.f);
                alpha[i] = maskRow[x] / 65535.f;
                product[i] = intensity[i] * alpha[i];
                square[i] = intensity[i] * intensity[i];
            }
            if (cancelled(cancel)) return {};
        }
        // Fast guided filtering: derive local model-resolution coefficients,
        // then evaluate them against the original pixels. This preserves the
        // model's soft alpha while using full-resolution image edges, instead
        // of treating an enlarged low-resolution binary mask as fine hair.
        const double scale = std::min(double(width) / source.width(), double(height) / source.height());
        const bool refine = options.featherRadius > 0;
        const int radius = std::clamp(2 + int(std::lround(std::clamp(options.featherRadius, 0, 128) * scale)), 2, 16);
        std::vector<float> meanI, meanP, meanIP, meanII;
        if (refine) {
          if (!boxMean(intensity, meanI, width, height, radius, cancel)
            || !boxMean(alpha, meanP, width, height, radius, cancel)
            || !boxMean(product, meanIP, width, height, radius, cancel)
            || !boxMean(square, meanII, width, height, radius, cancel)) return {};
        for (size_t i = 0; i < count; ++i) {
            const float variance = std::max(0.f, meanII[i] - meanI[i] * meanI[i]);
            product[i] = (meanIP[i] - meanI[i] * meanP[i]) / (variance + .001f);
            square[i] = meanP[i] - product[i] * meanI[i];
            intensity[i] = variance / (variance + .01f);
        }
        if (!boxMean(product, meanIP, width, height, radius, cancel)
            || !boxMean(square, meanII, width, height, radius, cancel)) return {};
        }
        const bool deep = janus::core::isDeepColor(source);
        QImage output = source.convertToFormat(deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
        if (output.isNull()) return {};
        QColor background = options.backgroundColor.isValid() ? options.backgroundColor : QColor(Qt::white);
        const auto backdrop = background.rgba64();
        for (int y = 0; y < output.height(); ++y) {
            const float my = (float(y) + .5f) * height / output.height() - .5f;
            auto* row8 = reinterpret_cast<QRgb*>(output.scanLine(y));
            auto* row16 = reinterpret_cast<QRgba64*>(output.scanLine(y));
            for (int x = 0; x < output.width(); ++x) {
                const QRgba64 pixel = deep ? row16[x] : QRgba64::fromArgb32(row8[x]);
                const float mx = (float(x) + .5f) * width / output.width() - .5f;
                const float brightness = luma(pixel.red() / 65535.f, pixel.green() / 65535.f, pixel.blue() / 65535.f);
                float coverage = interpolate(alpha, width, height, mx, my);
                // Never erase a confident strand or invent opacity in known
                // background. Flat/equal-luminance regions have no useful
                // guidance, so retain the model alpha there as well. Zero
                // feather is an exact opt-out from all guided smoothing.
                if (refine && coverage > .005f && coverage < .995f) {
                    const float guided = std::clamp(interpolate(meanIP, width, height, mx, my) * brightness
                        + interpolate(meanII, width, height, mx, my), 0.f, 1.f);
                    const float confidence = interpolate(intensity, width, height, mx, my);
                    coverage += .5f * confidence * (guided - coverage);
                }
                if (options.invert) coverage = 1.f - coverage;
                double a = coverage * pixel.alpha() / 65535.0;
                double r = pixel.red(), g = pixel.green(), b = pixel.blue();
                if (options.outputMode == OutputMode::SolidColor) {
                    const double ba = backdrop.alpha() / 65535.0 * (1 - a);
                    const double combined = a + ba;
                    if (combined > 0) {
                        r = (r * a + backdrop.red() * ba) / combined;
                        g = (g * a + backdrop.green() * ba) / combined;
                        b = (b * a + backdrop.blue() * ba) / combined;
                    }
                    a = combined;
                }
                const QRgba64 result = QRgba64::fromRgba64(quint16(std::lround(r)), quint16(std::lround(g)),
                    quint16(std::lround(b)), quint16(std::lround(a * 65535.0)));
                if (deep) row16[x] = result;
                else row8[x] = result.toArgb32();
            }
            if (cancelled(cancel)) return {};
        }
        return output;
    } catch (const std::bad_alloc&) { return {}; }
}

Result apply(const QImage& source, Mode mode, const Options& options, const std::atomic_bool* cancel) {
    if (cancelled(cancel)) return {{}, {}, true};
    if (mode == Mode::Classic) {
        const QImage output = matting::apply(source, options, cancel);
        return {output, output.isNull() && !cancelled(cancel) ? qtTrId("无法移除背景。") : QString{}, cancelled(cancel)};
    }
    if (!canProcess(source)) return {{}, qtTrId("图片尺寸或内存需求超出安全限制。")};
    try {
        const auto inferred = janus::ai::inferMatte(source, modelId(mode), cancel);
        if (!inferred.succeeded()) return {{}, inferred.error, inferred.cancelled};
        QImage output = compositeMatte(source, inferred.matte, options, cancel);
        if (cancelled(cancel)) return {{}, {}, true};
        if (output.isNull()) return {{}, qtTrId("无法生成全尺寸模型抠图结果。")};
        return {output, {}, false};
    } catch (const std::bad_alloc&) { return {{}, qtTrId("模型处理时内存不足。")}; }
}
} // namespace matting::model
