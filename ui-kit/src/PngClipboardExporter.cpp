#include "janus/uikit/PngClipboardExporter.h"

#include "janus/core/JxlLosslessCodec.h"

#include <QByteArray>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QUrl>

namespace janus::uikit {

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
    if (archivedOrigPath.trimmed().isEmpty() || !QFileInfo::exists(archivedOrigPath)) {
        if (errorOut) *errorOut = QStringLiteral("Source screenshot file does not exist.");
        return {};
    }

    const QFileInfo srcInfo(archivedOrigPath);
    if (srcInfo.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) == 0) {
        return QDir::cleanPath(srcInfo.absoluteFilePath());
    }

    cleanupExpiredDragStagingFiles(7);

    QDir stageDir(dragStagingDirectory());
    if (!stageDir.exists() && !stageDir.mkpath(QStringLiteral("."))) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create drag staging directory.");
        return {};
    }

    QString key = sha256Hex.trimmed().left(16).toLower();
    if (key.isEmpty()) {
        const QByteArray pathKey = QStringLiteral("%1|%2|%3")
                                       .arg(srcInfo.absoluteFilePath())
                                       .arg(srcInfo.size())
                                       .arg(srcInfo.lastModified().toMSecsSinceEpoch())
                                       .toUtf8();
        key = QString::fromLatin1(
            QCryptographicHash::hash(pathKey, QCryptographicHash::Sha256).toHex().left(16));
    }

    const QString stem = srcInfo.completeBaseName().isEmpty()
        ? QStringLiteral("screenshot")
        : srcInfo.completeBaseName();
    const QString stagedPng = stageDir.absoluteFilePath(
        QStringLiteral("%1_%2.png").arg(stem, key));

    if (QFileInfo::exists(stagedPng) && QFileInfo(stagedPng).size() > 0)
        return QDir::cleanPath(stagedPng);

    if (janus::core::JxlLosslessCodec::exportArchivedFile(
            archivedOrigPath, stagedPng, "PNG", 60, errorOut)
        != janus::core::JxlCodecStatus::Ok) {
        return {};
    }
    return QDir::cleanPath(stagedPng);
}

std::unique_ptr<QMimeData> PngClipboardExporter::createExternalPngDragMimeData(
    const QStringList& archivedOrigPaths,
    const QStringList& sha256List) {
    QList<QUrl> urls;
    QString firstPngPath;

    for (qsizetype i = 0; i < archivedOrigPaths.size(); ++i) {
        const QString sha = (i < sha256List.size()) ? sha256List.at(i) : QString{};
        const QString pngPath = materializePngForExternalDrag(archivedOrigPaths.at(i), sha);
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
