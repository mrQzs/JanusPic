#include "janus/core/EditRecord.h"

#include "janus/base/PathSemantics.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace janus::core {

namespace {

constexpr int kSchema = 1;
constexpr qint64 kFingerprintChunk = 64 * 1024;

QString indexKey(const QString& path, int page) {
    return janus::base::PathSemantics::canonicalCompareKey(path)
         + QLatin1Char('|') + QString::number(page);
}

bool writeAtomically(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

QJsonObject readJsonObject(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

qint64 directoryBytes(const QString& dir) {
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files);
    while (it.hasNext()) total += QFileInfo(it.next()).size();
    return total;
}

}  // namespace

bool EditStep::operator==(const EditStep& o) const {
    return id == o.id && kind == o.kind && opId == o.opId && opVersion == o.opVersion
        && params == o.params && enabled == o.enabled && rasterBlob == o.rasterBlob
        && title == o.title && detail == o.detail;
}

QByteArray editRecordToJson(const EditRecord& r) {
    QJsonArray steps;
    for (const EditStep& s : r.steps) {
        steps.append(QJsonObject{
            {QStringLiteral("id"), s.id.toString(QUuid::WithoutBraces)},
            {QStringLiteral("kind"), s.kind == EditStep::Kind::Raster ? QStringLiteral("raster")
                                                                       : QStringLiteral("param")},
            {QStringLiteral("op"), s.opId},
            {QStringLiteral("opVersion"), s.opVersion},
            {QStringLiteral("params"), QJsonObject::fromVariantMap(s.params)},
            {QStringLiteral("enabled"), s.enabled},
            {QStringLiteral("blob"), s.rasterBlob},
            {QStringLiteral("title"), s.title},
            {QStringLiteral("detail"), s.detail}});
    }
    const QJsonObject root{
        {QStringLiteral("schema"), r.schema},
        {QStringLiteral("path"), r.path},
        {QStringLiteral("page"), r.page},
        {QStringLiteral("size"), QString::number(r.size)},
        {QStringLiteral("modified"), r.modified.toString(Qt::ISODateWithMs)},
        {QStringLiteral("fingerprint"), QString::fromLatin1(r.fingerprint)},
        {QStringLiteral("updated"), r.updated.toString(Qt::ISODateWithMs)},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("source"), QJsonObject::fromVariantMap(r.source)}};
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool editRecordFromJson(const QByteArray& json, EditRecord* out) {
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject() || !out) return false;
    const QJsonObject root = doc.object();
    const int schema = root.value(QStringLiteral("schema")).toInt(0);
    if (schema < 1 || schema > kSchema) return false;
    EditRecord r;
    r.schema = schema;
    r.path = root.value(QStringLiteral("path")).toString();
    r.page = root.value(QStringLiteral("page")).toInt();
    r.size = root.value(QStringLiteral("size")).toString().toLongLong();
    r.modified = QDateTime::fromString(root.value(QStringLiteral("modified")).toString(), Qt::ISODateWithMs);
    r.fingerprint = root.value(QStringLiteral("fingerprint")).toString().toLatin1();
    r.updated = QDateTime::fromString(root.value(QStringLiteral("updated")).toString(), Qt::ISODateWithMs);
    r.source = root.value(QStringLiteral("source")).toObject().toVariantMap();
    for (const QJsonValue& v : root.value(QStringLiteral("steps")).toArray()) {
        const QJsonObject o = v.toObject();
        EditStep s;
        const QUuid id(o.value(QStringLiteral("id")).toString());
        if (!id.isNull()) s.id = id;
        s.kind = o.value(QStringLiteral("kind")).toString() == QLatin1String("raster")
            ? EditStep::Kind::Raster : EditStep::Kind::Parametric;
        s.opId = o.value(QStringLiteral("op")).toString();
        s.opVersion = o.value(QStringLiteral("opVersion")).toInt(1);
        s.params = o.value(QStringLiteral("params")).toObject().toVariantMap();
        s.enabled = o.value(QStringLiteral("enabled")).toBool(true);
        s.rasterBlob = o.value(QStringLiteral("blob")).toString();
        s.title = o.value(QStringLiteral("title")).toString();
        s.detail = o.value(QStringLiteral("detail")).toString();
        r.steps.append(s);
    }
    *out = r;
    return true;
}

QByteArray fileFingerprint(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const qint64 size = file.size();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArray::number(size));
    hash.addData(file.read(kFingerprintChunk));
    if (size > 2 * kFingerprintChunk) {
        if (!file.seek(size - kFingerprintChunk)) return {};
        hash.addData(file.read(kFingerprintChunk));
    }
    return hash.result().toHex();
}

