// A4 检查更新:file:// 本地清单模拟端点——更高版本发 newerAvailable、
// 同/低版本 upToDate、损坏 JSON 与缺失文件 failed;全程异步不阻塞。

#include "UpdateChecker.h"
#include <QtTest/QtTest>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

using janus::ui::UpdateChecker;
using janus::ui::UpdateRelease;

namespace {

QString writeManifest(const QDir& dir, const QString& name, const QByteArray& body) {
    const QString p = dir.absoluteFilePath(name);
    QFile f(p);
    if (!f.open(QIODevice::WriteOnly)) qFatal("cannot write manifest");
    f.write(body);
    return p;
}

}  // namespace

class UpdateCheckerTest : public QObject {
    Q_OBJECT
private slots:
    void officialEndpointIsProductionHttps() {
        const QUrl endpoint = UpdateChecker::officialEndpoint();
        QCOMPARE(endpoint.scheme(), QStringLiteral("https"));
        QCOMPARE(endpoint.host(), QStringLiteral("github.com"));
        QVERIFY(endpoint.path().contains(QStringLiteral("/releases/latest/download/")));
        QVERIFY(!endpoint.toString().contains(QStringLiteral("janus.local")));
    }

    void migratesPreReleaseEndpointButPreservesOverrides() {
        QCOMPARE(UpdateChecker::configuredEndpoint(QString()),
                 UpdateChecker::officialEndpoint());
        QCOMPARE(UpdateChecker::configuredEndpoint(
                     QStringLiteral("https://janus.local/updates/latest.json")),
                 UpdateChecker::officialEndpoint());
        QCOMPARE(UpdateChecker::configuredEndpoint(
                     QStringLiteral(" https://updates.example.test/latest.json ")),
                 QUrl(QStringLiteral("https://updates.example.test/latest.json")));
    }

    void richManifestCarriesVerifiedInstallerMetadata() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QByteArray sha(64, 'a');
        const QByteArray body = QByteArrayLiteral(
            "{\"schema\":1,\"version\":\"9.9.9\","
            "\"releaseNotesUrl\":\"https://github.com/mrQzs/JanusPic/releases/tag/v9.9.9\","
            "\"artifacts\":{\"windows-x64-installer\":{"
            "\"url\":\"https://github.com/mrQzs/JanusPic/releases/download/v9.9.9/setup.exe\","
            "\"sha256\":\"") + sha + QByteArrayLiteral(
            "\",\"size\":12345,\"signature\":\"authenticode\"}}}");
        const QString manifest = writeManifest(
            QDir(tmp.path()), QStringLiteral("rich.json"), body);

