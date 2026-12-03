#include "EncodedArtifact.h"
#include "ResizeExportWorker.h"

#include <QBuffer>
#include <QColorSpace>
#include <QFile>
#include <QImageReader>
#include <QSemaphore>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QtTest>

using namespace resize_export;

namespace {
std::shared_ptr<const EncodedArtifact> artifactWithBytes(const QByteArray& bytes) {
    auto file = std::make_unique<QTemporaryFile>();
    if (!file->open() || file->write(bytes) != bytes.size()) return {};
    return EncodedArtifact::adopt(QStringLiteral("png"), std::move(file));
}

class ShortWriteDevice final : public QIODevice {
public:
    explicit ShortWriteDevice(qint64 failAfter = -1) : m_failAfter(failAfter) {
        open(QIODevice::WriteOnly | QIODevice::Unbuffered);
    }
    QByteArray bytes;
protected:
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char* data, qint64 size) override {
        if (m_failAfter >= 0 && bytes.size() >= m_failAfter) {
            setErrorString(QStringLiteral("simulated disk full"));
            return -1;
        }
        const qint64 count = qMin(qint64(7), size);
        bytes.append(data, count);
        return count;
    }
private:
    qint64 m_failAfter;
};

Parameters sampleParameters(QSize target = QSize(8, 6)) {
    QImage image(16, 12, QImage::Format_ARGB32);
    image.fill(QColor(30, 80, 140, 90));
    image.setColorSpace(QColorSpace::SRgb);
    return {image, target, resize_engine::Algorithm::Nearest,
            QStringLiteral("png"), 92, 300, true};
}
}

class ResizeExportArtifactTest : public QObject {
    Q_OBJECT
private slots:
    void temporaryOwnerLivesUntilLastReference() {
        auto artifact = artifactWithBytes(QByteArray("encoded bytes"));
        QVERIFY(artifact);
        const QString path = artifact->path();
        auto second = artifact;
        artifact.reset();
        QVERIFY(QFile::exists(path));
        second.reset();
        QVERIFY(!QFile::exists(path));
    }

    void copyHandlesShortWritesAndErrors() {
        const QByteArray bytes(1024 * 1024 + 97, 'x');
        auto artifact = artifactWithBytes(bytes);
        QVERIFY(artifact);
        ShortWriteDevice shortWrites;
        QString error;
        QVERIFY2(artifact->copyTo(shortWrites, &error), qPrintable(error));
        QCOMPARE(shortWrites.bytes, bytes);
        ShortWriteDevice failed(21);
        QVERIFY(!artifact->copyTo(failed, &error));
        QCOMPARE(error, QStringLiteral("simulated disk full"));
        QBuffer closed;
        QVERIFY(!artifact->copyTo(closed, &error));
    }

