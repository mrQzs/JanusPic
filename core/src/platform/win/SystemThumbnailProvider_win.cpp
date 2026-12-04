#include "CorePlatformBackend.h"
#include "WicRuntime.h"

#include <QDir>
#include <QFileInfo>
#include <QImage>

#include <windows.h>
#include <shobjidl_core.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace janus::core::platform {
namespace {

using Microsoft::WRL::ComPtr;

janus::spi::PixelBuffer bufferFromBitmap(HBITMAP bitmap) {
    if (!bitmap) return {};

    BITMAP object{};
    if (GetObjectW(bitmap, sizeof(object), &object) != sizeof(object) ||
        object.bmWidth <= 0 || object.bmHeight == 0) {
        return {};
    }

    const int width = object.bmWidth;
    const int height = std::abs(object.bmHeight);
    QImage image(width, height, QImage::Format_ARGB32);
    if (image.isNull()) return {};

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;  // top-down DIB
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
    }

    janus::spi::PixelBuffer out;
    out.width = static_cast<uint32_t>(width);
    out.height = static_cast<uint32_t>(height);
    out.strideBytes = static_cast<uint32_t>(width * 4);
    out.format = janus::spi::PixelFormat::Bgra8888;
    out.bytes.resize(static_cast<size_t>(out.strideBytes) * out.height);
    for (int y = 0; y < height; ++y) {
        std::memcpy(out.bytes.data() + static_cast<size_t>(y) * out.strideBytes,
                    image.constScanLine(y), out.strideBytes);
    }
    return out;
}

class Win32SystemThumbnailProvider final : public janus::spi::ISystemThumbnailProvider {
public:
    janus::spi::PixelBuffer extractThumbnail(std::string_view filePath, int targetEdgePx) override {
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        if (qpath.isEmpty()) return {};
        const int extent = std::clamp(targetEdgePx, 32, 1024);

        wic::ComCallGuard apartment;
        if (!apartment.usable()) return {};

        const QString nativePath = QDir::toNativeSeparators(
            QFileInfo(qpath).absoluteFilePath());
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

        janus::spi::PixelBuffer buf = bufferFromBitmap(bitmap);
        DeleteObject(bitmap);
        return buf;
    }
};

}  // namespace

std::shared_ptr<janus::spi::ISystemThumbnailProvider> createDefaultSystemThumbnailProvider() {
    return std::make_shared<Win32SystemThumbnailProvider>();
}

}  // namespace janus::core::platform
