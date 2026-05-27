#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <tiffio.h>

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

#include <cstdint>
#include <vector>

using namespace janus;

namespace {

struct Rgba {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

void writeTiffDirectory(TIFF* tiff, uint32_t width, uint32_t height, Rgba color) {
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, height);

    std::vector<uint8_t> row(size_t(width) * 3);
    for (uint32_t x = 0; x < width; ++x) {
        row[size_t(x) * 3 + 0] = color.r;
        row[size_t(x) * 3 + 1] = color.g;
        row[size_t(x) * 3 + 2] = color.b;
    }
    for (uint32_t y = 0; y < height; ++y) {
        QVERIFY(TIFFWriteScanline(tiff, row.data(), y, 0) >= 0);
    }
    QVERIFY(TIFFWriteDirectory(tiff) == 1);
}

QString makeTiff(const QDir& dir, const QString& name, const std::vector<Rgba>& frames) {
    const QString path = dir.absoluteFilePath(name);
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), "w");
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), "w");
#endif
    Q_ASSERT(tiff);
    for (const Rgba color : frames) {
        writeTiffDirectory(tiff, 32, 24, color);
    }
    TIFFClose(tiff);
    return path;
}

QColor pixelColor(const QImage& image) {
    return image.convertToFormat(QImage::Format_RGBA8888).pixelColor(0, 0);
}

}  // namespace

class TiffImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void registersTiffSource();
    void decodesSingleFrameTiff();
    void exposesMultiPageFrames();
};

void TiffImageSourceTest::registersTiffSource() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(names.contains(QStringLiteral("TiffImageSource")));
    QVERIFY(ctx.imageSources()->supportedExtensions().contains(QStringLiteral("tif")));
    QVERIFY(names.indexOf(QStringLiteral("TiffImageSource")) < names.indexOf(QStringLiteral("QtImageSource")));
}

void TiffImageSourceTest::decodesSingleFrameTiff() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString tiff = makeTiff(dir, QStringLiteral("single.tif"), {{220, 40, 30}});

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffSingle"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(tiff);
    QVERIFY(stream);
    QCOMPARE(stream->size(), QSize(32, 24));
    QCOMPARE(stream->frameCount(), 1);

    const QImage frame = stream->readFrame(0);
    QVERIFY(!frame.isNull());
    QCOMPARE(pixelColor(frame), QColor(220, 40, 30, 255));
}

void TiffImageSourceTest::exposesMultiPageFrames() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString tiff = makeTiff(dir, QStringLiteral("multi.tiff"),
                                  {{10, 80, 200}, {30, 180, 70}});

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffMulti"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(tiff);
    QVERIFY(stream);
    QCOMPARE(stream->frameCount(), 2);
    QCOMPARE(pixelColor(stream->readFrame(0)), QColor(10, 80, 200, 255));
    QCOMPARE(pixelColor(stream->readFrame(1)), QColor(30, 180, 70, 255));
    QVERIFY(stream->readFrame(2).isNull());
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    TiffImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "TiffImageSourceTest.moc"
