#include "janus/core/VideoThumbnailer.h"

#include <QStringList>

#ifdef Q_OS_WIN
#include "WicRuntime.h"   // ComCallGuard(调用级 RAII,T6.1 契约)

#include <windows.h>
#include <shobjidl_core.h>
#include <propkey.h>
#include <propvarutil.h>
#include <propsys.h>
#include <wrl/client.h>

#include <thread>

using Microsoft::WRL::ComPtr;
#endif

namespace janus::core {

const QSet<QString>& VideoThumbnailer::videoExtensionsUpper() {
    static const QSet<QString> kExts = {
        QStringLiteral("MP4"),  QStringLiteral("MOV"), QStringLiteral("M4V"),
        QStringLiteral("MKV"),  QStringLiteral("AVI"), QStringLiteral("WEBM"),
        QStringLiteral("WMV"),  QStringLiteral("MPG"), QStringLiteral("MPEG"),
        QStringLiteral("TS"),   QStringLiteral("3GP"),
    };
    return kExts;
}

QString VideoThumbnailer::resolutionLabel(const QSize& dim) {
    if (!dim.isValid() || dim.isEmpty()) return {};
    const int longEdge  = qMax(dim.width(), dim.height());
    const int shortEdge = qMin(dim.width(), dim.height());
    if (longEdge >= 3840) return QStringLiteral("4K");
    if (longEdge >= 2560) return QStringLiteral("1440p");
    if (longEdge >= 1920) return QStringLiteral("1080p");
    if (longEdge >= 1280) return QStringLiteral("720p");
    if (longEdge >= 640)  return QStringLiteral("480p");
    return QStringLiteral("%1p").arg(shortEdge);
}

QString VideoThumbnailer::formatDuration(qint64 ms) {
    if (ms < 0) return {};
    const qint64 totalSec = ms / 1000;
    const qint64 h = totalSec / 3600;
    const qint64 m = (totalSec % 3600) / 60;
    const qint64 s = totalSec % 60;
    if (h > 0)
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

bool VideoThumbnailer::isPermanentFailure(long hresult) {
    if (hresult == 0) return false;
    switch (static_cast<unsigned long>(hresult)) {
    case 0x8004B200UL:   // WTS_E_FAILEDEXTRACTION(fake.mp4 实测)
    case 0x8004B201UL:   // WTS_E_EXTRACTIONTIMEDOUT 之外的提取家族按需扩
    case 0x80004001UL:   // E_NOTIMPL
    case 0x80070032UL:   // HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)
        return true;
    default:
        return false;
    }
}

#ifdef Q_OS_WIN

namespace {

// HBITMAP → QImage(设计 §2-T3/一审 M6 契约):GetDIBits 32bpp BI_RGB,
// biHeight 取负 = 自顶向下;高字节 alpha 不保证有效——全零则置 255
//(RGB32 实义,防「非空 QImage 绘制全透明」假绿);全部 GDI 返回值检查。
QImage hbitmapToImage(HBITMAP bmp) {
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

    // alpha 规范化:全零 → 置 255;否则按预乘语义标记。
    bool anyAlpha = false;
    for (int y = 0; y < h && !anyAlpha; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < w; ++x)
            if (qAlpha(line[x]) != 0) { anyAlpha = true; break; }
    }
    if (!anyAlpha) {
        for (int y = 0; y < h; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < w; ++x)
                line[x] |= 0xFF000000u;
        }
        return image;
    }
    // 有 alpha:shell 通常给预乘位图,按预乘标记(拷贝已在本地)。
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

// 单次提取(调用方保证本线程 COM 已可用)。
VideoThumbnail extractOnce(const QString& filePath, int edgePx) {
    VideoThumbnail out;
    const std::wstring wpath = filePath.toStdWString();

    ComPtr<IShellItemImageFactory> factory;
    HRESULT hr = SHCreateItemFromParsingName(wpath.c_str(), nullptr,
                                             IID_PPV_ARGS(&factory));
    out.hresult = long(hr);
    if (SUCCEEDED(hr)) {
        HBITMAP bmp = nullptr;
        const SIZE sz{edgePx > 0 ? edgePx : 256, edgePx > 0 ? edgePx : 256};
        hr = factory->GetImage(
            sz, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bmp);
        out.hresult = long(hr);
        if (SUCCEEDED(hr) && bmp) {
            out.frame = hbitmapToImage(bmp);
            DeleteObject(bmp);
            out.thumbnailOk = !out.frame.isNull();
        }
    }

    // 元数据:独立行程,提帧失败也照读(降级矩阵「属性在缩略缺」象限)。
    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(
            wpath.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store)))) {
        out.meta.valid = true;
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(store->GetValue(PKEY_Media_Duration, &v))) {
            ULONGLONG hundredNs = 0;
            if (SUCCEEDED(PropVariantToUInt64(v, &hundredNs)) && hundredNs > 0)
                out.meta.durationMs = qint64(hundredNs / 10000);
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
        if (w > 0 && h > 0) out.meta.dimensions = QSize(int(w), int(h));
        PROPVARIANT pr;
        PropVariantInit(&pr);
        if (SUCCEEDED(store->GetValue(PKEY_Video_FrameRate, &pr))) {
            UINT milliFps = 0;
            if (SUCCEEDED(PropVariantToUInt32(pr, &milliFps)))
                out.meta.frameRateMilli = int(milliFps);
        }
        PropVariantClear(&pr);
        PROPVARIANT pb;
        PropVariantInit(&pb);
        if (SUCCEEDED(store->GetValue(PKEY_Video_EncodingBitrate, &pb))) {
            UINT bps = 0;
            if (SUCCEEDED(PropVariantToUInt32(pb, &bps)))
                out.meta.bitrateBps = qint64(bps);
        }
        PropVariantClear(&pb);
    }
    return out;
}

bool isMarshalingFailure(long hr) {
    return static_cast<unsigned long>(hr) == 0x80004002UL   // E_NOINTERFACE
        || static_cast<unsigned long>(hr) == 0x8001010EUL;  // RPC_E_WRONG_THREAD
}

}  // namespace

VideoThumbnail VideoThumbnailer::extract(const QString& filePath, int edgePx) {
    VideoThumbnail out;
    {
        wic::ComCallGuard guard;   // MTA 主路径(设计 §2-T1 权威结论)
        if (guard.usable()) out = extractOnce(filePath, edgePx);
    }
    // 封送类失败:个别缺封送注册的第三方处理器 MTA 下拒答——单次临时
    // STA 线程重试(一审 M1 兜底;非封送类失败直接走降级分类)。
    if (!out.thumbnailOk && isMarshalingFailure(out.hresult)) {
        VideoThumbnail retry;
        std::thread staWorker([&]() {
            const HRESULT hr =
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
                retry = extractOnce(filePath, edgePx);
                if (SUCCEEDED(hr)) CoUninitialize();
            }
        });
        staWorker.join();
        if (retry.thumbnailOk || retry.meta.valid) out = retry;
    }
    return out;
}

#else   // !Q_OS_WIN — stub:恒失败(浏览管线走占位降级)

VideoThumbnail VideoThumbnailer::extract(const QString&, int) { return {}; }

#endif  // Q_OS_WIN

}  // namespace janus::core
