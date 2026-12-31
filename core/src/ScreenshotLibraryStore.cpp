#include "janus/core/ScreenshotLibraryStore.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/JxlLosslessCodec.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QVariant>

#include <atomic>

namespace janus::core {

namespace {

std::atomic<quint64> g_screenshotDbSeq{1};

QString nextConnectionName() {
    const quint64 seq = g_screenshotDbSeq.fetch_add(1, std::memory_order_relaxed);
    return QStringLiteral("janus_screenshots_db_%1").arg(seq);
}

QString nonNullText(const QString& text) {
    return text.isNull() ? QStringLiteral("") : text;
}

bool containsNonAsciiOrCjk(const QString& text) {
    for (const QChar ch : text) {
        if (ch.unicode() >= 0x80)
            return true;
    }
    return false;
}

// Builds a safe FTS5 prefix query from whitespace-separated tokens ("tok1"* AND "tok2"*).
QString buildFts5MatchExpression(const QString& rawQuery) {
    const QString trimmed = rawQuery.trimmed();
    if (trimmed.isEmpty())
        return {};
    static const QRegularExpression kWsRx(QStringLiteral("\\s+"));
    const QStringList parts = trimmed.split(kWsRx, Qt::SkipEmptyParts);
    QStringList tokens;
    for (QString part : parts) {
        part.remove(QLatin1Char('"'));
        part.remove(QLatin1Char('\''));
        part.remove(QLatin1Char('*'));
        if (!part.isEmpty())
            tokens.push_back(QLatin1Char('"') + part + QStringLiteral("\"*"));
    }
    return tokens.join(QStringLiteral(" AND "));
}

QString escapeLikePattern(QString text) {
    text.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    text.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    text.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    return text;
}

ScreenshotRecord readRecordFromQuery(const QSqlQuery& q) {
    ScreenshotRecord r;
    r.id             = q.value(0).toLongLong();
    r.createdAt      = q.value(1).toLongLong();
    r.width          = q.value(2).toInt();
    r.height         = q.value(3).toInt();
    r.hasAlpha       = q.value(4).toInt() != 0;
    r.format         = q.value(5).toString();
    r.fileSize       = q.value(6).toLongLong();
    r.sha256         = q.value(7).toString();
    r.origPath       = q.value(8).toString();
    r.thumbPath      = q.value(9).toString();
    r.sourceApp      = q.value(10).toString();
    r.windowTitle    = q.value(11).toString();
    r.ocrText        = q.value(12).toString();
    r.tags           = q.value(13).toString();
    r.isPinned       = q.value(14).toInt() != 0;
    r.annotationJson = q.value(15).toString();
    r.syncState      = q.value(16).toInt();
    return r;
}

constexpr const char* kSelectColumns =
    "s.id, s.created_at, s.width, s.height, s.has_alpha, s.format, s.file_size, "
    "s.sha256, s.orig_path, s.thumb_path, s.source_app, s.window_title, "
    "s.ocr_text, s.tags, s.is_pinned, s.annotation_json, s.sync_state";

}  // namespace

QString ScreenshotLibraryStore::defaultLibraryRootDir(const janus::base::IConfigStore* config) {
    if (config) {
        const QString custom = config->get(QStringLiteral("screenshot/library/dir"), QString{}).toString().trimmed();
        if (!custom.isEmpty())
            return normalizePath(custom);
    }
    QString baseDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (baseDir.isEmpty())
        baseDir = QDir::homePath() + QStringLiteral("/.januspic");
    return normalizePath(baseDir + QStringLiteral("/Screenshots"));
}

QString ScreenshotLibraryStore::defaultDatabasePath(const QString& libraryRootDir) {
    const QString root = libraryRootDir.trimmed().isEmpty()
        ? defaultLibraryRootDir(nullptr)
        : normalizePath(libraryRootDir);
    return normalizePath(root + QStringLiteral("/screenshots_library.db"));
}

QString ScreenshotLibraryStore::normalizePath(const QString& path) {
    if (path.trimmed().isEmpty())
        return QStringLiteral("");
    return QDir::cleanPath(QDir::fromNativeSeparators(path.trimmed()));
}

ScreenshotLibraryStore::ScreenshotLibraryStore(const QString& dbPath)
    : m_dbPath(normalizePath(dbPath)),
      m_connection(nextConnectionName()) {}

ScreenshotLibraryStore::~ScreenshotLibraryStore() {
    close();
}

bool ScreenshotLibraryStore::open(QString* errorOut) {
    if (m_open)
        return true;
    if (m_dbPath.isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Screenshot database path is empty.");
        return false;
    }

    const QFileInfo dbInfo(m_dbPath);
    QDir parent = dbInfo.dir();
    if (!parent.exists() && !parent.mkpath(QStringLiteral("."))) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create screenshot library directory.");
        return false;
    }

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(m_dbPath);
    if (!db.open()) {
        m_corrupt = true;
        if (errorOut) *errorOut = db.lastError().text();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_connection);
        return false;
    }

    {
        QSqlQuery pragma(db);
        pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000;"));
        if (!pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL;"))) {
            m_corrupt = true;
            if (errorOut) *errorOut = pragma.lastError().text();
            db.close();
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(m_connection);
            return false;
        }
        pragma.exec(QStringLiteral("PRAGMA synchronous = NORMAL;"));
        pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON;"));

        if (!pragma.exec(QStringLiteral("PRAGMA quick_check;")) || !pragma.next()
            || pragma.value(0).toString().compare(QStringLiteral("ok"), Qt::CaseInsensitive) != 0) {
            m_corrupt = true;
            if (errorOut) *errorOut = QStringLiteral("SQLite quick_check reported database corruption.");
            db.close();
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(m_connection);
            return false;
        }
    }

    if (!ensureSchema(errorOut)) {
        m_corrupt = true;
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(m_connection);
        return false;
    }

    m_corrupt = false;
    m_open = true;
    return true;
}

