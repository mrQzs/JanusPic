#include "PerfImageIo.h"

#include <QFile>
#include <QColorSpace>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

using namespace janus;
using namespace janus::ai::detail;

namespace {
QByteArray bytesAt(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}
QImage fixture(QImage::Format format) {
    QImage image(73, 41, format);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (format == QImage::Format_RGBA64) {
                auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
                row[x] = qRgba64(quint16(x * 877 + y), quint16(y * 1511 + x),
                                 quint16(x * 313 + y * 79), quint16(257 + x * 503 + y * 311));
            } else if (format == QImage::Format_Grayscale16) {
                reinterpret_cast<quint16*>(image.scanLine(y))[x] = quint16(7 + x * 877 + y * 193);
            } else if (format == QImage::Format_Grayscale8) {
                image.scanLine(y)[x] = uchar(x * 11 + y * 17);
            } else if (format == QImage::Format_RGB888) {
                auto* pixel = image.scanLine(y) + x * 3;
                pixel[0] = uchar(x * 3 % 256);
                pixel[1] = uchar(y * 5 % 256);
                pixel[2] = uchar((x + y) * 7 % 256);
            } else if (format == QImage::Format_RGB32) {
                reinterpret_cast<QRgb*>(image.scanLine(y))[x] = qRgb(x * 3 % 256, y * 5 % 256,
                                                                   (x + y) * 7 % 256);
            } else {
                reinterpret_cast<QRgb*>(image.scanLine(y))[x] = qRgba(x * 3 % 256, y * 5 % 256,
                                                                    (x + y) * 7 % 256, (x * 5 + y * 3) % 256);
            }
        }
    }
    return image;
}
base::PerfOptions options(const QString& directory) {
    base::PerfOptions value;
    value.outputDirectory = directory; value.role = "png-io-test";
    value.sampleProcess = false;
    return value;
}
}

