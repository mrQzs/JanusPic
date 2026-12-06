#include "CorePlatformBackend.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QString>
#include <QUrl>

#include <algorithm>
#include <cstring>

namespace janus::core::platform {
namespace {

QString xdgCacheRoot() {
    QString root = qEnvironmentVariable("XDG_CACHE_HOME").trimmed();
    if (root.isEmpty()) {
        root = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    }
    if (root.isEmpty()) {
        root = QDir::home().filePath(QStringLiteral(".cache"));
    }
    return root;
}

janus::spi::PixelBuffer pixelBufferFromImage(const QImage& img) {
    janus::spi::PixelBuffer out;
    if (img.isNull()) return out;
    const QImage rgba = (img.format() == QImage::Format_RGBA8888)
        ? img
        : img.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull() || rgba.width() <= 0 || rgba.height() <= 0) return out;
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

class LinuxSystemThumbnailProvider final : public janus::spi::ISystemThumbnailProvider {
public:
    janus::spi::PixelBuffer extractThumbnail(std::string_view filePath, int targetEdgePx) override {
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        if (qpath.isEmpty()) return {};
        const QFileInfo fi(qpath);
        if (!fi.exists() || !fi.isFile()) return {};

        const int extent = std::clamp(targetEdgePx > 0 ? targetEdgePx : 256, 32, 1024);
        const bool useLarge = extent > 128;
        const int specEdge = useLarge ? 256 : 128;
        const QString bucket = useLarge ? QStringLiteral("large") : QStringLiteral("normal");

        QString canonical = fi.canonicalFilePath();
        if (canonical.isEmpty()) canonical = fi.absoluteFilePath();
        const QByteArray uriBytes = QUrl::fromLocalFile(canonical).toEncoded(QUrl::FullyEncoded);
        const QString md5Hex = QString::fromLatin1(
            QCryptographicHash::hash(uriBytes, QCryptographicHash::Md5).toHex());

        const QString thumbBaseDir = QDir(xdgCacheRoot()).filePath(QStringLiteral("thumbnails"));
        const QString thumbDir = QDir(thumbBaseDir).filePath(bucket);
        const QString thumbPath = QDir(thumbDir).filePath(md5Hex + QStringLiteral(".png"));

        const qint64 mtimeSec = fi.lastModified().toSecsSinceEpoch();
        const qint64 fileSize = fi.size();

        // 1. Probe FreeDesktop XDG Thumbnail cache first.
        if (QFileInfo::exists(thumbPath)) {
            QImage cached;
            if (cached.load(thumbPath, "PNG") && !cached.isNull()) {
                bool ok = false;
                const qint64 cachedMtime = cached.text(QStringLiteral("Thumb::MTime")).toLongLong(&ok);
                if (ok && cachedMtime == mtimeSec) {
                    const QString cachedSizeStr = cached.text(QStringLiteral("Thumb::Size"));
                    bool sizeOk = true;
                    if (!cachedSizeStr.isEmpty()) {
                        bool parsed = false;
                        const qint64 cachedSize = cachedSizeStr.toLongLong(&parsed);
                        sizeOk = parsed && cachedSize == fileSize;
                    }
                    if (sizeOk) {
                        if (cached.width() > extent || cached.height() > extent) {
                            cached = cached.scaled(extent, extent, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                        }
                        return pixelBufferFromImage(cached);
                    }
                }
            }
        }

        // 2. Decode local image via QImageReader scaled to requested extent.
        QImageReader reader(canonical);
        reader.setAutoTransform(true);
        const QSize origSize = reader.size();
        const int decodeEdge = std::max(extent, specEdge);
        if (origSize.isValid() && !origSize.isEmpty()
            && (origSize.width() > decodeEdge || origSize.height() > decodeEdge)) {
            const QSize scaled = origSize.scaled(decodeEdge, decodeEdge, Qt::KeepAspectRatio);
            if (scaled.isValid() && !scaled.isEmpty()) {
                reader.setScaledSize(scaled);
            }
        }
        QImage img = reader.read();
        if (img.isNull()) return {};

        // 3. Persist into XDG thumbnail cache unless the source is already in the thumbnail cache.
        const QString cleanCanon = QDir::cleanPath(canonical);
        const QString cleanThumbBase = QDir::cleanPath(thumbBaseDir);
        if (!cleanCanon.startsWith(cleanThumbBase + QLatin1Char('/'))) {
            if (QDir().mkpath(thumbDir)) {
                QImage cacheImg = (img.width() > specEdge || img.height() > specEdge)
                    ? img.scaled(specEdge, specEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                    : img;
                cacheImg.setText(QStringLiteral("Thumb::URI"), QString::fromUtf8(uriBytes));
                cacheImg.setText(QStringLiteral("Thumb::MTime"), QString::number(mtimeSec));
                cacheImg.setText(QStringLiteral("Thumb::Size"), QString::number(fileSize));
                cacheImg.setText(QStringLiteral("Software"), QStringLiteral("JanusPic"));

                QSaveFile out(thumbPath);
                if (out.open(QIODevice::WriteOnly)) {
                    QImageWriter writer(&out, QByteArrayLiteral("png"));
                    if (writer.write(cacheImg) && out.commit()) {
                        QFile::setPermissions(
                            thumbPath,
                            QFileDevice::ReadOwner | QFileDevice::WriteOwner);
                    } else {
                        out.cancelWriting();
                    }
                }
            }
        }

        if (img.width() > extent || img.height() > extent) {
            img = img.scaled(extent, extent, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        return pixelBufferFromImage(img);
    }
};

}  // namespace

std::shared_ptr<janus::spi::ISystemThumbnailProvider> createDefaultSystemThumbnailProvider() {
    return std::make_shared<LinuxSystemThumbnailProvider>();
}

}  // namespace janus::core::platform