void ScreenshotLibraryStore::close() {
    if (QSqlDatabase::contains(m_connection)) {
        {
            QSqlDatabase db = QSqlDatabase::database(m_connection, false);
            if (db.isOpen())
                db.close();
        }
        QSqlDatabase::removeDatabase(m_connection);
    }
    m_open = false;
}

bool ScreenshotLibraryStore::ensureSchema(QString* errorOut) {
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);

    const char* kDdlMain =
        "CREATE TABLE IF NOT EXISTS screenshots ("
        "    id              INTEGER PRIMARY KEY AUTOINCREMENT,"
        "    created_at      INTEGER NOT NULL,"
        "    width           INTEGER NOT NULL,"
        "    height          INTEGER NOT NULL,"
        "    has_alpha       INTEGER NOT NULL DEFAULT 0,"
        "    format          TEXT    NOT NULL,"
        "    file_size       INTEGER NOT NULL DEFAULT 0,"
        "    sha256          TEXT    NOT NULL,"
        "    orig_path       TEXT    NOT NULL UNIQUE,"
        "    thumb_path      TEXT    NOT NULL DEFAULT '',"
        "    source_app      TEXT    NOT NULL DEFAULT '',"
        "    window_title    TEXT    NOT NULL DEFAULT '',"
        "    ocr_text        TEXT    NOT NULL DEFAULT '',"
        "    tags            TEXT    NOT NULL DEFAULT '',"
        "    is_pinned       INTEGER NOT NULL DEFAULT 0,"
        "    annotation_json TEXT    NOT NULL DEFAULT '',"
        "    sync_state      INTEGER NOT NULL DEFAULT 0"
        ");";

    if (!q.exec(QString::fromLatin1(kDdlMain))) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    if (!q.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_screenshots_timeline "
            "ON screenshots(is_pinned DESC, created_at DESC);"))
        || !q.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_screenshots_sha256 "
            "ON screenshots(sha256);"))
        || !q.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_screenshots_source "
            "ON screenshots(source_app, created_at DESC);"))) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }

    // Enable FTS5 virtual table when SQLite build supports fts5 (standard in Qt6 qsqlite).
    m_hasFts5 = q.exec(QStringLiteral(
        "CREATE VIRTUAL TABLE IF NOT EXISTS screenshots_fts USING fts5("
        "    window_title,"
        "    source_app,"
        "    ocr_text,"
        "    tags,"
        "    tokenize='unicode61'"
        ");"));
    return true;
}

