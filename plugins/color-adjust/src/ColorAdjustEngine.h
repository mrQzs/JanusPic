#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QVector>

#include <array>

// P13 调色引擎：纯函数。亮度/对比度/Gamma/色温/色调/阴影/高光/白色/黑色
// 合成为每通道 256 级 LUT 单趟应用，其后依序套 色调曲线 LUT、HSL 八域、
// 饱和/自然饱和混合，最后按需跑空间域（清晰度/锐化/降噪）。
// 管线（归一化 0..1，顺序固定）：
//   1) 通道增益   r*=1+temp/200, b*=1-temp/200, g*=1+tint/200
//   2) 阴影/高光  v += shadows/100·(1-v)²·0.5 ; v += highlights/100·v²·0.5
//   3) 白色/黑色  v += whites/100·v³·0.25 ; v += blacks/100·(1-v)³·0.25
//   4) 亮度       v += brightness/100·0.5
//   5) 对比度     v = (v-0.5)·contrast + 0.5
//   6) Gamma      v = clamp(v)^(1/gamma)
//   7) 曲线       主曲线(RGB) 后接单通道曲线（单调 PCHIP 采样 256 级）
//   8) HSL 八域   按色相距 8 个中心角的高斯权重应用 H/S/L 偏移
//   9) 饱和度     luma 锚点混合；vibrance 对低饱和像素加权更强
//  10) 空间域     clarity(大半径 USM) / sharpen(小半径) / denoise(box 回混)
// 16e(A1 16-bit 管线):高位深源(RGBA64/RGBX64/Grayscale16)走 16-bit
// 分支——同一浮点核采样 65536 级直索引 LUT,HSL/饱和逐像素浮点(0..65535
// 域),空间域 deep 版;8-bit 源走上述历史路径不变。PRD 切片 18 的 16-bit
// 源精度要求已落地(设计 docs/superpowers/specs/2026-07-06-16bit-*.md D3)。
namespace color_adjust {

// 单条色调曲线：控制点（x 升序，含端点），空 = 恒等。
using CurvePoints = QVector<QPointF>;

// HSL 八域偏移（红/橙/黄/绿/青/蓝/紫/品红，中心角见 kHslCenters）。
struct HslShift {
    int hue = 0;         // -100..100 → 色相偏移 ±30°
    int saturation = 0;  // -100..100 → 饱和倍率(-100 完全去饱和)
    int lightness = 0;   // -100..100 → 明度偏移 ±25%
    bool isZero() const noexcept {
        return hue == 0 && saturation == 0 && lightness == 0;
    }
};

inline constexpr std::array<double, 8> kHslCenters{
    0.0, 30.0, 60.0, 120.0, 180.0, 240.0, 280.0, 320.0};

struct Params {
    int    brightness  = 0;     // -100 .. +100（UI 展示为「曝光」）
    double contrast    = 1.0;   // 0.5 .. 2.0
    double gamma       = 1.0;   // 0.1 .. 5.0
    double saturation  = 1.0;   // 0 .. 3
    int    temperature = 0;     // -100(冷) .. +100(暖)
    int    tint        = 0;     // -100(品红) .. +100(绿)
    int    shadows     = 0;     // -100 .. +100（暗部压暗/抬升）
    int    highlights  = 0;     // -100 .. +100
    int    whites      = 0;     // -100 .. +100（白点，窄端权重）
    int    blacks      = 0;     // -100 .. +100（黑点）
    int    clarity     = 0;     // -100 .. +100（局部对比，USM 大半径）
    int    vibrance    = 0;     // -100 .. +100（低饱和像素加权）
    int    sharpen     = 0;     // 0 .. 100
    int    denoise     = 0;     // 0 .. 100
    CurvePoints curveRgb;       // 主曲线；空=恒等
    CurvePoints curveR, curveG, curveB;
    std::array<HslShift, 8> hsl{};

    bool isIdentity() const noexcept;
};

// 单调 PCHIP 曲线采样：把控制点烘成 256 级 LUT（供引擎与曲线控件共用）。
// 点数 <2 时输出恒等。
void sampleCurve(const CurvePoints& points, uchar* lut256);

// 应用调色；src 为空返回空图；isIdentity 时原样返回；alpha 通道保持不变。
QImage apply(const QImage& src, const Params& params);

// 白平衡预设（设计 color.js wbPresets 转录；名, 色温, 色调）。
struct WbPreset { QString name; int temp; int tint; };
QVector<WbPreset> wbPresets();

// 内置调色预设（设计 color.js PRESETS 转录，顺序即 chips 顺序）。
struct BuiltinPreset { QString name; Params params; };
QVector<BuiltinPreset> builtinPresets();

// 白平衡吸管：以取样像素为中性灰反推色温/色调补偿（夹 ±100）。
void neutralizeFromSample(const QColor& sample, int* tempOut, int* tintOut);

namespace detail {
// HSL 域权重(片P5:查表化,原 std::exp 逐像素直算)。dist 为色相距离
// [0,180],返回 exp(-dist²/(2·30²)) 的查表近似。测试锚点:精度契约
// (与直算差 ≤2e-3)由 tColorAdjustEngine::hslWeightLutMatchesExp 钉死。
double hslDomainWeight(double dist);
}  // namespace detail

}  // namespace color_adjust
