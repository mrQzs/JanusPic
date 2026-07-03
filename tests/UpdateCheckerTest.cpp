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

QTEST_MAIN(UpdateCheckerTest)
#include "UpdateCheckerTest.moc"
