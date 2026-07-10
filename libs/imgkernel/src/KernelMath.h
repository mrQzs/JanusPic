#pragma once

// imgkernel 内部共享(非公开头):Lanczos4 连续核权重单一真值——
// Resample(分离两趟)与 Warp(2D 外积 LUT)共用,防两处各写常量漂移
// (片0 契约的实现侧延伸)。

#include <cmath>

namespace janus::imgkernel::internal {

inline constexpr double kPi = 3.14159265358979323846;

// Lanczos4:sinc(x)·sinc(x/4) = 4·sin(πx)·sin(πx/4)/(π²x²),|x|≥4 截断;
// 整数相位解析归零(恒等契约)。
inline double lanczos4Weight(double x) {
    const double ax = std::abs(x);
    if (ax >= 4.0) return 0.0;
    if (ax < 1e-9) return 1.0;
    const double px = kPi * x;
    return 4.0 * std::sin(px) * std::sin(px / 4.0) / (px * px);
}

}  // namespace janus::imgkernel::internal
