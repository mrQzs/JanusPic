#include "janus/uikit/PngClipboardExporter.h"

#include "janus/core/JxlLosslessCodec.h"

#include <QBuffer>
#include <QByteArray>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageWriter>
#include <QSaveFile>
#include <QUrl>

#include <atomic>
#include <cstring>

namespace janus::uikit {

namespace {

std::atomic<PngClipboardExporter::AnnotationCompositorFn> g_annotationCompositor{nullptr};

bool writeExportBytesAtomically(const QString& targetPath,
                                const QByteArray& bytes,
                                QString* errorOut) {
    const QFileInfo info(targetPath);
    QDir parent = info.dir();
    if (!parent.exists() && !parent.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create export directory: ") + parent.absolutePath();
        return false;
    }
    QSaveFile save(targetPath);
    if (!save.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = save.errorString();
        return false;
    }
    if (save.write(bytes) != bytes.size() || !save.commit()) {
        save.cancelWriting();
        if (errorOut) *errorOut = save.errorString();
        return false;
    }
    return true;
}

}  // namespace

void PngClipboardExporter::setAnnotationCompositor(AnnotationCompositorFn compositor) noexcept {
    g_annotationCompositor.store(compositor, std::memory_order_release);
}

PngClipboardExporter::AnnotationCompositorFn PngClipboardExporter::annotationCompositor() noexcept {
    return g_annotationCompositor.load(std::memory_order_acquire);
}

QImage PngClipboardExporter::loadCompositedRgba(const QString& archivedOrigPath,
                                                const QString& annotationJson,
                                                QString* errorOut) {
    if (archivedOrigPath.trimmed().isEmpty() || !QFileInfo::exists(archivedOrigPath)) {
        if (errorOut) *errorOut = QStringLiteral("Source screenshot file does not exist.");
        return {};
    }

    QFile inFile(archivedOrigPath);
    if (!inFile.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = inFile.errorString();
        return {};
    }
    const QByteArray rawBytes = inFile.readAll();
    inFile.close();
    if (rawBytes.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Archived screenshot file is empty.");
        return {};
    }

    QImage decoded;
    const QString ext = QFileInfo(archivedOrigPath).suffix().toLower();
    const bool looksLikeJxl = (ext == QStringLiteral("jxl"))
        || (rawBytes.size() >= 2
            && static_cast<uint8_t>(rawBytes[0]) == 0xFFu
            && static_cast<uint8_t>(rawBytes[1]) == 0x0Au)
        || (rawBytes.size() >= 12
            && std::memcmp(rawBytes.constData(), "\x00\x00\x00\x0CJXL \x0D\x0A\x87\x0A", 12) == 0);

    if (looksLikeJxl) {
        if (janus::core::JxlLosslessCodec::decodeJxlToRgba(rawBytes, decoded, errorOut)
            != janus::core::JxlCodecStatus::Ok) {
            return {};
        }
    } else if (ext == QStringLiteral("png")) {
        if (janus::core::JxlLosslessCodec::decodePngToRgba(rawBytes, decoded, errorOut)
            != janus::core::JxlCodecStatus::Ok) {
            return {};
        }
    } else {
        if (!decoded.loadFromData(rawBytes)) {
            if (errorOut) *errorOut = QStringLiteral("Failed to decode archived screenshot.");
            return {};
        }
        decoded = janus::core::JxlLosslessCodec::normalizeToStraightRgba(decoded);
    }

    const QString trimmedAnn = annotationJson.trimmed();
    if (!trimmedAnn.isEmpty()) {
        if (const auto compositor = annotationCompositor()) {
            QImage composited = compositor(decoded, trimmedAnn);
            if (!composited.isNull())
                return janus::core::JxlLosslessCodec::normalizeToStraightRgba(composited);
        }
    }
    return decoded;
}

bool PngClipboardExporter::exportCompositedRecordToFile(const QString& archivedOrigPath,
                                                        const QString& annotationJson,
                                                        const QString& targetExportPath,
                                                        const char* formatName,
                                                        int quality,
                                                        QString* errorOut) {
    const QString trimmedAnn = annotationJson.trimmed();
    if (trimmedAnn.isEmpty() || annotationCompositor() == nullptr) {
        return janus::core::JxlLosslessCodec::exportArchivedFile(
                   archivedOrigPath, targetExportPath, formatName, quality, errorOut)
            == janus::core::JxlCodecStatus::Ok;
    }

    const QImage composited = loadCompositedRgba(archivedOrigPath, trimmedAnn, errorOut);
    if (composited.isNull())
        return false;

    const QByteArray fmt = (formatName && *formatName)
        ? QByteArray(formatName).toLower()
        : QByteArrayLiteral("png");
    if (fmt == QByteArrayLiteral("png")) {
        QByteArray pngBytes;
        if (janus::core::JxlLosslessCodec::encodeLosslessPng(composited, pngBytes, quality, errorOut)
            != janus::core::JxlCodecStatus::Ok) {
            return false;
        }
        return writeExportBytesAtomically(targetExportPath, pngBytes, errorOut);
    }

    QByteArray outBytes;
    QBuffer outBuf(&outBytes);
    if (!outBuf.open(QIODevice::WriteOnly)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to open export buffer.");
        return false;
    }
    QImageWriter writer(&outBuf, fmt);
    if (quality >= 0)
        writer.setQuality(quality);
    if (!writer.write(composited)) {
        if (errorOut) *errorOut = writer.errorString();
        return false;
    }
    return writeExportBytesAtomically(targetExportPath, outBytes, errorOut);
}

bool PngClipboardExporter::copyRgbaImageToClipboard(const QImage& image) {
    if (image.isNull() || !QGuiApplication::clipboard())
        return false;

    auto mime = std::make_unique<QMimeData>();
    // Preserve exact QImage representation so QClipboard::image() stays 100% compatible.
    mime->setImageData(image);

    QByteArray pngBytes;
    if (janus::core::JxlLosslessCodec::encodeLosslessPng(image, pngBytes, 80)
            == janus::core::JxlCodecStatus::Ok
        && !pngBytes.isEmpty()) {
        mime->setData(QStringLiteral("image/png"), pngBytes);
        mime->setData(QStringLiteral("PNG"), pngBytes);
        mime->setData(QStringLiteral("application/x-qt-windows-mime;value=\"PNG\""), pngBytes);
    }

    QGuiApplication::clipboard()->setMimeData(mime.release());
    return true;
}

QString PngClipboardExporter::dragStagingDirectory() {
    return QDir::cleanPath(QDir::tempPath() + QStringLiteral("/JanusPic/screenshot-drag"));
}

int PngClipboardExporter::cleanupExpiredDragStagingFiles(int maxAgeDays) {
    if (maxAgeDays <= 0)
        return 0;
    QDir dir(dragStagingDirectory());
    if (!dir.exists())
        return 0;

    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addDays(-maxAgeDays);
    int removed = 0;
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo& fi : entries) {
        if (fi.lastModified().isValid() && fi.lastModified().toUTC() < cutoff) {
            if (QFile::remove(fi.absoluteFilePath()))
                ++removed;
        }
    }
    return removed;
}

