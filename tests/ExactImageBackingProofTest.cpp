#include "janus/core/ExactImageBackingProof.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <cstring>
#include <future>
#include <type_traits>

using namespace janus::core;
using Proof = ExactImageBackingProof;
using Error = ExactImageBacking::Error;
static_assert(!std::is_default_constructible_v<Proof>);
static_assert(!std::is_constructible_v<Proof, std::shared_ptr<const ExactImageBacking>>);

namespace {
QImage fixture() {
    QImage image(19, 11, QImage::Format_RGBA64);
    for (qsizetype i = 0; i < image.sizeInBytes(); ++i) image.bits()[i] = uchar((i * 73 + i / 7) & 255);
    image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    image.setDevicePixelRatio(1.75); image.setDotsPerMeterX(3781); image.setDotsPerMeterY(4723);
    image.setOffset({-17, 29}); image.setText(QStringLiteral("caption"), QStringLiteral("exact α metadata"));
    return image;
}
QImage countedImage(const std::shared_ptr<std::atomic_int>& freed) {
    struct Allocation { std::unique_ptr<uchar[]> bytes; std::shared_ptr<std::atomic_int> freed; };
    auto* allocation = new Allocation{std::make_unique<uchar[]>(256), freed};
    QImage image(allocation->bytes.get(), 8, 8, 32, QImage::Format_ARGB32,
        [](void* context) {
            auto* pixels = static_cast<Allocation*>(context);
            ++*pixels->freed;
            delete pixels;
        }, allocation);
    image.fill(Qt::blue);
    return image;
}
}

