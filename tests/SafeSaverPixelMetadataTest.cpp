// The Qt-only privacy contract must run even when libexif is unavailable.
#include "janus/core/SafeSaver.h"

#include <QtTest>
#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include <algorithm>

using janus::core::SafeSaver;

namespace {
QByteArray bytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

QImage physicalPixels(const QImage& image) {
    QImage result = image.convertToFormat(QImage::Format_RGBA64);
    // PNG stores physical resolution, not Qt's in-memory device-pixel ratio.
    // Compare all 16-bit channels independently of that display-only value.
    result.setDevicePixelRatio(1.0);
    return result;
}

void addPrivateMetadata(QImage& image) {
    image.setColorSpace(QColorSpace::DisplayP3);
    image.setDotsPerMeterX(11811);
    image.setDotsPerMeterY(7937);
    image.setDevicePixelRatio(1.75);
    image.setOffset(QPoint(17, 23));
    image.setText(QStringLiteral("Author"), QStringLiteral("private-owner-marker"));
    image.setText(QStringLiteral("Comment"), QStringLiteral("private location α 日本語"));
    image.setText(QStringLiteral("XML:com.adobe.xmp"),
                  QStringLiteral("<x:xmpmeta>private-xmp-marker</x:xmpmeta>"));
    image.setText(QStringLiteral("Empty"), QString{});
}

QImage fixture(QImage::Format format) {
    QImage image(19, 13, format);
    if (format == QImage::Format_Indexed8) {
        image.setColorTable({qRgba(190, 23, 73, 255), qRgba(9, 161, 57, 123),
                             qRgba(8, 31, 211, 0), qRgba(52, 99, 17, 255)});
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                image.setPixel(x, y, (x + y) % 4);
    } else if (format == QImage::Format_RGBA64) {
        for (int y = 0; y < image.height(); ++y) {
            auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x)
                row[x] = QRgba64::fromRgba64(
                    quint16(19 + x * 137 + y * 503), quint16(60001 - x * 571 - y * 113),
                    quint16(1003 + x * 239 + y * 383), quint16(997 + x * 1031 + y * 211));
        }
    } else {
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                image.setPixelColor(x, y, QColor(x * 11, y * 17, (x * 13 + y * 19) % 256,
                                                (x * 23 + y * 31) % 256));
    }
    addPrivateMetadata(image);
    return image;
}

// Check the caller's object as well as its pixels; changing cache identity,
// detaching its storage or clearing metadata in place would corrupt owners.
void verifyUnchanged(const QImage& image, const QImage& baseline,
                     const uchar* originalData, qint64 originalKey) {
    QCOMPARE(image.constBits(), originalData);
    QCOMPARE(image.cacheKey(), originalKey);
    QCOMPARE(image, baseline);
    QCOMPARE(image.colorTable(), baseline.colorTable());
    QCOMPARE(image.colorSpace(), baseline.colorSpace());
    QCOMPARE(image.dotsPerMeterX(), baseline.dotsPerMeterX());
    QCOMPARE(image.dotsPerMeterY(), baseline.dotsPerMeterY());
    QCOMPARE(image.devicePixelRatio(), baseline.devicePixelRatio());
    QCOMPARE(image.offset(), baseline.offset());
    QCOMPARE(image.textKeys(), baseline.textKeys());
    for (const auto& key : baseline.textKeys()) QCOMPARE(image.text(key), baseline.text(key));
}
}

class SafeSaverPixelMetadataTest final : public QObject {
    Q_OBJECT
private slots:
    void pngStripsTextPreservesPixelsAndColor_data() {
        QTest::addColumn<int>("format");
        QTest::addColumn<bool>("keepShooting");
        for (const auto& format : {QImage::Format_ARGB32, QImage::Format_RGBA64,
                                   QImage::Format_Indexed8}) {
            for (bool keep : {false, true}) {
                const QByteArray name = QByteArray::number(format) + (keep ? "-keep" : "-erase");
                QTest::newRow(name.constData()) << int(format) << keep;
            }
        }
    }
    void pngStripsTextPreservesPixelsAndColor() {
        QFETCH(int, format);
        QFETCH(bool, keepShooting);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QImage image = fixture(QImage::Format(format));
        const QImage baseline = image.copy();
        const uchar* originalData = image.constBits();
        const qint64 originalKey = image.cacheKey();
        const QString source = temp.filePath(QStringLiteral("source.png"));
        const QString output = temp.filePath(QStringLiteral("safe.png"));
        QVERIFY(image.save(source, "PNG"));
        const QByteArray sourceBytes = bytes(source);
        QVERIFY(!QImage(source).textKeys().isEmpty());
        QCOMPARE(SafeSaver::save(image, source, output,
                    keepShooting ? SafeSaver::Strategy::KeepShooting : SafeSaver::Strategy::EraseAll),
                 SafeSaver::Result::SavedClean);
        const QImage restored(output);
        QVERIFY(!restored.isNull());
        QCOMPARE(restored.size(), image.size());
        QVERIFY2(restored.textKeys().isEmpty(), qPrintable(restored.textKeys().join(',')));
        QCOMPARE(restored.offset(), QPoint());
        QCOMPARE(restored.colorSpace(), image.colorSpace());
        QCOMPARE(restored.dotsPerMeterX(), image.dotsPerMeterX());
        QCOMPARE(restored.dotsPerMeterY(), image.dotsPerMeterY());
        QCOMPARE(physicalPixels(restored), physicalPixels(image));
        if (format == QImage::Format_RGBA64) QCOMPARE(restored.depth(), 64);
        verifyUnchanged(image, baseline, originalData, originalKey);
        QCOMPARE(bytes(source), sourceBytes);
    }

