#include "janus/plugin/PluginMarketplace.h"

#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTemporaryDir>
#include <utility>

using namespace janus::plugin;
using namespace janus::plugin::market;

namespace {
constexpr qint64 MiB = 1024 * 1024;
QString digest(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}
QByteArray signature(const QByteArray& bytes) { return QByteArray("fixture-only:") + digest(bytes).toLatin1(); }
QString verifyFixture(const QByteArray& bytes, const QByteArray& signedBytes) {
    return signedBytes == signature(bytes) ? QString{} : QStringLiteral("Fixture signature rejected");
}
QByteArray jsonBytes(const QJsonObject& object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }
bool write(const QString& path, const QByteArray& bytes) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}
QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}
QString signedFile(const QString& path, const QByteArray& bytes) {
    return write(path, bytes) && write(path + QStringLiteral(".p7s"), signature(bytes)) ? path : QString{};
}
QJsonObject hostJson(const Host& host = currentHost()) {
    return {{"version", host.version}, {"qtVersion", host.qtVersion}, {"abi", host.abi},
            {"platform", host.platform}, {"buildType", host.buildType}};
}
QString hostDigest(const Host& host = currentHost()) {
    return digest(QJsonDocument(QJsonArray{host.version, host.qtVersion, host.abi, host.platform, host.buildType})
                      .toJson(QJsonDocument::Compact));
}
QJsonObject metadata(const QString& version = QStringLiteral("1.0.0"),
                     const QString& id = QStringLiteral("com.janus.market-test")) {
    return {{"manifest_version", 1}, {"id", id}, {"name", "Market fixture"}, {"version", version},
            {"author", "Tests"}, {"license", "MIT"}, {"abi", currentHost().abi}, {"category", "test"},
            {"tier", 2}, {"load_mode", "in-process"}, {"lazy", true}, {"permissions", QJsonArray{}},
            {"depends_on", QJsonArray{}}, {"third_party", QJsonArray{}}, {"ui_anchors", QJsonArray{}}};
}
QJsonObject payload(const QString& path, const QByteArray& bytes) {
    return {{"path", path}, {"size", qint64(bytes.size())}, {"sha256", digest(bytes)},
            {"data", QString::fromLatin1(bytes.toBase64())}};
}
struct Artifact {
    QJsonObject meta, object;
    QByteArray bytes;
    Entry entry;
    explicit Artifact(const QString& version = QStringLiteral("1.0.0"),
                      const QString& id = QStringLiteral("com.janus.market-test")) : meta(metadata(version, id)) {
        object = {{"schema", 1}, {"metadata", meta}, {"host", hostJson()}, {"files", QJsonArray{
            payload(QStringLiteral("plugin.json"), jsonBytes(meta)),
            payload(id.section('.', -1) + QStringLiteral(".dll"), QByteArray("MZ-fixture-") + version.toUtf8()),
            payload(QStringLiteral("resources/empty.txt"), QByteArray{}),
            payload(QStringLiteral("resources/readme.md"), QByteArray("Safe resource\n"))}}};
        entry.metadata = PluginMetadata::fromJson(meta);
        entry.description = QStringLiteral("Local signed fixture");
        entry.host = currentHost();
        entry.packageUrl = QUrl(QStringLiteral("https://example.test/market/%1.jplug").arg(version));
        refresh();
    }
    void refresh() { bytes = jsonBytes(object); entry.packageBytes = bytes.size(); entry.packageSha256 = digest(bytes); }
    QJsonObject catalogEntry() const {
        return {{"metadata", meta}, {"description", entry.description}, {"host", hostJson(entry.host)},
                {"package", QJsonObject{{"url", entry.packageUrl.toString()}, {"size", entry.packageBytes},
                                       {"sha256", entry.packageSha256}}}};
    }
};
QJsonObject catalogJson(const QList<Artifact>& artifacts) {
    QJsonArray entries;
    for (const auto& artifact : artifacts) entries.append(artifact.catalogEntry());
    return {{"schema", 1}, {"generatedAt", QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate)},
            {"expiresAt", QDateTime::currentDateTimeUtc().addDays(1).toString(Qt::ISODate)}, {"entries", entries}};
}
struct Fixture {
    QTemporaryDir temporary;
    QString root = temporary.filePath(QStringLiteral("store"));
    Store store;
    explicit Fixture(SignatureVerifier verifier = verifyFixture) : store(root, std::move(verifier)) {}
    Catalog authorize(const QList<Artifact>& artifacts) {
        const auto path = signedFile(temporary.filePath(QStringLiteral("catalog.json")), jsonBytes(catalogJson(artifacts)));
        if (path.isEmpty()) { Catalog failure; failure.error = QStringLiteral("Fixture write failed"); return failure; }
        return store.loadCatalog(path);
    }
    QString package(const Artifact& artifact) const {
        return signedFile(temporary.filePath(artifact.entry.packageSha256 + QStringLiteral(".jplug")), artifact.bytes);
    }
    QString directory(const Artifact& artifact) const {
        return QDir(root).filePath(QStringLiteral("packages/%1/%2/%3/%4")
            .arg(artifact.entry.metadata.id, artifact.entry.metadata.version, hostDigest(artifact.entry.host), artifact.entry.packageSha256));
    }
    QString selectedPath() const { return QDir(root).filePath(QStringLiteral("selected.json")); }
};
QJsonObject selection(const Artifact& artifact) {
    return {{"id", artifact.entry.metadata.id}, {"version", artifact.entry.metadata.version},
            {"sha256", artifact.entry.packageSha256}, {"host", hostDigest(artifact.entry.host)}};
}
} // namespace

