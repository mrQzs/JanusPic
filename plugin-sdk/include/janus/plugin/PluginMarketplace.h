#pragma once
#include "janus/plugin/janus_plugin_export.h"
#include "janus/plugin/PluginManager.h"
#include <QByteArray>
#include <QDateTime>
#include <QUrl>
#include <atomic>
#include <functional>

namespace janus::plugin::market {
struct Result {
    QString error;
    bool cancelled = false;
    bool changed = false;
    bool restartRequired = false;
    bool succeeded() const { return error.isEmpty() && !cancelled; }
};
struct Host {
    QString version, qtVersion, abi, platform, buildType;
};
enum class Maintainer {
    Official,
    ThirdParty,
};
struct Revocation {
    QString id;
    QString version; // Empty revokes all versions of id.
    QString reason;
};
struct Entry {
    PluginMetadata metadata;
    QString description;
    Host host;
    QUrl packageUrl;
    QString packageSha256;
    qint64 packageBytes = 0;
    Maintainer maintainer = Maintainer::Official;
    QString compatibilityNote;
    bool revoked = false;
    QString revocationReason;
};
struct Catalog : Result {
    QList<Entry> entries;
    QString source;
    QDateTime generatedAt, expiresAt;
    QList<Revocation> revocations;
};
struct Installed {
    QString id, version, packageSha256;
    QString hostFingerprint;
    bool usable = true;
    bool revoked = false;
    QString revocationReason;
};
struct Snapshot : Result {
    QList<Installed> installed; // Selected versions, effective on next startup.
    QString trustError;
    QStringList warnings;
};
struct ActionPlan {
    bool compatible = false;
    bool canInstall = false;
    bool canUpgrade = false;
    bool canRemove = false;
    QString selectedVersion;
    QString reason;
    QStringList dependencyDiagnostics;
    bool revoked = false;
    QString revocationReason;
};

JANUS_PLUGIN_API Host currentHost();
JANUS_PLUGIN_API QString defaultRoot();
JANUS_PLUGIN_API QUrl officialCatalogUrl();
JANUS_PLUGIN_API QString revocationReason(const Catalog& catalog, const QString& id, const QString& version);
JANUS_PLUGIN_API ActionPlan plan(const Entry& entry, const Snapshot& snapshot,
                                 const QList<PluginEntry>& runningEntries, const Host& host = currentHost());

// All I/O and signature APIs are synchronous worker-thread operations. The
// default verifier trusts the signed application's publisher/certificate only.
// Explicit verifier injection supports deterministic SDK tests; it is never
// connected to app settings, environment variables, or an unsigned UI action.
using SignatureVerifier = std::function<QString(const QByteArray&, const QByteArray&)>;
class JANUS_PLUGIN_API Store final {
public:
    explicit Store(QString root = {}, SignatureVerifier verifier = {});
    Snapshot snapshot(const std::atomic_bool* cancel = nullptr) const;
    Catalog cachedCatalog(const std::atomic_bool* cancel = nullptr) const;
    Catalog loadCatalog(const QString& localCatalogPath = {}, const std::atomic_bool* cancel = nullptr) const;
    Result install(const Entry& entry, const QString& localPackagePath = {},
                   const std::atomic_bool* cancel = nullptr) const;
    Result remove(const QString& id, const std::atomic_bool* cancel = nullptr) const;
    QList<VerifiedPluginCandidate> candidates(QStringList* warnings = nullptr) const;
    QString root() const { return m_root; }
private:
    QString m_root;
    SignatureVerifier m_verifier;
    bool m_customVerifier = false;
};
} // namespace janus::plugin::market
