#include "janus/core/LibraryIndexStore.h"
#include "CodecFileAdapters.h"
#include "janus/base/PathSemantics.h"
#include "janus/core/ImageAttributes.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QVariant>

#include <algorithm>

namespace janus::core {

namespace {

Qt::CaseSensitivity pathSensitivityFor(const QString& path) {
    return janus::base::PathSemantics::qtCaseSensitivityAt(path);
}
// Runtime path sensitivity via PathSemantics
// (replaces compile-time kPathSensitivity).

QString nextConnectionName() {
    return QStringLiteral("janus_library_")
           + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString sqlErr(const QSqlError& err, const QString& fallback) {
    const QString text = err.text().trimmed();
    return text.isEmpty() ? fallback : text;
}

void setErr(QString* out, const QString& msg) {
    if (out) *out = msg;
}

LibraryRoot hydrateRoot(const QSqlQuery& q) {
    LibraryRoot r;
    r.id = q.value(0).toLongLong();
    r.path = q.value(1).toString();
    r.label = q.value(2).toString();
    r.addedAt = q.value(3).toLongLong();
    r.lastScanAt = q.value(4).toLongLong();
    r.fileCount = q.value(5).toInt();
    const QFileInfo fi(r.path);
    r.online = fi.exists() && fi.isDir();
    return r;
}

IndexedFileRecord hydrateIndexedFile(const QSqlQuery& q) {
    IndexedFileRecord f;
    f.id = q.value(0).toLongLong();
    f.rootId = q.value(1).toLongLong();
    f.relPath = q.value(2).toString();
    f.absPath = q.value(3).toString();
    f.fileName = q.value(4).toString();
    f.ext = q.value(5).toString();
    f.fileSize = q.value(6).toLongLong();
    f.mtimeMs = q.value(7).toLongLong();
    f.rating = q.value(8).toInt();
    f.verdict = q.value(9).toInt();
    f.title = q.value(10).toString();
    f.description = q.value(11).toString();
    return f;
}

bool sameNormalizedPath(const QString& a, const QString& b) {
    return janus::base::PathSemantics::samePath(a, b);
}

QString trimTrailingSlash(QString p) {
    while (p.size() > 1 && p.endsWith(QLatin1Char('/'))) {
        // Keep Windows drive roots like "C:/".
        if (p.size() == 3 && p.at(1) == QLatin1Char(':')) break;
        p.chop(1);
    }
    return p;
}

QString joinRootRel(const QString& normRoot, const QString& relPath) {
    if (normRoot.endsWith(QLatin1Char('/')))
        return normRoot + relPath;
    return normRoot + QLatin1Char('/') + relPath;
}

bool isSqlCorruptionError(const QSqlError& err) {
    const QString native = err.nativeErrorCode();
    // SQLITE_CORRUPT=11, SQLITE_NOTADB=26
    if (native == QLatin1String("11") || native == QLatin1String("26"))
        return true;
    const QString text = err.text().toLower();
    return text.contains(QLatin1String("malformed"))
           || text.contains(QLatin1String("not a database"))
           || text.contains(QLatin1String("file is encrypted"))
           || text.contains(QLatin1String("database disk image is malformed"));
}

struct ExistingScanMeta {
    qint64  id = 0;
    QString relPath;
    qint64  fileSize = 0;
    qint64  mtimeMs = 0;
    bool    seen = false;
};

QString scanExistingKey(const QString& rel, bool caseSensitive) {
    return caseSensitive ? rel : rel.toLower();
    //
    //
    //
    //
}

struct ScanTxBatch {
    QSqlDatabase& db;
    bool inTx = false;
    int  pendingWrites = 0;

    bool begin(LibraryScanResult& res) {
        if (inTx) return true;
        if (!db.transaction()) {
            res.status = LibraryScanResult::Status::DbError;
            res.error = sqlErr(db.lastError(), qtTrId("无法开启索引写入事务。"));
            return false;
        }
        inTx = true;
        return true;
    }

    bool commit(LibraryScanResult& res) {
        if (!inTx) return true;
        if (!db.commit()) {
            rollback();
            res.status = LibraryScanResult::Status::DbError;
            res.error = sqlErr(db.lastError(), qtTrId("提交索引写入失败。"));
            return false;
        }
        inTx = false;
        pendingWrites = 0;
        return true;
    }

    void rollback() {
        if (inTx) db.rollback();
        inTx = false;
        pendingWrites = 0;
    }
};

bool loadExistingScanSnapshot(QSqlDatabase& db, qint64 rootId, bool caseSensitive,
                              QHash<QString, ExistingScanMeta>& existing,
                              LibraryScanResult& res) {
    QSqlQuery sel(db);
    sel.prepare(QStringLiteral(
        "SELECT id, rel_path, file_size, mtime_ms FROM indexed_files WHERE root_id = ?"));
    sel.addBindValue(rootId);
    if (!sel.exec()) {
        res.status = LibraryScanResult::Status::DbError;
        res.error = sqlErr(sel.lastError(), qtTrId("读取既有索引记录失败。"));
        return false;
    }
    while (sel.next()) {
        ExistingScanMeta m;
        m.id = sel.value(0).toLongLong();
        m.relPath = sel.value(1).toString();
        m.fileSize = sel.value(2).toLongLong();
        m.mtimeMs = sel.value(3).toLongLong();
        existing.insert(scanExistingKey(m.relPath, caseSensitive), m);
    }
    return true;
}

void emitScanProgress(qint64 rootId, const LibraryScanResult& res, bool pausedNow,
                      const std::function<void(const LibraryScanProgress&)>& onProgress) {
    if (!onProgress) return;
    LibraryScanProgress p;
    p.rootId = rootId;
    p.scanned = res.scanned;
    p.added = res.added;
    p.updated = res.updated;
    p.skipped = res.skipped;
    p.removed = res.removed;
    p.paused = pausedNow;
    onProgress(p);
}

bool pollScanControl(LibraryScanControl* control, ScanTxBatch& tx, qint64 rootId,
                     LibraryScanResult& res,
                     const std::function<void(const LibraryScanProgress&)>& onProgress) {
    if (!control) return true;
    if (control->isPaused() && !control->isCancelled()) {
        if (!tx.commit(res)) return false;
        emitScanProgress(rootId, res, true, onProgress);
        control->waitIfPaused();
        if (!control->isCancelled()) emitScanProgress(rootId, res, false, onProgress);
    }
    if (control->isCancelled()) {
        if (!tx.commit(res)) return false;
        res.status = LibraryScanResult::Status::Cancelled;
        return false;
    }
    return true;
}

bool upsertScannedFile(ScanTxBatch& tx, QSqlQuery& ins, QSqlQuery& upd, qint64 rootId,
                       const QFileInfo& fi, const QString& ext, const QString& normAbs,
                       const QString& relPath, bool caseSensitive, QHash<QString, ExistingScanMeta>& existing,
                       LibraryScanResult& res) {
    const qint64 fsize = fi.size();
    const qint64 mtimeMs = fi.lastModified().toMSecsSinceEpoch();
    ++res.scanned;

    auto found = existing.find(scanExistingKey(relPath, caseSensitive));
    if (found != existing.end()) {
        found->seen = true;
        if (found->fileSize == fsize && found->mtimeMs == mtimeMs
            && found->relPath == relPath) {
            ++res.skipped;
            return true;
        }
        if (!tx.begin(res)) return false;
        upd.addBindValue(relPath);
        upd.addBindValue(normAbs);
        upd.addBindValue(fi.fileName());
        upd.addBindValue(ext);
        upd.addBindValue(fsize);
        upd.addBindValue(mtimeMs);
        upd.addBindValue(found->id);
        if (!upd.exec()) {
            tx.rollback();
            res.status = LibraryScanResult::Status::DbError;
            res.error = sqlErr(upd.lastError(), qtTrId("更新索引文件记录失败。"));
            return false;
        }
        found->relPath = relPath;
        ++res.updated;
        ++tx.pendingWrites;
        return true;
    }

    if (!tx.begin(res)) return false;
    ins.addBindValue(rootId);
    ins.addBindValue(relPath);
    ins.addBindValue(normAbs);
    ins.addBindValue(fi.fileName());
    ins.addBindValue(ext);
    ins.addBindValue(fsize);
    ins.addBindValue(mtimeMs);
    if (!ins.exec()) {
        tx.rollback();
        res.status = LibraryScanResult::Status::DbError;
        res.error = sqlErr(ins.lastError(), qtTrId("写入索引文件记录失败。"));
        return false;
    }
    ++res.added;
    ++tx.pendingWrites;
    return true;
}

bool pruneStaleAndStampRoot(ScanTxBatch& tx, qint64 rootId,
                            const QHash<QString, ExistingScanMeta>& existing,
                            LibraryScanResult& res) {
    QVector<qint64> toDelete;
    for (auto itEx = existing.cbegin(); itEx != existing.cend(); ++itEx) {
        if (!itEx.value().seen) toDelete.push_back(itEx.value().id);
    }

    if (!tx.begin(res)) return false;
    if (!toDelete.isEmpty()) {
        QSqlQuery del(tx.db);
        del.prepare(QStringLiteral("DELETE FROM indexed_files WHERE id = ?"));
        for (qint64 id : toDelete) {
            del.addBindValue(id);
            if (!del.exec()) {
                tx.rollback();
                res.status = LibraryScanResult::Status::DbError;
                res.error = sqlErr(del.lastError(), qtTrId("清理已删除文件索引失败。"));
                return false;
            }
            ++res.removed;
        }
    }

    QSqlQuery stamp(tx.db);
    stamp.prepare(QStringLiteral("UPDATE library_roots SET last_scan_at = ? WHERE id = ?"));
    stamp.addBindValue(QDateTime::currentMSecsSinceEpoch());
    stamp.addBindValue(rootId);
    if (!stamp.exec()) {
        tx.rollback();
        res.status = LibraryScanResult::Status::DbError;
        res.error = sqlErr(stamp.lastError(), qtTrId("更新图库扫描时间失败。"));
        return false;
    }

    return tx.commit(res);
}

}  // namespace

QString LibraryIndexStore::defaultDatabasePath(const QString& overridePath) {
    if (!overridePath.trimmed().isEmpty())
        return QDir::cleanPath(overridePath.trimmed());
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir::cleanPath(base + QStringLiteral("/library_index.sqlite"));
}

QString LibraryIndexStore::normalizeDirPath(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) return {};
    const QFileInfo fi(trimmed);
    const QString abs = fi.exists() ? fi.absoluteFilePath() : QDir(trimmed).absolutePath();
    return trimTrailingSlash(QDir::cleanPath(abs));
}

QString LibraryIndexStore::normalizeFilePath(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) return {};
    return QDir::cleanPath(QFileInfo(trimmed).absoluteFilePath());
}

