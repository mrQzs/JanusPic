#include "janus/core/IScreenshotCloudSyncProvider.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace janus::core {

namespace {

bool isCancelled(const std::atomic_bool* cancel) noexcept {
    return cancel && cancel->load(std::memory_order_acquire);
}

bool isValidSha256Hex(const QString& hex) {
    if (hex.size() != 64)
        return false;
    static const QRegularExpression kHexRx(QStringLiteral("^[0-9a-fA-F]{64}$"));
    return kHexRx.match(hex).hasMatch();
}

QString computeFileSha256Hex(const QString& filePath, QString* errorOut) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Cannot open screenshot file for SHA-256 hashing: ") + filePath;
        return {};
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&file)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed reading screenshot file for SHA-256 hashing: ") + filePath;
        return {};
    }
    return QString::fromLatin1(hasher.result().toHex()).toLower();
}

}  // namespace

QString LocalOnlyScreenshotCloudSyncProvider::providerId() const {
    return QStringLiteral("local-only");
}

bool LocalOnlyScreenshotCloudSyncProvider::isRemoteSyncEnabled() const noexcept {
    return false;
}

CloudDedupeCheckResult LocalOnlyScreenshotCloudSyncProvider::checkExistsBySha256(
    const QString& /*sha256Hex*/,
    const std::atomic_bool* /*cancel*/) {
    CloudDedupeCheckResult res;
    res.ok = false;
    res.error = QStringLiteral("Cloud sync is disabled (LocalOnly provider).");
    return res;
}

CloudUploadResult LocalOnlyScreenshotCloudSyncProvider::uploadBundle(
    const ScreenshotCloudSyncBundle& /*bundle*/,
    bool /*skipOriginalBlobUpload*/,
    const std::atomic_bool* /*cancel*/) {
    CloudUploadResult res;
    res.ok = false;
    res.error = QStringLiteral("Cloud sync is disabled (LocalOnly provider).");
    return res;
}

ScreenshotCloudSyncCoordinator::ScreenshotCloudSyncCoordinator(
    QString databasePath,
    std::shared_ptr<IScreenshotCloudSyncProvider> provider)
    : m_databasePath(ScreenshotLibraryStore::normalizePath(databasePath)),
      m_provider(provider ? std::move(provider)
                          : std::make_shared<LocalOnlyScreenshotCloudSyncProvider>()) {}

ScreenshotCloudSyncCoordinator::~ScreenshotCloudSyncCoordinator() = default;

void ScreenshotCloudSyncCoordinator::setDatabasePath(const QString& databasePath) {
    m_databasePath = ScreenshotLibraryStore::normalizePath(databasePath);
}

void ScreenshotCloudSyncCoordinator::setProvider(
    std::shared_ptr<IScreenshotCloudSyncProvider> provider) {
    m_provider = provider
        ? std::move(provider)
        : std::make_shared<LocalOnlyScreenshotCloudSyncProvider>();
}

bool ScreenshotCloudSyncCoordinator::isRemoteSyncEnabled() const noexcept {
    return m_provider && m_provider->isRemoteSyncEnabled();
}