bool ScreenshotLibraryStore::checkIntegrity(QString* errorOut) const {
    if (!m_open) {
        if (errorOut) *errorOut = QStringLiteral("Database is not open.");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA integrity_check;")) || !q.next()) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    const QString verdict = q.value(0).toString();
    if (verdict.compare(QStringLiteral("ok"), Qt::CaseInsensitive) != 0) {
        if (errorOut) *errorOut = verdict;
        return false;
    }
    return true;
}

bool ScreenshotLibraryStore::rebuildFromArchiveDir(const QString& archiveRootDir,
                                                   int* recoveredCountOut,
                                                   QString* errorOut) {
    if (recoveredCountOut) *recoveredCountOut = 0;
    close();

    // Remove or backup corrupted DB + WAL/SHM sidecars.
    if (QFileInfo::exists(m_dbPath)) {
        const QString backupPath = m_dbPath + QStringLiteral(".corrupt.")
            + QString::number(QDateTime::currentMSecsSinceEpoch());
        QFile::remove(backupPath);
        if (!QFile::rename(m_dbPath, backupPath))
            QFile::remove(m_dbPath);
    }
    QFile::remove(m_dbPath + QStringLiteral("-wal"));
    QFile::remove(m_dbPath + QStringLiteral("-shm"));

    if (!open(errorOut))
        return false;

    const QString root = normalizePath(archiveRootDir);
    if (root.isEmpty() || !QDir(root).exists())
        return true;

    int recovered = 0;
    QDirIterator it(root,
                    QStringList{QStringLiteral("*.jxl"), QStringLiteral("*.png")},
                    QDir::Files | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString filePath = normalizePath(it.next());
        if (filePath.contains(QStringLiteral("/.thumbs/")))
            continue;

        const QFileInfo fi(filePath);
        QFile f(filePath);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray bytes = f.readAll();
        f.close();
        if (bytes.isEmpty())
            continue;

        QImage decoded;
        const QString ext = fi.suffix().toUpper();
        if (ext == QStringLiteral("JXL")) {
            if (JxlLosslessCodec::decodeJxlToRgba(bytes, decoded) != JxlCodecStatus::Ok) {
                QImageReader reader(filePath);
                const QSize sz = reader.size();
                if (sz.isValid()) {
                    decoded = QImage(1, 1, QImage::Format_RGBA8888);
                }
            }
        } else {
            JxlLosslessCodec::decodePngToRgba(bytes, decoded);
        }

        ScreenshotRecord rec;
        rec.createdAt = fi.lastModified().isValid()
            ? fi.lastModified().toUTC().toMSecsSinceEpoch()
            : QDateTime::currentMSecsSinceEpoch();
        if (!decoded.isNull()) {
            rec.width = decoded.width();
            rec.height = decoded.height();
            rec.hasAlpha = JxlLosslessCodec::detectEffectiveAlpha(decoded);
        }
        rec.format = (ext == QStringLiteral("JXL")) ? QStringLiteral("JXL") : QStringLiteral("PNG");
        rec.fileSize = fi.size();
        rec.sha256 = QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        rec.origPath = filePath;
        const QString candWebp = normalizePath(root + QStringLiteral("/.thumbs/") + fi.completeBaseName() + QStringLiteral(".webp"));
        const QString candPng  = normalizePath(root + QStringLiteral("/.thumbs/") + fi.completeBaseName() + QStringLiteral(".png"));
        if (QFileInfo::exists(candWebp))
            rec.thumbPath = candWebp;
        else if (QFileInfo::exists(candPng))
            rec.thumbPath = candPng;

        const QString candidateThumb = root + QStringLiteral("/.thumbs/")
            + fi.completeBaseName() + QStringLiteral(".webp");
        if (QFileInfo::exists(candidateThumb))
            rec.thumbPath = normalizePath(candidateThumb);

        if (insertRecord(rec) > 0)
            ++recovered;
    }

    if (recoveredCountOut) *recoveredCountOut = recovered;
    return true;
}

bool ScreenshotLibraryStore::syncFtsRow(qint64 id,
                                        const QString& windowTitle,
                                        const QString& sourceApp,
                                        const QString& ocrText,
                                        const QString& tags,
                                        QString* errorOut) {
    if (!m_hasFts5 || id <= 0)
        return true;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM screenshots_fts WHERE rowid = ?;"));
    del.addBindValue(id);
    if (!del.exec()) {
        if (errorOut) *errorOut = del.lastError().text();
        return false;
    }
    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO screenshots_fts(rowid, window_title, source_app, ocr_text, tags) "
        "VALUES (?, ?, ?, ?, ?);"));
    ins.addBindValue(id);
    ins.addBindValue(nonNullText(windowTitle));
    ins.addBindValue(nonNullText(sourceApp));
    ins.addBindValue(nonNullText(ocrText));
    ins.addBindValue(nonNullText(tags));
    if (!ins.exec()) {
        if (errorOut) *errorOut = ins.lastError().text();
        return false;
    }
    return true;
}

bool ScreenshotLibraryStore::deleteFtsRow(qint64 id, QString* errorOut) {
    if (!m_hasFts5 || id <= 0)
        return true;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM screenshots_fts WHERE rowid = ?;"));
    del.addBindValue(id);
    if (!del.exec()) {
        if (errorOut) *errorOut = del.lastError().text();
        return false;
    }
    return true;
}

namespace {

bool beginImmediateTx(QSqlDatabase& db, QString* errorOut) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("BEGIN IMMEDIATE TRANSACTION;"))) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    return true;
}

bool commitImmediateTx(QSqlDatabase& db, QString* errorOut) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("COMMIT TRANSACTION;"))) {
        if (errorOut) *errorOut = q.lastError().text();
        QSqlQuery rb(db);
        rb.exec(QStringLiteral("ROLLBACK TRANSACTION;"));
        return false;
    }
    return true;
}

void rollbackImmediateTx(QSqlDatabase& db) {
    QSqlQuery rb(db);
    rb.exec(QStringLiteral("ROLLBACK TRANSACTION;"));
}

