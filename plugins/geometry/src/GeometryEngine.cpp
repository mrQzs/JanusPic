#include "GeometryEngine.h"

#include "janus/core/Precision.h"   // 16i:高位深分派(设计 16i)

#include <QTransform>
#include <QtMath>

#if JANUS_HAS_OPENCV
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <cmath>
#endif

namespace geometry {

QImage rotateQuarter(const QImage& src, int quarterTurns) {
    if (src.isNull()) return {};
    if (quarterTurns < 1 || quarterTurns > 3) return src;
    QTransform t;
    t.rotate(90.0 * quarterTurns);
    return src.transformed(t);   // 90° 整数倍走 Qt 精确快速路径，无重采样
}

QImage flipHorizontal(const QImage& src) {
    if (src.isNull()) return {};
    return src.mirrored(/*horizontal=*/true, /*vertical=*/false);
}

QImage flipVertical(const QImage& src) {
    if (src.isNull()) return {};
    return src.mirrored(/*horizontal=*/false, /*vertical=*/true);
}

QImage crop(const QImage& src, const QRect& rect) {
    if (src.isNull()) return {};
    const QRect clamped = rect.intersected(src.rect());
    if (clamped.isEmpty()) return {};
    return src.copy(clamped);
}

#if JANUS_HAS_OPENCV

namespace {

// 16i:高位深走 CV_16UC4(warpAffine/Lanczos4 原生支持 16U,插值在
// 16-bit 域执行);8-bit 原路径不动。warp 通道序无关,两分支均直接
// view 内存不做 cvtColor(与既有 8-bit 行为一致:非预乘直插值,透明
// 边缘晕染的既有取舍两位深同构)。
cv::Mat toMat(const QImage& src) {
    if (janus::core::isDeepColor(src)) {
        const QImage converted = src.convertToFormat(QImage::Format_RGBA64);
        cv::Mat view(converted.height(), converted.width(), CV_16UC4,
                     const_cast<uchar*>(converted.constBits()),
                     static_cast<size_t>(converted.bytesPerLine()));
        return view.clone();
    }
    const QImage converted = src.convertToFormat(QImage::Format_ARGB32);
    cv::Mat view(converted.height(), converted.width(), CV_8UC4,
                 const_cast<uchar*>(converted.constBits()),
                 static_cast<size_t>(converted.bytesPerLine()));
    return view.clone();   // 与 QImage 生命周期解耦
}

QImage toImage(const cv::Mat& mat) {
    if (mat.type() == CV_16UC4) {
        const QImage view(mat.data, mat.cols, mat.rows,
                          static_cast<qsizetype>(mat.step), QImage::Format_RGBA64);
        return view.copy();
    }
    const QImage view(mat.data, mat.cols, mat.rows,
                      static_cast<qsizetype>(mat.step), QImage::Format_ARGB32);
    return view.copy();
}

}  // namespace

QImage rotateArbitrary(const QImage& src, double degrees, bool expandCanvas) {
    if (src.isNull()) return {};

    const cv::Mat input = toMat(src);
    const cv::Point2f center(input.cols / 2.0F, input.rows / 2.0F);
    // OpenCV 正角为逆时针；对外约定顺时针为正，故取负。
    cv::Mat m = cv::getRotationMatrix2D(center, -degrees, 1.0);

    cv::Size dsize(input.cols, input.rows);
    if (expandCanvas) {
        const double rad = qDegreesToRadians(degrees);
        const double absCos = std::abs(std::cos(rad));
        const double absSin = std::abs(std::sin(rad));
        // 带 epsilon 的 ceil：90° 整数倍时 cos/sin 有 1e-17 级浮点噪声，
        // 裸 ceil 会把 20.000…024 抬成 21。
        constexpr double kEps = 1e-9;
        dsize.width  = static_cast<int>(std::ceil(input.cols * absCos + input.rows * absSin - kEps));
        dsize.height = static_cast<int>(std::ceil(input.cols * absSin + input.rows * absCos - kEps));
        m.at<double>(0, 2) += dsize.width / 2.0 - center.x;
        m.at<double>(1, 2) += dsize.height / 2.0 - center.y;
    }

    cv::Mat output;
    cv::warpAffine(input, output, m, dsize, cv::INTER_LANCZOS4,
                   cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0, 0));   // 新增区域全透明
    return toImage(output);
}

bool arbitraryRotationSupported() noexcept { return true; }

#else

QImage rotateArbitrary(const QImage&, double, bool) { return {}; }
bool arbitraryRotationSupported() noexcept { return false; }

#endif  // JANUS_HAS_OPENCV

}  // namespace geometry
