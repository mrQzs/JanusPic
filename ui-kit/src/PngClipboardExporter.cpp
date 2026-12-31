#include "janus/uikit/PngClipboardExporter.h"

#include "janus/core/JxlLosslessCodec.h"
#include "janus/uikit/VectorAnnotationDoc.h"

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
#include <QMimeData>
#include <QMetaType>
#include <QRunnable>
#include <QSaveFile>
#include <QThreadPool>
#include <QUrl>
#include <QVariant>

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>

namespace janus::uikit {

namespace {

std::atomic<PngClipboardExporter::AnnotationCompositorFn> g_annotationCompositor{
    &VectorAnnotationDoc::compositeBaseWithJson};

struct LazyPngPayload {
    std::mutex              mutex;
    std::condition_variable cv;
    bool                    ready = false;
    QByteArray              pngBytes;
};

QThreadPool& clipboardEncodePool() {
    static QThreadPool s_pool;
    static std::once_flag s_once;
    std::call_once(s_once, [] {
        s_pool.setMaxThreadCount(1);
        s_pool.setExpiryTimeout(10000);
        qAddPostRoutine([] { s_pool.waitForDone(); });
    });
    return s_pool;
}

bool isPngClipboardMime(const QString& mimeType) noexcept {
    return mimeType == QLatin1String("image/png")
        || mimeType == QLatin1String("PNG")
        || mimeType == QLatin1String("application/x-qt-windows-mime;value=\"PNG\"");
}

class LazyPngClipboardMimeData final : public QMimeData {
public:
    explicit LazyPngClipboardMimeData(const QImage& image)
        : m_payload(std::make_shared<LazyPngPayload>()) {
        setImageData(image);
        auto payload = m_payload;
        QImage copyForWorker = image;
        clipboardEncodePool().start(QRunnable::create([payload, img = std::move(copyForWorker)]() mutable {
            QByteArray encoded;
            (void)janus::core::JxlLosslessCodec::encodeLosslessPng(img, encoded, 80);
            {
                std::lock_guard<std::mutex> lock(payload->mutex);
                payload->pngBytes = std::move(encoded);
                payload->ready = true;
            }
            payload->cv.notify_all();
        }));
    }

    bool hasFormat(const QString& mimeType) const override {
        if (isPngClipboardMime(mimeType))
            return true;
        return QMimeData::hasFormat(mimeType);
    }

    QStringList formats() const override {
        QStringList list = QMimeData::formats();
        const QString kPng1 = QStringLiteral("image/png");
        const QString kPng2 = QStringLiteral("PNG");
        const QString kPng3 = QStringLiteral("application/x-qt-windows-mime;value=\"PNG\"");
        if (!list.contains(kPng1)) list.push_back(kPng1);
        if (!list.contains(kPng2)) list.push_back(kPng2);
        if (!list.contains(kPng3)) list.push_back(kPng3);
        return list;
    }

protected:
    QVariant retrieveData(const QString& mimeType, QMetaType preferredType) const override {
        if (isPngClipboardMime(mimeType)) {
            std::unique_lock<std::mutex> lock(m_payload->mutex);
            m_payload->cv.wait(lock, [&] { return m_payload->ready; });
            return QVariant::fromValue(m_payload->pngBytes);
        }
        return QMimeData::retrieveData(mimeType, preferredType);
    }

private:
    std::shared_ptr<LazyPngPayload> m_payload;
};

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
    g_annotationCompositor.store(
        compositor ? compositor : &VectorAnnotationDoc::compositeBaseWithJson,
        std::memory_order_release);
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

    constexpr qint64 kLazyEncodePixelThreshold = 320LL * 240LL;
    const qint64 totalPixels = static_cast<qint64>(image.width()) * static_cast<qint64>(image.height());
    if (totalPixels > kLazyEncodePixelThreshold) {
        // Delayed PNG rendering + background worker pre-warm: yields GUI thread in < 5 ms even on
        // 1920 x 20,000 scrolling screenshots while serving bit-exact lossless PNG bytes on paste.
        auto lazyMime = std::make_unique<LazyPngClipboardMimeData>(image);
        QGuiApplication::clipboard()->setMimeData(lazyMime.release());
        return true;
    }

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

QString PngClipboardExporter::extractStagedDragOriginalStem(const QString& filePath) {
    if (filePath.trimmed().isEmpty())
        return {};
    const QFileInfo fi(filePath);
    if (fi.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0)
        return {};
    const QString cleanDir = QDir::cleanPath(fi.absolutePath());
    if (cleanDir.compare(dragStagingDirectory(), Qt::CaseInsensitive) != 0)
        return {};
    const QString base = fi.completeBaseName();
    const qsizetype underscore = base.lastIndexOf(QLatin1Char('_'));
    if (underscore <= 0 || (base.size() - underscore - 1) != 16)
        return {};
    for (qsizetype i = underscore + 1; i < base.size(); ++i) {
        const QChar ch = base.at(i);
        const bool isHex = (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                        || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
                        || (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'));
        if (!isHex)
            return {};
    }
    return base.left(underscore);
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
