#pragma once

#include <QImage>
#include <QRect>

// P11 几何变换引擎：纯函数，QImage 进出，无状态。
// 90° 系旋转/翻转/裁剪用 Qt 自身精确实现；任意角度旋转走 OpenCV
// warpAffine + Lanczos4 重采样（构建无 OpenCV 时任意角返回空图）。
namespace geometry {

// quarterTurns ∈ {1,2,3}（顺时针 90°/180°/270°）；其它值返回原图。
QImage rotateQuarter(const QImage& src, int quarterTurns);

QImage flipHorizontal(const QImage& src);
QImage flipVertical(const QImage& src);

// rect 与图像区域取交集后拷贝；交集为空返回空图。
QImage crop(const QImage& src, const QRect& rect);

// 任意角度（度，顺时针为正）。expandCanvas=true 时扩展画布容纳整图
// （新增区域透明/白底按源格式），false 时保持原尺寸（角部被裁掉）。
// 需要 OpenCV；不可用或源为空时返回空图。
QImage rotateArbitrary(const QImage& src, double degrees, bool expandCanvas);

// 本构建是否支持任意角度旋转（OpenCV 编译开关）。
bool arbitraryRotationSupported() noexcept;

}  // namespace geometry