class PluginMarketplaceTest : public QObject {
    Q_OBJECT
private slots:
    void validCatalogPersistsAndRevalidatesOffline();
    void invalidCatalog_data();
    void invalidCatalog();
    void incompatibleHost_data();
    void incompatibleHost();
    void installRequiresCurrentCatalogAuthorization();
    void invalidPackage_data();
    void invalidPackage();
    void envelopeSizeAndSignatureFailures();
    void successfulInstallAndCandidateRevalidation_data();
    void successfulInstallAndCandidateRevalidation();
    void failedCommitPreservesPreviousSelection();
    void versionRulesAndRemovalKeepImmutableCache();
    void previousHostSelectionCanBeReplaced_data();
    void previousHostSelectionCanBeReplaced();
    void cancellationDoesNotSelectPackage();
    void replacedCatalogCannotCommitPreviouslyAuthorizedPackage();
    void selectedPluginLimit();
    void invalidSelection_data();
    void invalidSelection();
    void actionPlanChecksDependenciesAndRunningVersions();
};

void PluginMarketplaceTest::validCatalogPersistsAndRevalidatesOffline() {
    Fixture fixture;
    QVERIFY(fixture.temporary.isValid());
    Artifact artifact;
    const auto loaded = fixture.authorize({artifact});
    QVERIFY2(loaded.succeeded(), qPrintable(loaded.error));
    QCOMPARE(loaded.entries.size(), 1);
    QCOMPARE(loaded.entries.first().packageSha256, artifact.entry.packageSha256);
    QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
    QVERIFY(QFile::remove(fixture.temporary.filePath(QStringLiteral("catalog.json"))));
    const auto cached = fixture.store.cachedCatalog();
    QVERIFY2(cached.succeeded(), qPrintable(cached.error));
    QCOMPARE(cached.entries.first().metadata.id, artifact.entry.metadata.id);
    const QString pointer = QDir(fixture.root).filePath(QStringLiteral("catalog-current"));
    const QString cachedPath = QDir(fixture.root).filePath(QStringLiteral("catalogs/%1/catalog.json").arg(QString::fromLatin1(read(pointer))));
    QVERIFY(write(cachedPath + QStringLiteral(".p7s"), QByteArray("forged")));
    QVERIFY(!fixture.store.cachedCatalog().succeeded());
    QVERIFY(write(cachedPath + QStringLiteral(".p7s"), signature(read(cachedPath))));
    QVERIFY(write(cachedPath, read(cachedPath) + ' '));
    QVERIFY(!fixture.store.cachedCatalog().succeeded());
    QVERIFY(write(pointer, QByteArray("../not-a-digest")));
    QVERIFY(!fixture.store.cachedCatalog().succeeded());
}

