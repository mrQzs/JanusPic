#pragma once

// janus::imgkernel — T11 自研图像算法核(OpenCV 全退场,设计 T11 §2/§3)。
// 静态库,只进链接它的插件/测试,不入 core ABI。本头承载分离重采样的
// 公共契约与 resample() 入口。

#include <QImage>
#include <QSize>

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

// 分离重采样,四档全支持。约定:入参已预乘(ARGB32_Premultiplied /
// RGBA64_Premultiplied,格式策略由引擎负责),出参同入参格式;其他格式、
// 空图或目标任一边 <1 返回空。连续核采样中心 (dst+0.5)·scale−0.5,边界
// 索引 clamp(等效边缘复制,cv::resize 同语义);缩小时核支撑不随缩放比
// 放大(cv 非 AREA 模式既有行为)。权重每相位先浮点归一(cv Lanczos4
// 同款;三角/立方相位和本为 1)再 8U 定点量化(11-bit,cv 同款),末
// tap 补差保单轴和精确 2^11——纯色逐位不变的 DC 契约;16U 走 float
// 累加,末端饱和。同尺寸重采样对四核均逐位恒等(整数相位解析零点)。
// T12:输出行块并行(smooth 每条带私有环缓冲,nearest 行独立),并行与
// 串行逐位一致;workers:0=auto(硬件并发+护栏,阈值按输出像素)、
// 1=串行、≥2=显式条带数(测试/限流)。
QImage resample(const QImage& premultiplied, const QSize& target, Kernel k,
                int workers = 0);

}  // namespace janus::imgkernel
