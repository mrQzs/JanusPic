#include "janus/plugin/IEditOperationBase.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

#include <algorithm>
#include <cstring>

namespace janus::plugin {
namespace {

QImage imageFromView(const janus::spi::PixelBufferView& view) {
    if (view.width == 0 || view.height == 0 || view.bytes.empty()) return {};
    QImage::Format fmt = QImage::Format_Invalid;
    switch (view.format) {
    case janus::spi::PixelFormat::Rgba8888:    fmt = QImage::Format_RGBA8888; break;
    case janus::spi::PixelFormat::Bgra8888:    fmt = QImage::Format_ARGB32; break;
    case janus::spi::PixelFormat::Rgba16Unorm: fmt = QImage::Format_RGBA64; break;
    case janus::spi::PixelFormat::Rgba16Float: fmt = QImage::Format_RGBA16FPx4; break;
    case janus::spi::PixelFormat::Rgba32Float: fmt = QImage::Format_RGBA32FPx4; break;
    default: return {};
    }
    QImage img(int(view.width), int(view.height), fmt);
    if (img.isNull()) return {};
    const size_t srcStride = view.strideBytes > 0 ? size_t(view.strideBytes) : size_t(img.bytesPerLine());
    const size_t copyBytes = std::min(srcStride, size_t(img.bytesPerLine()));
    if (srcStride * size_t(view.height) > view.bytes.size()) return {};
    for (uint32_t y = 0; y < view.height; ++y) {
        std::memcpy(img.scanLine(int(y)), view.bytes.data() + size_t(y) * srcStride, copyBytes);
    }
    return img;
}

janus::spi::PixelBuffer pixelBufferFromImage(const QImage& img) {
    janus::spi::PixelBuffer out;
    if (img.isNull()) return out;
    const QImage rgba = img.format() == QImage::Format_RGBA8888
        ? img
        : img.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull()) return out;
    out.width = uint32_t(rgba.width());
    out.height = uint32_t(rgba.height());
    out.strideBytes = uint32_t(rgba.width()) * 4u;
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes.resize(size_t(out.strideBytes) * size_t(out.height));
    for (uint32_t y = 0; y < out.height; ++y) {
        std::memcpy(out.bytes.data() + size_t(y) * out.strideBytes,
                    rgba.constScanLine(int(y)),
                    out.strideBytes);
    }
    return out;
}

}  // namespace

janus::spi::PixelBuffer IEditOperationBase::applyBuffer(const janus::spi::PixelBufferView& input,
                                                          std::string_view paramsJson,
                                                          const std::atomic_bool* cancel) const {
    const QImage srcImg = imageFromView(input);
    if (srcImg.isNull()) return {};

    QVariantMap params;
    if (!paramsJson.empty()) {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(
            QByteArray(paramsJson.data(), qsizetype(paramsJson.size())), &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) {
            return {};
        }
        params = doc.object().toVariantMap();
    }

    const QImage result = apply(srcImg, params, cancel);
    return pixelBufferFromImage(result);
}

}  // namespace janus::plugin