void PluginMarketplaceTest::invalidCatalog_data() {
    QTest::addColumn<QString>("problem");
    for (const char* name : {"signature", "expired", "future", "too-long", "duplicate-id", "schema", "version",
                             "http", "credentials", "query", "fragment", "port", "digest", "size", "metadata", "too-many"})
        QTest::newRow(name) << QString::fromLatin1(name);
}
void PluginMarketplaceTest::invalidCatalog() {
    QFETCH(QString, problem);
    Fixture fixture; Artifact artifact;
    QVERIFY(fixture.authorize({artifact}).succeeded());
    const QString pointer = QDir(fixture.root).filePath(QStringLiteral("catalog-current"));
    const QByteArray previous = read(pointer);
    auto object = catalogJson({artifact});
    auto entry = artifact.catalogEntry();
    auto package = entry.value("package").toObject();
    if (problem == "expired") object["expiresAt"] = QDateTime::currentDateTimeUtc().addSecs(-1).toString(Qt::ISODate);
    else if (problem == "future") object["generatedAt"] = QDateTime::currentDateTimeUtc().addSecs(600).toString(Qt::ISODate);
    else if (problem == "too-long") object["expiresAt"] = QDateTime::fromString(object["generatedAt"].toString(), Qt::ISODate).addSecs(90 * 86400 + 1).toString(Qt::ISODate);
    else if (problem == "schema") object["schema"] = 1.5;
    else if (problem == "version" || problem == "metadata") {
        auto meta = artifact.meta; meta[problem == "version" ? "version" : "load_mode"] = problem == "version" ? "01.0.0" : "subprocess";
        entry["metadata"] = meta;
    } else if (problem == "digest") package["sha256"] = QStringLiteral("deadbeef");
    else if (problem == "size") package["size"] = 64 * MiB + 1;
    else {
        const QMap<QString, QString> urls{{"http", "http://example.test/a"}, {"credentials", "https://user@example.test/a"},
            {"query", "https://example.test/a?q=1"}, {"fragment", "https://example.test/a#b"}, {"port", "https://example.test:444/a"}};
        if (urls.contains(problem)) package["url"] = urls.value(problem);
    }
    entry["package"] = package;
    QJsonArray entries{entry};
    if (problem == "duplicate-id") entries.append(entry);
    if (problem == "too-many") for (int i = 0; i < 256; ++i) entries.append(entry);
    object["entries"] = entries;
    const QString path = signedFile(fixture.temporary.filePath(QStringLiteral("invalid.json")), jsonBytes(object));
    QVERIFY(!path.isEmpty());
    if (problem == "signature") QVERIFY(write(path + QStringLiteral(".p7s"), QByteArray("invalid")));
    const auto rejected = fixture.store.loadCatalog(path);
    QVERIFY(!rejected.succeeded());
    QVERIFY(!rejected.error.isEmpty());
    QCOMPARE(read(pointer), previous);
    QVERIFY(fixture.store.cachedCatalog().succeeded());
}

void PluginMarketplaceTest::incompatibleHost_data() {
    QTest::addColumn<QString>("field");
    for (const char* name : {"version", "qtVersion", "abi", "platform", "buildType"}) QTest::newRow(name) << QString::fromLatin1(name);
}
void PluginMarketplaceTest::incompatibleHost() {
    QFETCH(QString, field);
    Fixture fixture; Artifact artifact;
    if (field == "version") artifact.entry.host.version = QStringLiteral("65535.0.0");
    if (field == "qtVersion") artifact.entry.host.qtVersion = QStringLiteral("0.0.0");
    if (field == "platform") artifact.entry.host.platform = QStringLiteral("unsupported-platform");
    if (field == "buildType") artifact.entry.host.buildType = QStringLiteral("unsupported-build");
    if (field == "abi") {
        artifact.entry.host.abi = QStringLiteral("janus-plugin-99.0");
        artifact.entry.metadata.abi = artifact.entry.host.abi;
        artifact.meta["abi"] = artifact.entry.host.abi;
    }
    // A signed catalog can describe another host; that does not authorize it here.
    QVERIFY(fixture.authorize({artifact}).succeeded());
    const auto action = plan(artifact.entry, {}, {});
    QVERIFY(!action.compatible); QVERIFY(!action.canInstall); QVERIFY(!action.reason.isEmpty());
    const auto rejected = fixture.store.install(artifact.entry, fixture.package(artifact));
    QVERIFY(!rejected.succeeded()); QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
}

void PluginMarketplaceTest::installRequiresCurrentCatalogAuthorization() {
    Fixture fixture; Artifact artifact;
    const auto path = fixture.package(artifact); QVERIFY(!path.isEmpty());
    QVERIFY(!fixture.store.install(artifact.entry, path).succeeded());
    QVERIFY(fixture.authorize({}).succeeded());
    QVERIFY(!fixture.store.install(artifact.entry, path).succeeded());
    QVERIFY(fixture.authorize({artifact}).succeeded());
    auto altered = artifact.entry;
    altered.metadata.permissions.append(QStringLiteral("files.write"));
    QVERIFY(!fixture.store.install(altered, path).succeeded());
    altered = artifact.entry; altered.packageUrl = QUrl(QStringLiteral("https://example.test/different.jplug"));
    QVERIFY(!fixture.store.install(altered, path).succeeded());
    altered = artifact.entry; altered.packageSha256 = QString(64, QLatin1Char('a'));
    QVERIFY(!fixture.store.install(altered, path).succeeded());
    QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
    QVERIFY(!QFileInfo::exists(fixture.directory(artifact)));
}

