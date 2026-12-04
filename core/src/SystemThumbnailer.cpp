#include "janus/core/SystemThumbnailer.h"

#include "janus/core/CorePlatformRegistry.h"

#include <QImage>

#include <algorithm>
#include <cstring>

namespace janus::core {
namespace {

QImage imageFromPixelBuffer(const janus::spi::PixelBuffer& buf) {
    if (buf.empty()) return {};
    const QImage::Format fmt =
        (buf.format == janus::spi::PixelFormat::Rgba8888)
            ? QImage::Format_RGBA8888
            : QImage::Format_ARGB32;
    QImage img(int(buf.width), int(buf.height), fmt);
    if (img.isNull()) return {};
    const size_t rowCopyBytes = std::min(size_t(img.bytesPerLine()), size_t(buf.strideBytes));
    for (uint32_t y = 0; y < buf.height; ++y) {
        const size_t off = size_t(y) * size_t(buf.strideBytes);
        if (off + rowCopyBytes > buf.bytes.size()) return {};
        std::memcpy(img.scanLine(int(y)), buf.bytes.data() + off, rowCopyBytes);
    }
    if (fmt == QImage::Format_ARGB32) {
        bool hasTransparency = false;
        for (int y = 0; y < img.height() && !hasTransparency; ++y) {
            const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(row[x]) != 255) {
                    hasTransparency = true;
                    break;
                }
            }
        }
        if (hasTransparency) {
            return img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        }
    }
    return img;
}

}  // namespace

QImage SystemThumbnailer::load(const QString& filePath, int maximumExtent) {
    if (filePath.isEmpty()) return {};
    const int extent = std::clamp(maximumExtent, 32, kSystemThumbnailMaximumExtent);
    const auto provider = CorePlatformRegistry::systemThumbnailProvider();
    if (!provider) return {};

    const QByteArray utf8 = filePath.toUtf8();
    const janus::spi::PixelBuffer buf = provider->extractThumbnail(
        std::string_view(utf8.constData(), size_t(utf8.size())), extent);
    QImage image = imageFromPixelBuffer(buf);
    if (image.isNull()) return {};
    if (image.width() > extent || image.height() > extent) {
        image = image.scaled(extent, extent, Qt::KeepAspectRatio, Qt::FastTransformation);
    }
    return image;
}

}  // namespace janus::core
