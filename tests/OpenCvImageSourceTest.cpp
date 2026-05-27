#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

using namespace janus;

namespace {
QString makeImage(const QDir& dir, const QString& name, const char* format) {
    QImage image(96, 64, QImage::Format_RGB32);
    image.fill(QColor(48, 96, 160));
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, format)) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}
}  // namespace

class OpenCvImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void registersOpenCvSource();
    void decodesPngAndJpeg();
    void decodesByMagicWhenExtensionIsUnknown();
};

void OpenCvImageSourceTest::registersOpenCvSource() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OpenCvSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(names.contains(QStringLiteral("OpenCvImageSource")));
    QVERIFY(ctx.imageSources()->supportedExtensions().contains(QStringLiteral("jpg")));
}

void OpenCvImageSourceTest::decodesPngAndJpeg() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makeImage(dir, QStringLiteral("from-opencv.png"), "PNG");
    const QString jpg = makeImage(dir, QStringLiteral("from-opencv.jpg"), "JPG");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OpenCvDecode"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto pngStream = ctx.imageSources()->open(png);
    QVERIFY(pngStream);
    QCOMPARE(pngStream->size(), QSize(96, 64));

    auto jpgStream = ctx.imageSources()->open(jpg);
    QVERIFY(jpgStream);
    QCOMPARE(jpgStream->size(), QSize(96, 64));
}

void OpenCvImageSourceTest::decodesByMagicWhenExtensionIsUnknown() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makeImage(dir, QStringLiteral("from-opencv.unknown"), "PNG");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OpenCvMagic"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(path);
    QVERIFY(stream);
    QCOMPARE(stream->size(), QSize(96, 64));
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    OpenCvImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "OpenCvImageSourceTest.moc"
