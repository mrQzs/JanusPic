#pragma once

#include "janus/core/janus_core_export.h"

#include <QMutex>
#include <QPair>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <optional>

namespace janus::core {

struct LibraryRoot {
    qint64  id = 0;
    QString path;
    QString label;
    qint64  addedAt = 0;
    qint64  lastScanAt = 0;
    int     fileCount = 0;
    bool    online = false;
};

struct IndexedFileRecord {
    qint64  id = 0;
    qint64  rootId = 0;
    QString relPath;
    QString absPath;
    QString fileName;
    QString ext;
    qint64  fileSize = 0;
    qint64  mtimeMs = 0;
    int     rating = 0;
    int     verdict = 0;   // 0=None, 1=Adopt, 2=Reject
    QString title;
    QString description;
};

// Thread-safe pause/resume/cancel control shared between UI and background scan worker.
struct LibraryScanControl {
    std::atomic_bool paused{false};
    std::atomic_bool cancelled{false};
    QMutex           mutex;
    QWaitCondition   cond;

    void pause() {
        QMutexLocker lock(&mutex);
        paused.store(true, std::memory_order_release);
    }

    void resume() {
        QMutexLocker lock(&mutex);
        paused.store(false, std::memory_order_release);
        cond.wakeAll();
    }

    void cancel() {
        QMutexLocker lock(&mutex);
        cancelled.store(true, std::memory_order_release);
        paused.store(false, std::memory_order_release);
        cond.wakeAll();
    }

    bool isPaused() const { return paused.load(std::memory_order_acquire); }
    bool isCancelled() const { return cancelled.load(std::memory_order_acquire); }

    void waitIfPaused() {
        if (!paused.load(std::memory_order_acquire)
            || cancelled.load(std::memory_order_acquire))
            return;
        QMutexLocker lock(&mutex);
        while (paused.load(std::memory_order_acquire)
               && !cancelled.load(std::memory_order_acquire)) {
            cond.wait(&mutex);
        }
    }
};

struct LibraryScanProgress {
    qint64 rootId = 0;
    int    scanned = 0;
    int    added = 0;
    int    updated = 0;
    int    skipped = 0;
    int    removed = 0;
    bool   paused = false;
};

struct LibraryScanResult {
    enum class Status { Ok, Cancelled, Offline, RootNotFound, DbError };

    Status  status = Status::Ok;
    qint64  rootId = 0;
    int     scanned = 0;
    int     added = 0;
    int     updated = 0;
    int     skipped = 0;
    int     removed = 0;
    QString error;
};

struct KeywordNode {
    qint64  id = 0;
    qint64  parentId = 0;   // 0 = root keyword
    QString name;
    QString fullPath;       // "Parent|Child"
    int     directFileCount = 0;
};

struct JANUS_CORE_API LibraryFilter {
    int             minRating = 0;     // 0 = any, 1..5
    int             verdict = -1;      // -1 = any, 0 = none, 1 = adopt, 2 = reject
    QVector<qint64> keywordIds;        // AND semantics; each matches keyword + descendants
    QString         extUpper;          // "", "RAW", or specific upper ext e.g. "PNG"
    QString         queryText;         // matches file_name / title / description
    qint64          rootId = 0;        // 0 = all roots

    bool isEmpty() const;
    QByteArray toJson() const;
    static std::optional<LibraryFilter> fromJson(const QByteArray& json,
                                                 QString* errorOut = nullptr);
};

struct SavedView {
    qint64        id = 0;
    QString       name;
    LibraryFilter filter;
    qint64        createdAt = 0;
};

// SQLite-backed library catalog (WAL mode).
// Each instance owns a unique QSqlDatabase connection name; background threads
// should instantiate their own LibraryIndexStore against the same databasePath().
class JANUS_CORE_API LibraryIndexStore {
public:
    static QString defaultDatabasePath(const QString& overridePath = {});
    static QString normalizeDirPath(const QString& path);
    static QString normalizeFilePath(const QString& path);

    explicit LibraryIndexStore(const QString& dbPath);
    ~LibraryIndexStore();

