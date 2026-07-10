#include "ResizeEngine.h"

#include "janus/core/Precision.h"           // 16i:高位深分派(设计 16i)
#include "janus/imgkernel/Resample.h"       // T11:自研插值核(OpenCV 退场)

#include <QtMath>

namespace resize_engine {

namespace {

janus::imgkernel::Kernel kernelFor(Algorithm algo) {
    using janus::imgkernel::Kernel;
    switch (algo) {
    case Algorithm::Nearest:  return Kernel::Nearest;
    case Algorithm::Bilinear: return Kernel::Bilinear;
    case Algorithm::Bicubic:  return Kernel::Bicubic;
    case Algorithm::Lanczos:  return Kernel::Lanczos4;
    }
    return Kernel::Bilinear;
}

}  // namespace

QImage resize(const QImage& src, const QSize& target, Algorithm algo) {
    if (src.isNull() || target.width() < 1 || target.height() < 1) return {};

    // 预乘 alpha 后再插值:直通 alpha 会把全透明像素的隐藏 RGB 晕染进
    // 可见边缘(Codex review P2),预乘使透明像素贡献归零。
    // 16i:高位深走 RGBA64 预乘域重采样消台阶,出口转回非预乘工作格式;
    // 8-bit 原路径不动。T11:插值核由 janus::imgkernel 提供(四档语义
    // 对齐旧 cv::resize:Nearest floor 口径/Bicubic A=-0.75/Lanczos4),
    // 引擎只保留格式策略,Debug/Release 行为自此一致(不再有降级档)。
    if (janus::core::isDeepColor(src)) {
        const QImage converted =
            src.convertToFormat(QImage::Format_RGBA64_Premultiplied);
        const QImage out =
            janus::imgkernel::resample(converted, target, kernelFor(algo));
        return out.isNull() ? QImage()
                            : out.convertToFormat(QImage::Format_RGBA64);
    }
    const QImage converted =
        src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage out =
        janus::imgkernel::resample(converted, target, kernelFor(algo));
    return out.isNull() ? QImage()
                        : out.convertToFormat(QImage::Format_ARGB32);
}

QSize scaledSize(const QSize& src, double percent) {
    if (percent <= 0.0 || !src.isValid()) return {};
    return QSize(qMax(1, qRound(src.width() * percent / 100.0)),
                 qMax(1, qRound(src.height() * percent / 100.0)));
}

}  // namespace resize_engine
