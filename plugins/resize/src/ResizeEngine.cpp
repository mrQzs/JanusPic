#include "ResizeEngine.h"

#include "janus/core/Precision.h"   // 16i:高位深分派(设计 16i)

#include <QtMath>

#if JANUS_HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#endif

namespace resize_engine {

#if JANUS_HAS_OPENCV

namespace {

int interpolationFor(Algorithm algo) {
    switch (algo) {
    case Algorithm::Nearest:  return cv::INTER_NEAREST;
    case Algorithm::Bilinear: return cv::INTER_LINEAR;
    case Algorithm::Bicubic:  return cv::INTER_CUBIC;
    case Algorithm::Lanczos:  return cv::INTER_LANCZOS4;
    }
    return cv::INTER_LINEAR;
}

}  // namespace

QImage resize(const QImage& src, const QSize& target, Algorithm algo) {
    if (src.isNull() || target.width() < 1 || target.height() < 1) return {};

    // 预乘 alpha 后再插值：直通 alpha 会把全透明像素的隐藏 RGB 晕染进
    // 可见边缘（Codex review P2），预乘使透明像素贡献归零。
    // 16i:高位深走 CV_16UC4(cv::resize 各插值核原生支持 16U),重采样在
    // 16-bit 域执行消台阶;出口转回非预乘工作格式。8-bit 原路径不动。
    if (janus::core::isDeepColor(src)) {
        const QImage converted =
            src.convertToFormat(QImage::Format_RGBA64_Premultiplied);
        cv::Mat input(converted.height(), converted.width(), CV_16UC4,
                      const_cast<uchar*>(converted.constBits()),
                      static_cast<size_t>(converted.bytesPerLine()));
        cv::Mat output;
        cv::resize(input, output, cv::Size(target.width(), target.height()),
                   0.0, 0.0, interpolationFor(algo));
        const QImage view(output.data, output.cols, output.rows,
                          static_cast<qsizetype>(output.step),
                          QImage::Format_RGBA64_Premultiplied);
        return view.copy().convertToFormat(QImage::Format_RGBA64);
    }
    const QImage converted = src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    cv::Mat input(converted.height(), converted.width(), CV_8UC4,
                  const_cast<uchar*>(converted.constBits()),
                  static_cast<size_t>(converted.bytesPerLine()));
    cv::Mat output;
    cv::resize(input, output, cv::Size(target.width(), target.height()),
               0.0, 0.0, interpolationFor(algo));

    const QImage view(output.data, output.cols, output.rows,
                      static_cast<qsizetype>(output.step),
                      QImage::Format_ARGB32_Premultiplied);
    return view.copy().convertToFormat(QImage::Format_ARGB32);   // 与 Mat 生命周期解耦
}

bool openCvBacked() noexcept { return true; }

#else

QImage resize(const QImage& src, const QSize& target, Algorithm algo) {
    if (src.isNull() || target.width() < 1 || target.height() < 1) return {};
    // Qt 降级：最近邻→Fast，其余统一 Smooth（双线性近似）。
    const Qt::TransformationMode mode = algo == Algorithm::Nearest
        ? Qt::FastTransformation
        : Qt::SmoothTransformation;
    return src.scaled(target, Qt::IgnoreAspectRatio, mode);
}

bool openCvBacked() noexcept { return false; }

#endif  // JANUS_HAS_OPENCV

QSize scaledSize(const QSize& src, double percent) {
    if (percent <= 0.0 || !src.isValid()) return {};
    return QSize(qMax(1, qRound(src.width() * percent / 100.0)),
                 qMax(1, qRound(src.height() * percent / 100.0)));
}

}  // namespace resize_engine
