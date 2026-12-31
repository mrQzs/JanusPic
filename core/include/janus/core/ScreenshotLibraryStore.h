#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace janus::base { class IConfigStore; }

namespace janus::core {

enum class ScreenshotSyncState : int {
    LocalOnly = 0,
    PendingUpload = 1,
    Uploading = 2,
    Synced = 3,
    Error = 4,
};

struct ScreenshotRecord {
    qint64  id = 0;
    qint64  createdAt = 0;        // UTC epoch milliseconds
    int     width = 0;
    int     height = 0;
    bool    hasAlpha = false;
    QString format;               // "JXL" or "PNG"
    qint64  fileSize = 0;
    QString sha256;
    QString origPath;
    QString thumbPath;
    QString sourceApp;
    QString windowTitle;
    QString ocrText;
    QString tags;
    bool    isPinned = false;
    QString annotationJson;
    int     syncState = static_cast<int>(ScreenshotSyncState::LocalOnly);
};

struct ScreenshotQueryFilter {
    QString queryText;            // Full-text / substring match on ocr_text, window_title, source_app, tags
    QString sourceApp;            // Exact filter when non-empty
    QString formatUpper;          // "JXL" / "PNG" when non-empty
    bool    pinnedOnly = false;
    bool    pinnedFirst = true;
    qint64  createdAfterMs = 0;   // 0 = unbounded
    qint64  createdBeforeMs = 0;  // 0 = unbounded
    int     limit = 0;            // 0 = no limit
};

struct ScreenshotStorageSummary {
    int    totalCount = 0;
    int    pinnedCount = 0;
    int    jxlCount = 0;
    int    pngCount = 0;
    qint64 totalOrigBytes = 0;
    qint64 totalThumbBytes = 0;
};

struct ScreenshotRetentionPolicy {
    int    maxAgeDays = 0;        // <= 0 disables age limit
    qint64 maxTotalBytes = 0;     // <= 0 disables space cap
};

struct ScreenshotCleanupResult {
    int    removedCount = 0;
    qint64 freedBytes = 0;
};

// SQLite + FTS5 catalog for the dedicated "Screenshots Library" (WAL mode).
// Thread-safe pattern matching LibraryIndexStore: each instance uses its own
// unique QSqlDatabase connection name against the shared database file.
class JANUS_CORE_API ScreenshotLibraryStore {
public:
    static QString defaultLibraryRootDir(const janus::base::IConfigStore* config = nullptr);
    static QString defaultDatabasePath(const QString& libraryRootDir);
    static QString normalizePath(const QString& path);

    explicit ScreenshotLibraryStore(const QString& dbPath);
    ~ScreenshotLibraryStore();

    ScreenshotLibraryStore(const ScreenshotLibraryStore&) = delete;
    ScreenshotLibraryStore& operator=(const ScreenshotLibraryStore&) = delete;

    bool open(QString* errorOut = nullptr);
    void close();

    bool    isOpen() const noexcept { return m_open; }
    bool    isCorrupt() const noexcept { return m_corrupt; }
    bool    hasFts5() const noexcept { return m_hasFts5; }
    QString databasePath() const { return m_dbPath; }

    bool checkIntegrity(QString* errorOut = nullptr) const;
    // Rebuilds a corrupted or fresh SQLite index by scanning existing .jxl / .png
    // files inside archiveRootDir (preserving non-corrupt disk captures).
    bool rebuildFromArchiveDir(const QString& archiveRootDir,
                               int* recoveredCountOut = nullptr,
                               QString* errorOut = nullptr);

    qint64 insertRecord(ScreenshotRecord& record, QString* errorOut = nullptr);
    bool   updateOcrText(qint64 id, const QString& ocrText, QString* errorOut = nullptr);
    bool   updateAnnotation(qint64 id,
                            const QString& annotationJson,
                            const QString& newThumbPath = {},
                            QString* errorOut = nullptr);
    bool   setPinned(qint64 id, bool pinned, QString* errorOut = nullptr);
    bool   setTags(qint64 id, const QString& tags, QString* errorOut = nullptr);
    bool   setSyncState(qint64 id, int syncState, QString* errorOut = nullptr);
    bool   compareAndSetSyncState(qint64 id,
                                  int expectedSyncState,
                                  int newSyncState,
                                  QString* errorOut = nullptr);
    int    resetSyncStateWhere(int fromSyncState, int toSyncState, QString* errorOut = nullptr);

    std::optional<ScreenshotRecord> recordById(qint64 id, QString* errorOut = nullptr) const;
    std::optional<ScreenshotRecord> recordByOrigPath(const QString& origPath,
                                                     QString* errorOut = nullptr) const;
    std::optional<ScreenshotRecord> recordByOrigStem(const QString& origStem,
                                                     QString* errorOut = nullptr) const;
    std::optional<ScreenshotRecord> recordBySha256(const QString& sha256,
                                                   QString* errorOut = nullptr) const;
    QVector<ScreenshotRecord>       recordsBySyncStates(const QVector<int>& syncStates,
                                                        int limit = 0,
                                                        QString* errorOut = nullptr) const;

    QVector<ScreenshotRecord> queryRecords(const ScreenshotQueryFilter& filter = {},
                                           QString* errorOut = nullptr) const;
    QStringList               distinctSourceApps(QString* errorOut = nullptr) const;
    ScreenshotStorageSummary  storageSummary(QString* errorOut = nullptr,
                                             bool statThumbFiles = true) const;

    // Removes records from SQLite (and FTS5), optionally deleting orig_path and thumb_path from disk.
    int deleteRecords(const QVector<qint64>& ids,
                      bool removeDiskFiles = true,
                      QString* errorOut = nullptr);

    // Enforces age and total-bytes retention policies on non-pinned screenshots (is_pinned == 0),
    // strictly exempting is_pinned == 1 items and the activeOpenOrigPath if currently open in viewer.
    ScreenshotCleanupResult enforceRetentionPolicy(
        const ScreenshotRetentionPolicy& policy,
        const QString& activeOpenOrigPath = {},
        QString* errorOut = nullptr);

private:
    bool ensureSchema(QString* errorOut);
    bool syncFtsRow(qint64 id,
                    const QString& windowTitle,
                    const QString& sourceApp,
                    const QString& ocrText,
                    const QString& tags,
                    QString* errorOut);
    bool deleteFtsRow(qint64 id, QString* errorOut);

    QString m_dbPath;
    QString m_connection;
    bool    m_open = false;
    bool    m_corrupt = false;
    bool    m_hasFts5 = false;
};

}  // namespace janus::core