class AiPerfImageIoTest : public QObject {
    Q_OBJECT
private slots:
    void fastPngPreservesPixelsPrecisionAndMetadata_data() {
        pngDeviceDiagnosticsPreserveExactBytesAndPixels_data();
    }
    void fastPngPreservesPixelsPrecisionAndMetadata() {
        QFETCH(int, format);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto source = fixture(QImage::Format(format));
        // Worker masks/mattes carry no RGB ICC profile; libpng rejects an RGB
        // profile attached to a grayscale PNG in both compression modes.
        if (format == QImage::Format_RGB888 || format == QImage::Format_RGB32
            || format == QImage::Format_ARGB32 || format == QImage::Format_RGBA64)
            source.setColorSpace(QColorSpace(QColorSpace::SRgbLinear));
        source.setDotsPerMeterX(3780); source.setDotsPerMeterY(5669);
        source.setText("Description", "PNG temporary file precision contract");
        for (int compression : {-1, 11}) {
            const QString path = directory.filePath(QString::number(compression) + ".png");
            {
                PerfImageSaveFile file(path);
                QVERIFY(file.open(QIODevice::WriteOnly));
                QImageWriter writer(&file, "PNG");
                if (compression >= 0) writer.setCompression(compression);
                QVERIFY(writer.write(source)); QVERIFY(file.commit());
            }
            QImageReader reader(path, "PNG");
            const QImage decoded = reader.read();
            QCOMPARE(decoded.convertToFormat(source.format()), source);
            QCOMPARE(decoded.colorSpace(), source.colorSpace());
            QCOMPARE(decoded.dotsPerMeterX(), source.dotsPerMeterX());
            QCOMPARE(decoded.dotsPerMeterY(), source.dotsPerMeterY());
            QCOMPARE(decoded.text("Description"), source.text("Description"));
        }
    }
    void pngDeviceDiagnosticsPreserveExactBytesAndPixels_data() {
        QTest::addColumn<int>("format");
        QTest::newRow("rgb888") << int(QImage::Format_RGB888);
        QTest::newRow("rgb32") << int(QImage::Format_RGB32);
        QTest::newRow("rgba8") << int(QImage::Format_ARGB32);
        QTest::newRow("rgba16") << int(QImage::Format_RGBA64);
        QTest::newRow("mask8") << int(QImage::Format_Grayscale8);
        QTest::newRow("matte16") << int(QImage::Format_Grayscale16);
    }
    void pngDeviceDiagnosticsPreserveExactBytesAndPixels() {
        QFETCH(int, format);
        QTemporaryDir directory; QVERIFY(directory.isValid());
        auto image = fixture(QImage::Format(format));
        if (format == QImage::Format_RGB888 || format == QImage::Format_RGB32
            || format == QImage::Format_ARGB32 || format == QImage::Format_RGBA64)
            image.setColorSpace(QColorSpace(QColorSpace::SRgbLinear));
        const QString original = directory.filePath("original.png"), measured = directory.filePath("measured.png");
        QVERIFY(!base::perfEnabled());
        QVERIFY(saveInputPng(image, original)); // Explicit trace-off production path.
        base::PerfSession session(options(directory.filePath("trace")));
        QVERIFY(session.started());
        quint64 parentOperation = 0;
        {
            base::PerfScope stage("test.png.total");
            parentOperation = stage.context().operationId;
            QVERIFY(saveInputPng(image, measured));
            // Compression options and the complete PNG protocol stay identical.
            QCOMPARE(bytesAt(measured), bytesAt(original));
            PerfImageFile file(measured);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto header = file.peek(29);
            QCOMPARE(header.left(8), QByteArray::fromHex("89504e470d0a1a0a"));
            QCOMPARE(int(uchar(header[24])), format == QImage::Format_RGBA64 || format == QImage::Format_Grayscale16 ? 16 : 8);
            QImageReader reader(&file, "PNG");
            reader.setAutoTransform(false); reader.setDecideFormatFromContent(false);
            const auto decoded = reader.read();
            QVERIFY(!decoded.isNull());
            QCOMPARE(decoded.convertToFormat(image.format()), image);
            QCOMPARE(decoded.colorSpace(), image.colorSpace());
            QVERIFY(file.ioStats().readCalls > 0);
            QVERIFY(file.ioStats().readBytes >= bytesAt(measured).size());
            QVERIFY(file.ioStats().readNs >= 0);
            QCOMPARE(file.ioStats().errors, 0);
        }
        const auto report = session.stop();
        QVERIFY2(report.complete && !report.overflow && !report.droppedEvents, qPrintable(report.error));
        const auto trace = bytesAt(report.tracePath);
        QVERIFY(trace.contains("ai.png.logical_io.read_ns"));
        QVERIFY(trace.contains("ai.png.logical_io.write_ns"));
        QVERIFY(trace.contains("ai.png.logical_io.finalize_ns"));
        QVERIFY(!trace.contains("original.png"));
        QVERIFY(!trace.contains("measured.png"));
        int linkedFiles = 0;
        for (const auto& value : QJsonDocument::fromJson(trace).object()["traceEvents"].toArray()) {
            const auto event = value.toObject();
            if (event["name"].toString() == "ai.png.logical_io") {
                QCOMPARE(event["args"].toObject()["parentId"].toString(), QString::number(parentOperation));
                ++linkedFiles;
            }
        }
        QCOMPARE(linkedFiles, 2); // Input encoding and output decoding remain distinguishable.
    }
    void atomicWorkerOutputRetainsCommitAndCancellationSemantics() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QString path = directory.filePath("output.png");
        const auto original = fixture(QImage::Format_Grayscale16);
        QVERIFY(original.save(path, "PNG"));
        const auto originalBytes = bytesAt(path);
        base::PerfSession session(options(directory.filePath("trace")));
        QVERIFY(session.started());
        {
            PerfImageSaveFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QImageWriter writer(&file, "PNG");
            QVERIFY(writer.write(fixture(QImage::Format_RGBA64)));
            QVERIFY(file.ioStats().writeCalls > 0);
            QVERIFY(file.ioStats().writeBytes > 0);
            QCOMPARE(bytesAt(path), originalBytes); // Atomic target still intact.
            file.cancelWriting();
            QVERIFY(!file.commit());
            QVERIFY(file.ioStats().errors > 0);
        }
        QCOMPARE(bytesAt(path), originalBytes);
        const auto replacement = fixture(QImage::Format_RGBA64);
        {
            PerfImageSaveFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QImageWriter writer(&file, "PNG");
            QVERIFY(writer.write(replacement));
            QVERIFY(file.commit());
            QCOMPARE(file.ioStats().errors, 0);
            QVERIFY(file.ioStats().finalizeNs >= 0);
        }
        QCOMPARE(QImage(path).convertToFormat(replacement.format()), replacement);
        const auto report = session.stop();
        QVERIFY2(report.complete && !report.overflow && !report.droppedEvents, qPrintable(report.error));
    }
    void disabledDeviceDoesNotCollectCounters() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QString path = directory.filePath("plain.png");
        QVERIFY(!base::perfEnabled());
        QVERIFY(saveInputPng(fixture(QImage::Format_Grayscale16), path));
        PerfImageFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QImageReader reader(&file, "PNG");
        QVERIFY(!reader.read().isNull());
        QCOMPARE(file.ioStats().readCalls, 0);
        QCOMPARE(file.ioStats().readBytes, 0);
        QCOMPARE(file.ioStats().readNs, 0);
    }
    void fileStatisticsCannotLeakIntoNextCapture() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QString path = directory.filePath("cross-capture.png");
        QVERIFY(saveInputPng(fixture(QImage::Format_RGBA64), path));
        base::PerfSession first(options(directory.filePath("trace")));
        QVERIFY(first.started());
        auto file = std::make_unique<PerfImageFile>(path);
        QVERIFY(file->open(QIODevice::ReadOnly));
        QVERIFY(!file->readAll().isEmpty());
        QVERIFY(file->ioStats().readCalls > 0);
        const auto firstReport = first.stop();
        QVERIFY(firstReport.complete);
        QVERIFY(bytesAt(firstReport.tracePath).contains("ai.png.logical_io"));
        base::PerfSession second(options(directory.filePath("trace")));
        QVERIFY(second.started());
        file.reset();
        base::perfCounter("second_capture", 1);
        const auto secondReport = second.stop();
        QVERIFY(secondReport.complete);
        QVERIFY(bytesAt(secondReport.tracePath).contains("second_capture"));
        QVERIFY(!bytesAt(secondReport.tracePath).contains("ai.png.logical_io"));
    }
    void emptyInputLeavesExistingFileUntouchedInBothModes() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const QString path = directory.filePath("existing.png");
        QVERIFY(saveInputPng(fixture(QImage::Format_Grayscale16), path));
        const auto original = bytesAt(path);
        QVERIFY(!saveInputPng(QImage{}, path));
        QCOMPARE(bytesAt(path), original);
        base::PerfSession capture(options(directory.filePath("trace")));
        QVERIFY(capture.started());
        QVERIFY(!saveInputPng(QImage{}, path));
        QCOMPARE(bytesAt(path), original);
        QVERIFY(capture.stop().complete);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AiPerfImageIo, AiPerfImageIoTest)
#include "AiPerfImageIoTest.moc"
