#include "janus/core/ImageExportSafety.h"

#include <QColor>
#include <QImage>
#include <QRgb>
#include <QRgba64>

namespace janus::core {

bool imageHasActualTransparency(const QImage& image) noexcept {
    if (image.isNull() || !image.hasAlphaChannel()) return false;

    const int width = image.width();
    const int height = image.height();
    switch (image.format()) {
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
        // QImage 行缓冲原地读取；不 detach、不转换、不分配整图副本。
        for (int y = 0; y < height; ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < width; ++x)
                if (qAlpha(row[x]) < 255) return true;
        }
        return false;

    case QImage::Format_RGBA64:
    case QImage::Format_RGBA64_Premultiplied:
        // 保留 16-bit 精度：alpha=65534 也必须被识别，不能先降到 8-bit。
        for (int y = 0; y < height; ++y) {
            const auto* row =
                reinterpret_cast<const QRgba64*>(image.constScanLine(y));
            for (int x = 0; x < width; ++x)
                if (row[x].alpha() < 65535) return true;
        }
        return false;

    default:
        // 罕见带 alpha 格式(Alpha8/RGBA8888/浮点等)走 QImage 自身的安全
        // 像素转换，不假设字节序或通道布局，也不分配第二张大图。
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                if (image.pixelColor(x, y).alphaF() < 1.0f) return true;
        return false;
    }
}

bool outputSuffixSupportsAlpha(const QString& suffix) noexcept {
    return suffix.compare(QStringLiteral("png"), Qt::CaseInsensitive) == 0
        || suffix.compare(QStringLiteral("webp"), Qt::CaseInsensitive) == 0
        || suffix.compare(QStringLiteral("tif"), Qt::CaseInsensitive) == 0
        || suffix.compare(QStringLiteral("tiff"), Qt::CaseInsensitive) == 0
        || suffix.compare(QStringLiteral("avif"), Qt::CaseInsensitive) == 0;
}

bool canExportWithoutDroppingAlpha(const QImage& image,
                                   const QString& suffix) noexcept {
    // Alpha-capable targets are safe without an O(width*height) scan. Only
    // formats that would drop the channel need the actual-transparency probe.
    return outputSuffixSupportsAlpha(suffix)
        || !imageHasActualTransparency(image);
}

}  // namespace janus::core
