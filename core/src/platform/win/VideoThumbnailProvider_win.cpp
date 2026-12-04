#include "CorePlatformBackend.h"
#include "WicRuntime.h"

#include <QImage>
#include <QString>

#include <windows.h>
#include <shobjidl_core.h>
#include <propkey.h>
#include <propvarutil.h>
#include <propsys.h>
#include <wrl/client.h>

#include <cstring>
#include <thread>

namespace janus::core::platform {
namespace {

using Microsoft::WRL::ComPtr;

janus::spi::PixelBuffer hbitmapToBuffer(HBITMAP bmp) {
    if (!bmp) return {};
    BITMAP info{};
    if (!GetObjectW(bmp, sizeof(info), &info)) return {};
    const int w = info.bmWidth, h = info.bmHeight;
    if (w <= 0 || h <= 0) return {};

    QImage image(w, h, QImage::Format_ARGB32);
    if (image.isNull()) return {};

    BITMAPINFO bi{};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;   // top-down
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC dc = GetDC(nullptr);
    if (!dc) return {};
    const int got =
        GetDIBits(dc, bmp, 0, UINT(h), image.bits(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (got != h) return {};

    janus::spi::PixelBuffer buf;
    buf.width = static_cast<uint32_t>(w);
    buf.height = static_cast<uint32_t>(h);
    buf.strideBytes = static_cast<uint32_t>(w * 4);
    buf.format = janus::spi::PixelFormat::Bgra8888;
    buf.bytes.resize(static_cast<size_t>(buf.strideBytes) * buf.height);
    for (int y = 0; y < h; ++y) {
        std::memcpy(buf.bytes.data() + static_cast<size_t>(y) * buf.strideBytes,
                    image.constScanLine(y), buf.strideBytes);
    }
    return buf;
}

janus::spi::VideoProbeResult extractOnce(const QString& filePath, int edgePx) {
    janus::spi::VideoProbeResult out;
    const std::wstring wpath = filePath.toStdWString();

    ComPtr<IShellItemImageFactory> factory;
    HRESULT hr = SHCreateItemFromParsingName(wpath.c_str(), nullptr,
                                             IID_PPV_ARGS(&factory));
    out.errorCode = int32_t(hr);
    if (SUCCEEDED(hr)) {
        HBITMAP bmp = nullptr;
        const SIZE sz{edgePx > 0 ? edgePx : 256, edgePx > 0 ? edgePx : 256};
        hr = factory->GetImage(
            sz, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bmp);
        out.errorCode = int32_t(hr);
        if (SUCCEEDED(hr) && bmp) {
            out.frame = hbitmapToBuffer(bmp);
            DeleteObject(bmp);
            if (out.frame.empty()) out.errorCode = int32_t(0x80004005UL);
        }
    }

    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(
            wpath.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store)))) {
        out.metadataValid = true;
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(store->GetValue(PKEY_Media_Duration, &v))) {
            ULONGLONG hundredNs = 0;
            if (SUCCEEDED(PropVariantToUInt64(v, &hundredNs)) && hundredNs > 0)
                out.durationMs = int64_t(hundredNs / 10000);
        }
        PropVariantClear(&v);
        UINT w = 0, h = 0;
        PROPVARIANT pw, ph;
        PropVariantInit(&pw);
        PropVariantInit(&ph);
        if (SUCCEEDED(store->GetValue(PKEY_Video_FrameWidth, &pw)))
            PropVariantToUInt32(pw, &w);
        if (SUCCEEDED(store->GetValue(PKEY_Video_FrameHeight, &ph)))
            PropVariantToUInt32(ph, &h);
        PropVariantClear(&pw);
        PropVariantClear(&ph);
        if (w > 0 && h > 0) {
            out.width = int32_t(w);
            out.height = int32_t(h);
        }
        PROPVARIANT po;
        PropVariantInit(&po);
        if (SUCCEEDED(store->GetValue(PKEY_Video_Orientation, &po))) {
            UINT deg = 0;
            if (SUCCEEDED(PropVariantToUInt32(po, &deg))) {
                out.orientationDeg = int32_t(deg);
                if ((deg == 90 || deg == 270) && out.width > 0 && out.height > 0) {
                    std::swap(out.width, out.height);
                }
            }
        }
        PropVariantClear(&po);
        PROPVARIANT pr;
        PropVariantInit(&pr);
        if (SUCCEEDED(store->GetValue(PKEY_Video_FrameRate, &pr))) {
            UINT milliFps = 0;
            if (SUCCEEDED(PropVariantToUInt32(pr, &milliFps)))
                out.frameRate = double(milliFps) / 1000.0;
        }
        PropVariantClear(&pr);
        PROPVARIANT pb;
        PropVariantInit(&pb);
        if (SUCCEEDED(store->GetValue(PKEY_Video_EncodingBitrate, &pb))) {
            UINT bps = 0;
            if (SUCCEEDED(PropVariantToUInt32(pb, &bps)))
                out.bitrateBps = int64_t(bps);
        }
        PropVariantClear(&pb);
    }
    return out;
}

bool isMarshalingFailure(int32_t hr) {
    return static_cast<unsigned long>(hr) == 0x80004002UL   // E_NOINTERFACE
        || static_cast<unsigned long>(hr) == 0x8001010EUL;  // RPC_E_WRONG_THREAD
}

class Win32VideoThumbnailProvider final : public janus::spi::IVideoThumbnailProvider {
public:
    janus::spi::VideoProbeResult probeVideo(std::string_view filePath, int targetEdgePx) override {
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        janus::spi::VideoProbeResult out;
        {
            wic::ComCallGuard guard;
            if (guard.usable()) out = extractOnce(qpath, targetEdgePx);
        }
        if (out.frame.empty() && isMarshalingFailure(out.errorCode)) {
            janus::spi::VideoProbeResult retry;
            std::thread staWorker([&]() {
                const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
                    retry = extractOnce(qpath, targetEdgePx);
                    if (SUCCEEDED(hr)) CoUninitialize();
                }
            });
            staWorker.join();
            if (!retry.frame.empty()) {
                out.frame = std::move(retry.frame);
                out.errorCode = retry.errorCode;
            } else {
                out.staExhausted = true;
                if (retry.errorCode != 0) out.errorCode = retry.errorCode;
            }
            if (!out.metadataValid && retry.metadataValid) {
                out.metadataValid = true;
                out.durationMs = retry.durationMs;
                out.width = retry.width;
                out.height = retry.height;
                out.orientationDeg = retry.orientationDeg;
                out.frameRate = retry.frameRate;
                out.bitrateBps = retry.bitrateBps;
            }
        }
        return out;
    }
};

}  // namespace

std::shared_ptr<janus::spi::IVideoThumbnailProvider> createDefaultVideoThumbnailProvider() {
    return std::make_shared<Win32VideoThumbnailProvider>();
}

}  // namespace janus::core::platform