bool syncFtsRowFromLiveRecord(QSqlDatabase& db, bool hasFts5, qint64 id, QString* errorOut) {
    if (!hasFts5 || id <= 0)
        return true;
    QSqlQuery del(db);
    del.prepare(QStringLiteral("DELETE FROM screenshots_fts WHERE rowid = ?;"));
    del.addBindValue(id);
    if (!del.exec()) {
        if (errorOut) *errorOut = del.lastError().text();
        return false;
    }
    QSqlQuery ins(db);
    ins.prepare(QStringLiteral(
        "INSERT INTO screenshots_fts(rowid, window_title, source_app, ocr_text, tags) "
        "SELECT id, COALESCE(window_title, ''), COALESCE(source_app, ''), "
        "       COALESCE(ocr_text, ''), COALESCE(tags, '') "
        "FROM screenshots WHERE id = ?;"));
    ins.addBindValue(id);
    if (!ins.exec()) {
        if (errorOut) *errorOut = ins.lastError().text();
        return false;
    }
    return true;
}

}  // namespace

qint64 ScreenshotLibraryStore::insertRecord(ScreenshotRecord& record, QString* errorOut) {
    if (!m_open) {
        if (errorOut) *errorOut = QStringLiteral("Screenshot database is not open.");
        return 0;
    }
    record.origPath = normalizePath(record.origPath);
    record.thumbPath = normalizePath(record.thumbPath);
    if (record.origPath.isEmpty() || record.format.trimmed().isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("origPath and format are required.");
        return 0;
    }
    if (record.createdAt <= 0)
        record.createdAt = QDateTime::currentMSecsSinceEpoch();
    record.format = record.format.trimmed().toUpper();

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!beginImmediateTx(db, errorOut))
        return 0;

    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "INSERT INTO screenshots ("
        "    created_at, width, height, has_alpha, format, file_size, sha256, "
        "    orig_path, thumb_path, source_app, window_title, ocr_text, tags, "
        "    is_pinned, annotation_json, sync_state"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);"));
    q.addBindValue(record.createdAt);
    q.addBindValue(record.width);
    q.addBindValue(record.height);
    q.addBindValue(record.hasAlpha ? 1 : 0);
    q.addBindValue(nonNullText(record.format));
    q.addBindValue(record.fileSize);
    q.addBindValue(nonNullText(record.sha256));
    q.addBindValue(nonNullText(record.origPath));
    q.addBindValue(nonNullText(record.thumbPath));
    q.addBindValue(nonNullText(record.sourceApp));
    q.addBindValue(nonNullText(record.windowTitle));
    q.addBindValue(nonNullText(record.ocrText));
    q.addBindValue(nonNullText(record.tags));
    q.addBindValue(record.isPinned ? 1 : 0);
    q.addBindValue(nonNullText(record.annotationJson));
    q.addBindValue(record.syncState);

    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        rollbackImmediateTx(db);
        return 0;
    }

    const qint64 newId = q.lastInsertId().toLongLong();
    if (!syncFtsRowFromLiveRecord(db, m_hasFts5, newId, errorOut)) {
        rollbackImmediateTx(db);
        return 0;
    }
    if (!commitImmediateTx(db, errorOut))
        return 0;
    record.id = newId;
    return newId;
}

bool ScreenshotLibraryStore::updateOcrText(qint64 id, const QString& ocrText, QString* errorOut) {
    if (!m_open || id <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid database state or record id.");
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!beginImmediateTx(db, errorOut))
        return false;
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE screenshots "
        "SET ocr_text = ?, "
        "    sync_state = CASE WHEN sync_state IN (2, 3) THEN 1 ELSE sync_state END "
        "WHERE id = ?;"));
    q.addBindValue(nonNullText(ocrText));
    q.addBindValue(id);
    if (!q.exec() || q.numRowsAffected() == 0) {
        if (errorOut && errorOut->isEmpty()) {
            *errorOut = q.lastError().isValid()
                ? q.lastError().text()
                : QStringLiteral("Screenshot record not found.");
        }
        rollbackImmediateTx(db);
        return false;
    }
    if (!syncFtsRowFromLiveRecord(db, m_hasFts5, id, errorOut)) {
        rollbackImmediateTx(db);
        return false;
    }
    return commitImmediateTx(db, errorOut);
}

