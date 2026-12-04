#include "janus/base/BasePlatformRegistry.h"
#include "janus/base/PathSemantics.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace janus::base;

namespace {

class FixedCasePolicy final : public janus::spi::IPathCasePolicy {
public:
    explicit FixedCasePolicy(bool sensitive) : m_sensitive(sensitive) {}

    bool isCaseSensitiveAt(std::string_view /*path*/) const override {
        return m_sensitive;
    }

    std::string normalizeCompareKey(std::string_view path) const override {
        if (m_sensitive) return std::string(path);
        return QString::fromUtf8(path.data(), qsizetype(path.size()))
            .toCaseFolded()
            .toUtf8()
            .toStdString();
    }

private:
    bool m_sensitive = true;
};

bool probeActualFsCaseSensitivity(const QDir& dir) {
    const QString lower = dir.absoluteFilePath(QStringLiteral("case_probe_file.txt"));
    const QString upper = dir.absoluteFilePath(QStringLiteral("CASE_PROBE_FILE.TXT"));
    QFile f(lower);
    if (!f.open(QIODevice::WriteOnly)) return true;
    f.write("1");
    f.close();
    const bool sensitive = !QFileInfo::exists(upper);
    QFile::remove(lower);
    return sensitive;
}

}  // namespace

class PathSemanticsTest final : public QObject {
    Q_OBJECT

private slots:
    void guardsEmptyPaths() {
        QCOMPARE(PathSemantics::normalizeCleanPath(QString()), QString());
        QCOMPARE(PathSemantics::normalizeCleanPath(QStringLiteral("   ")), QString());
        QCOMPARE(PathSemantics::canonicalCompareKey(QString()), QString());
        QCOMPARE(PathSemantics::canonicalCompareKey(QStringLiteral("   ")), QString());
        QVERIFY(PathSemantics::samePath(QString(), QStringLiteral("  ")));
        QVERIFY(!PathSemantics::samePath(QString(), QStringLiteral("a.png")));
        QVERIFY(!PathSemantics::isSubpathOrEqual(QString(), QStringLiteral("/a")));
        QVERIFY(!PathSemantics::isSubpathOrEqual(QStringLiteral("/a"), QString()));
    }

    void matchesFilesystemCaseSensitivityAtRuntime() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const bool fsSensitive = probeActualFsCaseSensitivity(dir);
        QCOMPARE(PathSemantics::isCaseSensitiveAt(tmp.path()), fsSensitive);
        QCOMPARE(PathSemantics::qtCaseSensitivityAt(tmp.path()),
                 fsSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive);

        const QString p1 = dir.filePath(QStringLiteral("Sub/../Photo.PNG"));
        const QString p2 = dir.filePath(QStringLiteral("photo.png"));
        QCOMPARE(PathSemantics::samePath(p1, p2), !fsSensitive);
        QCOMPARE(PathSemantics::canonicalCompareKey(p1) == PathSemantics::canonicalCompareKey(p2),
                 !fsSensitive);
    }

    void subpathChecksSegmentBoundaries() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QString root = dir.filePath(QStringLiteral("Photos"));
        const QString child = dir.filePath(QStringLiteral("Photos/2026/a.png"));
        const QString sibling = dir.filePath(QStringLiteral("PhotosExtra/a.png"));
        QVERIFY(PathSemantics::isSubpathOrEqual(root, root));
        QVERIFY(PathSemantics::isSubpathOrEqual(root, child));
        QVERIFY(!PathSemantics::isSubpathOrEqual(root, sibling));
        QVERIFY(!PathSemantics::isSubpathOrEqual(child, root));
    }

    void policyOverrideControlsSensitivityAndKeyFolding() {
        const auto original = BasePlatformRegistry::pathCasePolicy();
        const auto restore = qScopeGuard([&] {
            BasePlatformRegistry::setPathCasePolicy(original);
        });

        BasePlatformRegistry::setPathCasePolicy(std::make_shared<FixedCasePolicy>(true));
        QVERIFY(PathSemantics::isCaseSensitiveAt(QStringLiteral("/tmp/Foo.PNG")));
        QVERIFY(!PathSemantics::samePath(QStringLiteral("/tmp/Foo.PNG"),
                                         QStringLiteral("/tmp/foo.png")));

        BasePlatformRegistry::setPathCasePolicy(std::make_shared<FixedCasePolicy>(false));
        QVERIFY(!PathSemantics::isCaseSensitiveAt(QStringLiteral("/tmp/Foo.PNG")));
        QVERIFY(PathSemantics::samePath(QStringLiteral("/tmp/Foo.PNG"),
                                        QStringLiteral("/tmp/foo.png")));
        QCOMPARE(PathSemantics::canonicalCompareKey(QStringLiteral("Foo.PNG")),
                 PathSemantics::canonicalCompareKey(QStringLiteral("foo.png")));
    }

    void tempDirectoryIsNotReadOnlyVolume() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(!PathSemantics::isVolumeReadOnly(tmp.path()));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(PathSemantics, PathSemanticsTest)
#include "PathSemanticsTest.moc"
