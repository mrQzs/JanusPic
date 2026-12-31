#pragma once

#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/core/janus_core_export.h"

#include <QByteArray>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>

namespace janus::core {

struct CloudDedupeCheckResult {
    bool    ok                    = false;
    bool    alreadyExistsRemotely = false;
    QString remoteObjectId;
    QString error;
};

struct ScreenshotCloudSyncBundle {
    qint64     recordId = 0;
    QString    sha256Hex;
    QString    format;       // "JXL" or "PNG"
    QString    origPath;     // Clean original file (.jxl / .png)
    QString    thumbPath;    // Preview thumbnail (.webp / .png)
    QByteArray metadataJson; // Canonical UTF-8 JSON (schemaVersion: 1)
};

struct CloudUploadResult {
    bool    ok               = false;
    bool    deduplicatedBlob = false;
    QString remoteObjectId;
    QString error;
};

// Standard extension contract for SHA-256 content-addressed cloud space synchronization
// of the Screenshots Library (.jxl lossless original + .webp thumbnail + metadata JSON).
// Can also be registered into janus::plugin::IServiceLocator by cloud sync plugins.
class JANUS_CORE_API IScreenshotCloudSyncProvider {
public:
    static constexpr const char* kInterfaceId = "janus.core.IScreenshotCloudSyncProvider";

    virtual ~IScreenshotCloudSyncProvider() = default;

    virtual QString providerId() const = 0;
    virtual bool    isRemoteSyncEnabled() const noexcept = 0;

    virtual CloudDedupeCheckResult checkExistsBySha256(
        const QString& sha256Hex,
        const std::atomic_bool* cancel = nullptr) = 0;

    virtual CloudUploadResult uploadBundle(
        const ScreenshotCloudSyncBundle& bundle,
        bool skipOriginalBlobUpload,
        const std::atomic_bool* cancel = nullptr) = 0;
};

// Default zero-network stub bound when no cloud provider is active.
class JANUS_CORE_API LocalOnlyScreenshotCloudSyncProvider final
    : public IScreenshotCloudSyncProvider {
public:
    QString providerId() const override;
    bool    isRemoteSyncEnabled() const noexcept override;

    CloudDedupeCheckResult checkExistsBySha256(
        const QString& sha256Hex,
        const std::atomic_bool* cancel = nullptr) override;

    CloudUploadResult uploadBundle(
        const ScreenshotCloudSyncBundle& bundle,
        bool skipOriginalBlobUpload,
        const std::atomic_bool* cancel = nullptr) override;
};

struct ScreenshotSyncRecordOutcome {
    qint64              recordId         = 0;
    bool                ok               = false;
    bool                cancelled        = false;
    bool                deduplicatedBlob = false;
    ScreenshotSyncState finalState       = ScreenshotSyncState::LocalOnly;
    QString             remoteObjectId;
    QString             error;
};

struct ScreenshotSyncBatchSummary {
    int                             attemptedCount    = 0;
    int                             syncedCount       = 0;
    int                             deduplicatedCount = 0;
    int                             failedCount       = 0;
    int                             recoveredStale    = 0;
    bool                            cancelled         = false;
    QVector<ScreenshotSyncRecordOutcome> outcomes;
};

// Drives the SQLite `sync_state` state machine (LocalOnly -> PendingUpload -> Uploading -> Synced/Error)
// with SHA-256 incremental deduplication, crash-interrupted Uploading recovery, and cooperative cancel.
class JANUS_CORE_API ScreenshotCloudSyncCoordinator final {
public:
    explicit ScreenshotCloudSyncCoordinator(
        QString databasePath,
        std::shared_ptr<IScreenshotCloudSyncProvider> provider = nullptr);
    ~ScreenshotCloudSyncCoordinator();

    void setDatabasePath(const QString& databasePath);
    QString databasePath() const { return m_databasePath; }

    void setProvider(std::shared_ptr<IScreenshotCloudSyncProvider> provider);
    std::shared_ptr<IScreenshotCloudSyncProvider> provider() const noexcept { return m_provider; }
    bool isRemoteSyncEnabled() const noexcept;

    // Transitions a record to PendingUpload when remote sync is enabled.
    // When forceEvenIfSynced == true (e.g. after non-destructive annotation_json / ocr_text / tag edits),
    // re-queues an already-Synced record for incremental metadata + thumbnail sync (skipping blob upload via SHA-256).
    bool enqueueRecord(qint64 recordId,
                       bool forceEvenIfSynced = false,
                       QString* errorOut = nullptr);

    // Resets crashed-session Uploading (2) rows back to PendingUpload (1).
    int recoverStaleUploadingStates(QString* errorOut = nullptr);

    // Synchronizes one record immediately through the active provider.
    ScreenshotSyncRecordOutcome syncRecord(qint64 recordId,
                                           const std::atomic_bool* cancel = nullptr);

    // Processes PendingUpload (and optionally Error) records in FIFO chronological order.
    ScreenshotSyncBatchSummary syncPendingBatch(int maxItems = 32,
                                                bool retryErrors = false,
                                                const std::atomic_bool* cancel = nullptr);

    static QByteArray serializeRecordMetadataJson(const ScreenshotRecord& record);

private:
    QString                                       m_databasePath;
    std::shared_ptr<IScreenshotCloudSyncProvider> m_provider;
};

}  // namespace janus::core
