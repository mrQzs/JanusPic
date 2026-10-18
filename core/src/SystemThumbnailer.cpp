#include "janus/core/SystemThumbnailer.h"

// Adapted from Snow Image Viewer system_thumbnail.{h,cpp} at
// mg-chao/snow-apps@4079db7160efcf9dff2c4ba413131dbe74659bb2.
// JanusPic changes: reuse WicRuntime::ComCallGuard and core image output.

#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <cstdlib>

#ifdef Q_OS_WIN
#include "WicRuntime.h"

#include <windows.h>
#include <shobjidl_core.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
#endif

namespace janus::core {

#ifdef Q_OS_WIN
namespace {

QImage imageFromBitmap(HBITMAP bitmap) {
    if (!bitmap) return {};

    BITMAP object{};
    if (GetObjectW(bitmap, sizeof(object), &object) != sizeof(object) ||
        object.bmWidth <= 0 || object.bmHeight == 0) return {};

    const int width = object.bmWidth;
    const int height = std::abs(object.bmHeight);
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull()) return {};

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down DIB
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    HDC deviceContext = GetDC(nullptr);
    const int copiedRows = deviceContext
        ? GetDIBits(deviceContext, bitmap, 0, static_cast<UINT>(height), image.bits(),
                    &info, DIB_RGB_COLORS)
        : 0;
    if (deviceContext) ReleaseDC(nullptr, deviceContext);
    if (copiedRows != height) return {};

    // Shell DIBs often leave alpha at zero even though RGB is opaque. Treat an
    // all-zero alpha plane as opaque, while preserving actual transparency.
    bool hasAlpha = false;
    for (int y = 0; y < height && !hasAlpha; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            if (qAlpha(row[x]) != 0) {
                hasAlpha = true;
                break;
            }
        }
    }
    if (!hasAlpha) {
        for (int y = 0; y < height; ++y) {
            QRgb* row = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < width; ++x) row[x] |= 0xff000000U;
        }
        return image;
    }
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

} // namespace
#endif

QImage SystemThumbnailer::load(const QString& filePath, int maximumExtent) {
    if (filePath.isEmpty()) return {};
    const int extent = std::clamp(maximumExtent, 32, kSystemThumbnailMaximumExtent);

#ifdef Q_OS_WIN
    wic::ComCallGuard apartment;
    if (!apartment.usable()) return {};

    const QString nativePath = QDir::toNativeSeparators(
        QFileInfo(filePath).absoluteFilePath());
    ComPtr<IShellItemImageFactory> factory;
    const HRESULT itemResult = SHCreateItemFromParsingName(
        reinterpret_cast<const wchar_t*>(nativePath.utf16()), nullptr,
        IID_PPV_ARGS(&factory));
    if (FAILED(itemResult) || !factory) return {};

    HBITMAP bitmap = nullptr;
    const SIZE requestedSize{extent, extent};
    const auto flags = static_cast<SIIGBF>(SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK);
    const HRESULT thumbnailResult = factory->GetImage(requestedSize, flags, &bitmap);
    if (FAILED(thumbnailResult) || !bitmap) {
        if (bitmap) DeleteObject(bitmap);
        return {};
    }

    QImage image = imageFromBitmap(bitmap);
    DeleteObject(bitmap);
    if (image.isNull()) return {};
    if (image.width() > extent || image.height() > extent)
        image = image.scaled(extent, extent, Qt::KeepAspectRatio,
                             Qt::FastTransformation);
    return image;
#else
    Q_UNUSED(extent)
    Q_UNUSED(filePath)
    return {};
#endif
}

} // namespace janus::core
