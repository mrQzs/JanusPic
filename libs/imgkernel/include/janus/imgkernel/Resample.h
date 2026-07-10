#pragma once

// janus::imgkernel — T11 自研图像算法核(OpenCV 全退场,设计 T11 §2/§3)。
// 静态库,只进链接它的插件/测试,不入 core ABI。本头承载分离重采样的
// 公共契约;resample() 管线本体片1/2 落地。

namespace janus::imgkernel {

// 与 UI 四档一一对应;数值语义对齐 OpenCV:Bicubic a=-0.75(非 Catmull-Rom
// 的 -0.5),Lanczos4 8-tap sinc(x)·sinc(x/4)。
enum class Kernel { Nearest, Bilinear, Bicubic, Lanczos4 };

// 分离核单侧支撑半径,tap 数 = 2*radius;Nearest 直取无窗口。
// 片1/2 的行环缓冲深度、边界扩展量均以此为唯一真值。
constexpr int supportRadius(Kernel k) noexcept {
    switch (k) {
    case Kernel::Nearest:  return 0;
    case Kernel::Bilinear: return 1;
    case Kernel::Bicubic:  return 2;
    case Kernel::Lanczos4: return 4;
    }
    return 1;
}

// Nearest 的目标→源坐标映射:cv INTER_NEAREST 口径 floor(dst·invScale)
// 再 clamp 到 [0, srcSize-1](invScale = src/dst)。设计门一审高①:
// 不是 half-pixel round——那是连续核的采样中心口径,两套并存是 cv 事实
// 行为,混用会在非整数比例下系统性偏一格。
int nearestSourceIndex(int dst, double invScale, int srcSize) noexcept;

}  // namespace janus::imgkernel