LibraryIndexStore::LibraryIndexStore(const QString& dbPath)
    : m_dbPath(QDir::cleanPath(dbPath.trimmed())),
      m_connection(nextConnectionName()) {}

LibraryIndexStore::~LibraryIndexStore() {
    close();
}

void LibraryIndexStore::close() {
    m_open = false;
    if (m_connection.isEmpty()) return;
    if (QSqlDatabase::contains(m_connection)) {
        {
            QSqlDatabase db = QSqlDatabase::database(m_connection, false);
            if (db.isOpen()) db.close();
        }
        QSqlDatabase::removeDatabase(m_connection);
    }
}

bool LibraryIndexStore::open(QString* errorOut) {
    close();
    m_corrupt = false;
    if (m_dbPath.isEmpty()) {
        setErr(errorOut, qtTrId("图库数据库路径为空。"));
        return false;
    }

    const QFileInfo info(m_dbPath);
    if (!QDir().mkpath(info.absolutePath())) {
        setErr(errorOut, qtTrId("无法创建图库数据库目录。"));
        return false;
    }

    bool openedOk = false;
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
        db.setDatabaseName(m_dbPath);
        if (!db.open()) {
            m_corrupt = isSqlCorruptionError(db.lastError());
            setErr(errorOut, sqlErr(db.lastError(), qtTrId("无法打开图库索引数据库。")));
        } else {
            QSqlQuery q(db);
            q.exec(QStringLiteral("PRAGMA busy_timeout=5000"));
            q.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
            if (!q.exec(QStringLiteral("PRAGMA quick_check"))) {
                m_corrupt = isSqlCorruptionError(q.lastError());
                setErr(errorOut, m_corrupt
                    ? qtTrId("图库索引数据库已损坏，需要重建。")
                    : sqlErr(q.lastError(), qtTrId("无法检查图库索引数据库状态。")));
            } else if (!q.next()
                       || !detail::equalsIgnoreCase(q.value(0).toString(), QLatin1String("ok"))) {
                m_corrupt = true;
                setErr(errorOut, qtTrId("图库索引完整性校验失败，需要重建。"));
            } else {
                // Enable WAL after integrity check so opening a non-SQLite garbage file fails cleanly above.
                q.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
                openedOk = true;
            }
        }
    }
    if (!openedOk) {
        close();
        return false;
    }

    if (!ensureSchema(errorOut)) {
        close();
        return false;
    }

    m_open = true;
    return true;
}

bool LibraryIndexStore::ensureSchema(QString* errorOut) {
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    static const char* const kStatements[] = {
        "CREATE TABLE IF NOT EXISTS library_roots ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " path TEXT UNIQUE NOT NULL,"
        " label TEXT NOT NULL,"
        " added_at INTEGER NOT NULL,"
        " last_scan_at INTEGER NOT NULL DEFAULT 0)",

        "CREATE TABLE IF NOT EXISTS indexed_files ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " root_id INTEGER NOT NULL REFERENCES library_roots(id) ON DELETE CASCADE,"
        " rel_path TEXT NOT NULL,"
        " abs_path TEXT UNIQUE NOT NULL,"
        " file_name TEXT NOT NULL,"
        " ext TEXT NOT NULL,"
        " file_size INTEGER NOT NULL DEFAULT 0,"
        " mtime_ms INTEGER NOT NULL DEFAULT 0,"
        " rating INTEGER NOT NULL DEFAULT 0,"
        " verdict INTEGER NOT NULL DEFAULT 0,"
        " title TEXT NOT NULL DEFAULT '',"
        " description TEXT NOT NULL DEFAULT '',"
        " UNIQUE(root_id, rel_path))",

        "CREATE INDEX IF NOT EXISTS idx_indexed_files_root ON indexed_files(root_id)",
        "CREATE INDEX IF NOT EXISTS idx_indexed_files_ext ON indexed_files(ext)",
        "CREATE INDEX IF NOT EXISTS idx_indexed_files_rating ON indexed_files(rating)",
        // Keep nocase index unconditional so APFS/Windows queries stay fast.
        "CREATE INDEX IF NOT EXISTS idx_indexed_files_abs_nocase ON indexed_files(abs_path COLLATE NOCASE)",
        //

        "CREATE TABLE IF NOT EXISTS keywords ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " parent_id INTEGER REFERENCES keywords(id) ON DELETE CASCADE,"
        " name TEXT NOT NULL)",

        "CREATE UNIQUE INDEX IF NOT EXISTS idx_keywords_sibling"
        " ON keywords(COALESCE(parent_id, 0), name COLLATE NOCASE)",

        "CREATE TABLE IF NOT EXISTS file_keywords ("
        " file_id INTEGER NOT NULL REFERENCES indexed_files(id) ON DELETE CASCADE,"
        " keyword_id INTEGER NOT NULL REFERENCES keywords(id) ON DELETE CASCADE,"
        " PRIMARY KEY(file_id, keyword_id))",

        "CREATE INDEX IF NOT EXISTS idx_file_keywords_kw ON file_keywords(keyword_id, file_id)",

        "CREATE TABLE IF NOT EXISTS saved_views ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT UNIQUE NOT NULL,"
        " filter_json TEXT NOT NULL,"
        " created_at INTEGER NOT NULL)",
    };

    for (const char* sql : kStatements) {
        if (!q.exec(QString::fromLatin1(sql))) {
            m_corrupt = isSqlCorruptionError(q.lastError());
            setErr(errorOut, sqlErr(q.lastError(), qtTrId("初始化图库索引结构失败。")));
            return false;
        }
    }
    return true;
}

bool LibraryIndexStore::checkIntegrity(QString* errorOut) const {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA quick_check")) || !q.next()) {
        setErr(errorOut, sqlErr(q.lastError(), qtTrId("无法执行索引完整性校验。")));
        return false;
    }
    const QString result = q.value(0).toString();
    if (!detail::equalsIgnoreCase(result, QLatin1String("ok"))) {
        setErr(errorOut, result);
        return false;
    }
    return true;
}

bool LibraryIndexStore::rebuild(const QVector<QPair<QString, QString>>& preserveRoots,
                                QString* errorOut) {
    QVector<QPair<QString, QString>> savedRoots = preserveRoots;
    if (savedRoots.isEmpty() && m_open) {
        for (const LibraryRoot& r : roots())
            savedRoots.push_back({r.path, r.label});
    }

    close();
    if (m_dbPath.isEmpty()) {
        setErr(errorOut, qtTrId("图库数据库路径为空。"));
        return false;
    }

    const QStringList sideFiles = {
        m_dbPath,
        m_dbPath + QStringLiteral("-wal"),
        m_dbPath + QStringLiteral("-shm"),
        m_dbPath + QStringLiteral("-journal"),
    };
    for (const QString& f : sideFiles) {
        if (QFileInfo::exists(f) && !QFile::remove(f)) {
            setErr(errorOut, qtTrId("无法删除旧的图库索引文件，请确认无其他窗口占用。"));
            return false;
        }
    }

    if (!open(errorOut)) return false;

    for (const auto& pair : savedRoots) {
        const QString norm = normalizeDirPath(pair.first);
        if (norm.isEmpty()) continue;
        // Preserve even currently offline roots so the user can relocate them after rebuild.
        QSqlDatabase db = QSqlDatabase::database(m_connection, false);
        QSqlQuery ins(db);
        ins.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO library_roots(path, label, added_at, last_scan_at)"
            " VALUES(?, ?, ?, 0)"));
        const QString label = pair.second.trimmed().isEmpty()
            ? (QFileInfo(norm).fileName().isEmpty() ? norm : QFileInfo(norm).fileName())
            : pair.second.trimmed();
        ins.addBindValue(norm);
        ins.addBindValue(label);
        ins.addBindValue(QDateTime::currentMSecsSinceEpoch());
        ins.exec();
    }
    return true;
}

