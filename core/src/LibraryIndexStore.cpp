#include "janus/core/LibraryIndexStore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QVariant>

namespace janus::core {

namespace {

constexpr Qt::CaseSensitivity kPathSensitivity =
#ifdef Q_OS_WIN
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif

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

QSet<QString> defaultImageExtensionsUpper() {
    return {
        QStringLiteral("JPG"),  QStringLiteral("JPEG"), QStringLiteral("PNG"),
        QStringLiteral("BMP"),  QStringLiteral("GIF"),  QStringLiteral("WEBP"),
        QStringLiteral("TIF"),  QStringLiteral("TIFF"), QStringLiteral("AVIF"),
        QStringLiteral("HEIC"), QStringLiteral("HEIF"), QStringLiteral("JXL"),
        QStringLiteral("PSD"),  QStringLiteral("PSB"),  QStringLiteral("EXR"),
        QStringLiteral("SVG"),  QStringLiteral("SVGZ"), QStringLiteral("ICO"),
        QStringLiteral("DNG"),  QStringLiteral("CR2"),  QStringLiteral("CR3"),
        QStringLiteral("NEF"),  QStringLiteral("ARW"),  QStringLiteral("RAF"),
        QStringLiteral("ORF"),  QStringLiteral("RW2"),  QStringLiteral("PEF"),
        QStringLiteral("SRW"),
    };
}

bool sameNormalizedPath(const QString& a, const QString& b) {
    return QString::compare(a, b, kPathSensitivity) == 0;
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

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(m_dbPath);
    if (!db.open()) {
        m_corrupt = isSqlCorruptionError(db.lastError());
        setErr(errorOut, sqlErr(db.lastError(), qtTrId("无法打开图库索引数据库。")));
        close();
        return false;
    }

    {
        QSqlQuery q(db);
        q.exec(QStringLiteral("PRAGMA busy_timeout=5000"));
        q.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
        if (!q.exec(QStringLiteral("PRAGMA quick_check"))) {
            m_corrupt = true;
            setErr(errorOut, qtTrId("图库索引数据库已损坏，需要重建。"));
            close();
            return false;
        }
        if (!q.next() || q.value(0).toString().compare(QLatin1String("ok"), Qt::CaseInsensitive) != 0) {
            m_corrupt = true;
            setErr(errorOut, qtTrId("图库索引完整性校验失败，需要重建。"));
            close();
            return false;
        }
        // Enable WAL after integrity check so opening a non-SQLite garbage file fails cleanly above.
        q.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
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
    if (result.compare(QLatin1String("ok"), Qt::CaseInsensitive) != 0) {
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
    if (sameNormalizedPath(normA, normB)) return true;
    const QString prefA = normA.endsWith(QLatin1Char('/')) ? normA : normA + QLatin1Char('/');
    const QString prefB = normB.endsWith(QLatin1Char('/')) ? normB : normB + QLatin1Char('/');
    return normB.startsWith(prefA, kPathSensitivity)
           || normA.startsWith(prefB, kPathSensitivity);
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
        LibraryRoot r;
        r.id = q.value(0).toLongLong();
        r.path = q.value(1).toString();
        r.label = q.value(2).toString();
        r.addedAt = q.value(3).toLongLong();
        r.lastScanAt = q.value(4).toLongLong();
        r.fileCount = q.value(5).toInt();
        const QFileInfo fi(r.path);
        r.online = fi.exists() && fi.isDir();
        out.push_back(r);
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
        out.push_back(f);
    }
    return out;
}

std::optional<IndexedFileRecord> LibraryIndexStore::fileByPath(const QString& absPath) const {
    if (!m_open) return std::nullopt;
    const QString norm = normalizeFilePath(absPath);
    if (norm.isEmpty()) return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT id, root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms,"
        " rating, verdict, title, description"
        " FROM indexed_files WHERE abs_path = ? COLLATE NOCASE LIMIT 1"));
    q.addBindValue(norm);
    if (!q.exec() || !q.next()) return std::nullopt;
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

    struct ExistingMeta {
        qint64 id = 0;
        qint64 fileSize = 0;
        qint64 mtimeMs = 0;
        bool   seen = false;
    };
    QHash<QString, ExistingMeta> existing;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    {
        QSqlQuery sel(db);
        sel.prepare(QStringLiteral(
            "SELECT id, rel_path, file_size, mtime_ms FROM indexed_files WHERE root_id = ?"));
        sel.addBindValue(rootId);
        if (!sel.exec()) {
            res.status = LibraryScanResult::Status::DbError;
            res.error = sqlErr(sel.lastError(), qtTrId("读取既有索引记录失败。"));
            return res;
        }
        while (sel.next()) {
            ExistingMeta m;
            m.id = sel.value(0).toLongLong();
            m.fileSize = sel.value(2).toLongLong();
            m.mtimeMs = sel.value(3).toLongLong();
            existing.insert(sel.value(1).toString(), m);
        }
    }

