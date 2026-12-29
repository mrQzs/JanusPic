#include "janus/core/VideoThumbnailer.h"

#include "janus/core/CorePlatformRegistry.h"

#include <QStringList>

#include <algorithm>
#include <cmath>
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
    return fmt == QImage::Format_ARGB32
        ? VideoThumbnailer::normalizeDibAlpha(std::move(img))
        : img;
}

}  // namespace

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
    switch (static_cast<uint32_t>(hresult)) {
    case 0x8004B200U:   // WTS_E_FAILEDEXTRACTION(fake.mp4 实测)
    case 0x80004001U:   // E_NOTIMPL
    case 0x80070032U:   // HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)
    case static_cast<uint32_t>(-3):  // POSIX/macOS: 无有效视频轨道或容器不可解析
    case static_cast<uint32_t>(-4):  // POSIX/macOS: 视频帧解码终态失败
        return true;
    default:
        return false;
    }
}

VideoThumbnail VideoThumbnailer::mergeStaRetry(const VideoThumbnail& primary,
                                               const VideoThumbnail& retry) {
    VideoThumbnail out = primary;
    if (retry.thumbnailOk) {
        out.frame       = retry.frame;
        out.thumbnailOk = true;
        out.hresult     = retry.hresult;
    } else {
        out.staExhausted = true;
        if (retry.hresult != 0) out.hresult = retry.hresult;
    }
    if (!out.meta.valid && retry.meta.valid) out.meta = retry.meta;
    return out;
}

QImage VideoThumbnailer::normalizeDibAlpha(QImage image) {
    if (image.isNull()) return image;
    if (image.format() != QImage::Format_ARGB32)
        image = image.convertToFormat(QImage::Format_ARGB32);
    const int w = image.width(), h = image.height();
    bool anyAlpha = false;
    for (int y = 0; y < h && !anyAlpha; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < w; ++x)
            if (qAlpha(line[x]) != 0) { anyAlpha = true; break; }
    }
    if (!anyAlpha) {
        for (int y = 0; y < h; ++y) {
            QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(y));
            for (int x = 0; x < w; ++x) line[x] |= 0xFF000000u;
        }
        return image;
    }
    return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

VideoThumbnail VideoThumbnailer::extract(const QString& filePath, int edgePx) {
    const auto provider = CorePlatformRegistry::videoThumbnailProvider();
    if (!provider || filePath.isEmpty()) return {};

    const QByteArray utf8 = filePath.toUtf8();
    const janus::spi::VideoProbeResult res = provider->probeVideo(
        std::string_view(utf8.constData(), size_t(utf8.size())), edgePx);

    VideoThumbnail out;
    out.hresult = res.errorCode;
    out.staExhausted = res.staExhausted;
    out.frame = imageFromPixelBuffer(res.frame);
    out.thumbnailOk = !out.frame.isNull();

    out.meta.valid = res.metadataValid;
    out.meta.durationMs = res.durationMs;
    if (res.width > 0 && res.height > 0) {
        out.meta.dimensions = QSize(res.width, res.height);
    }
    if (res.frameRate > 0.0) {
        out.meta.frameRateMilli = static_cast<int>(std::llround(res.frameRate * 1000.0));
    }
    out.meta.bitrateBps = res.bitrateBps;
    return out;
}

}  // namespace janus::core