QString PngClipboardExporter::materializePngForExternalDrag(const QString& archivedOrigPath,
                                                            const QString& sha256Hex,
                                                            QString* errorOut) {
    return materializePngForExternalDrag(archivedOrigPath, sha256Hex, QString{}, errorOut);
}

QString PngClipboardExporter::materializePngForExternalDrag(const QString& archivedOrigPath,
                                                            const QString& sha256Hex,
                                                            const QString& annotationJson,
                                                            QString* errorOut) {
    if (archivedOrigPath.trimmed().isEmpty() || !QFileInfo::exists(archivedOrigPath)) {
        if (errorOut) *errorOut = QStringLiteral("Source screenshot file does not exist.");
        return {};
    }

    const QString trimmedAnn = annotationJson.trimmed();
    const bool hasActiveCompositor = !trimmedAnn.isEmpty() && (annotationCompositor() != nullptr);

    const QFileInfo srcInfo(archivedOrigPath);
    if (!hasActiveCompositor
        && srcInfo.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) == 0) {
        return QDir::cleanPath(srcInfo.absoluteFilePath());
    }

    cleanupExpiredDragStagingFiles(7);

    QDir stageDir(dragStagingDirectory());
    if (!stageDir.exists() && !stageDir.mkpath(QStringLiteral("."))) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create drag staging directory.");
        return {};
    }

    QString baseSha = sha256Hex.trimmed().toLower();
    if (baseSha.isEmpty()) {
        const QByteArray pathKey = QStringLiteral("%1|%2|%3")
                                       .arg(srcInfo.absoluteFilePath())
                                       .arg(srcInfo.size())
                                       .arg(srcInfo.lastModified().toMSecsSinceEpoch())
                                       .toUtf8();
        baseSha = QString::fromLatin1(
            QCryptographicHash::hash(pathKey, QCryptographicHash::Sha256).toHex());
    }

    // F-C3: Composite cache key incorporates annotationJson so non-destructive vector edits
    // immediately bust stale pre-annotation staged PNGs even though orig_path SHA-256 is unchanged.
    const QString key = trimmedAnn.isEmpty()
        ? baseSha.left(16)
        : QString::fromLatin1(
              QCryptographicHash::hash((baseSha + QLatin1Char('|') + trimmedAnn).toUtf8(),
                                       QCryptographicHash::Sha256)
                  .toHex()
                  .left(16));

    const QString stem = srcInfo.completeBaseName().isEmpty()
        ? QStringLiteral("screenshot")
        : srcInfo.completeBaseName();
    const QString stagedPng = stageDir.absoluteFilePath(
        QStringLiteral("%1_%2.png").arg(stem, key));

    if (QFileInfo::exists(stagedPng) && QFileInfo(stagedPng).size() > 0)
        return QDir::cleanPath(stagedPng);

    if (!exportCompositedRecordToFile(
            archivedOrigPath, trimmedAnn, stagedPng, "PNG", 60, errorOut)) {
        return {};
    }
    return QDir::cleanPath(stagedPng);
}

