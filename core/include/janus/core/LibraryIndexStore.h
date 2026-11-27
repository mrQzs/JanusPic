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

private:
    bool ensureSchema(QString* errorOut);
    bool pathsOverlap(const QString& normA, const QString& normB) const;

    QString m_dbPath;
    QString m_connection;
    bool    m_open = false;
    bool    m_corrupt = false;
};

}  // namespace janus::core