    void jpegStripsCommentsForEitherStrategy_data() {
        QTest::addColumn<bool>("keepShooting");
        QTest::newRow("erase") << false;
        QTest::newRow("keep-without-exif-source") << true;
    }
    void jpegStripsCommentsForEitherStrategy() {
        QFETCH(bool, keepShooting);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QImage image(24, 16, QImage::Format_RGB32);
        image.fill(QColor(41, 109, 173));
        addPrivateMetadata(image);
        const QImage baseline = image.copy();
        const uchar* originalData = image.constBits();
        const qint64 originalKey = image.cacheKey();
        const QString output = temp.filePath(QStringLiteral("safe.jpg"));
        QCOMPARE(SafeSaver::save(image, {}, output,
                    keepShooting ? SafeSaver::Strategy::KeepShooting : SafeSaver::Strategy::EraseAll, 100),
                 SafeSaver::Result::SavedClean);
        const QImage restored(output);
        QVERIFY(!restored.isNull());
        QCOMPARE(restored.size(), image.size());
        QVERIFY(restored.textKeys().isEmpty());
        QCOMPARE(restored.colorSpace(), image.colorSpace());
        const auto color = restored.pixelColor(12, 8);
        QVERIFY(qAbs(color.red() - 41) <= 2 && qAbs(color.green() - 109) <= 2
                && qAbs(color.blue() - 173) <= 2); // JPEG is intentionally lossy
        verifyUnchanged(image, baseline, originalData, originalKey);
    }

    void externalStrideStaysAliveAndUnchanged() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        constexpr qsizetype stride = 128;
        auto* storage = new uchar[stride * 5];
        std::fill_n(storage, stride * 5, uchar(0xa5));
        int cleanups = 0;
        struct Owner { uchar* storage; int* cleanups; };
        auto* owner = new Owner{storage, &cleanups};
        QImage image(static_cast<const uchar*>(storage), 7, 5, stride, QImage::Format_RGBA64,
            [](void* info) {
                auto* owned = static_cast<Owner*>(info);
                ++*owned->cleanups;
                delete[] owned->storage;
                delete owned;
            }, owner);
        for (int y = 0; y < image.height(); ++y) {
            auto* row = reinterpret_cast<QRgba64*>(storage + y * stride);
            for (int x = 0; x < image.width(); ++x)
                row[x] = QRgba64::fromRgba64(quint16(103 + x), quint16(1001 + y), 50001, 49151);
        }
        addPrivateMetadata(image);
        QCOMPARE(image.constBits(), storage);
        const QImage baseline = image.copy();
        const qint64 originalKey = image.cacheKey();
        const QByteArray originalBytes(reinterpret_cast<const char*>(storage), stride * 5);
        QImage alias = image;
        const QString output = temp.filePath(QStringLiteral("stride.png"));
        QCOMPARE(SafeSaver::save(image, {}, output, SafeSaver::Strategy::EraseAll),
                 SafeSaver::Result::SavedClean);
        QCOMPARE(cleanups, 0);
        verifyUnchanged(image, baseline, storage, originalKey);
        QCOMPARE(QByteArray(reinterpret_cast<const char*>(storage), stride * 5), originalBytes);
        const QImage restored(output);
        QVERIFY(restored.textKeys().isEmpty());
        QCOMPARE(physicalPixels(restored), physicalPixels(baseline));
        image = {};
        QCOMPARE(cleanups, 0); // the caller's other owner still holds the data
        alias = {};
        QCOMPARE(cleanups, 1);
    }

    void rejectedExportsKeepExistingFileAndCaller_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<int>("format");
        QTest::newRow("alpha-would-be-lost") << QStringLiteral("existing.jpg") << int(QImage::Format_RGBA64);
        QTest::newRow("writer-unavailable") << QStringLiteral("existing.unsupported") << int(QImage::Format_RGB32);
    }
    void rejectedExportsKeepExistingFileAndCaller() {
        QFETCH(QString, name);
        QFETCH(int, format);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QImage image = fixture(QImage::Format(format));
        const QImage baseline = image.copy();
        const uchar* originalData = image.constBits();
        const qint64 originalKey = image.cacheKey();
        const QString path = temp.filePath(name);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("existing-file"), 13);
        file.close();
        QCOMPARE(SafeSaver::save(image, {}, path, SafeSaver::Strategy::EraseAll),
                 SafeSaver::Result::Failed);
        QCOMPARE(bytes(path), QByteArrayLiteral("existing-file"));
        verifyUnchanged(image, baseline, originalData, originalKey);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SafeSaverPixelMetadata, SafeSaverPixelMetadataTest)
#include "SafeSaverPixelMetadataTest.moc"
