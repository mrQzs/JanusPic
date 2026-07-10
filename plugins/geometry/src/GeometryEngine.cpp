#include "GeometryEngine.h"

#include "janus/core/Precision.h"       // 16i:高位深分派(设计 16i)
#include "janus/imgkernel/Warp.h"       // T11:自研旋转核(OpenCV 退场)

#include <QTransform>
#include <QtMath>

#include <cmath>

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

QImage rotateArbitrary(const QImage& src, double degrees, bool expandCanvas) {
    if (src.isNull()) return {};

    // 16i:高位深走 RGBA64(Lanczos4 插值在 16-bit 域);8-bit 走 ARGB32。
    // 两分支均非预乘直插值——透明边缘晕染的既有取舍两位深同构(T11 §3,
    // 与旧 cv::warpAffine 语义一致)。T11:核由 janus::imgkernel 提供,
    // 全配置同一实现,Debug 不再禁用任意角。
    const bool deep = janus::core::isDeepColor(src);
    const QImage input = src.convertToFormat(
        deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);

    const QPointF center(input.width() / 2.0, input.height() / 2.0);
    QSize dsize(input.width(), input.height());
    QPointF shift(0.0, 0.0);
    if (expandCanvas) {
        const double rad = qDegreesToRadians(degrees);
        const double absCos = std::abs(std::cos(rad));
        const double absSin = std::abs(std::sin(rad));
        // 带 epsilon 的 ceil:90° 整数倍时 cos/sin 有 1e-17 级浮点噪声,
        // 裸 ceil 会把 20.000…024 抬成 21。
        constexpr double kEps = 1e-9;
        dsize.setWidth(static_cast<int>(
            std::ceil(input.width() * absCos + input.height() * absSin - kEps)));
        dsize.setHeight(static_cast<int>(
            std::ceil(input.width() * absSin + input.height() * absCos - kEps)));
        shift = QPointF(dsize.width() / 2.0 - center.x(),
                        dsize.height() / 2.0 - center.y());
    }
    return janus::imgkernel::rotateLanczos(input, degrees, dsize, center, shift);
}

bool arbitraryRotationSupported() noexcept { return true; }

}  // namespace geometry