EditRecordStore::EditRecordStore(QString rootDir) : m_root(std::move(rootDir)) {}

QString EditRecordStore::keyFor(const QByteArray& fingerprint, int page) {
    return QString::fromLatin1(fingerprint.left(16)) + QStringLiteral("-p") + QString::number(page);
}

QString EditRecordStore::recordDir(const QString& key) const {
    return m_root + QLatin1Char('/') + key;
}

void EditRecordStore::invalidateCache() const {
    m_cacheValid = false;
    m_cachedIndex = {};
    m_cachedDirSizes.clear();
}

void EditRecordStore::ensureCacheSynced() const {
    if (m_root.isEmpty()) {
        invalidateCache();
        return;
    }
    const QFileInfo rootInfo(m_root);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        invalidateCache();
        return;
    }
    const QFileInfo idxInfo(m_root + QStringLiteral("/index.json"));
    const bool idxExists = idxInfo.exists();
    const qint64 idxSize = idxExists ? idxInfo.size() : -1;
    const QDateTime idxMtime = idxExists ? idxInfo.lastModified() : QDateTime{};
    const QDateTime rootMtime = rootInfo.lastModified();
    if (m_cacheValid
        && m_cachedRootMtime == rootMtime
        && m_cachedIndexExists == idxExists
        && m_cachedIndexSize == idxSize
        && m_cachedIndexMtime == idxMtime) {
        return;
    }
    m_cachedIndex = idxExists ? readJsonObject(idxInfo.absoluteFilePath()) : QJsonObject{};
    m_cachedDirSizes.clear();
    for (const QFileInfo& d : QDir(m_root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString dirKey = d.fileName();
        const auto r = readRecord(dirKey);
        m_cachedDirSizes.insert(dirKey, r ? r->size : -1);
    }
    m_cachedRootMtime = rootMtime;
    m_cachedIndexExists = idxExists;
    m_cachedIndexSize = idxSize;
    m_cachedIndexMtime = idxMtime;
    m_cacheValid = true;
}

QString EditRecordStore::readIndex(const QString& path, int page) const {
    ensureCacheSynced();
    if (!m_cacheValid || m_cachedIndex.isEmpty()) return {};
    return m_cachedIndex.value(indexKey(path, page)).toString();
}

void EditRecordStore::writeIndex(const QString& path, int page, const QString& key) {
    QDir().mkpath(m_root);
    QJsonObject index = readJsonObject(m_root + QStringLiteral("/index.json"));
    if (key.isEmpty()) index.remove(indexKey(path, page));
    else index.insert(indexKey(path, page), key);
    writeAtomically(m_root + QStringLiteral("/index.json"), QJsonDocument(index).toJson(QJsonDocument::Compact));
    invalidateCache();
}

std::optional<EditRecord> EditRecordStore::readRecord(const QString& key) const {
    QFile file(recordDir(key) + QStringLiteral("/stack.json"));
    EditRecord r;
    if (!file.open(QIODevice::ReadOnly) || !editRecordFromJson(file.readAll(), &r)) return std::nullopt;
    return r;
}

std::optional<EditRecord> EditRecordStore::lookup(const QString& path, int page, bool* staleOut) {
    if (staleOut) *staleOut = false;
    ensureCacheSynced();
    if (m_cachedDirSizes.isEmpty()) return std::nullopt;

    const QFileInfo info(path);
    if (!info.isFile()) return std::nullopt;

    QByteArray fingerprint;
    bool fingerprintComputed = false;
    auto ensureFingerprint = [&]() -> const QByteArray& {
        if (!fingerprintComputed) {
            fingerprint = fileFingerprint(path);
            fingerprintComputed = true;
        }
        return fingerprint;
    };

    if (!m_cachedIndex.isEmpty()) {
        if (const QString key = m_cachedIndex.value(indexKey(path, page)).toString(); !key.isEmpty()) {
            if (auto r = readRecord(key)) {
                if (r->size == info.size() && r->modified == info.lastModified()) {
                    return r;   // 路径、大小、修改时间都对得上:不用再读文件算指纹
                }
                const QByteArray& fp = ensureFingerprint();
                if (!fp.isEmpty() && r->fingerprint == fp) {
                    r->path = info.absoluteFilePath();
                    r->size = info.size();
                    r->modified = info.lastModified();
                    save(*r);
                    return r;
                }
                if (staleOut) *staleOut = true;
            }
        }
    }

    const QString pageSuffix = QStringLiteral("-p") + QString::number(page);
    bool hasSizeCandidate = false;
    for (auto it = m_cachedDirSizes.cbegin(); it != m_cachedDirSizes.cend(); ++it) {
        if (it.key().endsWith(pageSuffix) && (it.value() < 0 || it.value() == info.size())) {
            hasSizeCandidate = true;
            break;
        }
    }
    if (!hasSizeCandidate) return std::nullopt;

    const QByteArray& fp = ensureFingerprint();
    if (fp.isEmpty()) return std::nullopt;
    const QString key = keyFor(fp, page);
    auto r = readRecord(key);
    if (!r || r->fingerprint != fp) return std::nullopt;
    if (staleOut) *staleOut = false;
    if (r->path != info.absoluteFilePath() || r->modified != info.lastModified()) {
        // 文件被移动 / 改名,或只是修改时间变了(复制、同步盘):内容没变,改到新位置。
        r->path = info.absoluteFilePath();
        r->size = info.size();
        r->modified = info.lastModified();
        save(*r);
    }
    return r;
}