bool LibraryIndexStore::pathsOverlap(const QString& normA, const QString& normB) const {
    return janus::base::PathSemantics::isSubpathOrEqual(normA, normB)
           || janus::base::PathSemantics::isSubpathOrEqual(normB, normA);
    //
    //
    //
}

qint64 LibraryIndexStore::addRoot(const QString& path, const QString& label,
                                  QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    const QString norm = normalizeDirPath(path);
    if (norm.isEmpty()) {
        setErr(errorOut, qtTrId("图库目录路径无效。"));
        return 0;
    }
    const QFileInfo fi(norm);
    if (!fi.exists() || !fi.isDir()) {
        setErr(errorOut, qtTrId("所选图库目录不存在或不是文件夹。"));
        return 0;
    }

    for (const LibraryRoot& existing : roots()) {
        if (sameNormalizedPath(existing.path, norm)) {
            setErr(errorOut, qtTrId("该目录已在图库位置列表中。"));
            return 0;
        }
        if (pathsOverlap(existing.path, norm)) {
            setErr(errorOut, qtTrId("目录与现有图库位置「%1」重叠。").arg(existing.label));
            return 0;
        }
    }

    QString displayLabel = label.trimmed();
    if (displayLabel.isEmpty()) {
        displayLabel = QFileInfo(norm).fileName();
        if (displayLabel.isEmpty()) displayLabel = norm;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO library_roots(path, label, added_at, last_scan_at) VALUES(?, ?, ?, 0)"));
    q.addBindValue(norm);
    q.addBindValue(displayLabel);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!q.exec()) {
        setErr(errorOut, sqlErr(q.lastError(), qtTrId("添加图库位置失败。")));
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool LibraryIndexStore::removeRoot(qint64 rootId, QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    if (rootId <= 0) {
        setErr(errorOut, qtTrId("无效的图库位置编号。"));
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("DELETE FROM library_roots WHERE id = ?"));
    q.addBindValue(rootId);
    if (!q.exec()) {
        setErr(errorOut, sqlErr(q.lastError(), qtTrId("移除图库位置失败。")));
        return false;
    }
    if (q.numRowsAffected() == 0) {
        setErr(errorOut, qtTrId("未找到指定的图库位置。"));
        return false;
    }
    return true;
}

bool LibraryIndexStore::relocateRoot(qint64 rootId, const QString& newPath,
                                     QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    const auto existingOpt = rootById(rootId);
    if (!existingOpt) {
        setErr(errorOut, qtTrId("未找到指定的图库位置。"));
        return false;
    }

    const QString normNew = normalizeDirPath(newPath);
    if (normNew.isEmpty()) {
        setErr(errorOut, qtTrId("新的图库目录路径无效。"));
        return false;
    }
    const QFileInfo fi(normNew);
    if (!fi.exists() || !fi.isDir()) {
        setErr(errorOut, qtTrId("新的图库目录不存在或不是文件夹。"));
        return false;
    }

    for (const LibraryRoot& other : roots()) {
        if (other.id == rootId) continue;
        if (pathsOverlap(other.path, normNew)) {
            setErr(errorOut, qtTrId("新位置与现有图库位置「%1」重叠。").arg(other.label));
            return false;
        }
    }

    const QString oldDefaultLabel = QFileInfo(existingOpt->path).fileName();
    QString newLabel = existingOpt->label;
    if (existingOpt->label == oldDefaultLabel || existingOpt->label == existingOpt->path) {
        const QString cand = QFileInfo(normNew).fileName();
        newLabel = cand.isEmpty() ? normNew : cand;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!db.transaction()) {
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("无法启动重定位事务。")));
        return false;
    }

    QSqlQuery updRoot(db);
    updRoot.prepare(QStringLiteral("UPDATE library_roots SET path = ?, label = ? WHERE id = ?"));
    updRoot.addBindValue(normNew);
    updRoot.addBindValue(newLabel);
    updRoot.addBindValue(rootId);
    if (!updRoot.exec()) {
        db.rollback();
        setErr(errorOut, sqlErr(updRoot.lastError(), qtTrId("更新图库位置路径失败。")));
        return false;
    }

    // Rewrite abs_path for all indexed rows under this root while preserving IDs and relations.
    QSqlQuery sel(db);
    sel.prepare(QStringLiteral("SELECT id, rel_path FROM indexed_files WHERE root_id = ?"));
    sel.addBindValue(rootId);
    if (!sel.exec()) {
        db.rollback();
        setErr(errorOut, sqlErr(sel.lastError(), qtTrId("读取待重定位索引记录失败。")));
        return false;
    }

    QVector<QPair<qint64, QString>> rows;
    while (sel.next())
        rows.push_back({sel.value(0).toLongLong(), sel.value(1).toString()});

    // Two-phase abs_path rewrite prevents UNIQUE(abs_path) collisions when relocating
    // a root into an ancestor or descendant of its own previous path.
    QSqlQuery park(db);
    park.prepare(QStringLiteral(
        "UPDATE indexed_files SET abs_path = '__janus_reloc__' || id WHERE root_id = ?"));
    park.addBindValue(rootId);
    if (!park.exec()) {
        db.rollback();
        setErr(errorOut, sqlErr(park.lastError(), qtTrId("暂存待重定位索引路径失败。")));
        return false;
    }

    QSqlQuery updFile(db);
    updFile.prepare(QStringLiteral("UPDATE indexed_files SET abs_path = ? WHERE id = ?"));
    for (const auto& row : rows) {
        updFile.addBindValue(joinRootRel(normNew, row.second));
        updFile.addBindValue(row.first);
        if (!updFile.exec()) {
            db.rollback();
            setErr(errorOut, sqlErr(updFile.lastError(), qtTrId("更新索引文件路径失败。")));
            return false;
        }
    }

    if (!db.commit()) {
        db.rollback();
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("提交图库位置重定位失败。")));
        return false;
    }
    return true;
}

QVector<LibraryRoot> LibraryIndexStore::roots() const {
    QVector<LibraryRoot> out;
    if (!m_open) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT r.id, r.path, r.label, r.added_at, r.last_scan_at,"
            " (SELECT COUNT(*) FROM indexed_files f WHERE f.root_id = r.id)"
            " FROM library_roots r ORDER BY r.added_at ASC, r.id ASC"))) {
        return out;
    }
    while (q.next()) {
        out.push_back(hydrateRoot(q));
    }
    return out;
}

std::optional<LibraryRoot> LibraryIndexStore::rootById(qint64 rootId) const {
    if (!m_open || rootId <= 0) return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT r.id, r.path, r.label, r.added_at, r.last_scan_at,"
        " (SELECT COUNT(*) FROM indexed_files f WHERE f.root_id = r.id)"
        " FROM library_roots r WHERE r.id = ?"));
    q.addBindValue(rootId);
    if (!q.exec() || !q.next()) return std::nullopt;
    return hydrateRoot(q);
}

QVector<IndexedFileRecord> LibraryIndexStore::filesInRoot(qint64 rootId) const {
    QVector<IndexedFileRecord> out;
    if (!m_open || rootId <= 0) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms,"
        " rating, verdict, title, description"
        " FROM indexed_files WHERE root_id = ? ORDER BY rel_path ASC"));
    q.addBindValue(rootId);
    if (!q.exec()) return out;
    while (q.next()) {
        out.push_back(hydrateIndexedFile(q));
    }
    return out;
}

std::optional<IndexedFileRecord> LibraryIndexStore::fileByPath(const QString& absPath) const {
    if (!m_open) return std::nullopt;
    const QString norm = normalizeFilePath(absPath);
    if (norm.isEmpty()) return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!janus::base::PathSemantics::isCaseSensitiveAt(norm)) {
        q.prepare(QStringLiteral(
            "SELECT id, root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms,"
            " rating, verdict, title, description"
            " FROM indexed_files WHERE abs_path = ? COLLATE NOCASE LIMIT 1"));
    } else {
        q.prepare(QStringLiteral(
            "SELECT id, root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms,"
            " rating, verdict, title, description"
            " FROM indexed_files WHERE abs_path = ? LIMIT 1"));
    }
    q.addBindValue(norm);
    if (!q.exec() || !q.next()) return std::nullopt;
    return hydrateIndexedFile(q);
}

int LibraryIndexStore::totalIndexedFiles() const {
    if (!m_open) return 0;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT COUNT(*) FROM indexed_files")) || !q.next())
        return 0;
    return q.value(0).toInt();
}