bool ScreenshotLibraryStore::updateAnnotation(qint64 id,
                                              const QString& annotationJson,
                                              const QString& newThumbPath,
                                              QString* errorOut) {
    if (!m_open || id <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid database state or record id.");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!newThumbPath.trimmed().isEmpty()) {
        q.prepare(QStringLiteral(
            "UPDATE screenshots "
            "SET annotation_json = ?, thumb_path = ?, "
            "    sync_state = CASE WHEN sync_state IN (2, 3) THEN 1 ELSE sync_state END "
            "WHERE id = ?;"));
        q.addBindValue(nonNullText(annotationJson));
        q.addBindValue(normalizePath(newThumbPath));
        q.addBindValue(id);
    } else {
        q.prepare(QStringLiteral(
            "UPDATE screenshots "
            "SET annotation_json = ?, "
            "    sync_state = CASE WHEN sync_state IN (2, 3) THEN 1 ELSE sync_state END "
            "WHERE id = ?;"));
        q.addBindValue(nonNullText(annotationJson));
        q.addBindValue(id);
    }
    if (!q.exec() || q.numRowsAffected() == 0) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    return true;
}

bool ScreenshotLibraryStore::setPinned(qint64 id, bool pinned, QString* errorOut) {
    if (!m_open || id <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid database state or record id.");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE screenshots "
        "SET is_pinned = ?, "
        "    sync_state = CASE WHEN sync_state IN (2, 3) THEN 1 ELSE sync_state END "
        "WHERE id = ?;"));
    q.addBindValue(pinned ? 1 : 0);
    q.addBindValue(id);
    if (!q.exec() || q.numRowsAffected() == 0) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    return true;
}

bool ScreenshotLibraryStore::setTags(qint64 id, const QString& tags, QString* errorOut) {
    if (!m_open || id <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid database state or record id.");
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!beginImmediateTx(db, errorOut))
        return false;
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE screenshots "
        "SET tags = ?, "
        "    sync_state = CASE WHEN sync_state IN (2, 3) THEN 1 ELSE sync_state END "
        "WHERE id = ?;"));
    q.addBindValue(nonNullText(tags));
    q.addBindValue(id);
    if (!q.exec() || q.numRowsAffected() == 0) {
        if (errorOut && errorOut->isEmpty()) {
            *errorOut = q.lastError().isValid()
                ? q.lastError().text()
                : QStringLiteral("Screenshot record not found.");
        }
        rollbackImmediateTx(db);
        return false;
    }
    if (!syncFtsRowFromLiveRecord(db, m_hasFts5, id, errorOut)) {
        rollbackImmediateTx(db);
        return false;
    }
    return commitImmediateTx(db, errorOut);
}

bool ScreenshotLibraryStore::setSyncState(qint64 id, int syncState, QString* errorOut) {
    if (!m_open || id <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid database state or record id.");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE screenshots SET sync_state = ? WHERE id = ?;"));
    q.addBindValue(syncState);
    q.addBindValue(id);
    if (!q.exec() || q.numRowsAffected() == 0) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    return true;
}

bool ScreenshotLibraryStore::compareAndSetSyncState(qint64 id,
                                                    int expectedSyncState,
                                                    int newSyncState,
                                                    QString* errorOut) {
    if (!m_open || id <= 0) {
        if (errorOut) *errorOut = QStringLiteral("Invalid database state or record id.");
        return false;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "UPDATE screenshots SET sync_state = ? WHERE id = ? AND sync_state = ?;"));
    q.addBindValue(newSyncState);
    q.addBindValue(id);
    q.addBindValue(expectedSyncState);
    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return false;
    }
    return q.numRowsAffected() > 0;
}

int ScreenshotLibraryStore::resetSyncStateWhere(int fromSyncState, int toSyncState, QString* errorOut) {
    if (!m_open) {
        if (errorOut) *errorOut = QStringLiteral("Screenshot database is not open.");
        return -1;
    }
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("UPDATE screenshots SET sync_state = ? WHERE sync_state = ?;"));
    q.addBindValue(toSyncState);
    q.addBindValue(fromSyncState);
    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return -1;
    }
    return std::max(0, q.numRowsAffected());
}

QVector<ScreenshotRecord> ScreenshotLibraryStore::recordsBySyncStates(
    const QVector<int>& syncStates,
    int limit,
    QString* errorOut) const {
    QVector<ScreenshotRecord> out;
    if (!m_open) {
        if (errorOut) *errorOut = QStringLiteral("Screenshot database is not open.");
        return out;
    }
    if (syncStates.isEmpty())
        return out;

    QStringList placeholders;
    placeholders.reserve(syncStates.size());
    for (int i = 0; i < syncStates.size(); ++i)
        placeholders.push_back(QStringLiteral("?"));

    QString sql = QStringLiteral("SELECT %1 FROM screenshots s WHERE s.sync_state IN (%2) "
                                 "ORDER BY s.created_at ASC, s.id ASC")
                      .arg(QLatin1String(kSelectColumns), placeholders.join(QStringLiteral(", ")));
    if (limit > 0)
        sql += QStringLiteral(" LIMIT ?");
    sql += QLatin1Char(';');

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(sql);
    for (const int st : syncStates)
        q.addBindValue(st);
    if (limit > 0)
        q.addBindValue(limit);

    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return out;
    }
    while (q.next())
        out.push_back(readRecordFromQuery(q));
    return out;
}

