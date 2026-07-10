#pragma once

#include <QImage>
#include <QRect>

// P11 几何变换引擎：纯函数，QImage 进出，无状态。
// 90° 系旋转/翻转/裁剪用 Qt 自身精确实现;任意角度旋转走
// janus::imgkernel Lanczos4 逆映射(T11:OpenCV 退场,全配置可用)。
namespace geometry {

// quarterTurns ∈ {1,2,3}（顺时针 90°/180°/270°）；其它值返回原图。
QImage rotateQuarter(const QImage& src, int quarterTurns);

QImage flipHorizontal(const QImage& src);
QImage flipVertical(const QImage& src);

// rect 与图像区域取交集后拷贝；交集为空返回空图。
QImage crop(const QImage& src, const QRect& rect);

// 任意角度（度，顺时针为正）。expandCanvas=true 时扩展画布容纳整图
// （新增区域全透明），false 时保持原尺寸（角部被裁掉）。源为空返回空图。
QImage rotateArbitrary(const QImage& src, double degrees, bool expandCanvas);

// 恒 true(T11 起任意角全配置可用;保留探针防 UI 消费点改动)。
bool arbitraryRotationSupported() noexcept;

}  // namespace geometry