LibraryScanResult LibraryIndexStore::scanRoot(
    qint64 rootId,
    const QSet<QString>& supportedExtsUpper,
    LibraryScanControl* control,
    const std::function<void(const LibraryScanProgress&)>& onProgress) {
    LibraryScanResult res;
    res.rootId = rootId;

    if (!m_open) {
        res.status = LibraryScanResult::Status::DbError;
        res.error = qtTrId("图库索引尚未打开。");
        return res;
    }

    const auto rootOpt = rootById(rootId);
    if (!rootOpt) {
        res.status = LibraryScanResult::Status::RootNotFound;
        res.error = qtTrId("未找到指定的图库位置。");
        return res;
    }

    if (!rootOpt->online) {
        res.status = LibraryScanResult::Status::Offline;
        res.error = qtTrId("图库位置「%1」当前离线，已保留原有索引。").arg(rootOpt->label);
        return res;
    }

    const QSet<QString> exts =
        supportedExtsUpper.isEmpty() ? defaultImageExtensionsUpper() : supportedExtsUpper;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false); QHash<QString, ExistingScanMeta> existing;
    const bool caseSensitive = janus::base::PathSemantics::isCaseSensitiveAt(rootOpt->path);
    if (!loadExistingScanSnapshot(db, rootId, caseSensitive, existing, res)) return res;

    const QDir rootDir(rootOpt->path);
    QDirIterator it(rootOpt->path, QDir::Files | QDir::Readable | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);

    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO indexed_files(root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms)"
        " VALUES(?, ?, ?, ?, ?, ?, ?)"));

    QSqlQuery upd(db);
    upd.prepare(QStringLiteral(
        "UPDATE indexed_files SET rel_path = ?, abs_path = ?, file_name = ?, ext = ?, file_size = ?, mtime_ms = ?"
        " WHERE id = ?"));

    ScanTxBatch tx{db};
    while (it.hasNext()) {
        if (!pollScanControl(control, tx, rootId, res, onProgress)) return res;

        const QString filePath = it.next();
        const QFileInfo fi = it.fileInfo();
        const QString ext = fi.suffix().toUpper();
        if (ext.isEmpty() || !exts.contains(ext)) continue;

        const QString normAbs = QDir::cleanPath(fi.absoluteFilePath());
        const QString relPath = QDir::cleanPath(rootDir.relativeFilePath(normAbs));
        if (relPath.isEmpty() || relPath.startsWith(QLatin1String(".."))) continue;

        if (!upsertScannedFile(tx, ins, upd, rootId, fi, ext, normAbs, relPath, caseSensitive, existing, res)) {
            return res;
        }
        if (tx.pendingWrites >= 256 && !tx.commit(res)) return res;
        if ((res.scanned % 32) == 0) emitScanProgress(rootId, res, false, onProgress);
    }

    if (control && control->isCancelled()) {
        if (!tx.commit(res)) return res;
        res.status = LibraryScanResult::Status::Cancelled;
        return res;
    }

    // Never prune rows if the drive vanished mid-scan.
    const QFileInfo postCheck(rootOpt->path);
    if (!postCheck.exists() || !postCheck.isDir()) {
        if (!tx.commit(res)) return res;
        res.status = LibraryScanResult::Status::Offline;
        res.error = qtTrId("扫描期间图库位置「%1」已断开，已保留既有索引。").arg(rootOpt->label);
        return res;
    }

    if (!pruneStaleAndStampRoot(tx, rootId, existing, res)) return res;
    emitScanProgress(rootId, res, false, onProgress);
    res.status = LibraryScanResult::Status::Ok;
    return res;
}

// ---- B5-T2: LibraryFilter JSON serialization & strict validation ----

bool LibraryFilter::isEmpty() const {
    return minRating <= 0 && verdict < 0 && keywordIds.isEmpty()
           && extUpper.trimmed().isEmpty() && queryText.trimmed().isEmpty()
           && rootId <= 0;
}

