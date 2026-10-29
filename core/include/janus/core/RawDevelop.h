#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>
#include <QString>
#include <QVariantMap>

#include <atomic>

namespace janus::core {

// B7-T5 RAW 可调整显影(设计见 docs/design/B7-T3-T5-T6-plan.md 方案 B):
// 解码层(LibRaw,16 位)管白平衡来源和高光重建模式,这两样改了才重新解码;
// 图像层(16 位,线性光)管自定义色温 / 色调、曝光、高光压缩、降噪、锐化,拖滑块即时。
struct JANUS_CORE_API RawDevelopParams {
    enum class WhiteBalance { AsShot, Auto, Custom };
    WhiteBalance whiteBalance = WhiteBalance::AsShot;
    double temperature = 5500;   // 自定义:相对拍摄时白平衡(5500 K = 不变)
    double tint = 0;             // 自定义:-100 偏绿 .. 100 偏品红
    int highlight = 0;           // 高光恢复 0..100
    double exposure = 0;         // 曝光 EV,-3..+3
    int denoise = 0;             // 亮度降噪 0..100
    int sharpen = 0;             // 锐化 0..100

    bool isDefault() const;
    int libRawHighlightMode() const;   // 0 裁切 / 2 混合 / 5 重建
    bool sameDecode(const RawDevelopParams& other) const;   // 解码层参数相同:不用重新解码
    QVariantMap toMap() const;
    static RawDevelopParams fromMap(const QVariantMap& map);
    bool operator==(const RawDevelopParams&) const = default;
};

JANUS_CORE_API bool isRawPath(const QString& path);

// 解码层:LibRaw 全尺寸(halfSize = 预览用的半尺寸,快约 4 倍)16 位 sRGB,输出 RGBA64。
// progress 写 0..1000;cancel 置位尽快返回空图。没有 LibRaw 或解不了返回空图。
// fullSize(可空)收全尺寸输出的宽高(已按机身方向转过),解半尺寸时也是全尺寸的数。
JANUS_CORE_API QImage decodeRaw(const QString& path, const RawDevelopParams& params, bool halfSize,
                                const std::atomic_bool* cancel = nullptr, std::atomic_int* progress = nullptr,
                                QSize* fullSize = nullptr);

// 图像层。pixelScale = 这张图相对全尺寸的比例(预览 < 1),降噪 / 锐化半径按它换算,
// 预览和最终结果看起来一致。输出 RGBA64。
JANUS_CORE_API QImage developDecoded(const QImage& decoded, const RawDevelopParams& params,
                                     double pixelScale = 1.0, const std::atomic_bool* cancel = nullptr);

}  // namespace janus::core