        UpdateChecker checker;
        QSignalSpy releaseSpy(&checker, &UpdateChecker::releaseAvailable);
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(releaseSpy.count(), 1);
        const UpdateRelease release =
            qvariant_cast<UpdateRelease>(releaseSpy.takeFirst().at(0));
        QCOMPARE(release.version, QStringLiteral("9.9.9"));
        QCOMPARE(release.installer.sha256Hex, sha);
        QCOMPARE(release.installer.size, qint64(12345));
        QVERIFY(release.installer.isUsable());
    }

    // B11-04:清单 notes 只收字符串,去空白、跳过空项,最多 8 条。
    void manifestNotesAreSanitized() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = writeManifest(QDir(tmp.path()), QStringLiteral("notes.json"),
            QByteArrayLiteral("{\"version\":\"9.9.9\",\"url\":\"https://example.test/r\","
                              "\"notes\":[\"  \u4fee\u590d\uff1aA  \",42,\"\",\"2\",\"3\",\"4\","
                              "\"5\",\"6\",\"7\",\"8\",\"9\"]}"));
        UpdateChecker checker;
        QSignalSpy releaseSpy(&checker, &UpdateChecker::releaseAvailable);
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(releaseSpy.count(), 1);
        const UpdateRelease release = qvariant_cast<UpdateRelease>(releaseSpy.takeFirst().at(0));
        QCOMPARE(release.notes.size(), 8);
        QCOMPARE(release.notes.first(), QStringLiteral("修复：A"));
        QCOMPARE(release.notes.last(), QStringLiteral("8"));
    }

    void malformedInstallerMetadataFailsClosed() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = writeManifest(
            QDir(tmp.path()), QStringLiteral("bad-installer.json"),
            "{\"schema\":1,\"version\":\"9.9.9\",\"artifacts\":{"
            "\"windows-x64-installer\":{\"url\":\"http://example.test/setup.exe\","
            "\"sha256\":\"short\",\"size\":42,\"signature\":\"none\"}}}");
        UpdateChecker checker;
        QSignalSpy releaseSpy(&checker, &UpdateChecker::releaseAvailable);
        QSignalSpy failSpy(&checker, &UpdateChecker::failed);
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(failSpy.count(), 1);
        QCOMPARE(releaseSpy.count(), 0);
    }

    void structuredManifestRequiresSignedInstaller() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = writeManifest(
            QDir(tmp.path()), QStringLiteral("missing-installer.json"),
            "{\"schema\":1,\"version\":\"9.9.9\","
            "\"releaseNotesUrl\":\"https://example.test/release\"}");
        UpdateChecker checker;
        QSignalSpy releaseSpy(&checker, &UpdateChecker::releaseAvailable);
        QSignalSpy failSpy(&checker, &UpdateChecker::failed);
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(failSpy.count(), 1);
        QCOMPARE(releaseSpy.count(), 0);
    }

    void newerVersionSignals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = writeManifest(
            QDir(tmp.path()), QStringLiteral("v.json"),
            "{\"version\":\"9.9.9\",\"url\":\"https://example.test/download\"}");

        UpdateChecker checker;
        QSignalSpy newer(&checker, &UpdateChecker::newerAvailable);
        QSignalSpy same(&checker, &UpdateChecker::upToDate);
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(newer.count(), 1);
        QCOMPARE(same.count(), 0);
        QCOMPARE(newer.at(0).at(0).toString(), QStringLiteral("9.9.9"));
        QCOMPARE(newer.at(0).at(1).toString(),
                 QStringLiteral("https://example.test/download"));
    }

    void equalAndOlderAreUpToDate() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString same = writeManifest(
            QDir(tmp.path()), QStringLiteral("same.json"),
            "{\"version\":\"2.0.0\"}");
        const QString older = writeManifest(
            QDir(tmp.path()), QStringLiteral("older.json"),
            "{\"version\":\"1.9.0\"}");

        UpdateChecker checker;
        QSignalSpy ok(&checker, &UpdateChecker::upToDate);
        checker.check(QUrl::fromLocalFile(same), QStringLiteral("2.0.0"));
        QTRY_COMPARE(ok.count(), 1);
        checker.check(QUrl::fromLocalFile(older), QStringLiteral("2.0.0"));
        QTRY_COMPARE(ok.count(), 2);
    }

    void corruptAndMissingFail() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString bad = writeManifest(
            QDir(tmp.path()), QStringLiteral("bad.json"), "not json at all");

        UpdateChecker checker;
        QSignalSpy fail(&checker, &UpdateChecker::failed);
        checker.check(QUrl::fromLocalFile(bad), QStringLiteral("2.0.0"));
        QTRY_COMPARE(fail.count(), 1);

        checker.check(QUrl::fromLocalFile(
                          QDir(tmp.path()).absoluteFilePath(QStringLiteral("nope.json"))),
                      QStringLiteral("2.0.0"));
        QTRY_COMPARE(fail.count(), 2);

        checker.check(QUrl(), QStringLiteral("2.0.0"));   // 无效端点:同步 failed
        QCOMPARE(fail.count(), 3);

        checker.check(QUrl(QStringLiteral("https:missing-host")),
                      QStringLiteral("2.0.0"));
        QCOMPARE(fail.count(), 4);
    }

    void partialOrJunkVersionStringFails() {
        // 清单版本必须完整消费:"2.0.0-beta"(尾缀残留)与 "abc"(不可
        // 解析)都判格式错,不得误判 upToDate/newerAvailable。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString beta = writeManifest(
            QDir(tmp.path()), QStringLiteral("beta.json"),
            "{\"version\":\"2.0.0-beta\"}");
        const QString junk = writeManifest(
            QDir(tmp.path()), QStringLiteral("junk.json"),
            "{\"version\":\"abc\"}");

        UpdateChecker checker;
        QSignalSpy fail(&checker, &UpdateChecker::failed);
        QSignalSpy newer(&checker, &UpdateChecker::newerAvailable);
        QSignalSpy same(&checker, &UpdateChecker::upToDate);
        checker.check(QUrl::fromLocalFile(beta), QStringLiteral("2.0.0"));
        QTRY_COMPARE(fail.count(), 1);
        checker.check(QUrl::fromLocalFile(junk), QStringLiteral("2.0.0"));
        QTRY_COMPARE(fail.count(), 2);
        QCOMPARE(newer.count(), 0);
        QCOMPARE(same.count(), 0);
    }

    void partialCurrentVersionStringFails() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = writeManifest(
            QDir(tmp.path()), QStringLiteral("valid.json"),
            "{\"version\":\"9.9.9\"}");
        UpdateChecker checker;
        QSignalSpy fail(&checker, &UpdateChecker::failed);
        QSignalSpy newer(&checker, &UpdateChecker::newerAvailable);
        checker.check(QUrl::fromLocalFile(manifest),
                      QStringLiteral("2.0.0-junk"));
        QCOMPARE(fail.count(), 1);
        QCOMPARE(newer.count(), 0);
    }

    void rejectsNonHttpsDownloadUrl() {
        // 清单内容不可信:非 https 下载 URL(file://、http)一律置空,避免
        // 上层 openUrl 执行本地文件(审查发现 O2)。仍报 newerAvailable。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString evil = writeManifest(
            QDir(tmp.path()), QStringLiteral("evil.json"),
            "{\"version\":\"9.9.9\",\"url\":\"file:///C:/Windows/Temp/evil.exe\"}");
        const QString http = writeManifest(
            QDir(tmp.path()), QStringLiteral("http.json"),
            "{\"version\":\"9.9.9\",\"url\":\"http://example.test/dl\"}");

        UpdateChecker checker;
        QSignalSpy newer(&checker, &UpdateChecker::newerAvailable);
        checker.check(QUrl::fromLocalFile(evil), QStringLiteral("2.0.0"));
        QTRY_COMPARE(newer.count(), 1);
        QCOMPARE(newer.at(0).at(0).toString(), QStringLiteral("9.9.9"));
        QVERIFY(newer.at(0).at(1).toString().isEmpty());   // file:// 被剔除

        checker.check(QUrl::fromLocalFile(http), QStringLiteral("2.0.0"));
        QTRY_COMPARE(newer.count(), 2);
        QVERIFY(newer.at(1).at(1).toString().isEmpty());   // http 也剔除(仅 https)
    }

    void rejectsOversizedManifest() {
        // 超过 kMaxManifestBytes 的响应拒读,防大/恶意响应 OOM(审查发现 O2)。
        // 用【语法有效】的超大清单:去掉大小闸会解析成功发 newerAvailable(9.9.9),
        // 有闸则 failed——从而真正检出大小闸回归(而非撞上 JSON 校验路径)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QByteArray body = "{\"version\":\"9.9.9\",\"pad\":\"";
        body.append(QByteArray(UpdateChecker::kMaxManifestBytes, 'x'));
        body.append("\"}");
        const QString huge =
            writeManifest(QDir(tmp.path()), QStringLiteral("huge.json"), body);
        UpdateChecker checker;
        QSignalSpy fail(&checker, &UpdateChecker::failed);
        QSignalSpy newer(&checker, &UpdateChecker::newerAvailable);
        checker.check(QUrl::fromLocalFile(huge), QStringLiteral("2.0.0"));
        QTRY_COMPARE(fail.count(), 1);
        QCOMPARE(newer.count(), 0);   // 无闸时会误发 newerAvailable
    }

    void inFlightSecondCheckIgnored() {
        // 在飞守卫:同一 checker 连续两次 check,只有一次结果落地。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString manifest = writeManifest(
            QDir(tmp.path()), QStringLiteral("v.json"),
            "{\"version\":\"9.9.9\"}");

        UpdateChecker checker;
        QSignalSpy newer(&checker, &UpdateChecker::newerAvailable);
        QSignalSpy fail(&checker, &UpdateChecker::failed);
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(newer.count(), 1);
        QTest::qWait(100);   // 若第二次未被忽略,这里会追上第二发
        QCOMPARE(newer.count(), 1);
        QCOMPARE(fail.count(), 0);

        // 完成后可再次检查(守卫已复位)。
        checker.check(QUrl::fromLocalFile(manifest), QStringLiteral("2.0.0"));
        QTRY_COMPARE(newer.count(), 2);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(UpdateChecker, UpdateCheckerTest)
#include "UpdateCheckerTest.moc"