std::optional<ScreenshotRecord> ScreenshotLibraryStore::recordById(qint64 id, QString* errorOut) const {
    if (!m_open || id <= 0)
        return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT %1 FROM screenshots s WHERE s.id = ?;")
                  .arg(QLatin1String(kSelectColumns)));
    q.addBindValue(id);
    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    return readRecordFromQuery(q);
}

std::optional<ScreenshotRecord> ScreenshotLibraryStore::recordByOrigPath(const QString& origPath,
                                                                         QString* errorOut) const {
    if (!m_open || origPath.trimmed().isEmpty())
        return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT %1 FROM screenshots s WHERE s.orig_path = ?;")
                  .arg(QLatin1String(kSelectColumns)));
    q.addBindValue(normalizePath(origPath));
    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    return readRecordFromQuery(q);
}

std::optional<ScreenshotRecord> ScreenshotLibraryStore::recordByOrigStem(const QString& origStem,
                                                                         QString* errorOut) const {
    const QString stem = origStem.trimmed();
    if (!m_open || stem.isEmpty())
        return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT %1 FROM screenshots s "
        "WHERE s.orig_path LIKE ? ESCAPE '\\' "
        "ORDER BY s.created_at DESC, s.id DESC;")
                  .arg(QLatin1String(kSelectColumns)));
    q.addBindValue(QStringLiteral("%/") + escapeLikePattern(stem) + QStringLiteral(".%"));
    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return std::nullopt;
    }
    while (q.next()) {
        ScreenshotRecord rec = readRecordFromQuery(q);
        if (QFileInfo(rec.origPath).completeBaseName().compare(stem, Qt::CaseInsensitive) == 0)
            return rec;
    }
    return std::nullopt;
}

std::optional<ScreenshotRecord> ScreenshotLibraryStore::recordBySha256(const QString& sha256,
                                                                       QString* errorOut) const {
    if (!m_open || sha256.trimmed().isEmpty())
        return std::nullopt;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(QStringLiteral(
        "SELECT %1 FROM screenshots s WHERE s.sha256 = ? ORDER BY s.created_at DESC LIMIT 1;")
                  .arg(QLatin1String(kSelectColumns)));
    q.addBindValue(sha256.trimmed().toLower());
    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return std::nullopt;
    }
    if (!q.next())
        return std::nullopt;
    return readRecordFromQuery(q);
}

QVector<ScreenshotRecord> ScreenshotLibraryStore::queryRecords(const ScreenshotQueryFilter& filter,
                                                               QString* errorOut) const {
    QVector<ScreenshotRecord> out;
    if (!m_open) {
        if (errorOut) *errorOut = QStringLiteral("Screenshot database is not open.");
        return out;
    }

    QStringList whereClauses;
    QVariantList bindValues;

    if (filter.pinnedOnly)
        whereClauses.push_back(QStringLiteral("s.is_pinned = 1"));
    if (!filter.sourceApp.trimmed().isEmpty()) {
        whereClauses.push_back(QStringLiteral("s.source_app = ?"));
        bindValues.push_back(filter.sourceApp.trimmed());
    }
    if (!filter.formatUpper.trimmed().isEmpty()) {
        whereClauses.push_back(QStringLiteral("s.format = ?"));
        bindValues.push_back(filter.formatUpper.trimmed().toUpper());
    }
    if (filter.createdAfterMs > 0) {
        whereClauses.push_back(QStringLiteral("s.created_at >= ?"));
        bindValues.push_back(filter.createdAfterMs);
    }
    if (filter.createdBeforeMs > 0) {
        whereClauses.push_back(QStringLiteral("s.created_at <= ?"));
        bindValues.push_back(filter.createdBeforeMs);
    }

    const QString queryText = filter.queryText.trimmed();
    if (!queryText.isEmpty()) {
        // F-C2: Tokenize on whitespace into AND-conjoined per-token clauses so mixed ASCII + CJK
        // cross-field queries (e.g. "Chrome 报错") match source_app AND window_title/ocr_text/tags.
        static const QRegularExpression kWsRx(QStringLiteral("\\s+"));
        QStringList rawTokens = queryText.split(kWsRx, Qt::SkipEmptyParts);
        if (rawTokens.size() > 16)
            rawTokens.resize(16);

        for (const QString& tok : std::as_const(rawTokens)) {
            const QString ftsExpr = m_hasFts5 ? buildFts5MatchExpression(tok) : QString{};
            const QString likeVal = QLatin1Char('%') + escapeLikePattern(tok) + QLatin1Char('%');

            if (!ftsExpr.isEmpty() && !containsNonAsciiOrCjk(tok) && tok.size() >= 3) {
                whereClauses.push_back(QStringLiteral(
                    "(s.id IN (SELECT rowid FROM screenshots_fts WHERE screenshots_fts MATCH ?) "
                    " OR s.window_title LIKE ? ESCAPE '\\' "
                    " OR s.source_app LIKE ? ESCAPE '\\' "
                    " OR s.ocr_text LIKE ? ESCAPE '\\' "
                    " OR s.tags LIKE ? ESCAPE '\\')"));
                bindValues.push_back(ftsExpr);
                bindValues.push_back(likeVal);
                bindValues.push_back(likeVal);
                bindValues.push_back(likeVal);
                bindValues.push_back(likeVal);
            } else {
                whereClauses.push_back(QStringLiteral(
                    "(s.window_title LIKE ? ESCAPE '\\' "
                    " OR s.source_app LIKE ? ESCAPE '\\' "
                    " OR s.ocr_text LIKE ? ESCAPE '\\' "
                    " OR s.tags LIKE ? ESCAPE '\\')"));
                bindValues.push_back(likeVal);
                bindValues.push_back(likeVal);
                bindValues.push_back(likeVal);
                bindValues.push_back(likeVal);
            }
        }
    }

    QString sql = QStringLiteral("SELECT %1 FROM screenshots s").arg(QLatin1String(kSelectColumns));
    if (!whereClauses.isEmpty())
        sql += QStringLiteral(" WHERE ") + whereClauses.join(QStringLiteral(" AND "));
    sql += filter.pinnedFirst
        ? QStringLiteral(" ORDER BY s.is_pinned DESC, s.created_at DESC, s.id DESC")
        : QStringLiteral(" ORDER BY s.created_at DESC, s.id DESC");
    if (filter.limit > 0) {
        sql += QStringLiteral(" LIMIT ?");
        bindValues.push_back(filter.limit);
    }
    sql += QLatin1Char(';');

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    q.prepare(sql);
    for (const QVariant& val : bindValues)
        q.addBindValue(val);

    if (!q.exec()) {
        if (errorOut) *errorOut = q.lastError().text();
        return out;
    }
    while (q.next())
        out.push_back(readRecordFromQuery(q));
    return out;
}

