#include "janus/core/SystemThumbnailer.h"

#include <QtTest>
#include <QCoreApplication>

using janus::core::SystemThumbnailer;

class SystemThumbnailerTest : public QObject {
    Q_OBJECT
private slots:
    void missingFileFailsGracefully();
#ifdef Q_OS_WIN
    void loadsShellThumbnailWhenAvailable();
#endif
#ifdef Q_OS_MACOS
    void loadsQuickLookThumbnailWhenAvailable();
#endif
};

void SystemThumbnailerTest::missingFileFailsGracefully() {
    QVERIFY(SystemThumbnailer::load(QStringLiteral("Z:/no/such/file.jpg"), 128).isNull());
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

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(SystemThumbnailer) {
    QCoreApplication app(argc, argv);
    SystemThumbnailerTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "SystemThumbnailerTest.moc"