class ExactImageBackingProofTest : public QObject {
    Q_OBJECT
private slots:
    void sharedOwnerMatchesButEqualIndependentPixelsDoNot() {
        const QImage source = fixture();
        const auto created = Proof::create(source); QVERIFY(created.succeeded());
        QVERIFY(created.proof->matchesSource(source));
        const QImage shared = source;
        QCOMPARE(shared.constBits(), source.constBits()); QCOMPARE(shared.cacheKey(), source.cacheKey());
        QVERIFY(created.proof->matchesSource(shared));
        const QImage independent = source.copy();
        QCOMPARE(independent, source); QVERIFY(independent.constBits() != source.constBits());
        QVERIFY(!created.proof->matchesSource(independent));
        // Same address alone is insufficient: this wrapper is a different Qt
        // owner with a separate cache identity, even though every byte is equal.
        QImage otherWrapper(source.constBits(), source.width(), source.height(), source.bytesPerLine(), source.format());
        otherWrapper.setColorSpace(source.colorSpace()); otherWrapper.setDevicePixelRatio(source.devicePixelRatio());
        otherWrapper.setDotsPerMeterX(source.dotsPerMeterX()); otherWrapper.setDotsPerMeterY(source.dotsPerMeterY());
        otherWrapper.setOffset(source.offset()); otherWrapper.setText(QStringLiteral("caption"), source.text(QStringLiteral("caption")));
        QCOMPARE(otherWrapper.constBits(), source.constBits());
        QVERIFY(otherWrapper.cacheKey() != source.cacheKey()); QVERIFY(!created.proof->matchesSource(otherWrapper));
        QVERIFY(!created.proof->matchesSource({}));
        const auto restored = created.proof->backing()->materialize(); QVERIFY(restored.succeeded());
        QCOMPARE(restored.image.sizeInBytes(), source.sizeInBytes());
        QCOMPARE(std::memcmp(restored.image.constBits(), source.constBits(), size_t(source.sizeInBytes())), 0);
    }
    void normalQtMutationsReject_data() {
        QTest::addColumn<int>("change");
        const char* names[] = {"pixel", "format", "size", "dpr", "dpm-x", "dpm-y", "offset", "text-value",
            "text-key", "color-space", "color-description", "palette", "writable-bits"};
        for (int i = 0; i < int(std::size(names)); ++i) QTest::newRow(names[i]) << i;
    }
    void normalQtMutationsReject() {
        QFETCH(int, change);
        const QImage source = fixture();
        const auto created = Proof::create(source); QVERIFY(created.succeeded());
        QImage candidate = source;
        switch (change) {
        case 0: candidate.setPixelColor(2, 3, Qt::red); break;
        case 1: candidate = candidate.convertToFormat(QImage::Format_RGBA32FPx4); break;
        case 2: candidate = candidate.copy(0, 0, 17, 9); break;
        case 3: candidate.setDevicePixelRatio(2.0); break;
        case 4: candidate.setDotsPerMeterX(1); break;
        case 5: candidate.setDotsPerMeterY(2); break;
        case 6: candidate.setOffset({29, -17}); break;
        case 7: candidate.setText(QStringLiteral("caption"), QStringLiteral("changed")); break;
        case 8: candidate.setText(QStringLiteral("new"), QStringLiteral("value")); break;
        case 9: candidate.setColorSpace(QColorSpace(QColorSpace::SRgb)); break;
        case 10: {
            auto space = candidate.colorSpace(); space.setDescription(QStringLiteral("different label"));
            // Qt considers colorimetrically equal spaces equal even when the
            // label differs; clear first so setColorSpace installs the label.
            candidate.setColorSpace({}); candidate.setColorSpace(space);
            QCOMPARE(candidate.colorSpace().description(), QStringLiteral("different label")); break;
        }
        case 11: candidate.setColorTable({qRgba(17, 19, 31, 37), qRgba(41, 43, 47, 53)}); break;
        case 12: (void)candidate.bits(); break; // detachment alone makes a new owner
        }
        QVERIFY(!created.proof->matchesSource(candidate));
        QVERIFY(created.proof->matchesSource(source));
        // Mutating a shared copy cannot change the immutable captured pixels.
        const auto restored = created.proof->backing()->materialize(); QVERIFY(restored.succeeded());
        QCOMPARE(std::memcmp(restored.image.constBits(), source.constBits(), size_t(source.sizeInBytes())), 0);
    }
    void everyQtFormatAndInvalidOrCustomColorSpace() {
        for (int format = QImage::Format_Mono; format < QImage::NImageFormats; ++format) {
            const QImage source = fixture().convertToFormat(QImage::Format(format));
            const auto created = Proof::create(source); QVERIFY(created.succeeded());
            QVERIFY(created.proof->matchesSource(source));
            const QImage shared = source;
            QVERIFY(created.proof->matchesSource(shared));
            QVERIFY(!created.proof->matchesSource(source.copy()));
        }
        for (const auto& space : {QColorSpace{}, QColorSpace(QColorSpace::Primaries::SRgb, QColorSpace::TransferFunction::Gamma, 1.91f)}) {
            QImage source = fixture(); source.setColorSpace(space);
            const auto created = Proof::create(source); QVERIFY(created.succeeded());
            QVERIFY(created.proof->matchesSource(source));
            const auto restored = created.proof->backing()->materialize(); QVERIFY(restored.succeeded());
            QCOMPARE(restored.image.colorSpace(), space); QCOMPARE(restored.image.colorSpace().iccProfile(), space.iccProfile());
        }
    }
    void oneFileSharedByConsumersAndProofLeaseReallyReleasesCpu() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        ExactImageBacking::CreateOptions options; options.directory = directory.path();
        const auto freed = std::make_shared<std::atomic_int>(0);
        QImage caller = countedImage(freed);
        QImage documentRequest = caller, editorRequest = caller;
        auto created = Proof::create(caller, options); QVERIFY(created.succeeded());
        auto sharedProof = created.proof;
        QVERIFY(created.proof->matchesSource(documentRequest));
        QVERIFY(created.proof->matchesSource(editorRequest));
        auto documentBacking = created.proof->backing();
        auto editorBacking = created.proof->backing();
        QCOMPARE(documentBacking.get(), editorBacking.get());
        QCOMPARE(QDir(directory.path()).entryList(QDir::Files).size(), 1);
        const QString path = documentBacking->filePath();
        caller = {}; documentRequest = {}; editorRequest = {};
        QCOMPARE(freed->load(), 0); // only proof copies still pin the source
        created.proof.reset(); QCOMPARE(freed->load(), 0);
        sharedProof.reset(); QCOMPARE(freed->load(), 1);
        QVERIFY(QFileInfo::exists(path));
        const auto restored = editorBacking->materialize(); QVERIFY(restored.succeeded());
        QCOMPARE(restored.image.pixelColor(0, 0), QColor(Qt::blue));
        documentBacking.reset(); QVERIFY(QFileInfo::exists(path));
        editorBacking.reset(); QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(restored.image.pixelColor(0, 0), QColor(Qt::blue)); // restored image owns memory independently
    }
    void failureCancelAndBudgetKeepCallerAndCleanTemporaryFiles() {
        QTemporaryDir directory; QVERIFY(directory.isValid());
        const auto freed = std::make_shared<std::atomic_int>(0);
        QImage source = countedImage(freed);
        const auto key = source.cacheKey(); const auto* bits = source.constBits();
        ExactImageBacking::CreateOptions options; options.directory = directory.path();
        std::atomic_bool cancel{true};
        auto canceled = Proof::create(source, options, &cancel);
        QCOMPARE(canceled.error, Error::Canceled); QVERIFY(!canceled.proof);
        options.maximumBytes = 1;
        auto budget = Proof::create(source, options);
        QCOMPARE(budget.error, Error::LimitExceeded); QVERIFY(!budget.proof);
        options.maximumBytes = ExactImageBacking::DefaultMaximumBytes;
        options.directory = directory.filePath(QStringLiteral("missing/subdirectory"));
        auto failed = Proof::create(source, options);
        QCOMPARE(failed.error, Error::Io); QVERIFY(!failed.proof);
        QCOMPARE(Proof::create({}).error, Error::InvalidInput);
        QVERIFY(QDir(directory.path()).entryList(QDir::Files).isEmpty());
        QCOMPARE(source.cacheKey(), key); QCOMPARE(source.constBits(), bits);
        QCOMPARE(source.pixelColor(0, 0), QColor(Qt::blue)); QCOMPARE(freed->load(), 0);
        source = {}; QCOMPARE(freed->load(), 1);
    }
    void concurrentProofAndSourceLeasesAreReadOnly() {
        const QImage source = fixture();
        auto pending = std::async(std::launch::async, [source] { return Proof::create(source); });
        const auto created = pending.get(); QVERIFY(created.succeeded());
        // std::future is move-only; use independent named futures rather than
        // introducing shared QFile/session state in this immutable primitive.
        auto read = [proof = created.proof, source] {
            for (int i = 0; i < 100; ++i) if (!proof->matchesSource(source)) return false;
            return proof->backing()->readRegion({3, 2, 7, 5}).succeeded();
        };
        auto first = std::async(std::launch::async, read);
        auto second = std::async(std::launch::async, read);
        QVERIFY(first.get()); QVERIFY(second.get());
        QVERIFY(created.proof->matchesSource(source));
    }
    void identityCheckDoesNotPretendToValidateDiskAvailability() {
        const QImage source = fixture();
        const auto created = Proof::create(source); QVERIFY(created.succeeded());
        QVERIFY(QFile::remove(created.proof->backing()->filePath()));
        QVERIFY(created.proof->matchesSource(source)); // ownership check does no file I/O
        QCOMPARE(created.proof->backing()->materialize().error, Error::Io);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ExactImageBackingProof, ExactImageBackingProofTest)
#include "ExactImageBackingProofTest.moc"