QStringList ScreenshotLibraryStore::distinctSourceApps(QString* errorOut) const {
    QStringList apps;
    if (!m_open)
        return apps;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT DISTINCT source_app FROM screenshots "
            "WHERE source_app <> '' ORDER BY source_app COLLATE NOCASE ASC;"))) {
        if (errorOut) *errorOut = q.lastError().text();
        return apps;
    }
    while (q.next())
        apps.push_back(q.value(0).toString());
    return apps;
}

ScreenshotStorageSummary ScreenshotLibraryStore::storageSummary(QString* errorOut,
                                                                bool statThumbFiles) const {
    ScreenshotStorageSummary sum;
    if (!m_open)
        return sum;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT COUNT(*), "
            "       COALESCE(SUM(CASE WHEN is_pinned <> 0 THEN 1 ELSE 0 END), 0), "
            "       COALESCE(SUM(CASE WHEN format = 'JXL' THEN 1 ELSE 0 END), 0), "
            "       COALESCE(SUM(CASE WHEN format = 'PNG' THEN 1 ELSE 0 END), 0), "
            "       COALESCE(SUM(file_size), 0) "
            "FROM screenshots;"))
        || !q.next()) {
        if (errorOut) *errorOut = q.lastError().text();
        return sum;
    }
    sum.totalCount     = q.value(0).toInt();
    sum.pinnedCount    = q.value(1).toInt();
    sum.jxlCount       = q.value(2).toInt();
    sum.pngCount       = q.value(3).toInt();
    sum.totalOrigBytes = q.value(4).toLongLong();

    if (statThumbFiles) {
        QSqlQuery tq(db);
        if (tq.exec(QStringLiteral("SELECT thumb_path FROM screenshots WHERE thumb_path <> '';"))) {
            while (tq.next()) {
                const QFileInfo fi(tq.value(0).toString());
                if (fi.exists())
                    sum.totalThumbBytes += fi.size();
            }
        }
    }
    return sum;
}

