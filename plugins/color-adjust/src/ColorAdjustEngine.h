#pragma once

#include <QImage>

// P13 调色引擎：纯函数。亮度/对比度/Gamma/色温/色调/阴影/高光合成为
// 每通道 256 级 LUT 单趟应用，饱和度按 Rec.601 亮度逐像素混合。
// 管线（归一化 0..1，顺序固定）：
//   1) 通道增益   r*=1+temp/200, b*=1-temp/200, g*=1+tint/200
//   2) 阴影/高光  v += shadows/100·(1-v)²·0.5 ; v += highlights/100·v²·0.5
//   3) 亮度       v += brightness/100·0.5
//   4) 对比度     v = (v-0.5)·contrast + 0.5
//   5) Gamma      v = clamp(v)^(1/gamma)
// 注：规格要求的 16-bit 源精度缓冲依赖内核 PrecisionImageBuffer（📋），
// 当前为 8-bit LUT 路径，偏差记录于 PRD 切片 18。
namespace color_adjust {

struct Params {
    int    brightness  = 0;     // -100 .. +100
    double contrast    = 1.0;   // 0.5 .. 2.0
    double gamma       = 1.0;   // 0.1 .. 5.0
    double saturation  = 1.0;   // 0 .. 3
    int    temperature = 0;     // -100(冷) .. +100(暖)
    int    tint        = 0;     // -100(品红) .. +100(绿)
    int    shadows     = 0;     // -100 .. +100（暗部压暗/抬升）
    int    highlights  = 0;     // -100 .. +100

    bool isIdentity() const noexcept;
};

// 应用调色；src 为空返回空图；isIdentity 时原样返回；alpha 通道保持不变。
QImage apply(const QImage& src, const Params& params);

}  // namespace color_adjust