QByteArray ScreenshotCloudSyncCoordinator::serializeRecordMetadataJson(
    const ScreenshotRecord& record) {
    QJsonObject obj;
    obj.insert(QStringLiteral("schemaVersion"), 1);
    obj.insert(QStringLiteral("id"), record.id);
    obj.insert(QStringLiteral("createdAt"), record.createdAt);
    obj.insert(QStringLiteral("width"), record.width);
    obj.insert(QStringLiteral("height"), record.height);
    obj.insert(QStringLiteral("hasAlpha"), record.hasAlpha);
    obj.insert(QStringLiteral("format"), record.format);
    obj.insert(QStringLiteral("fileSize"), record.fileSize);
    obj.insert(QStringLiteral("sha256"), record.sha256.trimmed().toLower());
    obj.insert(QStringLiteral("sourceApp"), record.sourceApp);
    obj.insert(QStringLiteral("windowTitle"), record.windowTitle);
    obj.insert(QStringLiteral("ocrText"), record.ocrText);
    obj.insert(QStringLiteral("tags"), record.tags);
    obj.insert(QStringLiteral("isPinned"), record.isPinned);
    obj.insert(QStringLiteral("annotationJson"), record.annotationJson);
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

bool ScreenshotCloudSyncCoordinator::enqueueRecord(qint64 recordId,
                                                   bool forceEvenIfSynced,
                                                   QString* errorOut) {
    if (recordId <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid screenshot record id.");
        return false;
    }
    if (!isRemoteSyncEnabled())
        return false;

    ScreenshotLibraryStore store(m_databasePath);
    if (!store.open(errorOut))
        return false;

    const auto rec = store.recordById(recordId, errorOut);
    if (!rec.has_value()) {
        if (errorOut && errorOut->isEmpty())
            *errorOut = QStringLiteral("Screenshot record not found.");
        return false;
    }

    const auto curState = static_cast<ScreenshotSyncState>(rec->syncState);
    if (curState == ScreenshotSyncState::Synced && !forceEvenIfSynced)
        return true;
    if (curState == ScreenshotSyncState::Uploading)
        return true;

    return store.setSyncState(
        recordId, static_cast<int>(ScreenshotSyncState::PendingUpload), errorOut);
}

int ScreenshotCloudSyncCoordinator::recoverStaleUploadingStates(QString* errorOut) {
    if (m_databasePath.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Screenshot database path is empty.");
        return -1;
    }
    ScreenshotLibraryStore store(m_databasePath);
    if (!store.open(errorOut))
        return -1;

    return store.resetSyncStateWhere(
        static_cast<int>(ScreenshotSyncState::Uploading),
        static_cast<int>(ScreenshotSyncState::PendingUpload),
        errorOut);
}

ScreenshotSyncRecordOutcome ScreenshotCloudSyncCoordinator::syncRecord(
    qint64 recordId,
    const std::atomic_bool* cancel) {
    ScreenshotSyncRecordOutcome out;
    out.recordId = recordId;

    if (recordId <= 0 || m_databasePath.isEmpty()) {
        out.finalState = ScreenshotSyncState::Error;
        out.error = QStringLiteral("Invalid screenshot record id or database path.");
        return out;
    }

    ScreenshotLibraryStore store(m_databasePath);
    QString dbErr;
    if (!store.open(&dbErr)) {
        out.finalState = ScreenshotSyncState::Error;
        out.error = dbErr;
        return out;
    }

    const auto recOpt = store.recordById(recordId, &dbErr);
    if (!recOpt.has_value()) {
        out.finalState = ScreenshotSyncState::Error;
        out.error = dbErr.isEmpty() ? QStringLiteral("Screenshot record does not exist.") : dbErr;
        return out;
    }
    ScreenshotRecord rec = *recOpt;

    if (!isRemoteSyncEnabled()) {
        out.ok = true;
        out.finalState = static_cast<ScreenshotSyncState>(rec.syncState);
        return out;
    }

    if (isCancelled(cancel)) {
        out.cancelled = true;
        out.finalState = static_cast<ScreenshotSyncState>(rec.syncState);
        return out;
    }

    // Validate original archive file on disk before transitioning to Uploading.
    const QFileInfo origInfo(rec.origPath);
    if (rec.origPath.trimmed().isEmpty() || !origInfo.exists() || !origInfo.isFile()) {
        out.finalState = ScreenshotSyncState::Error;
        out.error = QStringLiteral("Original screenshot archive file is missing on disk.");
        store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::Error));
        return out;
    }

    QString sha256 = rec.sha256.trimmed().toLower();
    if (!isValidSha256Hex(sha256)) {
        QString hashErr;
        sha256 = computeFileSha256Hex(rec.origPath, &hashErr);
        if (!isValidSha256Hex(sha256)) {
            out.finalState = ScreenshotSyncState::Error;
            out.error = hashErr.isEmpty() ? QStringLiteral("Invalid SHA-256 digest.") : hashErr;
            store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::Error));
            return out;
        }
        rec.sha256 = sha256;
    }

    if (!store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::Uploading), &dbErr)) {
        out.finalState = ScreenshotSyncState::Error;
        out.error = dbErr;
        return out;
    }

    const CloudDedupeCheckResult dedupeRes = m_provider->checkExistsBySha256(sha256, cancel);
    if (isCancelled(cancel)) {
        store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::PendingUpload));
        out.cancelled = true;
        out.finalState = ScreenshotSyncState::PendingUpload;
        return out;
    }
    if (!dedupeRes.ok) {
        store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::Error));
        out.finalState = ScreenshotSyncState::Error;
        out.error = dedupeRes.error.isEmpty()
            ? QStringLiteral("Cloud SHA-256 deduplication check failed.")
            : dedupeRes.error;
        return out;
    }

    ScreenshotCloudSyncBundle bundle;
    bundle.recordId     = rec.id;
    bundle.sha256Hex    = sha256;
    bundle.format       = rec.format;
    bundle.origPath     = rec.origPath;
    bundle.thumbPath    = (!rec.thumbPath.trimmed().isEmpty() && QFileInfo::exists(rec.thumbPath))
        ? rec.thumbPath
        : QString{};
    bundle.metadataJson = serializeRecordMetadataJson(rec);

    const bool skipBlob = dedupeRes.alreadyExistsRemotely;
    const CloudUploadResult uploadRes = m_provider->uploadBundle(bundle, skipBlob, cancel);
    if (isCancelled(cancel)) {
        store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::PendingUpload));
        out.cancelled = true;
        out.finalState = ScreenshotSyncState::PendingUpload;
        return out;
    }
    if (!uploadRes.ok) {
        store.setSyncState(recordId, static_cast<int>(ScreenshotSyncState::Error));
        out.finalState = ScreenshotSyncState::Error;
        out.error = uploadRes.error.isEmpty()
            ? QStringLiteral("Cloud bundle upload failed.")
            : uploadRes.error;
        return out;
    }

    ScreenshotSyncState settledState = ScreenshotSyncState::Synced;
    if (!store.compareAndSetSyncState(recordId,
                                      static_cast<int>(ScreenshotSyncState::Uploading),
                                      static_cast<int>(ScreenshotSyncState::Synced),
                                      &dbErr)) {
        const auto afterOpt = store.recordById(recordId, &dbErr);
        if (!afterOpt.has_value()) {
            out.finalState = ScreenshotSyncState::Error;
            out.error = dbErr.isEmpty()
                ? QStringLiteral("Screenshot record removed during upload.")
                : dbErr;
            return out;
        }
        const auto liveState = static_cast<ScreenshotSyncState>(afterOpt->syncState);
        if (liveState != ScreenshotSyncState::PendingUpload
            && liveState != ScreenshotSyncState::Synced) {
            out.finalState = ScreenshotSyncState::Error;
            out.error = dbErr.isEmpty()
                ? QStringLiteral("Unexpected sync state transition during upload.")
                : dbErr;
            return out;
        }
        // A concurrent metadata/annotation edit dirty-marked the row back to PendingUpload (1);
        // keep PendingUpload intact so the next batch pushes the fresh metadata + thumbnail.
        settledState = liveState;
    }

    out.ok               = true;
    out.deduplicatedBlob = skipBlob || uploadRes.deduplicatedBlob;
    out.finalState       = settledState;
    out.remoteObjectId   = !uploadRes.remoteObjectId.isEmpty()
        ? uploadRes.remoteObjectId
        : dedupeRes.remoteObjectId;
    return out;
}