std::unique_ptr<QMimeData> PngClipboardExporter::createExternalPngDragMimeData(
    const QStringList& archivedOrigPaths,
    const QStringList& sha256List,
    const QStringList& annotationJsonList) {
    QList<QUrl> urls;
    QString firstPngPath;

    for (qsizetype i = 0; i < archivedOrigPaths.size(); ++i) {
        const QString sha = (i < sha256List.size()) ? sha256List.at(i) : QString{};
        const QString ann = (i < annotationJsonList.size()) ? annotationJsonList.at(i) : QString{};
        const QString pngPath = materializePngForExternalDrag(archivedOrigPaths.at(i), sha, ann);
        if (pngPath.isEmpty())
            continue;
        if (firstPngPath.isEmpty())
            firstPngPath = pngPath;
        urls.push_back(QUrl::fromLocalFile(pngPath));
    }
    if (urls.isEmpty())
        return nullptr;

    auto mime = std::make_unique<QMimeData>();
    mime->setUrls(urls);
    if (urls.size() == 1 && !firstPngPath.isEmpty()) {
        QFile f(firstPngPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray pngBytes = f.readAll();
            if (!pngBytes.isEmpty()) {
                mime->setData(QStringLiteral("image/png"), pngBytes);
                QImage img;
                if (janus::core::JxlLosslessCodec::decodePngToRgba(pngBytes, img)
                    == janus::core::JxlCodecStatus::Ok) {
                    mime->setImageData(img);
                }
            }
        }
    }
    return mime;
}

}  // namespace janus::uikit