QByteArray LibraryFilter::toJson() const {
    QJsonObject obj;
    obj.insert(QStringLiteral("schema"), 1);
    obj.insert(QStringLiteral("minRating"), std::clamp(minRating, 0, 5));
    obj.insert(QStringLiteral("verdict"), std::clamp(verdict, -1, 2));
    QJsonArray kws;
    for (qint64 id : keywordIds) {
        if (id > 0) kws.append(id);
    }
    obj.insert(QStringLiteral("keywordIds"), kws);
    obj.insert(QStringLiteral("ext"), extUpper.trimmed().toUpper());
    obj.insert(QStringLiteral("query"), queryText.trimmed());
    obj.insert(QStringLiteral("rootId"), rootId > 0 ? rootId : 0);
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

std::optional<LibraryFilter> LibraryFilter::fromJson(const QByteArray& json,
                                                     QString* errorOut) {
    if (json.isEmpty() || json.size() > 32 * 1024) {
        setErr(errorOut, qtTrId("筛选视图数据为空或超出大小限制。"));
        return std::nullopt;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        setErr(errorOut, qtTrId("筛选视图 JSON 格式无效。"));
        return std::nullopt;
    }
    const QJsonObject obj = doc.object();
    if (obj.contains(QStringLiteral("schema"))) {
        const QJsonValue sv = obj.value(QStringLiteral("schema"));
        if (!sv.isDouble() || sv.toDouble() != 1.0) {
            setErr(errorOut, qtTrId("不支持的筛选视图版本。"));
            return std::nullopt;
        }
    }

    LibraryFilter f;
    if (obj.contains(QStringLiteral("minRating"))) {
        if (!obj.value(QStringLiteral("minRating")).isDouble()) {
            setErr(errorOut, qtTrId("筛选评分条件类型无效。"));
            return std::nullopt;
        }
        const int r = obj.value(QStringLiteral("minRating")).toInt(-1);
        if (r < 0 || r > 5) {
            setErr(errorOut, qtTrId("筛选评分范围必须在 0 到 5 之间。"));
            return std::nullopt;
        }
        f.minRating = r;
    }
    if (obj.contains(QStringLiteral("verdict"))) {
        if (!obj.value(QStringLiteral("verdict")).isDouble()) {
            setErr(errorOut, qtTrId("筛选裁决条件类型无效。"));
            return std::nullopt;
        }
        const int v = obj.value(QStringLiteral("verdict")).toInt(-99);
        if (v < -1 || v > 2) {
            setErr(errorOut, qtTrId("筛选裁决值无效。"));
            return std::nullopt;
        }
        f.verdict = v;
    }
    if (obj.contains(QStringLiteral("keywordIds"))) {
        if (!obj.value(QStringLiteral("keywordIds")).isArray()) {
            setErr(errorOut, qtTrId("筛选关键词列表格式无效。"));
            return std::nullopt;
        }
        const QJsonArray arr = obj.value(QStringLiteral("keywordIds")).toArray();
        for (const QJsonValue& val : arr) {
            if (!val.isDouble()) {
                setErr(errorOut, qtTrId("筛选关键词编号无效。"));
                return std::nullopt;
            }
            const qint64 id = val.toInteger(0);
            if (id <= 0) {
                setErr(errorOut, qtTrId("筛选关键词编号必须为正整数。"));
                return std::nullopt;
            }
            if (!f.keywordIds.contains(id)) f.keywordIds.push_back(id);
        }
    }
    if (obj.contains(QStringLiteral("ext"))) {
        if (!obj.value(QStringLiteral("ext")).isString()) {
            setErr(errorOut, qtTrId("筛选格式条件类型无效。"));
            return std::nullopt;
        }
        f.extUpper = obj.value(QStringLiteral("ext")).toString().trimmed().toUpper();
    }
    if (obj.contains(QStringLiteral("query"))) {
        if (!obj.value(QStringLiteral("query")).isString()) {
            setErr(errorOut, qtTrId("筛选搜索词类型无效。"));
            return std::nullopt;
        }
        f.queryText = obj.value(QStringLiteral("query")).toString().trimmed();
    }
    if (obj.contains(QStringLiteral("rootId"))) {
        if (!obj.value(QStringLiteral("rootId")).isDouble()) {
            setErr(errorOut, qtTrId("筛选图库位置编号无效。"));
            return std::nullopt;
        }
        const qint64 rid = obj.value(QStringLiteral("rootId")).toInteger(-1);
        if (rid < 0) {
            setErr(errorOut, qtTrId("筛选图库位置编号无效。"));
            return std::nullopt;
        }
        f.rootId = rid;
    }
    return f;
}

// ---- B5-T2: Hierarchical keywords, batch tagging, combined filter & saved views ----

namespace {

bool validateKeywordName(const QString& raw, QString& cleaned, QString* errorOut) {
    cleaned = raw.trimmed();
    if (cleaned.isEmpty()) {
        setErr(errorOut, qtTrId("关键词名称不能为空。"));
        return false;
    }
    if (cleaned.size() > 64) {
        setErr(errorOut, qtTrId("关键词名称不能超过 64 个字符。"));
        return false;
    }
    for (QChar ch : cleaned) {
        if (ch == QLatin1Char('|') || ch.unicode() < 0x20 || ch.unicode() == 0x7F) {
            setErr(errorOut, qtTrId("关键词名称不能包含“|”或换行符。"));
            return false;
        }
    }
    return true;
}

QString escapeLike(QString s) {
    s.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    s.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    s.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    return s;
}

}  // namespace

qint64 LibraryIndexStore::createKeyword(const QString& name, qint64 parentId,
                                        QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    QString cleaned;
    if (!validateKeywordName(name, cleaned, errorOut)) return 0;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (parentId > 0) {
        QSqlQuery chk(db);
        chk.prepare(QStringLiteral("SELECT 1 FROM keywords WHERE id = ?"));
        chk.addBindValue(parentId);
        if (!chk.exec() || !chk.next()) {
            setErr(errorOut, qtTrId("指定的父级关键词不存在。"));
            return 0;
        }
    } else if (parentId < 0) {
        setErr(errorOut, qtTrId("父级关键词编号无效。"));
        return 0;
    }

    QSqlQuery dup(db);
    if (parentId > 0) {
        dup.prepare(QStringLiteral(
            "SELECT 1 FROM keywords WHERE parent_id = ? AND name = ? COLLATE NOCASE"));
        dup.addBindValue(parentId);
        dup.addBindValue(cleaned);
    } else {
        dup.prepare(QStringLiteral(
            "SELECT 1 FROM keywords WHERE parent_id IS NULL AND name = ? COLLATE NOCASE"));
        dup.addBindValue(cleaned);
    }
    if (dup.exec() && dup.next()) {
        setErr(errorOut, qtTrId("同级已存在名为「%1」的关键词。").arg(cleaned));
        return 0;
    }

    QSqlQuery ins(db);
    ins.prepare(QStringLiteral("INSERT INTO keywords(parent_id, name) VALUES(?, ?)"));
    ins.addBindValue(parentId > 0 ? QVariant(parentId) : QVariant(QMetaType(QMetaType::LongLong)));
    ins.addBindValue(cleaned);
    if (!ins.exec()) {
        setErr(errorOut, sqlErr(ins.lastError(), qtTrId("创建关键词失败。")));
        return 0;
    }
    return ins.lastInsertId().toLongLong();
}

qint64 LibraryIndexStore::ensureKeywordPath(const QString& hierarchicalPath,
                                            QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    const QStringList rawParts = hierarchicalPath.split(QLatin1Char('|'), Qt::KeepEmptyParts);
    QStringList parts;
    for (const QString& p : rawParts) {
        const QString t = p.trimmed();
        if (!t.isEmpty()) parts.push_back(t);
    }
    if (parts.isEmpty()) {
        setErr(errorOut, qtTrId("关键词路径不能为空。"));
        return 0;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    qint64 parentId = 0;
    for (const QString& seg : parts) {
        QString cleaned;
        if (!validateKeywordName(seg, cleaned, errorOut)) return 0;

        QSqlQuery sel(db);
        if (parentId > 0) {
            sel.prepare(QStringLiteral(
                "SELECT id FROM keywords WHERE parent_id = ? AND name = ? COLLATE NOCASE LIMIT 1"));
            sel.addBindValue(parentId);
            sel.addBindValue(cleaned);
        } else {
            sel.prepare(QStringLiteral(
                "SELECT id FROM keywords WHERE parent_id IS NULL AND name = ? COLLATE NOCASE LIMIT 1"));
            sel.addBindValue(cleaned);
        }
        if (sel.exec() && sel.next()) {
            parentId = sel.value(0).toLongLong();
            continue;
        }
        const qint64 created = createKeyword(cleaned, parentId, errorOut);
        if (created <= 0) return 0;
        parentId = created;
    }
    return parentId;
}

bool LibraryIndexStore::renameKeyword(qint64 keywordId, const QString& newName,
                                      QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    if (keywordId <= 0) {
        setErr(errorOut, qtTrId("关键词编号无效。"));
        return false;
    }
    QString cleaned;
    if (!validateKeywordName(newName, cleaned, errorOut)) return false;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery sel(db);
    sel.prepare(QStringLiteral("SELECT parent_id, name FROM keywords WHERE id = ?"));
    sel.addBindValue(keywordId);
    if (!sel.exec() || !sel.next()) {
        setErr(errorOut, qtTrId("未找到指定的关键词。"));
        return false;
    }
    const qint64 parentId = sel.value(0).isNull() ? 0 : sel.value(0).toLongLong();

    QSqlQuery dup(db);
    if (parentId > 0) {
        dup.prepare(QStringLiteral(
            "SELECT 1 FROM keywords WHERE parent_id = ? AND name = ? COLLATE NOCASE AND id != ?"));
        dup.addBindValue(parentId);
        dup.addBindValue(cleaned);
        dup.addBindValue(keywordId);
    } else {
        dup.prepare(QStringLiteral(
            "SELECT 1 FROM keywords WHERE parent_id IS NULL AND name = ? COLLATE NOCASE AND id != ?"));
        dup.addBindValue(cleaned);
        dup.addBindValue(keywordId);
    }
    if (dup.exec() && dup.next()) {
        setErr(errorOut, qtTrId("同级已存在名为「%1」的关键词。").arg(cleaned));
        return false;
    }

    QSqlQuery upd(db);
    upd.prepare(QStringLiteral("UPDATE keywords SET name = ? WHERE id = ?"));
    upd.addBindValue(cleaned);
    upd.addBindValue(keywordId);
    if (!upd.exec()) {
        setErr(errorOut, sqlErr(upd.lastError(), qtTrId("重命名关键词失败。")));
        return false;
    }
    return true;
}

bool LibraryIndexStore::isKeywordDescendant(qint64 candidateId, qint64 ancestorId) const {
    if (candidateId <= 0 || ancestorId <= 0) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "WITH RECURSIVE tree(id) AS ("
        " SELECT id FROM keywords WHERE parent_id = ?"
        " UNION"
        " SELECT k.id FROM keywords k JOIN tree t ON k.parent_id = t.id"
        ") SELECT 1 FROM tree WHERE id = ? LIMIT 1"));
    q.addBindValue(ancestorId);
    q.addBindValue(candidateId);
    return q.exec() && q.next();
}

bool LibraryIndexStore::mergeKeywordInTx(qint64 sourceId, qint64 targetId, QString* errorOut) {
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);

    // 1. Move all file associations from sourceId to targetId without PK collisions.
    QSqlQuery relink(db);
    relink.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO file_keywords(file_id, keyword_id)"
        " SELECT file_id, ? FROM file_keywords WHERE keyword_id = ?"));
    relink.addBindValue(targetId);
    relink.addBindValue(sourceId);
    if (!relink.exec()) {
        setErr(errorOut, sqlErr(relink.lastError(), qtTrId("迁移关键词文件关联失败。")));
        return false;
    }

    // 2. Vacate sourceId's sibling name unconditionally before reparenting children so no
    // deeper recursive merge can ever collide with and merge back into the soon-to-be-deleted sourceId.
    {
        QSqlQuery vacate(db);
        vacate.prepare(QStringLiteral("UPDATE keywords SET name = ? WHERE id = ?"));
        vacate.addBindValue(QStringLiteral("\x01__janus_merge_%1").arg(sourceId));
        vacate.addBindValue(sourceId);
        if (!vacate.exec()) {
            setErr(errorOut, sqlErr(vacate.lastError(), qtTrId("准备合并子关键词失败。")));
            return false;
        }
    }

    // Reparent children of sourceId to targetId, recursively merging sibling name collisions.
    QSqlQuery children(db);
    children.prepare(QStringLiteral("SELECT id, name FROM keywords WHERE parent_id = ?"));
    children.addBindValue(sourceId);
    if (!children.exec()) {
        setErr(errorOut, sqlErr(children.lastError(), qtTrId("读取子关键词失败。")));
        return false;
    }
    QVector<QPair<qint64, QString>> childRows;
    while (children.next())
        childRows.push_back({children.value(0).toLongLong(), children.value(1).toString()});

    for (const auto& ch : childRows) {
        QSqlQuery existing(db);
        existing.prepare(QStringLiteral(
            "SELECT id FROM keywords WHERE parent_id = ? AND id != ? AND name = ? COLLATE NOCASE LIMIT 1"));
        existing.addBindValue(targetId);
        existing.addBindValue(sourceId);
        existing.addBindValue(ch.second);
        if (existing.exec() && existing.next()) {
            const qint64 collidingTargetId = existing.value(0).toLongLong();
            if (!mergeKeywordInTx(ch.first, collidingTargetId, errorOut)) return false;
        } else {
            QSqlQuery move(db);
            move.prepare(QStringLiteral("UPDATE keywords SET parent_id = ? WHERE id = ?"));
            move.addBindValue(targetId);
            move.addBindValue(ch.first);
            if (!move.exec()) {
                setErr(errorOut, sqlErr(move.lastError(), qtTrId("迁移子关键词失败。")));
                return false;
            }
        }
    }

    // 3. Delete source keyword (CASCADE cleans up its old file_keywords rows).
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM keywords WHERE id = ?"));
    del.addBindValue(sourceId);
    if (!del.exec()) {
        setErr(errorOut, sqlErr(del.lastError(), qtTrId("删除源关键词失败。")));
        return false;
    }
    return true;
}