ScreenshotSyncBatchSummary ScreenshotCloudSyncCoordinator::syncPendingBatch(
    int maxItems,
    bool retryErrors,
    const std::atomic_bool* cancel) {
    ScreenshotSyncBatchSummary summary;
    if (!isRemoteSyncEnabled() || m_databasePath.isEmpty())
        return summary;

    const int recovered = recoverStaleUploadingStates();
    if (recovered > 0)
        summary.recoveredStale = recovered;

    ScreenshotLibraryStore store(m_databasePath);
    if (!store.open())
        return summary;

    QVector<int> states{static_cast<int>(ScreenshotSyncState::PendingUpload)};
    if (retryErrors)
        states.push_back(static_cast<int>(ScreenshotSyncState::Error));

    const int clampedMax = std::max(0, maxItems);
    const QVector<ScreenshotRecord> pending = store.recordsBySyncStates(states, clampedMax);
    store.close();

    summary.outcomes.reserve(pending.size());
    for (const ScreenshotRecord& rec : pending) {
        if (isCancelled(cancel)) {
            summary.cancelled = true;
            break;
        }
        ++summary.attemptedCount;
        ScreenshotSyncRecordOutcome res = syncRecord(rec.id, cancel);
        if (res.cancelled) {
            summary.cancelled = true;
            summary.outcomes.push_back(std::move(res));
            break;
        }
        if (res.ok) {
            ++summary.syncedCount;
            if (res.deduplicatedBlob)
                ++summary.deduplicatedCount;
        } else {
            ++summary.failedCount;
        }
        summary.outcomes.push_back(std::move(res));
    }
    return summary;
}

}  // namespace janus::core
