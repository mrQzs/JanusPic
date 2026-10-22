#include "FavoritesStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace {

// 实例唯一的 QSqlDatabase 连接名。注意：本文件可能同时编译进插件 DLL 与
// 测试 exe，static 计数器会在每个模块各有一份并都从 0 起——同名连接会被
// QSqlDatabase::addDatabase 顶替，悄悄杀掉另一个模块的连接。改用 QUuid
// 保证进程内全局唯一。
QString nextConnectionName() {
    return QStringLiteral("janus_favorites_")
           + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

// 文件内容 sha1（hex）。分块读，避免整图入内存；失败返回空串。
QString sha1OfFile(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha1);
    if (!hash.addData(&f)) return {};
    return QString::fromLatin1(hash.result().toHex());
}

QString normalized(const QString& filePath) {
    return QDir::cleanPath(QFileInfo(filePath).absoluteFilePath());
}

}  // namespace

FavoritesStore::FavoritesStore(const QString& dbPath)
    : m_connection(nextConnectionName()) {
    const QFileInfo info(dbPath);
    if (!QDir().mkpath(info.absolutePath())) return;

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    db.setDatabaseName(dbPath);
    if (!db.open()) return;

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS favorites ("
            " path TEXT PRIMARY KEY,"
            " sha1 TEXT NOT NULL,"
            " added_at INTEGER NOT NULL)"))) return;
    // P02 收藏集:旧库无 collection 列时补列。先 PRAGMA 探测,只有确实
    // 缺列才 ALTER,迁移失败(锁/IO/权限)记日志并按无收藏集降级,不与
    // "列已存在"混淆(Codex review 高级项)。
    bool hasCollectionCol = false;
    QSqlQuery probe(db);
    if (probe.exec(QStringLiteral("PRAGMA table_info(favorites)"))) {
        while (probe.next()) {
            if (probe.value(1).toString() == QStringLiteral("collection")) {
                hasCollectionCol = true;
                break;
            }
        }
    }
    if (!hasCollectionCol) {
        QSqlQuery mig(db);
        if (!mig.exec(QStringLiteral(
                "ALTER TABLE favorites ADD COLUMN collection TEXT NOT NULL DEFAULT ''"))) {
            qWarning("FavoritesStore: collection 列迁移失败: %s",
                     qPrintable(mig.lastError().text()));
        }
    }
    if (!query.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_favorites_sha1 ON favorites(sha1)"))) return;
    m_valid = true;
}

FavoritesStore::~FavoritesStore() {
    {
        QSqlDatabase db = QSqlDatabase::database(m_connection, /*open=*/false);
        if (db.isValid() && db.isOpen()) db.close();
    }
    // QSqlDatabase 句柄须先离开作用域才能安全移除连接。
    QSqlDatabase::removeDatabase(m_connection);
}

bool FavoritesStore::isValid() const noexcept { return m_valid; }

bool FavoritesStore::add(const QString& filePath) {
    if (!m_valid) return false;
    const QString path = normalized(filePath);
    const QString sha1 = sha1OfFile(path);
    if (sha1.isEmpty()) return false;   // 文件不可读：无法建立内容 key

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);

    // 已按路径收藏：内容可能已变化，仅刷新 sha1。
    query.prepare(QStringLiteral("UPDATE favorites SET sha1 = ? WHERE path = ?"));
    query.addBindValue(sha1);
    query.addBindValue(path);
    if (!query.exec()) return false;
    if (query.numRowsAffected() > 0) return true;

    // 同内容旧记录（文件被移动）：迁移到新路径，保留收藏时间。
    query.prepare(QStringLiteral("UPDATE favorites SET path = ? WHERE sha1 = ?"));
    query.addBindValue(path);
    query.addBindValue(sha1);
    if (!query.exec()) return false;
    if (query.numRowsAffected() > 0) return true;

    query.prepare(QStringLiteral(
        "INSERT INTO favorites (path, sha1, added_at) VALUES (?, ?, ?)"));
    query.addBindValue(path);
    query.addBindValue(sha1);
    query.addBindValue(QDateTime::currentMSecsSinceEpoch());
    return query.exec();
}