int ScreenshotLibraryStore::deleteRecords(const QVector<qint64>& ids,
                                          bool removeDiskFiles,
                                          QString* errorOut) {
    if (!m_open || ids.isEmpty())
        return 0;

    QVector<QPair<QString, QString>> filesToRemove;
    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    if (!beginImmediateTx(db, errorOut))
        return 0;

    int deleted = 0;
    for (const qint64 id : ids) {
        if (id <= 0)
            continue;
        if (removeDiskFiles) {
            QSqlQuery sel(db);
            sel.prepare(QStringLiteral("SELECT orig_path, thumb_path FROM screenshots WHERE id = ?;"));
            sel.addBindValue(id);
            if (sel.exec() && sel.next()) {
                filesToRemove.push_back({sel.value(0).toString(), sel.value(1).toString()});
            }
        }
        QSqlQuery del(db);
        del.prepare(QStringLiteral("DELETE FROM screenshots WHERE id = ?;"));
        del.addBindValue(id);
        if (!del.exec()) {
            if (errorOut) *errorOut = del.lastError().text();
            rollbackImmediateTx(db);
            return 0;
        }
        if (del.numRowsAffected() > 0) {
            ++deleted;
            if (!deleteFtsRow(id, errorOut)) {
                rollbackImmediateTx(db);
                return 0;
            }
        }
    }

    if (!commitImmediateTx(db, errorOut))
        return 0;

    if (removeDiskFiles) {
        for (const auto& pair : filesToRemove) {
            if (!pair.first.isEmpty())
                QFile::remove(pair.first);
            if (!pair.second.isEmpty())
                QFile::remove(pair.second);
        }
    }
    return deleted;
}

ScreenshotCleanupResult ScreenshotLibraryStore::enforceRetentionPolicy(
    const ScreenshotRetentionPolicy& policy,
    const QString& activeOpenOrigPath,
    QString* errorOut) {
    ScreenshotCleanupResult result;
    if (!m_open || (policy.maxAgeDays <= 0 && policy.maxTotalBytes <= 0))
        return result;

    const QString protectedPath = normalizePath(activeOpenOrigPath);
    const QString protectedStagedStem = [&]() -> QString {
        if (protectedPath.isEmpty())
            return {};
        const QFileInfo fi(protectedPath);
        if (fi.suffix().compare(QStringLiteral("png"), Qt::CaseInsensitive) != 0)
            return {};
        if (!fi.path().endsWith(QStringLiteral("/JanusPic/screenshot-drag"), Qt::CaseInsensitive))
            return {};
        const QString base = fi.completeBaseName();
        const qsizetype us = base.lastIndexOf(QLatin1Char('_'));
        if (us <= 0 || (base.size() - us - 1) != 16)
            return {};
        for (qsizetype i = us + 1; i < base.size(); ++i) {
            const QChar ch = base.at(i);
            const bool hex = (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                          || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
                          || (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'));
            if (!hex)
                return {};
        }
        return base.left(us);
    }();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 cutoffMs = (policy.maxAgeDays > 0)
        ? (nowMs - static_cast<qint64>(policy.maxAgeDays) * 86400000LL)
        : 0;

    QSqlDatabase db = QSqlDatabase::database(m_connection, false);
    QSqlQuery q(db);
    // Fetch all unpinned items ordered oldest-first (is_pinned == 1 is strictly exempt!).
    if (!q.exec(QStringLiteral(
            "SELECT id, created_at, file_size, orig_path "
            "FROM screenshots "
            "WHERE is_pinned = 0 "
            "ORDER BY created_at ASC, id ASC;"))) {
        if (errorOut) *errorOut = q.lastError().text();
        return result;
    }

    struct Candidate {
        qint64  id = 0;
        qint64  createdAt = 0;
        qint64  fileSize = 0;
        QString origPath;
    };
    QVector<Candidate> unpinned;
    while (q.next()) {
        unpinned.push_back({q.value(0).toLongLong(),
                            q.value(1).toLongLong(),
                            q.value(2).toLongLong(),
                            normalizePath(q.value(3).toString())});
    }

    // F-C5: Query totalOrigBytes directly in SQL without per-row filesystem QFileInfo stat calls.
    qint64 totalBytes = storageSummary(nullptr, /*statThumbFiles=*/false).totalOrigBytes;
    QVector<qint64> idsToPurge;
    qint64 bytesToFree = 0;

    for (const Candidate& c : unpinned) {
        if (!protectedPath.isEmpty()
            && QString::compare(c.origPath, protectedPath, Qt::CaseInsensitive) == 0) {
            continue;
        }
        if (!protectedStagedStem.isEmpty()
            && QFileInfo(c.origPath).completeBaseName().compare(
                   protectedStagedStem, Qt::CaseInsensitive) == 0) {
            continue;
        }
        const bool expiredByAge = (policy.maxAgeDays > 0 && c.createdAt < cutoffMs);
        const bool overSpaceCap = (policy.maxTotalBytes > 0 && (totalBytes - bytesToFree) > policy.maxTotalBytes);
        if (expiredByAge || overSpaceCap) {
            idsToPurge.push_back(c.id);
            bytesToFree += c.fileSize;
        }
    }

    if (!idsToPurge.isEmpty()) {
        const int removed = deleteRecords(idsToPurge, true, errorOut);
        if (removed > 0) {
            result.removedCount = removed;
            result.freedBytes = bytesToFree;
        }
    }
    return result;
}

}  // namespace janus::core