bool LibraryIndexStore::mergeKeyword(qint64 sourceId, qint64 targetId, QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    if (sourceId <= 0 || targetId <= 0 || sourceId == targetId) {
        setErr(errorOut, qtTrId("不能将关键词合并到自身或无效目标。"));
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    auto exists = [&](qint64 id) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("SELECT 1 FROM keywords WHERE id = ?"));
        q.addBindValue(id);
        return q.exec() && q.next();
    };
    if (!exists(sourceId) || !exists(targetId)) {
        setErr(errorOut, qtTrId("源关键词或目标关键词不存在。"));
        return false;
    }
    if (isKeywordDescendant(targetId, sourceId)) {
        setErr(errorOut, qtTrId("不能将父关键词合并到其子关键词下。"));
        return false;
    }

    if (!db.transaction()) {
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("无法开启合并关键词事务。")));
        return false;
    }
    if (!mergeKeywordInTx(sourceId, targetId, errorOut)) {
        db.rollback();
        return false;
    }
    if (!db.commit()) {
        db.rollback();
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("提交关键词合并失败。")));
        return false;
    }
    return true;
}

bool LibraryIndexStore::deleteKeyword(qint64 keywordId, QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    if (keywordId <= 0) {
        setErr(errorOut, qtTrId("关键词编号无效。"));
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM keywords WHERE id = ?"));
    del.addBindValue(keywordId);
    if (!del.exec()) {
        setErr(errorOut, sqlErr(del.lastError(), qtTrId("删除关键词失败。")));
        return false;
    }
    if (del.numRowsAffected() == 0) {
        setErr(errorOut, qtTrId("未找到指定的关键词。"));
        return false;
    }
    return true;
}

QVector<KeywordNode> LibraryIndexStore::keywords() const {
    QVector<KeywordNode> out;
    if (!m_open) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT k.id, COALESCE(k.parent_id, 0), k.name,"
            " (SELECT COUNT(*) FROM file_keywords fk WHERE fk.keyword_id = k.id)"
            " FROM keywords k ORDER BY k.name COLLATE NOCASE ASC, k.id ASC"))) {
        return out;
    }
    QHash<qint64, KeywordNode> byId;
    while (q.next()) {
        KeywordNode n;
        n.id = q.value(0).toLongLong();
        n.parentId = q.value(1).toLongLong();
        n.name = q.value(2).toString();
        n.directFileCount = q.value(3).toInt();
        byId.insert(n.id, n);
        out.push_back(n);
    }

    for (KeywordNode& n : out) {
        QStringList chain;
        qint64 cur = n.id;
        int guard = 0;
        while (cur > 0 && guard++ < 64) {
            auto it = byId.constFind(cur);
            if (it == byId.constEnd()) break;
            chain.prepend(it->name);
            cur = it->parentId;
        }
        n.fullPath = chain.join(QLatin1Char('|'));
    }
    std::sort(out.begin(), out.end(), [](const KeywordNode& a, const KeywordNode& b) {
        const int cmp = detail::compareIgnoreCase(a.fullPath, b.fullPath);
        return cmp != 0 ? cmp < 0 : a.id < b.id;
    });
    return out;
}

QVector<qint64> LibraryIndexStore::descendantKeywordIds(qint64 keywordId) const {
    QVector<qint64> out;
    if (!m_open || keywordId <= 0) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "WITH RECURSIVE tree(id) AS ("
        " SELECT id FROM keywords WHERE id = ?"
        " UNION"
        " SELECT k.id FROM keywords k JOIN tree t ON k.parent_id = t.id"
        ") SELECT id FROM tree"));
    q.addBindValue(keywordId);
    if (!q.exec()) return out;
    while (q.next()) out.push_back(q.value(0).toLongLong());
    return out;
}

qint64 LibraryIndexStore::ensureFileIndexed(const QString& absPath, QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    const QString norm = normalizeFilePath(absPath);
    if (norm.isEmpty()) {
        setErr(errorOut, qtTrId("文件路径无效。"));
        return 0;
    }
    if (const auto existing = fileByPath(norm)) return existing->id;

    const QFileInfo fi(norm);
    if (!fi.exists() || !fi.isFile()) {
        setErr(errorOut, qtTrId("文件不存在或处于离线位置，无法建立索引记录。"));
        return 0;
    }

    qint64 matchedRootId = 0;
    QString matchedRootPath;
    for (const LibraryRoot& r : roots()) {
        const QString pref = r.path.endsWith(QLatin1Char('/')) ? r.path : r.path + QLatin1Char('/');
        if (norm.startsWith(pref, pathSensitivityFor(r.path))) {
            matchedRootId = r.id;
            matchedRootPath = r.path;
            break;
        }
    }
    if (matchedRootId <= 0) {
        setErr(errorOut, qtTrId("文件不在已添加的图库位置中，请先将该目录添加到「图库位置」。"));
        return 0;
    }

    const QString rel = QDir::cleanPath(QDir(matchedRootPath).relativeFilePath(norm));
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO indexed_files(root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms)"
        " VALUES(?, ?, ?, ?, ?, ?, ?)"));
    ins.addBindValue(matchedRootId);
    ins.addBindValue(rel);
    ins.addBindValue(norm);
    ins.addBindValue(fi.fileName());
    ins.addBindValue(fi.suffix().toUpper());
    ins.addBindValue(fi.size());
    ins.addBindValue(fi.lastModified().toMSecsSinceEpoch());
    if (!ins.exec()) {
        setErr(errorOut, sqlErr(ins.lastError(), qtTrId("登记索引文件失败。")));
        return 0;
    }
    return ins.lastInsertId().toLongLong();
}

