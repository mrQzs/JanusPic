#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>
#include <QString>

// Adapted from Snow Image Viewer system_thumbnail.{h,cpp} at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: exported core API and integration with ThumbnailLoader.

namespace janus::core {

// Windows Shell 的系统缩略图兜底。Shell 只在 THUMBNAILONLY 模式下取真实
// 缩略图，不把文件类型图标误当作图像；其他平台恒返回空图。
inline constexpr int kSystemThumbnailMaximumExtent = 1024;

class JANUS_CORE_API SystemThumbnailer {
public:
    // maximumExtent 为最长边上限。输入会被限制在 [32, 1024]，调用方若有
    // 更小的显示尺寸可在返回后继续缩放。失败或文件不存在时返回空图。
    static QImage load(const QString& filePath,
                       int maximumExtent = kSystemThumbnailMaximumExtent);
};

} // namespace janus::core
