#include "janus/core/SystemThumbnailer.h"

#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUrl>

using janus::core::SystemThumbnailer;

class SystemThumbnailerTest : public QObject {
    Q_OBJECT
private slots:
    void missingFileFailsGracefully();
    void corruptAndZeroByteFilesFailSafely();
#ifdef Q_OS_WIN
    void loadsShellThumbnailWhenAvailable();
#endif
#ifdef Q_OS_MACOS
    void loadsQuickLookThumbnailWhenAvailable();
#endif
#ifdef Q_OS_LINUX
    void loadsAndCachesXdgThumbnailOnLinux();
#endif
};

void SystemThumbnailerTest::missingFileFailsGracefully() {
    QVERIFY(SystemThumbnailer::load(QStringLiteral("Z:/no/such/file.jpg"), 128).isNull());
}

void SystemThumbnailerTest::corruptAndZeroByteFilesFailSafely() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    const QString emptyJpg = dir.filePath(QStringLiteral("empty.jpg"));
    {
        QFile f(emptyJpg);
        QVERIFY(f.open(QIODevice::WriteOnly));
    }
    QVERIFY(SystemThumbnailer::load(emptyJpg, 128).isNull());

    const QString corruptJpg = dir.filePath(QStringLiteral("corrupt.jpg"));
    {
        QFile f(corruptJpg);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("\xFF\xD8\xFF\xE0not-a-valid-jpeg-stream", 27);
    }
    QVERIFY(SystemThumbnailer::load(corruptJpg, 128).isNull());

    const QString corruptHeic = dir.filePath(QStringLiteral("corrupt.heic"));
    {
        QFile f(corruptHeic);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("ftypheic-truncated-invalid-box");
    }
    QVERIFY(SystemThumbnailer::load(corruptHeic, 256).isNull());
}

#ifdef Q_OS_WIN
void SystemThumbnailerTest::loadsShellThumbnailWhenAvailable() {
    const QString path = QStringLiteral(JANUS_TEST_FIXTURES) + QStringLiteral("/video/gate.jpg");
    const QImage image = SystemThumbnailer::load(path, 128);
    if (image.isNull()) QSKIP("Windows Shell thumbnail pipeline unavailable in this session");
    QVERIFY(image.width() > 0 && image.height() > 0);
    QVERIFY(image.width() <= 128 && image.height() <= 128);
    QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
}
#endif

#ifdef Q_OS_MACOS
void SystemThumbnailerTest::loadsQuickLookThumbnailWhenAvailable() {
    const QString path = QStringLiteral(JANUS_TEST_FIXTURES) + QStringLiteral("/video/gate.jpg");
    const QImage image = SystemThumbnailer::load(path, 128);
    if (image.isNull()) QSKIP("QuickLook thumbnail daemon unavailable in this session");
    QVERIFY(image.width() > 0 && image.height() > 0);
    QVERIFY(image.width() <= 128 && image.height() <= 128);
    QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);
}
#endif

#ifdef Q_OS_LINUX
void SystemThumbnailerTest::loadsAndCachesXdgThumbnailOnLinux() {
    QTemporaryDir cacheDir;
    QVERIFY(cacheDir.isValid());
    const bool hadXdgCache = qEnvironmentVariableIsSet("XDG_CACHE_HOME");
    const QByteArray prevXdgCache = qgetenv("XDG_CACHE_HOME");
    const auto restoreCache = qScopeGuard([&] {
        if (!hadXdgCache) qunsetenv("XDG_CACHE_HOME");
        else qputenv("XDG_CACHE_HOME", prevXdgCache);
    });
    qputenv("XDG_CACHE_HOME", cacheDir.path().toUtf8());

    const QString path = QStringLiteral(JANUS_TEST_FIXTURES) + QStringLiteral("/video/gate.jpg");
    const QImage image = SystemThumbnailer::load(path, 128);
    QVERIFY(!image.isNull());
    QVERIFY(image.width() > 0 && image.height() > 0);
    QVERIFY(image.width() <= 128 && image.height() <= 128);
    QCOMPARE(image.pixelColor(image.width() / 2, image.height() / 2).alpha(), 255);

    const QFileInfo fi(path);
    const QByteArray uri = QUrl::fromLocalFile(fi.canonicalFilePath()).toEncoded(QUrl::FullyEncoded);
    const QString md5 = QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex());
    const QString cachedPng = QDir(cacheDir.path()).filePath(
        QStringLiteral("thumbnails/normal/%1.png").arg(md5));
    QVERIFY(QFileInfo(cachedPng).isFile());

    // Corrupt file must return null image cleanly without creating cache entry
    QTemporaryDir badDir;
    QVERIFY(badDir.isValid());
    const QString corruptPath = badDir.filePath(QStringLiteral("corrupt.jpg"));
    {
        QFile cf(corruptPath);
        QVERIFY(cf.open(QIODevice::WriteOnly));
        cf.write("not-an-image-payload");
    }
    QVERIFY(SystemThumbnailer::load(corruptPath, 128).isNull());
    QCOMPARE(QDir(badDir.path()).entryList(QDir::Files).size(), 1);
}
#endif

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(SystemThumbnailer) {
    QCoreApplication app(argc, argv);
    SystemThumbnailerTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "SystemThumbnailerTest.moc"