std::optional<EditRecord> EditRecordStore::find(const QString& path, int page) {
    return lookup(path, page, nullptr);
}

bool EditRecordStore::hasStaleRecord(const QString& path, int page) {
    bool stale = false;
    lookup(path, page, &stale);
    return stale;
}

bool EditRecordStore::save(const EditRecord& record, const QHash<QString, QImage>& newBlobs,
                           const QSet<QString>& keepBlobs) {
    if (record.fingerprint.isEmpty()) return false;
    const QString key = keyFor(record.fingerprint, record.page);
    const QString dir = recordDir(key);
    if (!QDir().mkpath(dir)) return false;
    for (auto it = newBlobs.cbegin(); it != newBlobs.cend(); ++it) {
        QSaveFile file(dir + QLatin1Char('/') + it.key());
        if (!file.open(QIODevice::WriteOnly) || !it.value().save(&file, "PNG") || !file.commit()) return false;
    }
    if (!writeAtomically(dir + QStringLiteral("/stack.json"), editRecordToJson(record))) return false;
    // 不再被引用的像素步骤图(撤销 / 删除后留下的)一并清掉。
    QSet<QString> referenced = keepBlobs;
    referenced << QStringLiteral("stack.json");
    for (const EditStep& s : record.steps)
        if (!s.rasterBlob.isEmpty()) referenced << s.rasterBlob;
    for (const QFileInfo& f : QDir(dir).entryInfoList(QDir::Files))
        if (!referenced.contains(f.fileName())) QFile::remove(f.absoluteFilePath());
    writeIndex(record.path, record.page, key);
    return true;
}

QImage EditRecordStore::loadBlob(const EditRecord& record, const QString& blobName) const {
    if (blobName.isEmpty() || blobName.contains(QLatin1Char('/')) || blobName.contains(QLatin1Char('\\')))
        return {};
    return QImage(recordDir(keyFor(record.fingerprint, record.page)) + QLatin1Char('/') + blobName);
}

bool EditRecordStore::remove(const QString& path, int page) {
    const QString key = readIndex(path, page);
    writeIndex(path, page, QString());
    const bool ok = key.isEmpty() || QDir(recordDir(key)).removeRecursively();
    invalidateCache();
    return ok;
}

QString EditRecordStore::resolveRoot(const QString& configuredDir) {
    if (!configuredDir.isEmpty()) return configuredDir;
    if (QCoreApplication::applicationName() != QLatin1String("JanusPic")) return {};
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/edits");
}

qint64 EditRecordStore::totalBytes() const {
    qint64 total = 0;
    QDirIterator it(m_root, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) total += QFileInfo(it.next()).size();
    return total;
}

bool EditRecordStore::clearAll() {
    const bool ok = m_root.isEmpty() || !QDir(m_root).exists() || QDir(m_root).removeRecursively();
    invalidateCache();
    return ok;
}

int EditRecordStore::prune(qint64 maxBytes) {
    struct Entry { QString key; QDateTime updated; qint64 bytes; };
    QVector<Entry> entries;
    qint64 total = 0;
    for (const QFileInfo& d : QDir(m_root).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto r = readRecord(d.fileName());
        const qint64 bytes = directoryBytes(d.absoluteFilePath());
        total += bytes;
        entries.push_back({d.fileName(), r ? r->updated : QDateTime(), bytes});
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.updated < b.updated; });
    int removed = 0;
    for (const Entry& e : entries) {
        if (total <= maxBytes) break;
        if (QDir(recordDir(e.key)).removeRecursively()) {
            total -= e.bytes;
            ++removed;
        }
    }
    if (removed > 0) invalidateCache();
    return removed;
}

}  // namespace janus::core