    void failedSavePreservesExistingDestination() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto artifact = artifactWithBytes(QByteArray("new encoded bytes"));
        QVERIFY(artifact);
        const QString target = dir.filePath(QStringLiteral("existing.png"));
        QFile original(target);
        QVERIFY(original.open(QIODevice::WriteOnly));
        QCOMPARE(original.write("original"), qint64(8));
        original.close();
        QString error;
        QVERIFY(!artifact->saveTo(dir.filePath(QStringLiteral("missing/out.png")), &error));
        QVERIFY(!error.isEmpty());
        QFile corrupt(artifact->path());
        QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        corrupt.close();
        QVERIFY(!artifact->saveTo(target, &error));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("original"));
    }

    void encodedBytesPixelsAndMetadataMatchSavedFile() {
        const auto result = encode(sampleParameters());
        QVERIFY2(result.artifact, qPrintable(result.error));
        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("out.png"));
        QVERIFY(result.artifact->saveTo(target));
        QFile original(result.artifact->path()), saved(target);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.size(), result.artifact->byteSize());
        QCOMPARE(saved.readAll(), original.readAll());
        QImage image(target);
        QCOMPARE(image.size(), QSize(8, 6));
        QCOMPARE(image.pixelColor(4, 3).alpha(), 90);
        QVERIFY(qAbs(image.pixelColor(4, 3).red() - 30) <= 1);
        QCOMPARE(image.dotsPerMeterX(), qRound(300 / 0.0254));
        QCOMPARE(image.dotsPerMeterY(), qRound(300 / 0.0254));
        QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::SRgb));
    }

    void jpegFlattensAlphaAndKeepsDpiAndProfile() {
        auto parameters = sampleParameters();
        parameters.source.fill(QColor(255, 0, 0, 0));
        parameters.format = QStringLiteral("jpg");
        const auto result = encode(parameters);
        QVERIFY2(result.artifact, qPrintable(result.error));
        QImage image(result.artifact->path());
        QVERIFY(!image.isNull());
        QVERIFY(image.pixelColor(1, 1).red() >= 250);
        QVERIFY(image.pixelColor(1, 1).green() >= 250);
        QVERIFY(image.pixelColor(1, 1).blue() >= 250);
        QVERIFY(qAbs(image.dotsPerMeterX() - qRound(300 / 0.0254)) <= 1);
        QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::SRgb));
    }

    void srgbOptionConvertsTaggedPixelsAndOtherwisePreservesProfile() {
        auto parameters = sampleParameters(QSize(16, 12));
        parameters.source.fill(QColor(190, 60, 40));
        parameters.source.setColorSpace(QColorSpace::DisplayP3);
        const auto expected = parameters.source.convertedToColorSpace(QColorSpace::SRgb);
        auto result = encode(parameters);
        QVERIFY2(result.artifact, qPrintable(result.error));
        QImage image(result.artifact->path());
        QCOMPARE(image.pixelColor(3, 3), expected.pixelColor(3, 3));
        QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::SRgb));
        parameters.srgb = false;
        result = encode(parameters);
        QVERIFY2(result.artifact, qPrintable(result.error));
        image.load(result.artifact->path());
        QCOMPARE(image.pixelColor(3, 3), parameters.source.pixelColor(3, 3));
        QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
    }

    void budgetAndUnsupportedFormatsRejectBeforeAllocation() {
        auto parameters = sampleParameters(QSize(65536, 65536));
        auto result = encode(parameters);
        QVERIFY(!result.artifact);
        QVERIFY(result.error.contains(QStringLiteral("预算")));
        parameters.target = QSize(8, 6);
        parameters.format = QStringLiteral("not-a-format");
        result = encode(parameters);
        QVERIFY(!result.artifact);
        QVERIFY(result.error.contains(QStringLiteral("不支持")));
    }

    void latestRevisionWinsAndDestroyedReceiverIsIgnored() {
        QThreadPool pool;
        pool.setMaxThreadCount(1);
        Worker worker(&pool);
        QSemaphore occupied, release;
        QFuture<void> blocker;
        // Install cleanup before starting the blocking task or asserting its
        // startup; join before the semaphores themselves leave scope.
        const auto unblock = qScopeGuard([&] {
            release.release();
            blocker.waitForFinished();
        });
        blocker = QtConcurrent::run(&pool, [&] {
            occupied.release();
            release.acquire();
        });
        QVERIFY(occupied.tryAcquire(1, 3000));
        QObject receiver;
        auto first = std::make_shared<std::atomic_bool>(false);
        auto latest = std::make_shared<std::atomic_bool>(false);
        int firstReplies = 0, latestReplies = 0;
        Result accepted;
        worker.request(sampleParameters(QSize(4, 3)), first, &receiver,
                       [&](Result) { ++firstReplies; });
        worker.request(sampleParameters(QSize(12, 9)), latest, &receiver,
                       [&](Result result) { ++latestReplies; accepted = std::move(result); });
        QVERIFY(first->load());
        release.release();
        QTRY_COMPARE_WITH_TIMEOUT(latestReplies, 1, 5000);
        QCOMPARE(firstReplies, 0);
        QVERIFY(accepted.artifact);
        QCOMPARE(QImage(accepted.artifact->path()).size(), QSize(12, 9));

        auto* gone = new QObject;
        int destroyedReplies = 0;
        auto token = std::make_shared<std::atomic_bool>(false);
        worker.request(sampleParameters(), token, gone,
                       [&](Result) { ++destroyedReplies; });
        token->store(true);
        delete gone;
        worker.cancelAndWait();
        QCoreApplication::processEvents();
        QCOMPARE(destroyedReplies, 0);
        pool.waitForDone();
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ResizeExportArtifact, ResizeExportArtifactTest)
#include "ResizeExportArtifactTest.moc"
