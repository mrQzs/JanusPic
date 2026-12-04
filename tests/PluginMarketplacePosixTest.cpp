#include "janus/plugin/PluginMarketplace.h"

#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <utility>

using namespace janus::plugin;
using namespace janus::plugin::market;

namespace {

QString digestHex(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QByteArray signFixture(const QByteArray& bytes) {
    return QByteArray("posix-fixture:") + digestHex(bytes).toLatin1();
}

QString verifyFixture(const QByteArray& bytes, const QByteArray& sig) {
    return sig == signFixture(bytes) ? QString{} : QStringLiteral("Fixture signature rejected");
}

QByteArray jsonBytes(const QJsonObject& obj) {
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

bool writeBytes(const QString& path, const QByteArray& bytes) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QString writeSigned(const QString& path, const QByteArray& bytes) {
    return writeBytes(path, bytes) && writeBytes(path + QStringLiteral(".p7s"), signFixture(bytes))
        ? path : QString{};
}

QString expectedPlatformExt(const QString& platform) {
    if (platform.startsWith(QLatin1String("windows-"))) return QStringLiteral(".dll");
    if (platform.startsWith(QLatin1String("darwin-"))) return QStringLiteral(".dylib");
    return QStringLiteral(".so");
}

QByteArray platformMagicHeader(const QString& platform) {
    if (platform.startsWith(QLatin1String("windows-"))) return QByteArray("MZ-fixture-bin");
    if (platform.startsWith(QLatin1String("darwin-"))) return QByteArray("\xcf\xfa\xed\xfe""macho64-fixture", 19);
    return QByteArray("\x7f""ELF-fixture-bin");
}

QJsonObject hostJson(const Host& host = currentHost()) {
    return {{"version", host.version}, {"qtVersion", host.qtVersion}, {"abi", host.abi},
            {"platform", host.platform}, {"buildType", host.buildType}};
}

QJsonObject makeMeta(const QString& id, const QString& version) {
    return {{"manifest_version", 1}, {"id", id}, {"name", "Posix Market Fixture"}, {"version", version},
            {"author", "Tests"}, {"license", "Apache-2.0"}, {"abi", currentHost().abi}, {"category", "test"},
            {"tier", 2}, {"load_mode", "in-process"}, {"lazy", true}, {"permissions", QJsonArray{}},
            {"depends_on", QJsonArray{}}, {"third_party", QJsonArray{}}, {"ui_anchors", QJsonArray{}}};
}

QJsonObject makePayload(const QString& path, const QByteArray& bytes) {
    return {{"path", path}, {"size", qint64(bytes.size())}, {"sha256", digestHex(bytes)},
            {"data", QString::fromLatin1(bytes.toBase64())}};
}

struct PosixArtifact {
    QJsonObject meta, obj;
    QByteArray bytes;
    Entry entry;

    PosixArtifact(const QString& id, const QString& version, const QByteArray& binaryPayload)
        : meta(makeMeta(id, version)) {
        const Host host = currentHost();
        const QString libName = id.section(QLatin1Char('.'), -1) + expectedPlatformExt(host.platform);
        obj = {{"schema", 1}, {"metadata", meta}, {"host", hostJson(host)}, {"files", QJsonArray{
            makePayload(QStringLiteral("plugin.json"), jsonBytes(meta)),
            makePayload(libName, binaryPayload),
            makePayload(QStringLiteral("resources/info.txt"), QByteArray("cross-platform\n"))}}};
        bytes = jsonBytes(obj);
        entry.metadata = PluginMetadata::fromJson(meta);
        entry.description = QStringLiteral("Cross-platform signed fixture");
        entry.host = host;
        entry.packageUrl = QUrl(QStringLiteral("https://example.test/market/%1-%2.jplug").arg(id, version));
        entry.packageBytes = bytes.size();
        entry.packageSha256 = digestHex(bytes);
    }

    QJsonObject catalogEntry() const {
        return {{"metadata", meta}, {"description", entry.description}, {"host", hostJson(entry.host)},
                {"package", QJsonObject{{"url", entry.packageUrl.toString()},
                                        {"size", entry.packageBytes},
                                        {"sha256", entry.packageSha256}}}};
    }
};

}  // namespace

class PluginMarketplacePosixTest final : public QObject {
    Q_OBJECT
private slots:
    void currentHostMatchesCompiledPlatform() {
        const Host host = currentHost();
#ifdef JANUS_HOST_PLATFORM
        QCOMPARE(host.platform, QStringLiteral(JANUS_HOST_PLATFORM));
#endif
        QVERIFY(!host.platform.isEmpty());
#ifdef Q_OS_MACOS
        QVERIFY(host.platform == QStringLiteral("darwin-arm64")
                || host.platform == QStringLiteral("darwin-x64"));
#elif defined(Q_OS_LINUX)
        QVERIFY(host.platform.startsWith(QStringLiteral("linux-")));
#endif
    }

    void installsAndRevalidatesPlatformPackageUnderTempDir() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString storeRoot = temp.filePath(QStringLiteral("store"));
        Store store(storeRoot, verifyFixture);

        const QString id = QStringLiteral("com.janus.posix-fixture");
        const Host host = currentHost();
        const PosixArtifact pkg(id, QStringLiteral("1.2.3"), platformMagicHeader(host.platform));

        const QJsonObject catObj{
            {"schema", 1},
            {"generatedAt", QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate)},
            {"expiresAt", QDateTime::currentDateTimeUtc().addDays(1).toString(Qt::ISODate)},
            {"entries", QJsonArray{pkg.catalogEntry()}}
        };
        const QString catPath = writeSigned(temp.filePath(QStringLiteral("catalog.json")), jsonBytes(catObj));
        QVERIFY(!catPath.isEmpty());
        const Catalog loaded = store.loadCatalog(catPath);
        QVERIFY2(loaded.succeeded(), qPrintable(loaded.error));

        const QString pkgPath = writeSigned(temp.filePath(QStringLiteral("pkg.jplug")), pkg.bytes);
        QVERIFY(!pkgPath.isEmpty());
        const Result installed = store.install(pkg.entry, pkgPath);
        QVERIFY2(installed.succeeded(), qPrintable(installed.error));
        QVERIFY(installed.changed);
        QVERIFY(installed.restartRequired);

        QStringList warnings;
        const auto candidates = store.candidates(&warnings);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join(QLatin1Char(';'))));
        QCOMPARE(candidates.size(), 1);
        QVERIFY(candidates.first().entry.libraryPath.endsWith(expectedPlatformExt(host.platform)));
        QString revalErr;
        QVERIFY2(candidates.first().revalidate(&revalErr), qPrintable(revalErr));

        const Result removed = store.remove(id);
        QVERIFY2(removed.succeeded(), qPrintable(removed.error));
        QVERIFY(store.candidates().isEmpty());
    }

    void rejectsInvalidBinaryMagicForCurrentPlatform() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString storeRoot = temp.filePath(QStringLiteral("store"));
        Store store(storeRoot, verifyFixture);

        const QString id = QStringLiteral("com.janus.bad-magic");
        const PosixArtifact pkg(id, QStringLiteral("1.0.0"), QByteArray("NOT_A_VALID_PLATFORM_BINARY"));
        const QJsonObject catObj{
            {"schema", 1},
            {"generatedAt", QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate)},
            {"expiresAt", QDateTime::currentDateTimeUtc().addDays(1).toString(Qt::ISODate)},
            {"entries", QJsonArray{pkg.catalogEntry()}}
        };
        const QString catPath = writeSigned(temp.filePath(QStringLiteral("catalog.json")), jsonBytes(catObj));
        QVERIFY(!catPath.isEmpty());
        QVERIFY(store.loadCatalog(catPath).succeeded());

        const QString pkgPath = writeSigned(temp.filePath(QStringLiteral("bad.jplug")), pkg.bytes);
        QVERIFY(!pkgPath.isEmpty());
        const Result res = store.install(pkg.entry, pkgPath);
        QVERIFY(!res.succeeded());
    }

#ifndef Q_OS_WIN
    void rejectsSymlinkInsideStoreEvenWhenTempDirUsesRootVarLink() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString realDir = temp.filePath(QStringLiteral("real"));
        QVERIFY(QDir().mkpath(realDir));
        const QString linkStore = temp.filePath(QStringLiteral("symlink-store"));
        QVERIFY(QFile::link(realDir, linkStore));

        Store store(linkStore, verifyFixture);
        const PosixArtifact pkg(QStringLiteral("com.janus.link-test"), QStringLiteral("1.0.0"),
                                platformMagicHeader(currentHost().platform));
        const QJsonObject catObj{
            {"schema", 1},
            {"generatedAt", QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODate)},
            {"expiresAt", QDateTime::currentDateTimeUtc().addDays(1).toString(Qt::ISODate)},
            {"entries", QJsonArray{pkg.catalogEntry()}}
        };
        const QString catPath = writeSigned(temp.filePath(QStringLiteral("catalog.json")), jsonBytes(catObj));
        const Catalog cat = store.loadCatalog(catPath);
        QVERIFY(!cat.succeeded());
    }
#endif
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(PluginMarketplacePosix, PluginMarketplacePosixTest)
#include "PluginMarketplacePosixTest.moc"
