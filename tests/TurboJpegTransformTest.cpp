#include "TurboJpegTransform.h"

#include <QtTest>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QTemporaryDir>

namespace {

// Insert a minimal synthetic APP1 Exif marker right after the SOI (FF D8) so we
// can verify lossless tjTransform preserves EXIF alongside ICC profiles.
bool injectSyntheticExifApp1(const QString& jpegPath, const QByteArray& markerPayload) {
    QFile f(jpegPath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QByteArray bytes = f.readAll();
    f.close();
    if (bytes.size() < 4 || static_cast<unsigned char>(bytes[0]) != 0xFF
        || static_cast<unsigned char>(bytes[1]) != 0xD8) {
        return false;
    }
    const quint16 segLen = quint16(markerPayload.size() + 2);
    QByteArray app1;
    app1.append(char(0xFF));
    app1.append(char(0xE1));
    app1.append(char((segLen >> 8) & 0xFF));
    app1.append(char(segLen & 0xFF));
    app1.append(markerPayload);
    bytes.insert(2, app1);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    return f.write(bytes) == bytes.size();
}

}  // namespace

class TurboJpegTransformTest final : public QObject {
    Q_OBJECT
private slots:
    void rotatesLosslesslyAndPreservesExifAndIcc() {
        if (!janus::geometry::hasTurboJpegSupport())
            QSKIP("TurboJPEG is not enabled in this build.");

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString jpgPath = temp.filePath(QStringLiteral("sample.jpg"));

        QImage src(64, 48, QImage::Format_RGB32);
        src.fill(QColor(210, 40, 40));
        src.setColorSpace(QColorSpace::DisplayP3);
        QVERIFY(src.save(jpgPath, "JPEG", 95));

        const QByteArray exifMarker = QByteArray("Exif\0\0JANUS-EXIF-MARKER", 23);
        QVERIFY(injectSyntheticExifApp1(jpgPath, exifMarker));

        const auto r90 = janus::geometry::rotateJpegLosslessInProcess(jpgPath, 90);
        QVERIFY2(r90.ok, qPrintable(r90.error));
        QImageReader reader90(jpgPath);
        QCOMPARE(reader90.size(), QSize(48, 64));
        const QImage loaded90 = reader90.read();
        QVERIFY(!loaded90.isNull());
        QVERIFY(loaded90.colorSpace().isValid());

        QFile afterFile(jpgPath);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        const QByteArray afterBytes = afterFile.readAll();
        QVERIFY(afterBytes.contains(exifMarker));

        const auto r180 = janus::geometry::rotateJpegLosslessInProcess(jpgPath, 180);
        QVERIFY2(r180.ok, qPrintable(r180.error));
        QCOMPARE(QImageReader(jpgPath).size(), QSize(48, 64));

        const auto r270 = janus::geometry::rotateJpegLosslessInProcess(jpgPath, 270);
        QVERIFY2(r270.ok, qPrintable(r270.error));
        QCOMPARE(QImageReader(jpgPath).size(), QSize(64, 48));
    }

    void rejectsUnsupportedAnglesAndMissingFiles() {
        if (!janus::geometry::hasTurboJpegSupport())
            QSKIP("TurboJPEG is not enabled in this build.");

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto badAngle = janus::geometry::rotateJpegLosslessInProcess(
            temp.filePath(QStringLiteral("missing.jpg")), 45);
        QVERIFY(!badAngle.ok);

        const auto missing = janus::geometry::rotateJpegLosslessInProcess(
            temp.filePath(QStringLiteral("missing.jpg")), 90);
        QVERIFY(!missing.ok);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(TurboJpegTransform, TurboJpegTransformTest)
#include "TurboJpegTransformTest.moc"
