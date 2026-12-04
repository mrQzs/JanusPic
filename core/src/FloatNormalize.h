#pragma once

#include "janus/core/janus_core_export.h"

#include <QtGlobal>

#include <cstddef>

namespace janus::core::floatnorm {

// R1/T6.2:float 科研值域归一(G 批次 foldTo8U 语义 + 设计 T6 §2.4 通道
// 语义修正:min/max 与非有限统计仅扫颜色样本,alpha 不参与)。两遍式:
// Accumulator 逐块累计(TIFF strip/tile 第一遍 / WIC RGBA 整幅)→
// paramsFor 定映射 → mapColor/mapAlpha 逐样本(第二遍)。
class JANUS_CORE_API Accumulator {
public:
    // 连续颜色样本(灰度平面 / 已剔 alpha 的任意排布)。
    void addSamples(const float* samples, size_t count);
    // RGBA 交错(WIC 128bppRGBAFloat 布局):每像素仅前 3 样本进统计。
    void addRgbaPixels(const float* rgba, size_t pixelCount);
    // 通用交错:samplesPerPixel 中前 colorSamples 个进统计(TIFF spp 布局)。
    void addStridedPixels(const float* base, size_t pixelCount,
                          int samplesPerPixel, int colorSamples);

    double minVal      = 0.0;
    double maxVal      = 0.0;
    qint64 finiteCount = 0;
    qint64 totalCount  = 0;
};

struct NormParams {
    double scale  = 0.0;   // 输出 = clamp(v, min..max) * scale + offset
    double offset = 0.0;
    double minVal = 0.0;   // 非有限:NaN/−Inf 夹 minVal,+Inf 夹 maxVal
    double maxVal = 0.0;
    bool   allBlack = false;   // 全非有限 → 恒黑
};

// foldTo8U 决策:全非有限→黑;[0,1]⊆值域→绝对亮度 ×255;min<max→拉伸;
// 常数→正白非正黑。
JANUS_CORE_API NormParams paramsFor(const Accumulator& acc);

JANUS_CORE_API quint8 mapColor(float v, const NormParams& p);

// alpha 独立映射:[0,1] clamp ×255;非有限 → 255(保守不透明)。
JANUS_CORE_API quint8 mapAlpha(float a);

}  // namespace janus::core::floatnorm