void PluginMarketplaceTest::invalidPackage_data() {
    QTest::addColumn<QString>("problem");
    for (const char* name : {"traversal", "absolute", "backslash", "drive", "reserved", "trailing-dot", "case-collision",
        "file-directory-collision", "extra-dll", "nested-dll", "executable", "script", "missing-library", "missing-manifest",
        "manifest-mismatch", "identity-mismatch", "package-host", "schema", "base64", "noncanonical-base64", "file-hash",
        "file-size", "oversized-file", "too-many-files", "invalid-pe"}) QTest::newRow(name) << QString::fromLatin1(name);
}
void PluginMarketplaceTest::invalidPackage() {
    QFETCH(QString, problem);
    Fixture fixture; Artifact artifact;
    auto files = artifact.object.value("files").toArray();
    const QMap<QString, QString> invalidPaths{{"traversal", "../escape.txt"}, {"absolute", "/escape.txt"},
        {"backslash", "a\\escape.txt"}, {"drive", "C:/escape.txt"}, {"reserved", "resources/CON.txt"},
        {"trailing-dot", "resources/file.txt."}, {"extra-dll", "extra.dll"}, {"nested-dll", "nested/market-test.dll"},
        {"executable", "helper.exe"}, {"script", "helper.ps1"}};
    if (invalidPaths.contains(problem)) files.append(payload(invalidPaths.value(problem), QByteArray("MZ-extra")));
    else if (problem == "case-collision") files.append(payload(QStringLiteral("PLUGIN.JSON"), jsonBytes(artifact.meta)));
    else if (problem == "file-directory-collision") {
        files.append(payload(QStringLiteral("a.txt"), QByteArray("a")));
        files.append(payload(QStringLiteral("A.TXT/child.txt"), QByteArray("b")));
    } else if (problem == "missing-library") files.removeAt(1);
    else if (problem == "missing-manifest") files.removeAt(0);
    else if (problem == "manifest-mismatch") files[0] = payload(QStringLiteral("plugin.json"), jsonBytes(metadata(QStringLiteral("2.0.0"))));
    else if (problem == "identity-mismatch") {
        auto meta = artifact.meta; meta["permissions"] = QJsonArray{QStringLiteral("files.write")};
        artifact.object["metadata"] = meta; files[0] = payload(QStringLiteral("plugin.json"), jsonBytes(meta));
    } else if (problem == "package-host") {
        auto host = hostJson(); host["qtVersion"] = QStringLiteral("0.0.0"); artifact.object["host"] = host;
    } else if (problem == "schema") artifact.object["schema"] = 1.5;
    else if (problem == "too-many-files") {
        for (int i = files.size(); i < 129; ++i) files.append(payload(QStringLiteral("resource%1.txt").arg(i), {}));
    } else if (problem == "invalid-pe") files[1] = payload(QStringLiteral("market-test.dll"), QByteArray("not PE"));
    else {
        auto file = payload(QStringLiteral("bad.txt"), QByteArray("a"));
        if (problem == "base64") file["data"] = QStringLiteral("!!!!");
        if (problem == "noncanonical-base64") file["data"] = QStringLiteral("YR==");
        if (problem == "file-hash") file["sha256"] = QString(64, QLatin1Char('0'));
        if (problem == "file-size") file["size"] = 2;
        if (problem == "oversized-file") file["size"] = 32 * MiB + 1;
        files.append(file);
    }
    artifact.object["files"] = files; artifact.refresh();
    const auto catalog = fixture.authorize({artifact});
    QVERIFY2(catalog.succeeded(), qPrintable(catalog.error));
    const auto path = fixture.package(artifact); QVERIFY(!path.isEmpty());
    const auto rejected = fixture.store.install(artifact.entry, path);
    QVERIFY(!rejected.succeeded()); QVERIFY(!rejected.error.isEmpty());
    QVERIFY(!rejected.changed); QVERIFY(!rejected.restartRequired);
    QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
    QVERIFY(!QFileInfo::exists(fixture.directory(artifact)));
    QVERIFY(!QFileInfo::exists(fixture.temporary.filePath(QStringLiteral("escape.txt"))));
    QVERIFY(QDir(fixture.root).entryList({QStringLiteral(".staging-*")}, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
}

void PluginMarketplaceTest::envelopeSizeAndSignatureFailures() {
    Fixture fixture; Artifact artifact;
    QVERIFY(fixture.authorize({artifact}).succeeded());
    const auto path = fixture.package(artifact); QVERIFY(!path.isEmpty());
    QVERIFY(write(path + QStringLiteral(".p7s"), QByteArray("invalid")));
    QVERIFY(!fixture.store.install(artifact.entry, path).succeeded());
    QVERIFY(write(path + QStringLiteral(".p7s"), signature(artifact.bytes)));
    QVERIFY(write(path, artifact.bytes + ' '));
    QVERIFY(!fixture.store.install(artifact.entry, path).succeeded());
    auto changedBytes = artifact.bytes; changedBytes[changedBytes.size() - 1] = ' ';
    QVERIFY(write(path, changedBytes));
    QVERIFY(!fixture.store.install(artifact.entry, path).succeeded());
    auto oversized = artifact.entry; oversized.packageBytes = 64 * MiB + 1;
    QVERIFY(!fixture.store.install(oversized, path).succeeded());
    const QString hugeCatalog = fixture.temporary.filePath(QStringLiteral("huge.json"));
    QVERIFY(!signedFile(hugeCatalog, QByteArray(MiB + 1, ' ')).isEmpty());
    QVERIFY(!fixture.store.loadCatalog(hugeCatalog).succeeded());
    QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
}

void PluginMarketplaceTest::successfulInstallAndCandidateRevalidation_data() {
    QTest::addColumn<QString>("tamper");
    for (const char* name : {"library", "manifest", "signature", "envelope", "extra-file", "missing-file"})
        QTest::newRow(name) << QString::fromLatin1(name);
}
void PluginMarketplaceTest::successfulInstallAndCandidateRevalidation() {
    QFETCH(QString, tamper);
    Fixture fixture; Artifact artifact;
    QVERIFY(fixture.authorize({artifact}).succeeded());
    const auto installed = fixture.store.install(artifact.entry, fixture.package(artifact));
    QVERIFY2(installed.succeeded(), qPrintable(installed.error));
    QVERIFY(installed.changed); QVERIFY(installed.restartRequired);
    const auto snapshot = fixture.store.snapshot();
    QVERIFY(snapshot.succeeded()); QVERIFY(snapshot.trustError.isEmpty()); QVERIFY(snapshot.warnings.isEmpty());
    QCOMPARE(snapshot.installed.size(), 1);
    QCOMPARE(snapshot.installed.first().packageSha256, artifact.entry.packageSha256);
    QCOMPARE(snapshot.installed.first().hostFingerprint, hostDigest());
    QVERIFY(snapshot.installed.first().usable);
    QStringList warnings;
    const auto candidates = fixture.store.candidates(&warnings);
    QCOMPARE(candidates.size(), 1); QVERIFY(warnings.isEmpty());
    const auto& candidate = candidates.first();
    QCOMPARE(candidate.entry.metadata.id, artifact.entry.metadata.id);
    QVERIFY(QFileInfo(candidate.entry.libraryPath).isAbsolute());
    QString reason = QStringLiteral("old error"); QVERIFY(candidate.revalidate(&reason)); QVERIFY(reason.isEmpty());
    const QString base = fixture.directory(artifact);
    if (tamper == "library") QVERIFY(write(candidate.entry.libraryPath, QByteArray("MZ-modified")));
    if (tamper == "manifest") QVERIFY(write(candidate.entry.manifestPath, QByteArray("{}")));
    if (tamper == "signature") QVERIFY(write(QDir(base).filePath(QStringLiteral("package.jplug.p7s")), QByteArray("forged")));
    if (tamper == "envelope") QVERIFY(write(QDir(base).filePath(QStringLiteral("package.jplug")), artifact.bytes + ' '));
    if (tamper == "extra-file") QVERIFY(write(QDir(base).filePath(QStringLiteral("content/extra.dll")), QByteArray("MZ-extra")));
    if (tamper == "missing-file") QVERIFY(QFile::remove(QDir(base).filePath(QStringLiteral("content/resources/empty.txt"))));
    QVERIFY(!candidate.revalidate(&reason)); QVERIFY(!reason.isEmpty());
    QVERIFY(fixture.store.candidates(&warnings).isEmpty()); QVERIFY(!warnings.isEmpty());
    const auto damaged = fixture.store.snapshot();
    QCOMPARE(damaged.installed.size(), 1); QVERIFY(!damaged.warnings.isEmpty());
    QVERIFY(!damaged.installed.first().usable);
}

void PluginMarketplaceTest::failedCommitPreservesPreviousSelection() {
    Fixture fixture; Artifact original; Artifact update(QStringLiteral("2.0.0"));
    QVERIFY(fixture.authorize({original}).succeeded());
    QVERIFY(fixture.store.install(original.entry, fixture.package(original)).succeeded());
    const QByteArray previous = read(fixture.selectedPath());
    QVERIFY(fixture.authorize({update}).succeeded());
    // A regular file blocks the final staging-directory rename, after payload verification.
    const QString blocked = QFileInfo(fixture.directory(update)).absolutePath();
    QVERIFY(write(blocked, QByteArray("do not replace")));
    const auto failed = fixture.store.install(update.entry, fixture.package(update));
    QVERIFY(!failed.succeeded()); QVERIFY(!failed.changed);
    QCOMPARE(read(fixture.selectedPath()), previous);
    QCOMPARE(read(blocked), QByteArray("do not replace"));
    QCOMPARE(fixture.store.candidates().first().entry.metadata.version, QStringLiteral("1.0.0"));
    QVERIFY(QDir(fixture.root).entryList({QStringLiteral(".staging-*")}, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
}

void PluginMarketplaceTest::versionRulesAndRemovalKeepImmutableCache() {
    Fixture fixture; Artifact original; Artifact replacement; Artifact update(QStringLiteral("2.0.0"));
    QVERIFY(fixture.authorize({original}).succeeded());
    QVERIFY(fixture.store.install(original.entry, fixture.package(original)).succeeded());
    auto files = replacement.object.value("files").toArray();
    files[1] = payload(QStringLiteral("market-test.dll"), QByteArray("MZ-repacked-same-version"));
    replacement.object["files"] = files; replacement.refresh();
    QVERIFY(replacement.entry.packageSha256 != original.entry.packageSha256);
    QVERIFY(fixture.authorize({replacement}).succeeded());
    QVERIFY(!fixture.store.install(replacement.entry, fixture.package(replacement)).succeeded());
    QCOMPARE(fixture.store.snapshot().installed.first().packageSha256, original.entry.packageSha256);
    QVERIFY(fixture.authorize({update}).succeeded());
    QVERIFY(fixture.store.install(update.entry, fixture.package(update)).succeeded());
    QCOMPARE(fixture.store.snapshot().installed.first().version, QStringLiteral("2.0.0"));
    QVERIFY(fixture.authorize({original}).succeeded());
    QVERIFY(!fixture.store.install(original.entry, fixture.package(original)).succeeded());
    QCOMPARE(fixture.store.snapshot().installed.first().version, QStringLiteral("2.0.0"));
    const auto removed = fixture.store.remove(original.entry.metadata.id);
    QVERIFY(removed.succeeded()); QVERIFY(removed.changed); QVERIFY(removed.restartRequired);
    QVERIFY(fixture.store.snapshot().installed.isEmpty()); QVERIFY(fixture.store.candidates().isEmpty());
    QVERIFY(fixture.store.cachedCatalog().succeeded());
    QVERIFY(QFileInfo::exists(QDir(fixture.directory(original)).filePath(QStringLiteral("package.jplug"))));
    QVERIFY(QFileInfo::exists(QDir(fixture.directory(update)).filePath(QStringLiteral("package.jplug"))));
    const auto again = fixture.store.remove(original.entry.metadata.id);
    QVERIFY(again.succeeded()); QVERIFY(!again.changed); QVERIFY(!again.restartRequired);
    // Removing a selection does not permit rewriting an immutable published version.
    QVERIFY(fixture.authorize({replacement}).succeeded());
    QVERIFY(!fixture.store.install(replacement.entry, fixture.package(replacement)).succeeded());
}

void PluginMarketplaceTest::cancellationDoesNotSelectPackage() {
    std::atomic_bool cancel{true}; bool cancelPackage = false;
    Fixture fixture([&](const QByteArray& bytes, const QByteArray& signedBytes) {
        const auto error = verifyFixture(bytes, signedBytes);
        if (cancelPackage && QJsonDocument::fromJson(bytes).object().contains("files")) cancel.store(true);
        return error;
    });
    Artifact artifact;
    const auto path = fixture.package(artifact); QVERIFY(!path.isEmpty());
    QVERIFY(fixture.store.snapshot(&cancel).cancelled);
    QVERIFY(fixture.store.cachedCatalog(&cancel).cancelled);
    QVERIFY(fixture.store.loadCatalog(path, &cancel).cancelled);
    QVERIFY(fixture.store.install(artifact.entry, path, &cancel).cancelled);
    QVERIFY(fixture.store.remove(artifact.entry.metadata.id, &cancel).cancelled);
    QVERIFY(!QFileInfo::exists(fixture.root));
    cancel.store(false); QVERIFY(fixture.authorize({artifact}).succeeded());
    cancelPackage = true;
    const auto interrupted = fixture.store.install(artifact.entry, path, &cancel);
    QVERIFY(interrupted.cancelled); QVERIFY(!interrupted.changed); QVERIFY(!interrupted.restartRequired);
    QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
    cancelPackage = false; cancel.store(false);
    QVERIFY(fixture.store.install(artifact.entry, path, &cancel).succeeded());
    cancel.store(true); const QByteArray previous = read(fixture.selectedPath());
    QVERIFY(fixture.store.remove(artifact.entry.metadata.id, &cancel).cancelled);
    QCOMPARE(read(fixture.selectedPath()), previous);
}

void PluginMarketplaceTest::previousHostSelectionCanBeReplaced_data() {
    QTest::addColumn<QString>("previousVersion");
    QTest::newRow("same-version-new-host-build") << QStringLiteral("1.0.0");
    QTest::newRow("old-host-newer-version") << QStringLiteral("3.0.0");
}
void PluginMarketplaceTest::previousHostSelectionCanBeReplaced() {
    QFETCH(QString, previousVersion);
    Fixture fixture; Artifact current; Artifact old(previousVersion);
    old.entry.host.qtVersion = QStringLiteral("0.0.0");
    old.object["host"] = hostJson(old.entry.host); old.refresh();
    const QString oldDirectory = fixture.directory(old);
    QVERIFY(!signedFile(QDir(oldDirectory).filePath(QStringLiteral("package.jplug")), old.bytes).isEmpty());
    for (const auto& value : old.object.value("files").toArray()) {
        const auto file = value.toObject();
        QVERIFY(write(QDir(oldDirectory).filePath(QStringLiteral("content/") + file.value("path").toString()),
                      QByteArray::fromBase64(file.value("data").toString().toLatin1())));
    }
    QVERIFY(write(fixture.selectedPath(), jsonBytes({{"schema", 1}, {"selected", QJsonArray{selection(old)}}})));
    const auto before = fixture.store.snapshot();
    QVERIFY(before.succeeded()); QCOMPARE(before.installed.size(), 1); QVERIFY(!before.installed.first().usable);
    QVERIFY(!before.warnings.isEmpty()); QVERIFY(fixture.store.candidates().isEmpty());
    const auto action = plan(current.entry, before, {});
    QVERIFY(action.canUpgrade); QVERIFY(action.canRemove);
    QVERIFY(fixture.authorize({current}).succeeded());
    const auto installed = fixture.store.install(current.entry, fixture.package(current));
    QVERIFY2(installed.succeeded(), qPrintable(installed.error));
    const auto after = fixture.store.snapshot();
    QVERIFY(after.warnings.isEmpty()); QCOMPARE(after.installed.size(), 1); QVERIFY(after.installed.first().usable);
    QCOMPARE(after.installed.first().hostFingerprint, hostDigest());
    QCOMPARE(after.installed.first().packageSha256, current.entry.packageSha256);
    QVERIFY(QFileInfo::exists(QDir(oldDirectory).filePath(QStringLiteral("package.jplug"))));
}

void PluginMarketplaceTest::replacedCatalogCannotCommitPreviouslyAuthorizedPackage() {
    bool armed = false, replacementSucceeded = false;
    QString root, replacementPath;
    Fixture fixture([&](const QByteArray& bytes, const QByteArray& signedBytes) {
        const auto error = verifyFixture(bytes, signedBytes);
        if (armed && QJsonDocument::fromJson(bytes).object().contains("files")) {
            armed = false;
            replacementSucceeded = Store(root, verifyFixture).loadCatalog(replacementPath).succeeded();
        }
        return error;
    });
    root = fixture.root; Artifact artifact;
    QVERIFY(fixture.authorize({artifact}).succeeded());
    replacementPath = signedFile(fixture.temporary.filePath(QStringLiteral("replacement.json")), jsonBytes(catalogJson({})));
    QVERIFY(!replacementPath.isEmpty()); armed = true;
    const auto result = fixture.store.install(artifact.entry, fixture.package(artifact));
    QVERIFY(replacementSucceeded); QVERIFY(!result.succeeded()); QVERIFY(!result.changed);
    QVERIFY(fixture.store.cachedCatalog().entries.isEmpty());
    QVERIFY(!QFileInfo::exists(fixture.selectedPath()));
    QVERIFY(fixture.store.candidates().isEmpty());
}

void PluginMarketplaceTest::selectedPluginLimit() {
    Fixture fixture; Artifact artifact;
    QVERIFY(fixture.authorize({artifact}).succeeded());
    QJsonArray selected;
    for (int i = 0; i < 256; ++i) selected.append(QJsonObject{{"id", QStringLiteral("com.fixture.plugin%1").arg(i)},
        {"version", "1.0.0"}, {"sha256", QString(64, QLatin1Char('a'))}, {"host", hostDigest()}});
    const QByteArray full = jsonBytes({{"schema", 1}, {"selected", selected}});
    QVERIFY(write(fixture.selectedPath(), full));
    const auto rejected = fixture.store.install(artifact.entry, fixture.package(artifact));
    QVERIFY(!rejected.succeeded()); QVERIFY(!rejected.changed);
    QCOMPARE(read(fixture.selectedPath()), full);
    QVERIFY(!QFileInfo::exists(fixture.directory(artifact)));
    // Updating an existing ID at the limit remains possible.
    Artifact existing(QStringLiteral("2.0.0"), QStringLiteral("com.fixture.plugin0"));
    QVERIFY(fixture.authorize({existing}).succeeded());
    const auto accepted = fixture.store.install(existing.entry, fixture.package(existing));
    QVERIFY2(accepted.succeeded(), qPrintable(accepted.error));
    const auto after = QJsonDocument::fromJson(read(fixture.selectedPath())).object().value("selected").toArray();
    QCOMPARE(after.size(), 256);
    QCOMPARE(after.last().toObject().value("version").toString(), QStringLiteral("2.0.0"));
}

void PluginMarketplaceTest::invalidSelection_data() {
    QTest::addColumn<QString>("problem");
    for (const char* name : {"json", "schema", "missing-list", "duplicate-id", "id", "version", "digest", "host", "too-many"})
        QTest::newRow(name) << QString::fromLatin1(name);
}
void PluginMarketplaceTest::invalidSelection() {
    QFETCH(QString, problem);
    Fixture fixture; Artifact artifact;
    QVERIFY(fixture.authorize({artifact}).succeeded());
    auto record = selection(artifact);
    if (problem == "id") record["id"] = QStringLiteral("../escape");
    if (problem == "version") record["version"] = QStringLiteral("1.0");
    if (problem == "digest") record["sha256"] = QStringLiteral("bad");
    if (problem == "host") record["host"] = QStringLiteral("bad");
    QJsonArray records{record};
    if (problem == "duplicate-id") records.append(record);
    if (problem == "too-many") for (int i = 0; i < 256; ++i) records.append(record);
    QJsonObject object{{"schema", 1}, {"selected", records}};
    if (problem == "schema") object["schema"] = 1.5;
    if (problem == "missing-list") object.remove("selected");
    const QByteArray bytes = problem == "json" ? QByteArray("{truncated") : jsonBytes(object);
    QVERIFY(write(fixture.selectedPath(), bytes));
    const auto snapshot = fixture.store.snapshot();
    QVERIFY(!snapshot.succeeded()); QVERIFY(!snapshot.error.isEmpty());
    QStringList warnings; QVERIFY(fixture.store.candidates(&warnings).isEmpty()); QVERIFY(!warnings.isEmpty());
    QVERIFY(!fixture.store.remove(artifact.entry.metadata.id).succeeded());
    QVERIFY(!fixture.store.install(artifact.entry, fixture.package(artifact)).succeeded());
    QCOMPARE(read(fixture.selectedPath()), bytes);
}

void PluginMarketplaceTest::actionPlanChecksDependenciesAndRunningVersions() {
    Artifact artifact(QStringLiteral("2.0.0"));
    QVERIFY(plan(artifact.entry, {}, {}).canInstall);
    artifact.entry.metadata.depends_on = {QStringLiteral("com.janus.dependency")};
    auto action = plan(artifact.entry, {}, {});
    QVERIFY(action.compatible); QVERIFY(!action.canInstall); QCOMPARE(action.dependencyDiagnostics.size(), 1);
    PluginEntry dependency; dependency.metadata.id = QStringLiteral("com.janus.dependency");
    dependency.enabled = true; dependency.state = PluginState::Active;
    QVERIFY(plan(artifact.entry, {}, {dependency}).canInstall);
    dependency.enabled = false; QVERIFY(!plan(artifact.entry, {}, {dependency}).canInstall);
    Snapshot snapshot; snapshot.installed.append({dependency.metadata.id, QStringLiteral("1.0.0"), QString(64, QLatin1Char('a'))});
    QVERIFY(plan(artifact.entry, snapshot, {}).canInstall);
    snapshot.installed.first().usable = false;
    QVERIFY(!plan(artifact.entry, snapshot, {}).canInstall);
    snapshot.installed.first().usable = true;
    PluginEntry running; running.metadata = artifact.entry.metadata; running.metadata.version = QStringLiteral("1.0.0");
    running.enabled = true; running.state = PluginState::Active;
    QVERIFY(plan(artifact.entry, snapshot, {running}).canUpgrade);
    snapshot.installed.append({artifact.entry.metadata.id, QStringLiteral("2.0.0"), artifact.entry.packageSha256});
    action = plan(artifact.entry, snapshot, {running});
    QVERIFY(action.canRemove); QVERIFY(!action.canUpgrade); QVERIFY(!action.canInstall);
    snapshot.trustError = QStringLiteral("Untrusted publisher");
    action = plan(artifact.entry, snapshot, {});
    QCOMPARE(action.reason, snapshot.trustError); QVERIFY(!action.canInstall);
}

QTEST_GUILESS_MAIN(PluginMarketplaceTest)
#include "PluginMarketplaceTest.moc"