    const QDir rootDir(rootOpt->path);
    QDirIterator it(rootOpt->path, QDir::Files | QDir::Readable | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);

    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO indexed_files(root_id, rel_path, abs_path, file_name, ext, file_size, mtime_ms)"
        " VALUES(?, ?, ?, ?, ?, ?, ?)"));

    QSqlQuery upd(db);
    upd.prepare(QStringLiteral(
        "UPDATE indexed_files SET abs_path = ?, file_name = ?, ext = ?, file_size = ?, mtime_ms = ?"
        " WHERE id = ?"));

    bool inTx = false;
    int pendingWrites = 0;
    auto beginTxIfNeeded = [&]() -> bool {
        if (inTx) return true;
        if (!db.transaction()) {
            res.status = LibraryScanResult::Status::DbError;
            res.error = sqlErr(db.lastError(), qtTrId("无法开启索引写入事务。"));
            return false;
        }
        inTx = true;
        return true;
    };
    auto commitTxIfNeeded = [&]() -> bool {
        if (!inTx) return true;
        if (!db.commit()) {
            db.rollback();
            inTx = false;
            res.status = LibraryScanResult::Status::DbError;
            res.error = sqlErr(db.lastError(), qtTrId("提交索引写入失败。"));
            return false;
        }
        inTx = false;
        pendingWrites = 0;
        return true;
    };

    auto emitProgress = [&](bool pausedNow) {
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
    };

    while (it.hasNext()) {
        if (control) {
            if (control->isPaused() && !control->isCancelled()) {
                if (!commitTxIfNeeded()) return res;
                emitProgress(true);
                control->waitIfPaused();
                if (!control->isCancelled()) emitProgress(false);
            }
            if (control->isCancelled()) {
                if (!commitTxIfNeeded()) return res;
                res.status = LibraryScanResult::Status::Cancelled;
                return res;
            }
        }

        const QString filePath = it.next();
        const QFileInfo fi = it.fileInfo();
        const QString ext = fi.suffix().toUpper();
        if (ext.isEmpty() || !exts.contains(ext)) continue;

        const QString normAbs = QDir::cleanPath(fi.absoluteFilePath());
        const QString relPath = QDir::cleanPath(rootDir.relativeFilePath(normAbs));
        if (relPath.isEmpty() || relPath.startsWith(QLatin1String(".."))) continue;

        const qint64 fsize = fi.size();
        const qint64 mtimeMs = fi.lastModified().toMSecsSinceEpoch();
        ++res.scanned;

        auto found = existing.find(relPath);
        if (found != existing.end()) {
            found->seen = true;
            if (found->fileSize == fsize && found->mtimeMs == mtimeMs) {
                ++res.skipped;
            } else {
                if (!beginTxIfNeeded()) return res;
                upd.addBindValue(normAbs);
                upd.addBindValue(fi.fileName());
                upd.addBindValue(ext);
                upd.addBindValue(fsize);
                upd.addBindValue(mtimeMs);
                upd.addBindValue(found->id);
                if (!upd.exec()) {
                    db.rollback();
                    res.status = LibraryScanResult::Status::DbError;
                    res.error = sqlErr(upd.lastError(), qtTrId("更新索引文件记录失败。"));
                    return res;
                }
                ++res.updated;
                ++pendingWrites;
            }
        } else {
            if (!beginTxIfNeeded()) return res;
            ins.addBindValue(rootId);
            ins.addBindValue(relPath);
            ins.addBindValue(normAbs);
            ins.addBindValue(fi.fileName());
            ins.addBindValue(ext);
            ins.addBindValue(fsize);
            ins.addBindValue(mtimeMs);
            if (!ins.exec()) {
                db.rollback();
                res.status = LibraryScanResult::Status::DbError;
                res.error = sqlErr(ins.lastError(), qtTrId("写入索引文件记录失败。"));
                return res;
            }
            ++res.added;
            ++pendingWrites;
        }

        if (pendingWrites >= 256) {
            if (!commitTxIfNeeded()) return res;
        }
        if ((res.scanned % 32) == 0) emitProgress(false);
    }

    if (control && control->isCancelled()) {
        if (!commitTxIfNeeded()) return res;
        res.status = LibraryScanResult::Status::Cancelled;
        return res;
    }

    // Never prune rows if the drive vanished mid-scan.
    const QFileInfo postCheck(rootOpt->path);
    if (!postCheck.exists() || !postCheck.isDir()) {
        if (!commitTxIfNeeded()) return res;
        res.status = LibraryScanResult::Status::Offline;
        res.error = qtTrId("扫描期间图库位置「%1」已断开，已保留既有索引。").arg(rootOpt->label);
        return res;
    }

    QVector<qint64> toDelete;
    for (auto itEx = existing.cbegin(); itEx != existing.cend(); ++itEx) {
        if (!itEx.value().seen) toDelete.push_back(itEx.value().id);
    }

    if (!beginTxIfNeeded()) return res;
    if (!toDelete.isEmpty()) {
        QSqlQuery del(db);
        del.prepare(QStringLiteral("DELETE FROM indexed_files WHERE id = ?"));
        for (qint64 id : toDelete) {
            del.addBindValue(id);
            if (!del.exec()) {
                db.rollback();
                res.status = LibraryScanResult::Status::DbError;
                res.error = sqlErr(del.lastError(), qtTrId("清理已删除文件索引失败。"));
                return res;
            }
            ++res.removed;
        }
    }

    QSqlQuery stamp(db);
    stamp.prepare(QStringLiteral("UPDATE library_roots SET last_scan_at = ? WHERE id = ?"));
    stamp.addBindValue(QDateTime::currentMSecsSinceEpoch());
    stamp.addBindValue(rootId);
    if (!stamp.exec()) {
        db.rollback();
        res.status = LibraryScanResult::Status::DbError;
        res.error = sqlErr(stamp.lastError(), qtTrId("更新图库扫描时间失败。"));
        return res;
    }

    if (!commitTxIfNeeded()) return res;
    emitProgress(false);
    res.status = LibraryScanResult::Status::Ok;
    return res;
}

}  // namespace janus::core
