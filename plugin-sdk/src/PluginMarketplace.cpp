#include "janus/plugin/PluginMarketplace.h"
#include "MarketSignature.h"
#include "MarketManifest.h"
#include "MarketIo.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#ifndef JANUS_MARKET_HOST_VERSION
#define JANUS_MARKET_HOST_VERSION "2.0.0"
#endif
#ifndef JANUS_MARKET_BUILD_TYPE
#define JANUS_MARKET_BUILD_TYPE "Release"
#endif

namespace janus::plugin::market {
using namespace detail;
namespace {
QList<Installed> selections(const QString& root, QString& error) {
    const auto path = QDir(root).filePath(QStringLiteral("selected.json"));
    if (!QFileInfo::exists(path)) return {};
    if (!noLinks(path)) { error = qtTrId("插件存储路径不安全或不可写。"); return {}; }
    const auto bytes = readFile(path, MiB, error);
    if (!error.isEmpty()) return {};
    const auto object = QJsonDocument::fromJson(bytes).object();
    const auto list = object.value("selected").toArray();
    if (!integer(object.value("schema"), 1, 1) || !object.value("selected").isArray() || list.size() > 256) {
        error = qtTrId("插件选择记录无效，未加载用户插件。"); return {};
    }
    QList<Installed> result; QSet<QString> ids;
    for (const auto& value : list) {
        const auto record = value.toObject();
        Installed item{record.value("id").toString(), record.value("version").toString(), record.value("sha256").toString(), record.value("host").toString()};
        if (!idValid(item.id) || !versionValid(item.version) || !sha(item.packageSha256) || !sha(item.hostFingerprint) || ids.contains(item.id)) {
            error = qtTrId("插件选择记录无效，未加载用户插件。"); return {};
        }
        ids.insert(item.id); result.append(item);
    }
    return result;
}
bool saveSelections(const QString& root, const QList<Installed>& values, QString& error) {
    QJsonArray selected;
    for (const auto& value : values) selected.append(QJsonObject{{"id", value.id}, {"version", value.version}, {"sha256", value.packageSha256}, {"host", value.hostFingerprint}});
    return writeFile(QDir(root).filePath(QStringLiteral("selected.json")),
        QJsonDocument(QJsonObject{{"schema", 1}, {"selected", selected}}).toJson(QJsonDocument::Compact), error);
}
QString packageDirectory(const QString& root, const Installed& selected) {
    return QDir(root).filePath(QStringLiteral("packages/%1/%2/%3/%4").arg(selected.id, selected.version, selected.hostFingerprint, selected.packageSha256));
}
bool acquire(QLockFile& lock, const std::atomic_bool* cancel, Result& result) {
    lock.setStaleLockTime(0);
    for (int i = 0; i < 100; ++i) {
        if (stopped(cancel)) { result.cancelled = true; return false; }
        if (lock.tryLock(0)) return true;
        if (lock.error() != QLockFile::LockFailedError) break;
        QThread::msleep(50);
    }
    result.error = qtTrId("另一个窗口正在修改插件，请稍后重试。"); return false;
}
QString verifyFiles(const QString& directory, const Package& package, const std::atomic_bool* cancel) {
    const QString content = QDir(directory).filePath(QStringLiteral("content"));
    if (!noLinks(content)) return qtTrId("插件存储路径不安全或不可写。");
    QSet<QString> expected;
    for (const auto& file : package.files) {
        if (stopped(cancel)) return {};
        const QString path = QDir(content).filePath(file.path);
        if (!noLinks(path)) return qtTrId("插件存储路径不安全或不可写。");
        QString error; const auto bytes = readFile(path, 32 * MiB, error);
        // Empty resources are valid; readFile deliberately rejects empty trust
        // envelopes, so account for an actual empty regular resource here.
        if (file.size == 0 && QFileInfo(path).isFile() && QFileInfo(path).size() == 0) error.clear();
        if (!error.isEmpty() || bytes.size() != file.size || hash(bytes) != file.sha256)
            return qtTrId("已安装插件文件被修改或缺失，已拒绝加载。");
        expected.insert(file.path.toLower());
    }
    QDirIterator iterator(content, QDir::Files | QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const auto path = iterator.next(); const auto info = iterator.fileInfo();
        if (info.isSymLink() || info.isJunction()) return qtTrId("插件存储路径不安全或不可写。");
        if (info.isFile() && !expected.contains(QDir(content).relativeFilePath(path).toLower()))
            return qtTrId("已安装插件包含清单之外的文件，已拒绝加载。");
    }
    return {};
}
Package installedPackage(const QString& directory, const QString& digest, const SignatureVerifier& verifier,
                         const std::atomic_bool* cancel = nullptr) {
    Package result;
    if (!noLinks(directory)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    const auto bytes = readFile(QDir(directory).filePath(QStringLiteral("package.jplug")), 64 * MiB, result.error);
    if (!result.error.isEmpty()) return result;
    const auto signature = readFile(QDir(directory).filePath(QStringLiteral("package.jplug.p7s")), MiB, result.error);
    if (!result.error.isEmpty()) return result;
    if (hash(bytes) != digest) { result.error = qtTrId("插件包哈希与选择记录不符。"); return result; }
    result.error = verifier(bytes, signature); if (!result.error.isEmpty() || stopped(cancel)) return result;
    result = parsePackage(bytes, currentHost(), cancel);
    if (result.error.isEmpty() && !stopped(cancel)) result.error = verifyFiles(directory, result, cancel);
    return result;
}
Catalog verifiedCatalogForRevocation(const QString& root, const SignatureVerifier& verifier,
                                     const std::atomic_bool* cancel = nullptr) {
    if (stopped(cancel)) return {};
    const QString pointer = QDir(root).filePath(QStringLiteral("catalog-current"));
    if (!QFileInfo::exists(pointer) || !noLinks(pointer)) return {};
    QString error;
    const QString digest = QString::fromLatin1(readFile(pointer, 64, error));
    if (!error.isEmpty() || !sha(digest)) return {};
    const QString path = QDir(root).filePath(QStringLiteral("catalogs/%1/catalog.json").arg(digest));
    if (!noLinks(path)) return {};
    const auto bytes = readFile(path, MiB, error);
    if (!error.isEmpty()) return {};
    const auto signature = readFile(path + QStringLiteral(".p7s"), MiB, error);
    if (!error.isEmpty() || hash(bytes) != digest || !verifier(bytes, signature).isEmpty()) return {};
    return parseCatalog(bytes, QDateTime::currentDateTimeUtc(), /*enforceExpiry=*/false);
}
} // namespace

Host currentHost() { return {QStringLiteral(JANUS_MARKET_HOST_VERSION), QString::fromLatin1(qVersion()),
    QStringLiteral("janus-plugin-2.3"), QStringLiteral(JANUS_HOST_PLATFORM), QStringLiteral(JANUS_MARKET_BUILD_TYPE)}; }
QString defaultRoot() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/plugin-market"); }
QUrl officialCatalogUrl() { return QUrl(QStringLiteral("https://github.com/mrQzs/JanusPic/releases/latest/download/plugins-catalog.json")); }

QString revocationReason(const Catalog& catalog, const QString& id, const QString& version) {
    for (const auto& rev : catalog.revocations)
        if (rev.id == id && (rev.version.isEmpty() || rev.version == version)) return rev.reason;
    for (const auto& entry : catalog.entries)
        if (entry.metadata.id == id && entry.metadata.version == version && entry.revoked) return entry.revocationReason;
    return {};
}

ActionPlan plan(const Entry& entry, const Snapshot& snapshot, const QList<PluginEntry>& runningEntries, const Host& host) {
    ActionPlan result;
    QString usableSelected;
    QString installedRevokeReason;
    for (const auto& value : snapshot.installed) if (value.id == entry.metadata.id) {
        result.canRemove = true; result.selectedVersion = value.version;
        if (value.revoked) installedRevokeReason = value.revocationReason;
        else if (value.usable) usableSelected = value.version;
    }
    if (!snapshot.error.isEmpty()) { result.reason = snapshot.error; return result; }
    if (entry.revoked) {
        result.revoked = true;
        result.revocationReason = entry.revocationReason;
        result.compatible = sameHost(entry.host, host) && entry.metadata.abi == host.abi && versionValid(entry.metadata.version);
        result.reason = qtTrId("此插件版本已被撤回：%1").arg(entry.revocationReason);
        return result;
    }
    if (!installedRevokeReason.isEmpty()) {
        result.revoked = true;
        result.revocationReason = installedRevokeReason;
    }
    if (!sameHost(entry.host, host) || entry.metadata.abi != host.abi || !versionValid(entry.metadata.version)) {
        result.reason = qtTrId("此插件版本与当前应用、Qt 或架构不兼容。"); return result;
    }
    result.compatible = true;
    if (!snapshot.trustError.isEmpty()) { result.reason = snapshot.trustError; return result; }
    QSet<QString> available, disabled;
    QString runningVersion;
    for (const auto& value : runningEntries) {
        if (value.enabled && value.state != PluginState::Error) available.insert(value.metadata.id);
        if (!value.enabled) disabled.insert(value.metadata.id);
        if (value.metadata.id == entry.metadata.id) runningVersion = value.metadata.version;
    }
    for (const auto& value : snapshot.installed) if (value.usable && !disabled.contains(value.id)) available.insert(value.id);
    for (const auto& dependency : entry.metadata.depends_on) if (!available.contains(dependency))
        result.dependencyDiagnostics.append(qtTrId("需先安装并启用依赖：%1").arg(dependency));
    if (!result.dependencyDiagnostics.isEmpty()) { result.reason = result.dependencyDiagnostics.join('\n'); return result; }
    const QString selected = usableSelected.isEmpty() ? runningVersion : usableSelected;
    if (!selected.isEmpty() && !newer(entry.metadata.version, selected)) {
        result.reason = qtTrId("已安装此版本或更新版本。"); return result;
    }
    result.canInstall = selected.isEmpty() && !result.canRemove;
    result.canUpgrade = !selected.isEmpty() || result.canRemove;
    if (!installedRevokeReason.isEmpty() && result.canUpgrade) {
        result.revoked = true;
        result.revocationReason = installedRevokeReason;
        result.reason = qtTrId("已安装版本已被撤回（%1），建议升级到此安全版本或移除用户版本。").arg(installedRevokeReason);
        return result;
    }
    result.reason = qtTrId("安装、更新和移除将在下次启动生效。"); return result;
}

Store::Store(QString root, SignatureVerifier verifier)
    : m_root(QDir::cleanPath(QFileInfo(root.isEmpty() ? defaultRoot() : root).absoluteFilePath())),
      m_verifier(verifier ? verifier : verifyOfficialMarketSignature), m_customVerifier(bool(verifier)) {}

Snapshot Store::snapshot(const std::atomic_bool* cancel) const {
    Snapshot result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    result.installed = selections(m_root, result.error);
    if (!m_customVerifier) result.trustError = officialMarketTrustError();
    const auto revCatalog = verifiedCatalogForRevocation(m_root, m_verifier, cancel);
    for (auto& installed : result.installed) {
        if (stopped(cancel)) { result.cancelled = true; return result; }
        const QString revokeWhy = revocationReason(revCatalog, installed.id, installed.version);
        if (!revokeWhy.isEmpty()) {
            installed.revoked = true;
            installed.revocationReason = revokeWhy;
            installed.usable = false;
            result.warnings.append(installed.id + QStringLiteral(": ") + qtTrId("已撤回（%1）").arg(revokeWhy));
            continue;
        }
        const auto package = installedPackage(packageDirectory(m_root, installed), installed.packageSha256, m_verifier, cancel);
        installed.usable = package.error.isEmpty() && installed.hostFingerprint == hostFingerprint(currentHost())
            && package.metadata.id == installed.id && package.metadata.version == installed.version;
        if (!package.error.isEmpty()) result.warnings.append(installed.id + QStringLiteral(": ") + package.error);
    }
    if (stopped(cancel)) result.cancelled = true;
    return result;
}

Catalog Store::cachedCatalog(const std::atomic_bool* cancel) const {
    Catalog result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    const QString pointer = QDir(m_root).filePath(QStringLiteral("catalog-current"));
    if (!QFileInfo::exists(pointer)) { result.error = qtTrId("尚未加载插件目录，请刷新官方目录或导入已签名目录。"); return result; }
    if (!noLinks(pointer)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    const QString digest = QString::fromLatin1(readFile(pointer, 64, result.error));
    if (!result.error.isEmpty()) return result;
    if (!sha(digest)) { result.error = qtTrId("插件目录缓存无效，请重新刷新。"); return result; }
    const QString path = QDir(m_root).filePath(QStringLiteral("catalogs/%1/catalog.json").arg(digest));
    if (!noLinks(path)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    const auto bytes = readFile(path, MiB, result.error);
    if (!result.error.isEmpty()) return result;
    const auto signature = readFile(path + QStringLiteral(".p7s"), MiB, result.error);
    if (!result.error.isEmpty()) return result;
    if (hash(bytes) != digest) { result.error = qtTrId("插件目录缓存无效，请重新刷新。"); return result; }
    result.error = m_verifier(bytes, signature); if (!result.error.isEmpty()) return result;
    result = parseCatalog(bytes, QDateTime::currentDateTimeUtc()); result.source = qtTrId("已验证的本地目录缓存");
    if (stopped(cancel)) result.cancelled = true;
    return result;
}

Catalog Store::loadCatalog(const QString& localCatalogPath, const std::atomic_bool* cancel) const {
    Catalog result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    const auto content = readSignedContent(localCatalogPath, officialCatalogUrl(), MiB, cancel, result.error);
    const auto& bytes = content.bytes;
    const auto& signature = content.signature;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    if (!result.error.isEmpty()) return result;
    result.error = m_verifier(bytes, signature); if (!result.error.isEmpty()) return result;
    result = parseCatalog(bytes, QDateTime::currentDateTimeUtc()); if (!result.succeeded()) return result;
    result.source = localCatalogPath.isEmpty() ? officialCatalogUrl().toDisplayString() : QFileInfo(localCatalogPath).fileName();
    if (!makeDirectory(m_root)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    QLockFile lock(QDir(m_root).filePath(QStringLiteral("store.lock")));
    if (!acquire(lock, cancel, result)) return result;
    const auto existingCatalog = verifiedCatalogForRevocation(m_root, m_verifier, cancel);
    if (existingCatalog.generatedAt.isValid() && result.generatedAt.isValid()
        && result.generatedAt < existingCatalog.generatedAt) {
        result.error = qtTrId("拒绝加载早于当前已验证版本的旧插件目录（防回滚保护）。");
        return result;
    }
    const QString digest = hash(bytes);
    const QString path = QDir(m_root).filePath(QStringLiteral("catalogs/%1/catalog.json").arg(digest));
    if (!writeFile(path, bytes, result.error) || !writeFile(path + QStringLiteral(".p7s"), signature, result.error)) return result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    writeFile(QDir(m_root).filePath(QStringLiteral("catalog-current")), digest.toLatin1(), result.error);
    return result;
}

Result Store::install(const Entry& entry, const QString& localPackagePath, const std::atomic_bool* cancel) const {
    Result result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    if (entry.revoked) {
        result.error = qtTrId("此插件版本已被撤回：%1").arg(entry.revocationReason);
        return result;
    }
    if (!idValid(entry.metadata.id) || !versionValid(entry.metadata.version) || !sha(entry.packageSha256)
        || entry.packageBytes <= 0 || entry.packageBytes > 64 * MiB || !sameHost(entry.host, currentHost())) {
        result.error = qtTrId("此插件版本与当前应用、Qt 或架构不兼容。"); return result;
    }
    // Revalidate authorization at the action, not just when the list was shown.
    // A dialog left open cannot install from an expired or replaced catalog.
    const auto catalog = cachedCatalog(cancel);
    if (!catalog.succeeded()) { result.error = catalog.error; result.cancelled = catalog.cancelled; return result; }
    if (const QString why = revocationReason(catalog, entry.metadata.id, entry.metadata.version); !why.isEmpty()) {
        result.error = qtTrId("此插件版本已被撤回：%1").arg(why);
        return result;
    }
    const auto authorized = [&entry](const Catalog& value) {
        for (const auto& current : value.entries)
            if (!current.revoked && sameMetadata(current.metadata, entry.metadata) && sameHost(current.host, entry.host)
                && current.packageSha256 == entry.packageSha256 && current.packageBytes == entry.packageBytes
                && current.packageUrl == entry.packageUrl) return true;
        return false;
    };
    if (!authorized(catalog)) { result.error = qtTrId("此插件已不在当前有效目录中，请刷新后重试。"); return result; }
    const auto content = readSignedContent(localPackagePath, entry.packageUrl, entry.packageBytes, cancel, result.error);
    const auto& bytes = content.bytes;
    const auto& signature = content.signature;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    if (!result.error.isEmpty()) return result;
    if (bytes.size() != entry.packageBytes || hash(bytes) != entry.packageSha256) {
        result.error = qtTrId("插件包大小或 SHA-256 与目录不符。"); return result;
    }
    result.error = m_verifier(bytes, signature); if (!result.error.isEmpty()) return result;
    const auto package = parsePackage(bytes, currentHost(), cancel);
    if (stopped(cancel)) { result.cancelled = true; return result; }
    if (!package.error.isEmpty()) { result.error = package.error; return result; }
    if (!sameMetadata(package.metadata, entry.metadata) || !sameHost(package.host, entry.host)) {
        result.error = qtTrId("插件包身份与目录条目不符。"); return result;
    }
    if (!makeDirectory(m_root)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    QLockFile lock(QDir(m_root).filePath(QStringLiteral("store.lock")));
    if (!acquire(lock, cancel, result)) return result;
    auto selected = selections(m_root, result.error); if (!result.error.isEmpty()) return result;
    bool alreadySelected = false;
    for (const auto& previous : selected) if (previous.id == entry.metadata.id) alreadySelected = true;
    if (!alreadySelected && selected.size() >= 256) {
        result.error = qtTrId("用户插件数量已达上限，请先移除不再使用的插件。"); return result;
    }
    for (const auto& previous : selected) if (previous.id == entry.metadata.id
        && previous.hostFingerprint == hostFingerprint(currentHost())
        && newer(previous.version, entry.metadata.version)
        && revocationReason(catalog, previous.id, previous.version).isEmpty()) {
        result.error = qtTrId("不能用旧版本覆盖已选择的新插件版本。"); return result;
    }
    const Installed installed{entry.metadata.id, entry.metadata.version, entry.packageSha256, hostFingerprint(currentHost())};
    const QString destination = packageDirectory(m_root, installed);
    const QString versionDirectory = QFileInfo(destination).absolutePath();
    if (!noLinks(versionDirectory)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    for (const auto& name : QDir(versionDirectory).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (name != entry.packageSha256) { result.error = qtTrId("此版本已有不同内容的插件包，请发布新的版本号。"); return result; }
    if (QFileInfo::exists(destination)) {
        result.error = installedPackage(destination, entry.packageSha256, m_verifier, cancel).error;
        if (!result.error.isEmpty()) return result;
    } else {
        QTemporaryDir staging(QDir(m_root).filePath(QStringLiteral(".staging-XXXXXX")));
        if (!staging.isValid()) { result.error = qtTrId("无法创建插件安装临时目录。"); return result; }
        if (!writeFile(staging.filePath(QStringLiteral("package.jplug")), bytes, result.error)
            || !writeFile(staging.filePath(QStringLiteral("package.jplug.p7s")), signature, result.error)) return result;
        for (const auto& file : package.files) {
            if (stopped(cancel)) { result.cancelled = true; return result; }
            if (!writeFile(staging.filePath(QStringLiteral("content/") + file.path), file.bytes, result.error)) return result;
        }
        result.error = verifyFiles(staging.path(), package, cancel); if (!result.error.isEmpty()) return result;
        if (stopped(cancel)) { result.cancelled = true; return result; }
        if (!makeDirectory(versionDirectory) || !QDir().rename(staging.path(), destination)) {
            result.error = qtTrId("无法提交插件安装目录，原版本保持不变。"); return result;
        }
        staging.setAutoRemove(false);
    }
    if (stopped(cancel)) { result.cancelled = true; return result; }
    // Another instance may have changed the catalog while this package was
    // downloading. Recheck it under the same lock as the selection commit.
    const auto currentCatalog = cachedCatalog(cancel);
    if (!currentCatalog.succeeded()) { result.error = currentCatalog.error; result.cancelled = currentCatalog.cancelled; return result; }
    if (const QString why = revocationReason(currentCatalog, entry.metadata.id, entry.metadata.version); !why.isEmpty()) {
        result.error = qtTrId("此插件版本已被撤回：%1").arg(why);
        return result;
    }
    if (!authorized(currentCatalog)) { result.error = qtTrId("此插件已不在当前有效目录中，请刷新后重试。"); return result; }
    for (qsizetype i = selected.size(); i-- > 0;) if (selected[i].id == installed.id) selected.removeAt(i);
    selected.append(installed);
    if (!saveSelections(m_root, selected, result.error)) return result;
    // Commit is complete. A later cancellation must not claim it was undone.
    result.changed = true; result.restartRequired = true; return result;
}

Result Store::remove(const QString& id, const std::atomic_bool* cancel) const {
    Result result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    if (!idValid(id)) { result.error = qtTrId("插件 ID 无效。"); return result; }
    if (!makeDirectory(m_root)) { result.error = qtTrId("插件存储路径不安全或不可写。"); return result; }
    QLockFile lock(QDir(m_root).filePath(QStringLiteral("store.lock")));
    if (!acquire(lock, cancel, result)) return result;
    auto selected = selections(m_root, result.error); if (!result.error.isEmpty()) return result;
    bool found = false;
    for (qsizetype i = selected.size(); i-- > 0;) if (selected[i].id == id) { selected.removeAt(i); found = true; }
    if (!found) return result;
    if (stopped(cancel)) { result.cancelled = true; return result; }
    if (!saveSelections(m_root, selected, result.error)) return result;
    // Immutable package content stays cached: another JanusPic instance may
    // still have this DLL/resources loaded. It is no longer a load candidate.
    result.changed = true; result.restartRequired = true; return result;
}

QList<VerifiedPluginCandidate> Store::candidates(QStringList* warnings) const {
    QList<VerifiedPluginCandidate> result;
    QString error; const auto selected = selections(m_root, error);
    if (!error.isEmpty()) { if (warnings) warnings->append(error); return result; }
    const auto revCatalog = verifiedCatalogForRevocation(m_root, m_verifier);
    for (const auto& installed : selected) {
        if (const QString revokeWhy = revocationReason(revCatalog, installed.id, installed.version); !revokeWhy.isEmpty()) {
            if (warnings) warnings->append(installed.id + QStringLiteral(": ") + qtTrId("已撤回（%1）").arg(revokeWhy));
            continue;
        }
        if (installed.hostFingerprint != hostFingerprint(currentHost())) {
            if (warnings) warnings->append(installed.id + QStringLiteral(": ") + qtTrId("此插件版本与当前应用、Qt 或架构不兼容。"));
            continue;
        }
        const QString directory = packageDirectory(m_root, installed);
        const auto package = installedPackage(directory, installed.packageSha256, m_verifier);
        if (!package.error.isEmpty() || package.metadata.id != installed.id || package.metadata.version != installed.version) {
            if (warnings) warnings->append(installed.id + QStringLiteral(": ") + (package.error.isEmpty() ? qtTrId("插件身份与选择记录不符。") : package.error));
            continue;
        }
        PluginEntry entry;
        entry.metadata = package.metadata;
        entry.manifestPath = QDir(directory).filePath(QStringLiteral("content/plugin.json"));
        entry.libraryPath = QDir(directory).filePath(QStringLiteral("content/") + expectedLibraryName(installed.id, currentHost().platform));
        const QString root = m_root;
        const auto verifier = m_verifier;
        result.append({entry, [root, directory, installed, verifier](QString* error) {
            if (const QString revokeWhy = revocationReason(verifiedCatalogForRevocation(root, verifier), installed.id, installed.version); !revokeWhy.isEmpty()) {
                if (error) *error = qtTrId("此插件版本已被撤回：%1").arg(revokeWhy);
                return false;
            }
            const auto checked = installedPackage(directory, installed.packageSha256, verifier);
            QString reason = checked.error;
            if (reason.isEmpty() && (checked.metadata.id != installed.id || checked.metadata.version != installed.version))
                reason = qtTrId("插件身份与选择记录不符。");
            if (error) *error = reason;
            return reason.isEmpty();
        }});
    }
    return result;
}
} // namespace janus::plugin::market
