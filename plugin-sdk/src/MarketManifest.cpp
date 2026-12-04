#include "MarketManifest.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QVersionNumber>
#include <cmath>

namespace janus::plugin::market::detail {
QString hash(const QByteArray& bytes) { return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()); }
bool sha(const QString& value) { return QRegularExpression(QStringLiteral("^[a-f0-9]{64}$")).match(value).hasMatch(); }
bool idValid(const QString& id) {
    return id.size() <= 128 && QRegularExpression(QStringLiteral("^[a-z][a-z0-9]*(?:\\.[a-z0-9][a-z0-9-]*)+$")).match(id).hasMatch();
}
bool versionValid(const QString& version) {
    if (!QRegularExpression(QStringLiteral("^(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})\\.(0|[1-9][0-9]{0,4})$")).match(version).hasMatch()) return false;
    for (const auto& part : version.split('.')) if (part.toInt() > 65535) return false;
    return true;
}
bool newer(const QString& a, const QString& b) { return QVersionNumber::compare(QVersionNumber::fromString(a), QVersionNumber::fromString(b)) > 0; }
bool integer(const QJsonValue& value, qint64 minimum, qint64 maximum) {
    const double number = value.toDouble(-1);
    return value.isDouble() && std::isfinite(number) && number == std::floor(number) && number >= minimum && number <= maximum;
}
static bool safePath(const QString& path) {
    if (path.isEmpty() || path.size() > 220 || path.startsWith('/') || path.endsWith('/')) return false;
    static const QRegularExpression segment(QStringLiteral("^[A-Za-z0-9_][A-Za-z0-9_.-]*$"));
    static const QRegularExpression reserved(QStringLiteral("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\\.|$)"), QRegularExpression::CaseInsensitiveOption);
    for (const auto& part : path.split('/'))
        if (!segment.match(part).hasMatch() || part.endsWith('.') || reserved.match(part).hasMatch()) return false;
    return true;
}
bool validDownloadUrl(const QUrl& url) {
    return url.isValid() && url.scheme() == QStringLiteral("https") && !url.host().isEmpty()
        && url.userInfo().isEmpty() && (url.port(-1) == -1 || url.port() == 443)
        && !url.hasFragment() && !url.hasQuery();
}
static Host parseHost(const QJsonObject& object) {
    return {object.value("version").toString(), object.value("qtVersion").toString(), object.value("abi").toString(),
            object.value("platform").toString(), object.value("buildType").toString()};
}
bool sameHost(const Host& a, const Host& b) {
    return a.version == b.version && a.qtVersion == b.qtVersion && a.abi == b.abi && a.platform == b.platform && a.buildType == b.buildType;
}
static bool validMetadata(const QJsonObject& json) {
    if (!integer(json.value("manifest_version"), 1, 1) || !integer(json.value("tier"), 0, 7)
        || !json.value("lazy").isBool() || !idValid(json.value("id").toString())
        || !versionValid(json.value("version").toString()) || json.value("name").toString().isEmpty()
        || json.value("name").toString().size() > 160 || json.value("author").toString().size() > 160
        || json.value("license").toString().size() > 160 || json.value("category").toString().size() > 80
        || json.value("abi").toString().isEmpty() || json.value("abi").toString().size() > 80
        || json.value("load_mode").toString() != QStringLiteral("in-process")) return false;
    for (const auto* name : {"permissions", "depends_on", "third_party", "ui_anchors"}) {
        if (!json.value(QLatin1String(name)).isArray() || json.value(QLatin1String(name)).toArray().size() > 64) return false;
        for (const auto& value : json.value(QLatin1String(name)).toArray())
            if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 240) return false;
    }
    for (const auto& value : json.value("depends_on").toArray()) if (!idValid(value.toString())) return false;
    return true;
}
bool sameMetadata(const PluginMetadata& a, const PluginMetadata& b) {
    return a.manifest_version == b.manifest_version && a.id == b.id && a.name == b.name && a.version == b.version
        && a.author == b.author && a.license == b.license && a.abi == b.abi && a.category == b.category
        && a.tier == b.tier && a.load_mode == b.load_mode && a.lazy == b.lazy && a.depends_on == b.depends_on
        && a.third_party == b.third_party && a.ui_anchors == b.ui_anchors && a.permissions == b.permissions;
}
QString hostFingerprint(const Host& host) {
    return hash(QJsonDocument(QJsonArray{host.version, host.qtVersion, host.abi,
                                        host.platform, host.buildType}).toJson(QJsonDocument::Compact));
}
Package parsePackage(const QByteArray& bytes, const Host& host, const std::atomic_bool* cancel) {
    Package result;
    auto bad = [&]() -> Package { result.error = qtTrId("插件包格式、文件清单或内容校验失败。"); return result; };
    const auto object = QJsonDocument::fromJson(bytes).object();
    const auto metadata = object.value("metadata").toObject();
    const auto files = object.value("files").toArray();
    if (!integer(object.value("schema"), 1, 1) || !validMetadata(metadata) || files.isEmpty() || files.size() > 128) return bad();
    result.metadata = PluginMetadata::fromJson(metadata); result.host = parseHost(object.value("host").toObject());
    if (!sameHost(result.host, host) || result.metadata.abi != result.host.abi) {
        result.error = qtTrId("插件包与当前应用、Qt、架构或构建类型不兼容。"); return result;
    }
    const QString library = expectedLibraryName(result.metadata.id, result.host.platform);
    QSet<QString> paths;
    qint64 total = 0; bool manifestFound = false, libraryFound = false;
    for (const auto& item : files) {
        if (stopped(cancel)) return result;
        const auto file = item.toObject();
        const QString path = file.value("path").toString(), digest = file.value("sha256").toString();
        const QString key = path.toLower();
        const auto encoded = file.value("data").toString().toLatin1();
        if (!safePath(path) || !sha(digest) || paths.contains(key) || !integer(file.value("size"), 0, 32 * MiB)) return bad();
        const qint64 size = file.value("size").toInteger(); total += size;
        if (total > 48 * MiB || encoded.size() != 4 * ((size + 2) / 3)) return bad();
        for (const auto& other : paths)
            if (other.startsWith(key + '/') || key.startsWith(other + '/')) return bad();
        paths.insert(key);
        const QString suffix = QFileInfo(path).suffix().toLower();
        static const QSet<QString> resources = {"json", "txt", "md", "png", "jpg", "jpeg", "svg", "webp", "qm", "qss", "ttf", "otf", "icc", "icm"};
        if (path != library && !resources.contains(suffix)) return bad();
        const auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.size() != size || decoded.decoded.toBase64() != encoded || hash(decoded.decoded) != digest) return bad();
        if (path == QStringLiteral("plugin.json")) {
            if (QJsonDocument::fromJson(decoded.decoded).object() != metadata) return bad();
            manifestFound = true;
        }
        if (path == library) { if (!validLibraryBinary(decoded.decoded, result.host.platform)) return bad(); libraryFound = true; }
        result.files.append({path, digest, size, decoded.decoded});
    }
    if (!manifestFound || !libraryFound) return bad();
    return result;
}
Catalog parseCatalog(const QByteArray& bytes, const QDateTime& now, bool enforceExpiry) {
    Catalog result;
    const auto object = QJsonDocument::fromJson(bytes).object();
    auto bad = [&]() -> Catalog {
        result.error = qtTrId("插件目录格式或条目无效。");
        result.entries.clear();
        result.revocations.clear();
        return result;
    };
    if (!integer(object.value("schema"), 1, 1) || !object.value("entries").isArray() || object.value("entries").toArray().size() > 256) return bad();
    result.generatedAt = QDateTime::fromString(object.value("generatedAt").toString(), Qt::ISODate);
    result.expiresAt = QDateTime::fromString(object.value("expiresAt").toString(), Qt::ISODate);
    if (!result.generatedAt.isValid() || !result.expiresAt.isValid() || result.expiresAt <= result.generatedAt
        || result.generatedAt.secsTo(result.expiresAt) > 90 * 86400
        || (enforceExpiry && (result.generatedAt > now.addSecs(300) || result.expiresAt <= now))) {
        result.error = qtTrId("插件目录已过期或有效期不正确，请刷新官方目录。"); return result;
    }
    if (object.contains("revoked")) {
        if (!object.value("revoked").isArray() || object.value("revoked").toArray().size() > 256) return bad();
        QSet<QString> seenRevoked;
        for (const auto& value : object.value("revoked").toArray()) {
            if (!value.isObject()) return bad();
            const auto rev = value.toObject();
            const QString id = rev.value("id").toString();
            const auto versionVal = rev.value("version");
            if (!versionVal.isUndefined() && !versionVal.isNull() && !versionVal.isString()) return bad();
            const QString version = versionVal.toString();
            if (!idValid(id) || (!version.isEmpty() && !versionValid(version))) return bad();
            if (!rev.value("reason").isString()) return bad();
            const QString reason = rev.value("reason").toString().trimmed();
            if (reason.isEmpty() || rev.value("reason").toString().size() > 1024) return bad();
            const QString key = id + QLatin1Char('@') + version;
            if (seenRevoked.contains(key)) return bad();
            seenRevoked.insert(key);
            result.revocations.append({id, version, reason});
        }
    }
    QSet<QString> ids;
    for (const auto& value : object.value("entries").toArray()) {
        if (!value.isObject()) return bad();
        const auto entry = value.toObject(), metadata = entry.value("metadata").toObject(), package = entry.value("package").toObject();
        if (!validMetadata(metadata) || ids.contains(metadata.value("id").toString()) || entry.value("description").toString().size() > 4096
            || !integer(package.value("size"), 1, 64 * MiB) || !sha(package.value("sha256").toString())) return bad();
        Maintainer maintainer = Maintainer::Official;
        if (entry.contains("maintainer")) {
            if (!entry.value("maintainer").isString()) return bad();
            const QString rawMaintainer = entry.value("maintainer").toString();
            if (rawMaintainer == QStringLiteral("official")) maintainer = Maintainer::Official;
            else if (rawMaintainer == QStringLiteral("third-party")) maintainer = Maintainer::ThirdParty;
            else return bad();
        }
        QString compatibilityNote;
        if (entry.contains("compatibilityNote")) {
            if (!entry.value("compatibilityNote").isString()) return bad();
            compatibilityNote = entry.value("compatibilityNote").toString().trimmed();
            if (entry.value("compatibilityNote").toString().size() > 1024) return bad();
        }
        bool entryRevoked = false;
        if (entry.contains("revoked")) {
            if (!entry.value("revoked").isBool()) return bad();
            entryRevoked = entry.value("revoked").toBool();
        }
        QString entryRevokeReason;
        if (entry.contains("revocationReason")) {
            if (!entry.value("revocationReason").isString() || entry.value("revocationReason").toString().size() > 1024) return bad();
            entryRevokeReason = entry.value("revocationReason").toString().trimmed();
        }
        if (entryRevoked ? entryRevokeReason.isEmpty() : !entryRevokeReason.isEmpty()) return bad();
        Entry item{PluginMetadata::fromJson(metadata), entry.value("description").toString(), parseHost(entry.value("host").toObject()),
            QUrl(package.value("url").toString()), package.value("sha256").toString(), package.value("size").toInteger(),
            maintainer, compatibilityNote, entryRevoked, entryRevokeReason};
        if (!versionValid(item.host.version) || item.host.qtVersion.isEmpty() || item.host.abi != item.metadata.abi
            || item.host.platform.isEmpty() || item.host.buildType.isEmpty() || !validDownloadUrl(item.packageUrl)) return bad();
        if (!item.revoked) {
            for (const auto& rev : result.revocations)
                if (rev.id == item.metadata.id && (rev.version.isEmpty() || rev.version == item.metadata.version)) {
                    item.revoked = true;
                    item.revocationReason = rev.reason;
                    break;
                }
        }
        ids.insert(item.metadata.id); result.entries.append(item);
    }
    return result;
}