int LibraryIndexStore::addKeywordsToFiles(const QStringList& absPaths,
                                          const QVector<qint64>& keywordIds,
                                          QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    if (absPaths.isEmpty() || keywordIds.isEmpty()) {
        setErr(errorOut, qtTrId("未指定要打标的文件或关键词。"));
        return 0;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!db.transaction()) {
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("无法开启打标事务。")));
        return 0;
    }

    QVector<qint64> requestedKwIds;
    requestedKwIds.reserve(keywordIds.size());
    for (qint64 kid : keywordIds) {
        if (kid > 0 && !requestedKwIds.contains(kid)) requestedKwIds.push_back(kid);
    }
    if (requestedKwIds.isEmpty()) {
        db.rollback();
        setErr(errorOut, qtTrId("所选关键词不存在。"));
        return 0;
    }

    constexpr int kBatchChunk = 200;
    QSet<qint64> existingKwSet;
    for (int offset = 0; offset < requestedKwIds.size(); offset += kBatchChunk) {
        const int count = std::min(kBatchChunk, int(requestedKwIds.size()) - offset);
        QStringList placeholders;
        placeholders.reserve(count);
        for (int i = 0; i < count; ++i) placeholders.push_back(QStringLiteral("?"));
        QSqlQuery chk(db);
        chk.prepare(QStringLiteral("SELECT id FROM keywords WHERE id IN (%1)")
                        .arg(placeholders.join(QLatin1Char(','))));
        for (int i = 0; i < count; ++i) chk.addBindValue(requestedKwIds.at(offset + i));
        if (!chk.exec()) {
            db.rollback();
            setErr(errorOut, sqlErr(chk.lastError(), qtTrId("所选关键词不存在。")));
            return 0;
        }
        while (chk.next()) existingKwSet.insert(chk.value(0).toLongLong());
    }

    QVector<qint64> validKwIds;
    validKwIds.reserve(existingKwSet.size());
    for (qint64 kid : requestedKwIds) {
        if (existingKwSet.contains(kid)) validKwIds.push_back(kid);
    }
    if (validKwIds.isEmpty()) {
        db.rollback();
        setErr(errorOut, qtTrId("所选关键词不存在。"));
        return 0;
    }

    auto pathKey = [](const QString& p) -> QString {
        return janus::base::PathSemantics::canonicalCompareKey(p);
        //
        //
        //
        //
    };

    QString firstFileErr;
    QStringList uniqueNormPaths;
    uniqueNormPaths.reserve(absPaths.size());
    QSet<QString> seenKeys;
    for (const QString& p : absPaths) {
        const QString norm = normalizeFilePath(p);
        if (norm.isEmpty()) {
            if (firstFileErr.isEmpty()) firstFileErr = qtTrId("文件路径无效。");
            continue;
        }
        const QString key = pathKey(norm);
        if (!seenKeys.contains(key)) {
            seenKeys.insert(key);
            uniqueNormPaths.push_back(norm);
        }
    }

    QHash<QString, qint64> existingFiles;
    for (int offset = 0; offset < uniqueNormPaths.size(); offset += kBatchChunk) {
        const int count = std::min(kBatchChunk, int(uniqueNormPaths.size()) - offset);
        QStringList placeholders;
        placeholders.reserve(count);
        for (int i = 0; i < count; ++i) placeholders.push_back(QStringLiteral("?"));
        QSqlQuery lookup(db);
        if (!uniqueNormPaths.isEmpty() && !janus::base::PathSemantics::isCaseSensitiveAt(uniqueNormPaths.constFirst())) {
            lookup.prepare(QStringLiteral(
                "SELECT id, abs_path FROM indexed_files WHERE abs_path COLLATE NOCASE IN (%1)")
                               .arg(placeholders.join(QLatin1Char(','))));
        } else {
            lookup.prepare(QStringLiteral(
                "SELECT id, abs_path FROM indexed_files WHERE abs_path IN (%1)")
                               .arg(placeholders.join(QLatin1Char(','))));
        }
        for (int i = 0; i < count; ++i) lookup.addBindValue(uniqueNormPaths.at(offset + i));
        if (!lookup.exec()) {
            db.rollback();
            setErr(errorOut, sqlErr(lookup.lastError(), qtTrId("登记索引文件失败。")));
            return 0;
        }
        while (lookup.next()) {
            existingFiles.insert(pathKey(lookup.value(1).toString()), lookup.value(0).toLongLong());
        }
    }

    bool rootsLoaded = false;
    QVector<QPair<qint64, QString>> rootPaths;
    QSqlQuery insFile(db);
    bool insFilePrepared = false;

    QVector<qint64> fileIds;
    fileIds.reserve(uniqueNormPaths.size());
    for (const QString& norm : uniqueNormPaths) {
        const auto found = existingFiles.constFind(pathKey(norm));
        if (found != existingFiles.constEnd()) {
            if (!fileIds.contains(found.value())) fileIds.push_back(found.value());
            continue;
        }

        const QFileInfo fi(norm);
        if (!fi.exists() || !fi.isFile()) {
            if (firstFileErr.isEmpty())
                firstFileErr = qtTrId("文件不存在或处于离线位置，无法建立索引记录。");
            continue;
        }

        if (!rootsLoaded) {
            QSqlQuery rq(db);
            if (!rq.exec(QStringLiteral(
                    "SELECT id, path FROM library_roots ORDER BY added_at ASC, id ASC"))) {
                db.rollback();
                setErr(errorOut, sqlErr(rq.lastError(), qtTrId("登记索引文件失败。")));
                return 0;
            }
            while (rq.next()) {
                rootPaths.push_back({rq.value(0).toLongLong(), rq.value(1).toString()});
            }
            rootsLoaded = true;
        }

        qint64 matchedRootId = 0;
        QString matchedRootPath;
        for (const auto& rp : rootPaths) {
            const QString pref = rp.second.endsWith(QLatin1Char('/'))
                                     ? rp.second
                                     : rp.second + QLatin1Char('/');
            if (norm.startsWith(pref, pathSensitivityFor(rp.second))) {
                matchedRootId = rp.first;
                matchedRootPath = rp.second;
                break;
            }
        }
        if (matchedRootId <= 0) {
            if (firstFileErr.isEmpty())
                firstFileErr = qtTrId("文件不在已添加的图库位置中，请先将该目录添加到「图库位置」。");
            continue;
        }

        if (!insFilePrepared) {
            insFile.prepare(QStringLiteral(
                "INSERT INTO indexed_files(root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms)"
                " VALUES(?, ?, ?, ?, ?, ?, ?)"));
            insFilePrepared = true;
        }
        const QString rel = QDir::cleanPath(QDir(matchedRootPath).relativeFilePath(norm));
        insFile.addBindValue(matchedRootId);
        insFile.addBindValue(rel);
        insFile.addBindValue(norm);
        insFile.addBindValue(fi.fileName());
        insFile.addBindValue(fi.suffix().toUpper());
        insFile.addBindValue(fi.size());
        insFile.addBindValue(fi.lastModified().toMSecsSinceEpoch());
        if (!insFile.exec()) {
            db.rollback();
            setErr(errorOut, sqlErr(insFile.lastError(), qtTrId("登记索引文件失败。")));
            return 0;
        }
        const qint64 fid = insFile.lastInsertId().toLongLong();
        if (fid > 0 && !fileIds.contains(fid)) fileIds.push_back(fid);
    }

    if (fileIds.isEmpty()) {
        db.rollback();
        setErr(errorOut, firstFileErr.isEmpty() ? qtTrId("没有可打标的已索引文件。") : firstFileErr);
        return 0;
    }

    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO file_keywords(file_id, keyword_id) VALUES(?, ?)"));
    for (qint64 fid : fileIds) {
        for (qint64 kid : validKwIds) {
            ins.addBindValue(fid);
            ins.addBindValue(kid);
            if (!ins.exec()) {
                db.rollback();
                setErr(errorOut, sqlErr(ins.lastError(), qtTrId("写入文件关键词关联失败。")));
                return 0;
            }
        }
    }
    if (!db.commit()) {
        db.rollback();
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("提交文件关键词打标失败。")));
        return 0;
    }
    if (!firstFileErr.isEmpty()) setErr(errorOut, firstFileErr);
    return fileIds.size();
}

int LibraryIndexStore::removeKeywordsFromFiles(const QStringList& absPaths,
                                               const QVector<qint64>& keywordIds,
                                               QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    if (absPaths.isEmpty() || keywordIds.isEmpty()) return 0;

    QVector<qint64> fileIds;
    for (const QString& p : absPaths) {
        if (const auto rec = fileByPath(p)) {
            if (!fileIds.contains(rec->id)) fileIds.push_back(rec->id);
        }
    }
    if (fileIds.isEmpty()) return 0;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!db.transaction()) {
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("无法开启移除关键词事务。")));
        return 0;
    }
    QSqlQuery del(db);
    del.prepare(QStringLiteral(
        "DELETE FROM file_keywords WHERE file_id = ? AND keyword_id = ?"));
    int affectedFiles = 0;
    for (qint64 fid : fileIds) {
        bool touched = false;
        for (qint64 kid : keywordIds) {
            del.addBindValue(fid);
            del.addBindValue(kid);
            if (!del.exec()) {
                db.rollback();
                setErr(errorOut, sqlErr(del.lastError(), qtTrId("移除文件关键词关联失败。")));
                return 0;
            }
            if (del.numRowsAffected() > 0) touched = true;
        }
        if (touched) ++affectedFiles;
    }
    if (!db.commit()) {
        db.rollback();
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("提交移除关键词失败。")));
        return 0;
    }
    return affectedFiles;
}

QVector<KeywordNode> LibraryIndexStore::keywordsForFile(const QString& absPath) const {
    QVector<KeywordNode> out;
    if (!m_open) return out;
    const auto fileOpt = fileByPath(absPath);
    if (!fileOpt) return out;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "WITH RECURSIVE anc(id, parent_id, name) AS ("
        " SELECT k.id, COALESCE(k.parent_id, 0), k.name"
        " FROM file_keywords fk JOIN keywords k ON k.id = fk.keyword_id"
        " WHERE fk.file_id = ?"
        " UNION"
        " SELECT k.id, COALESCE(k.parent_id, 0), k.name"
        " FROM keywords k JOIN anc a ON k.id = a.parent_id"
        ")"
        " SELECT a.id, a.parent_id, a.name,"
        " EXISTS(SELECT 1 FROM file_keywords fk WHERE fk.file_id = ? AND fk.keyword_id = a.id),"
        " CASE WHEN EXISTS(SELECT 1 FROM file_keywords fk WHERE fk.file_id = ? AND fk.keyword_id = a.id)"
        " THEN (SELECT COUNT(*) FROM file_keywords fk2 WHERE fk2.keyword_id = a.id) ELSE 0 END"
        " FROM anc a"));
    q.addBindValue(fileOpt->id);
    q.addBindValue(fileOpt->id);
    q.addBindValue(fileOpt->id);
    if (!q.exec()) return out;

    QHash<qint64, KeywordNode> byId;
    QVector<qint64> assignedIds;
    while (q.next()) {
        KeywordNode n;
        n.id = q.value(0).toLongLong();
        n.parentId = q.value(1).toLongLong();
        n.name = q.value(2).toString();
        const bool assigned = q.value(3).toInt() != 0;
        n.directFileCount = q.value(4).toInt();
        byId.insert(n.id, n);
        if (assigned) assignedIds.push_back(n.id);
    }

    out.reserve(assignedIds.size());
    for (qint64 id : assignedIds) {
        KeywordNode n = byId.value(id);
        QStringList chain;
        qint64 cur = n.id;
        int guard = 0;
        while (cur > 0 && guard++ < 64) {
            const auto it = byId.constFind(cur);
            if (it == byId.constEnd()) break;
            chain.prepend(it->name);
            cur = it->parentId;
        }
        n.fullPath = chain.join(QLatin1Char('|'));
        out.push_back(std::move(n));
    }
    std::sort(out.begin(), out.end(), [](const KeywordNode& a, const KeywordNode& b) {
        const int cmp = detail::compareIgnoreCase(a.fullPath, b.fullPath);
        return cmp != 0 ? cmp < 0 : a.id < b.id;
    });
    return out;
}