    LibraryIndexStore(const LibraryIndexStore&) = delete;
    LibraryIndexStore& operator=(const LibraryIndexStore&) = delete;

    bool open(QString* errorOut = nullptr);
    void close();

    bool    isOpen() const { return m_open; }
    bool    isCorrupt() const { return m_corrupt; }
    QString databasePath() const { return m_dbPath; }

    bool checkIntegrity(QString* errorOut = nullptr) const;
    // Recreates a clean SQLite database after corruption or user-triggered rebuild,
    // optionally re-registering known (path, label) roots.
    bool rebuild(const QVector<QPair<QString, QString>>& preserveRoots = {},
                 QString* errorOut = nullptr);

    // ---- B5-T1: Library locations & incremental indexing ----
    qint64 addRoot(const QString& path, const QString& label = {},
                   QString* errorOut = nullptr);
    bool   removeRoot(qint64 rootId, QString* errorOut = nullptr);
    bool   relocateRoot(qint64 rootId, const QString& newPath,
                        QString* errorOut = nullptr);

    QVector<LibraryRoot>       roots() const;
    std::optional<LibraryRoot> rootById(qint64 rootId) const;

    QVector<IndexedFileRecord>       filesInRoot(qint64 rootId) const;
    std::optional<IndexedFileRecord> fileByPath(const QString& absPath) const;
    int                              totalIndexedFiles() const;

    LibraryScanResult scanRoot(
        qint64 rootId,
        const QSet<QString>& supportedExtsUpper,
        LibraryScanControl* control = nullptr,
        const std::function<void(const LibraryScanProgress&)>& onProgress = nullptr);

    // ---- B5-T2: Hierarchical keywords, batch tagging, combined filter & saved views ----
    qint64 createKeyword(const QString& name, qint64 parentId = 0,
                         QString* errorOut = nullptr);
    qint64 ensureKeywordPath(const QString& hierarchicalPath,
                             QString* errorOut = nullptr);
    bool   renameKeyword(qint64 keywordId, const QString& newName,
                         QString* errorOut = nullptr);
    bool   mergeKeyword(qint64 sourceId, qint64 targetId,
                        QString* errorOut = nullptr);
    bool   deleteKeyword(qint64 keywordId, QString* errorOut = nullptr);
    QVector<KeywordNode> keywords() const;
    QVector<qint64>      descendantKeywordIds(qint64 keywordId) const;

    qint64 ensureFileIndexed(const QString& absPath, QString* errorOut = nullptr);
    int    addKeywordsToFiles(const QStringList& absPaths,
                              const QVector<qint64>& keywordIds,
                              QString* errorOut = nullptr);
    int    removeKeywordsFromFiles(const QStringList& absPaths,
                                   const QVector<qint64>& keywordIds,
                                   QString* errorOut = nullptr);
    QVector<KeywordNode> keywordsForFile(const QString& absPath) const;

    bool setFileMetadata(const QString& absPath,
                         int rating,
                         int verdict,
                         const QString& title,
                         const QString& description,
                         QString* errorOut = nullptr);
    bool setFileRating(const QString& absPath, int rating, QString* errorOut = nullptr);
    bool setFileVerdict(const QString& absPath, int verdict, QString* errorOut = nullptr);

    QVector<IndexedFileRecord> queryFiles(const LibraryFilter& filter,
                                          QString* errorOut = nullptr) const;

    qint64             saveView(const QString& name, const LibraryFilter& filter,
                                QString* errorOut = nullptr);
    QVector<SavedView> savedViews(QString* errorOut = nullptr) const;
    bool               deleteSavedView(qint64 viewId, QString* errorOut = nullptr);

private:
    bool ensureSchema(QString* errorOut);
    bool pathsOverlap(const QString& normA, const QString& normB) const;
    bool isKeywordDescendant(qint64 candidateId, qint64 ancestorId) const;
    bool mergeKeywordInTx(qint64 sourceId, qint64 targetId, QString* errorOut);

    QString m_dbPath;
    QString m_connection;
    bool    m_open = false;
    bool    m_corrupt = false;
};

}  // namespace janus::core