bool FavoritesStore::remove(const QString& filePath) {
    if (!m_valid) return false;
    const QString path = normalized(filePath);

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM favorites WHERE path = ?"));
    query.addBindValue(path);
    if (!query.exec()) return false;
    if (query.numRowsAffected() > 0) return true;

    // 路径未命中：文件可能被移动过，按内容 sha1 删。
    const QString sha1 = sha1OfFile(path);
    if (sha1.isEmpty()) return false;
    query.prepare(QStringLiteral("DELETE FROM favorites WHERE sha1 = ?"));
    query.addBindValue(sha1);
    if (!query.exec()) return false;
    return query.numRowsAffected() > 0;
}

bool FavoritesStore::contains(const QString& filePath) const {
    if (!m_valid) return false;
    const QString path = normalized(filePath);

    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT 1 FROM favorites WHERE path = ? LIMIT 1"));
    query.addBindValue(path);
    if (query.exec() && query.next()) return true;

    const QString sha1 = sha1OfFile(path);
    if (sha1.isEmpty()) return false;
    query.prepare(QStringLiteral("SELECT 1 FROM favorites WHERE sha1 = ? LIMIT 1"));
    query.addBindValue(sha1);
    return query.exec() && query.next();
}

bool FavoritesStore::toggle(const QString& filePath) {
    if (!m_valid) return false;
    if (contains(filePath)) {
        remove(filePath);
        return false;
    }
    return add(filePath);
}

QStringList FavoritesStore::allPaths() const {
    QStringList out;
    if (!m_valid) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT path FROM favorites ORDER BY added_at DESC, rowid DESC"))) return out;
    while (query.next()) out << query.value(0).toString();
    return out;
}

int FavoritesStore::count() const {
    if (!m_valid) return 0;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("SELECT COUNT(*) FROM favorites")) || !query.next())
        return 0;
    return query.value(0).toInt();
}

bool FavoritesStore::exportM3u(const QString& outPath, const QString& collection) const {
    if (!m_valid) return false;
    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("#EXTM3U\n");
    const QStringList paths = collection.isEmpty() ? allPaths() : pathsInCollection(collection);
    for (const QString& p : paths) {
        f.write(p.toUtf8());
        f.write("\n");
    }
    return true;
}

bool FavoritesStore::exportJson(const QString& outPath) const {
    if (!m_valid) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT path, sha1, added_at FROM favorites"
            " ORDER BY added_at DESC, rowid DESC"))) return false;

    QJsonArray favorites;
    while (query.next()) {
        QJsonObject entry;
        entry.insert(QStringLiteral("path"),    query.value(0).toString());
        entry.insert(QStringLiteral("sha1"),    query.value(1).toString());
        entry.insert(QStringLiteral("addedAt"), query.value(2).toDouble());
        favorites.append(entry);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("favorites"), favorites);

    QFile f(outPath);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}

bool FavoritesStore::setCollection(const QString& filePath, const QString& name) {
    // 存在性单独判定:UPDATE 同值时部分驱动 numRowsAffected 返回 0,
    // 不能当失败(Codex review 中级项)。
    if (!m_valid || !contains(filePath)) return false;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "UPDATE favorites SET collection = :c WHERE path = :p"));
    query.bindValue(QStringLiteral(":c"), name);
    query.bindValue(QStringLiteral(":p"), filePath);
    return query.exec();
}

QString FavoritesStore::collectionOf(const QString& filePath) const {
    if (!m_valid) return {};
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT collection FROM favorites WHERE path = :p"));
    query.bindValue(QStringLiteral(":p"), filePath);
    if (!query.exec() || !query.next()) return {};
    return query.value(0).toString();
}

QStringList FavoritesStore::collections() const {
    QStringList out;
    if (!m_valid) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT DISTINCT collection FROM favorites "
            "WHERE collection <> '' ORDER BY collection")))
        return out;
    while (query.next()) out << query.value(0).toString();
    return out;
}

QStringList FavoritesStore::pathsInCollection(const QString& name) const {
    if (name.isEmpty()) return allPaths();
    QStringList out;
    if (!m_valid) return out;
    QSqlDatabase db = QSqlDatabase::database(m_connection);
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT path FROM favorites WHERE collection = :c ORDER BY added_at DESC"));
    query.bindValue(QStringLiteral(":c"), name);
    if (!query.exec()) return out;
    while (query.next()) out << query.value(0).toString();
    return out;
}