bool LibraryIndexStore::setFileMetadata(const QString& absPath,
                                        int rating,
                                        int verdict,
                                        const QString& title,
                                        const QString& description,
                                        QString* errorOut) {
    const qint64 fid = ensureFileIndexed(absPath, errorOut);
    if (fid <= 0) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery upd(db);
    upd.prepare(QStringLiteral(
        "UPDATE indexed_files SET rating = ?, verdict = ?, title = ?, description = ? WHERE id = ?"));
    const QString cleanTitle = title.trimmed();
    const QString cleanDesc = description.trimmed();
    upd.addBindValue(std::clamp(rating, 0, 5));
    upd.addBindValue(std::clamp(verdict, 0, 2));
    upd.addBindValue(cleanTitle.isEmpty() ? QStringLiteral("") : cleanTitle);
    upd.addBindValue(cleanDesc.isEmpty() ? QStringLiteral("") : cleanDesc);
    upd.addBindValue(fid);
    if (!upd.exec()) {
        setErr(errorOut, sqlErr(upd.lastError(), qtTrId("更新文件元数据失败。")));
        return false;
    }
    return true;
}

bool LibraryIndexStore::setFileRating(const QString& absPath, int rating, QString* errorOut) {
    const qint64 fid = ensureFileIndexed(absPath, errorOut);
    if (fid <= 0) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery upd(db);
    upd.prepare(QStringLiteral("UPDATE indexed_files SET rating = ? WHERE id = ?"));
    upd.addBindValue(std::clamp(rating, 0, 5));
    upd.addBindValue(fid);
    if (!upd.exec()) {
        setErr(errorOut, sqlErr(upd.lastError(), qtTrId("更新文件评分失败。")));
        return false;
    }
    return true;
}

bool LibraryIndexStore::setFileVerdict(const QString& absPath, int verdict, QString* errorOut) {
    const qint64 fid = ensureFileIndexed(absPath, errorOut);
    if (fid <= 0) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery upd(db);
    upd.prepare(QStringLiteral("UPDATE indexed_files SET verdict = ? WHERE id = ?"));
    upd.addBindValue(std::clamp(verdict, 0, 2));
    upd.addBindValue(fid);
    if (!upd.exec()) {
        setErr(errorOut, sqlErr(upd.lastError(), qtTrId("更新文件选片裁决失败。")));
        return false;
    }
    return true;
}

QVector<IndexedFileRecord> LibraryIndexStore::queryFiles(const LibraryFilter& filter,
                                                         QString* errorOut) const {
    QVector<IndexedFileRecord> out;
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return out;
    }

    QString sql = QStringLiteral(
        "SELECT f.id, f.root_id, f.rel_path, f.abs_path, f.file_name, f.ext,"
        " f.file_size, f.mtime_ms, f.rating, f.verdict, f.title, f.description"
        " FROM indexed_files f WHERE 1=1");
    QVariantList binds;

    if (filter.rootId > 0) {
        sql += QStringLiteral(" AND f.root_id = ?");
        binds.push_back(filter.rootId);
    }
    if (filter.minRating > 0) {
        sql += QStringLiteral(" AND f.rating >= ?");
        binds.push_back(std::clamp(filter.minRating, 1, 5));
    }
    if (filter.verdict >= 0 && filter.verdict <= 2) {
        sql += QStringLiteral(" AND f.verdict = ?");
        binds.push_back(filter.verdict);
    }
    const QString ext = filter.extUpper.trimmed().toUpper();
    if (!ext.isEmpty()) {
        if (ext == QLatin1String("RAW")) {
            const QStringList& raws = rawExtensionsUpper();
            QStringList placeholders;
            placeholders.reserve(raws.size());
            for (const QString& r : raws) {
                placeholders.push_back(QStringLiteral("?"));
                binds.push_back(r);
            }
            sql += QStringLiteral(" AND f.ext IN (%1)").arg(placeholders.join(QLatin1Char(',')));
        } else if (ext == QLatin1String("JPG") || ext == QLatin1String("JPEG")) {
            sql += QStringLiteral(" AND f.ext IN ('JPG','JPEG')");
        } else if (ext == QLatin1String("TIF") || ext == QLatin1String("TIFF")) {
            sql += QStringLiteral(" AND f.ext IN ('TIF','TIFF')");
        } else if (ext == QLatin1String("HEIF") || ext == QLatin1String("HEIC")) {
            sql += QStringLiteral(" AND f.ext IN ('HEIF','HEIC')");
        } else {
            sql += QStringLiteral(" AND f.ext = ?");
            binds.push_back(ext);
        }
    }
    const QString qtxt = filter.queryText.trimmed();
    if (!qtxt.isEmpty()) {
        const QString pat = QLatin1Char('%') + escapeLike(qtxt) + QLatin1Char('%');
        sql += QStringLiteral(
            " AND (f.file_name LIKE ? ESCAPE '\\' COLLATE NOCASE"
            " OR f.title LIKE ? ESCAPE '\\' COLLATE NOCASE"
            " OR f.description LIKE ? ESCAPE '\\' COLLATE NOCASE)");
        binds.push_back(pat);
        binds.push_back(pat);
        binds.push_back(pat);
    }
    for (qint64 kid : filter.keywordIds) {
        if (kid <= 0) continue;
        sql += QStringLiteral(
            " AND EXISTS (SELECT 1 FROM file_keywords fk WHERE fk.file_id = f.id"
            " AND fk.keyword_id IN ("
            "  WITH RECURSIVE tree(id) AS ("
            "   SELECT id FROM keywords WHERE id = ?"
            "   UNION"
            "   SELECT k.id FROM keywords k JOIN tree t ON k.parent_id = t.id"
            "  ) SELECT id FROM tree))");
        binds.push_back(kid);
    }
    sql += QStringLiteral(" ORDER BY f.mtime_ms DESC, f.file_name COLLATE NOCASE ASC");

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant& b : binds) q.addBindValue(b);
    if (!q.exec()) {
        setErr(errorOut, sqlErr(q.lastError(), qtTrId("执行图库组合筛选失败。")));
        return out;
    }
    while (q.next()) {
        out.push_back(hydrateIndexedFile(q));
    }
    return out;
}

qint64 LibraryIndexStore::saveView(const QString& name, const LibraryFilter& filter,
                                   QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return 0;
    }
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        setErr(errorOut, qtTrId("保存视图名称不能为空。"));
        return 0;
    }
    if (trimmed.size() > 64) {
        setErr(errorOut, qtTrId("保存视图名称不能超过 64 个字符。"));
        return 0;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery existing(db);
    existing.prepare(QStringLiteral("SELECT id FROM saved_views WHERE name = ? COLLATE NOCASE"));
    existing.addBindValue(trimmed);
    if (existing.exec() && existing.next()) {
        const qint64 id = existing.value(0).toLongLong();
        QSqlQuery upd(db);
        upd.prepare(QStringLiteral("UPDATE saved_views SET filter_json = ?, created_at = ? WHERE id = ?"));
        upd.addBindValue(QString::fromUtf8(filter.toJson()));
        upd.addBindValue(QDateTime::currentMSecsSinceEpoch());
        upd.addBindValue(id);
        if (!upd.exec()) {
            setErr(errorOut, sqlErr(upd.lastError(), qtTrId("更新保存视图失败。")));
            return 0;
        }
        return id;
    }

    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO saved_views(name, filter_json, created_at) VALUES(?, ?, ?)"));
    ins.addBindValue(trimmed);
    ins.addBindValue(QString::fromUtf8(filter.toJson()));
    ins.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!ins.exec()) {
        setErr(errorOut, sqlErr(ins.lastError(), qtTrId("创建保存视图失败。")));
        return 0;
    }
    return ins.lastInsertId().toLongLong();
}

QVector<SavedView> LibraryIndexStore::savedViews(QString* errorOut) const {
    QVector<SavedView> out;
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return out;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT id, name, filter_json, created_at FROM saved_views"
            " ORDER BY created_at DESC, id DESC"))) {
        setErr(errorOut, sqlErr(q.lastError(), qtTrId("读取保存视图列表失败。")));
        return out;
    }
    int skippedCorrupt = 0;
    while (q.next()) {
        const QByteArray raw = q.value(2).toString().toUtf8();
        QString parseErr;
        const auto parsed = LibraryFilter::fromJson(raw, &parseErr);
        if (!parsed) {
            ++skippedCorrupt;
            continue;
        }
        SavedView v;
        v.id = q.value(0).toLongLong();
        v.name = q.value(1).toString();
        v.filter = *parsed;
        v.createdAt = q.value(3).toLongLong();
        out.push_back(v);
    }
    if (skippedCorrupt > 0) {
        setErr(errorOut, qtTrId("已跳过 %1 个损坏的保存视图记录。").arg(skippedCorrupt));
    }
    return out;
}

bool LibraryIndexStore::deleteSavedView(qint64 viewId, QString* errorOut) {
    if (!m_open) {
        setErr(errorOut, qtTrId("图库索引尚未打开。"));
        return false;
    }
    if (viewId <= 0) {
        setErr(errorOut, qtTrId("保存视图编号无效。"));
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM saved_views WHERE id = ?"));
    del.addBindValue(viewId);
    if (!del.exec()) {
        setErr(errorOut, sqlErr(del.lastError(), qtTrId("删除保存视图失败。")));
        return false;
    }
    if (del.numRowsAffected() == 0) {
        setErr(errorOut, qtTrId("未找到指定的保存视图。"));
        return false;
    }
    return true;
}

}  // namespace janus::core