QString expectedLibrarySuffix(const QString& platform) {
    if (platform.startsWith(QLatin1String("windows-"))) return QStringLiteral(".dll");
    if (platform.startsWith(QLatin1String("darwin-"))) return QStringLiteral(".dylib");
    return QStringLiteral(".so");
}

QString expectedLibraryName(const QString& pluginId, const QString& platform) {
    return pluginId.section(QLatin1Char('.'), -1) + expectedLibrarySuffix(platform);
}

bool validLibraryBinary(const QByteArray& bytes, const QString& platform) {
    if (platform.startsWith(QLatin1String("windows-")))
        return bytes.size() >= 2 && bytes.startsWith("MZ");
    if (platform.startsWith(QLatin1String("darwin-"))) {
        if (bytes.size() < 4) return false;
        const auto* b = reinterpret_cast<const unsigned char*>(bytes.constData());
        const quint32 magic = (quint32(b[0]) << 24) | (quint32(b[1]) << 16) | (quint32(b[2]) << 8) | quint32(b[3]);
        return magic == 0xfeedfaceu || magic == 0xcefaedfeu
            || magic == 0xfeedfacfu || magic == 0xcffaedfeu
            || magic == 0xcafebabeu || magic == 0xbebafecau
            || magic == 0xcafebabfu || magic == 0xbfbafecau;
    }
    return bytes.size() >= 4 && bytes.startsWith("\x7f""ELF");
}
} // namespace janus::plugin::market::detail
