#include "janus/ui/ClipboardFileCache.h"

#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

using janus::ui::ClipboardFileCache;

class ClipboardFileCacheTest final : public QObject {
    Q_OBJECT
private slots:
    void retainedExportSurvivesDirectoryOwner();
    void expiredUnlockedExportsAreRemoved();
};

void ClipboardFileCacheTest::retainedExportSurvivesDirectoryOwner() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    ClipboardFileCache cache(root.path());
    QString error;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    auto directory = cache.createDirectory(&error, now);
    QVERIFY2(directory, qPrintable(error));
    QVERIFY(error.isEmpty());
    const QString path = directory->path();
    QVERIFY(!path.isEmpty());
    QVERIFY(QDir(path).exists());
    QVERIFY(QFile(QDir(path).filePath(QStringLiteral("image.png"))).open(QIODevice::WriteOnly));
    directory->retain();
    directory.reset();
    QVERIFY2(QDir(path).exists(), "retained clipboard export must outlive the staging owner");
    QVERIFY(QDir(path).removeRecursively());
}

void ClipboardFileCacheTest::expiredUnlockedExportsAreRemoved() {
    QTemporaryDir root;
    QVERIFY(root.isValid());
    ClipboardFileCache cache(root.path());
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const qint64 oldStamp = now.addDays(-ClipboardFileCache::RetentionDays - 1)
        .toMSecsSinceEpoch();
    const qint64 freshStamp = now.addDays(-1).toMSecsSinceEpoch();
    QDir dir(root.path());
    const QString oldPath = dir.filePath(QStringLiteral("export-%1-abcdef").arg(oldStamp));
    const QString freshPath = dir.filePath(QStringLiteral("export-%1-abcdef").arg(freshStamp));
    QVERIFY(dir.mkpath(oldPath));
    QVERIFY(dir.mkpath(freshPath));

    cache.removeExpired(now);
    QVERIFY2(!QDir(oldPath).exists(), "expired unlocked exports must be collected");
    QVERIFY2(QDir(freshPath).exists(), "fresh clipboard exports must be retained");
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ClipboardFileCache, ClipboardFileCacheTest)
#include "ClipboardFileCacheTest.moc"
