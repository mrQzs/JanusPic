#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>

class QImage;

namespace janus::core {

// 图像是否实际含有至少一个非完全不透明像素(alpha < 通道满值)。
// 不能用 QImage::hasAlphaChannel() 代替：ARGB32/RGBA64 即使所有 alpha 均为
// 满值也会报告带 alpha 通道。空图和不带 alpha 通道的格式返回 false。
JANUS_CORE_API bool imageHasActualTransparency(const QImage& image) noexcept;

// 后缀对应的输出格式是否保留 alpha 通道。suffix 不含点且不区分大小写；当前
// 允许 PNG/WebP/TIFF/AVIF，其他或未知后缀保守返回 false。这里只判断是否会
// 整体丢弃 alpha；有损格式或低位深编码仍可能量化通道值，不承诺逐码值无损。
JANUS_CORE_API bool outputSuffixSupportsAlpha(const QString& suffix) noexcept;

// 将 image 写入 suffix 对应格式时，是否不会整体删除实际存在的透明度。
// 不含实际透明像素的图像始终可导出；此函数不承诺 alpha 位深或逐码值无损。
JANUS_CORE_API bool canExportWithoutDroppingAlpha(const QImage& image,
                                                  const QString& suffix) noexcept;

}  // namespace janus::core
