#include "janus/core/ExactImagePyramid.h"
#include "ImagePyramidReference.h"

#include <QFile>
#include <QFileInfo>
#include <QTest>
#include <QtGui/qrgbafloat.h>
#include <cstring>
#include <future>
#include <limits>
#include <thread>

using namespace janus::core;
using Backing = ExactImageBacking;
using Error = Backing::Error;

namespace {
QImage fixture(QSize size = {73, 47}) {
    QImage image(size, QImage::Format_RGBA64);
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<QRgba64*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const quint16 alpha[] = {0, 1, 257, 1001, 32001, 65534, 65535};
            row[x] = qRgba64(quint16(x * 2331 + y * 719), quint16(x * 919 + y * 3557),
                            quint16(x * 7919 + y * 331), alpha[(x + y) % 7]);
        }
    }
    image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    image.setDevicePixelRatio(1.75);
    image.setDotsPerMeterX(3781); image.setDotsPerMeterY(4779);
    image.setOffset({-17, 29}); image.setText(QStringLiteral("fixture"), QStringLiteral("exact α source"));
    return image;
}
bool equalPixels(const QImage& a, const QImage& b) {
    if (a.isNull() || b.isNull() || a.size() != b.size() || a.format() != b.format()) return false;
    if (a.depth() == 1) {
        for (int y = 0; y < a.height(); ++y) for (int x = 0; x < a.width(); ++x)
            if (a.pixelIndex(x, y) != b.pixelIndex(x, y)) return false;
    } else {
        for (int y = 0; y < a.height(); ++y)
            if (std::memcmp(a.constScanLine(y), b.constScanLine(y), size_t(a.width() * a.depth() / 8))) return false;
    }
    return true;
}
void corruptByte(const QString& path, qint64 offset) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite)); QVERIFY(file.seek(offset));
    auto byte = file.read(1); QCOMPARE(byte.size(), 1);
    byte[0] = char(uchar(byte[0]) ^ 0x35);
    QVERIFY(file.seek(offset)); QCOMPARE(file.write(byte), qint64(1)); QVERIFY(file.flush());
}
}

class ExactImagePyramidTest : public QObject {
    Q_OBJECT
private slots:
    void allFormatsMatchOriginalKernel_data() {
        QTest::addColumn<int>("format");
        for (int value = QImage::Format_Mono; value < QImage::NImageFormats; ++value)
            QTest::newRow(qPrintable(QString::number(value))) << value;
    }
    void allFormatsMatchOriginalKernel() {
        QFETCH(int, format);
        const QImage source = fixture().convertToFormat(QImage::Format(format));
        const auto created = Backing::create(source);
        QVERIFY(created.succeeded());
        const auto disk = ExactImagePyramid::create(created.backing);
        QVERIFY(disk); QVERIFY(disk->overview().isNull());
        const pyramid_reference::ReferenceMemoryPyramid reference(source);
        QCOMPARE(disk->levelSizes(), reference.levelSizes());
        const QRect originalRegion(7, 3, 59, 39);
        const auto original = disk->readRegion(0, originalRegion);
        QVERIFY(equalPixels(original, source.copy(originalRegion)));
        QCOMPARE(original.colorTable(), source.colorTable());
        for (int level = 1; level < disk->levelSizes().size(); ++level) {
            const auto size = disk->levelSizes()[level];
            const auto actual = disk->readRegion(level, QRect(QPoint{}, size));
            const auto expected = reference.readRegion(level, QRect(QPoint{}, size), nullptr);
            QVERIFY2(equalPixels(actual, expected), qPrintable(QString("level %1 format %2").arg(level).arg(format)));
            QCOMPARE(actual.colorSpace(), source.colorSpace());
            QCOMPARE(actual.colorSpace().iccProfile(), source.colorSpace().iccProfile());
            QCOMPARE(actual.dotsPerMeterX(), source.dotsPerMeterX());
            QCOMPARE(actual.dotsPerMeterY(), source.dotsPerMeterY());
            QCOMPARE(actual.offset(), source.offset()); QCOMPARE(actual.devicePixelRatio(), 1.0);
            QCOMPARE(actual.text(QStringLiteral("fixture")), source.text(QStringLiteral("fixture")));
        }
    }
    void globalOddFootprintsAndTileSeams() {
        const QImage source = fixture({1031, 517});
        const auto created = Backing::create(source);
        QVERIFY(created.succeeded());
        const auto disk = ExactImagePyramid::create(created.backing);
        const auto memory = makeMemoryPyramid(source);
        QVERIFY(disk);
        for (int level : {1, 2, 4, 8}) {
            const auto size = disk->levelSizes()[level];
            for (int y = 0; y < size.height(); y += 67) for (int x = 0; x < size.width(); x += 127) {
                const QRect region(x, y, qMin(127, size.width() - x), qMin(67, size.height() - y));
                const auto actual = disk->readRegionDetailed(level, region);
                QVERIFY(actual.succeeded());
                QVERIFY(equalPixels(actual.image, memory->readRegion(level, region)));
                QVERIFY(actual.io.maximumRegionSize.width() <= 512);
                QCOMPARE(actual.io.maximumRegionSize.height(), 1);
                QVERIFY(actual.io.peakCacheBytes <= 64 * 1024);
            }
        }
        // Independent whole-vs-split requests use identical global footprints.
        const auto whole = disk->readRegion(2, {0, 0, 258, 130});
        QVERIFY(equalPixels(disk->readRegion(2, {127, 19, 131, 111}), whole.copy(127, 19, 131, 111)));
    }
    void readerValidatesMetadataOnceAndOwnsLease() {
        QImage image(4096, 64, QImage::Format_RGBA8888); image.fill(QColor(17, 31, 49, 127));
        image.setText(QStringLiteral("large"), QString(200000, QChar('a')));
        auto created = Backing::create(image); QVERIFY(created.succeeded());
        const QString path = created.backing->filePath();
        const qint64 metadataBytes = created.backing->storedBytes() - image.sizeInBytes();
        auto opened = created.backing->openReader(nullptr, 1); QVERIFY(opened.succeeded());
        created.backing.reset(); QVERIFY(QFileInfo::exists(path));
        for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); x += 512) {
            const auto result = opened.reader->readRegion({x, y, 512, 1});
            QVERIFY(result.succeeded()); QVERIFY(equalPixels(result.image, image.copy(x, y, 512, 1)));
        }
        const auto stats = opened.reader->statistics();
        QCOMPARE(stats.metadataBytesRead, metadataBytes);
        QCOMPARE(stats.pixelBytesRead, image.sizeInBytes());
        QCOMPARE(stats.payloadBlockReads, image.sizeInBytes() / (64 * 1024));
        QCOMPARE(stats.peakCacheBytes, qint64(64 * 1024)); QCOMPARE(stats.regionReads, qint64(512));
        QCOMPARE(stats.maximumRegionSize, QSize(512, 1));
        opened.reader.reset(); QVERIFY(!QFileInfo::exists(path));
    }
    void readerCacheIntegrityAndThreadAffinity() {
        QImage image(512, 100, QImage::Format_RGBA8888); image.fill(QColor(51, 91, 173, 57));
        const auto created = Backing::create(image); QVERIFY(created.succeeded());
        auto opened = created.backing->openReader(); QVERIFY(opened.succeeded());
        const auto first = opened.reader->readRegion({0, 0, 512, 1}); QVERIFY(first.succeeded());
        const auto io = opened.reader->statistics().pixelBytesRead;
        const auto second = opened.reader->readRegion({0, 1, 512, 1}); QVERIFY(second.succeeded());
        QCOMPARE(opened.reader->statistics().pixelBytesRead, io);
        const auto foreign = std::async(std::launch::async, [&] { return opened.reader->readRegion({0, 0, 1, 1}); }).get();
        QCOMPARE(foreign.error, Error::InvalidInput); QVERIFY(foreign.image.isNull());
        const qint64 pixelOffset = created.backing->storedBytes() - image.sizeInBytes();
        corruptByte(created.backing->filePath(), pixelOffset + 64 * 1024 + 13);
        const auto broken = opened.reader->readRegion({0, 31, 512, 3});
        QCOMPARE(broken.error, Error::Corrupt); QVERIFY(broken.image.isNull());
        // The first block is still its previously verified, immutable snapshot.
        QVERIFY(equalPixels(opened.reader->readRegion({0, 0, 512, 1}).image, first.image));
        std::atomic_bool cancel{true};
        QCOMPARE(opened.reader->readRegion({0, 0, 1, 1}, &cancel).error, Error::Canceled);
        QCOMPARE(created.backing->openReader(nullptr, 0).error, Error::InvalidInput);
    }
    void localLodHasBoundedIoAndCoarsestReadsOnce() {
        QImage source(4096, 2048, QImage::Format_ARGB32); source.fill(QColor(71, 139, 29, 81));
        const auto created = Backing::create(source); QVERIFY(created.succeeded());
        const auto disk = ExactImagePyramid::create(created.backing); QVERIFY(disk);
        const auto local = disk->readRegionDetailed(1, {611, 203, 17, 13}); QVERIFY(local.succeeded());
        QVERIFY(local.io.pixelBytesRead < source.sizeInBytes() / 20);
        QCOMPARE(local.io.metadataBytesRead, created.backing->storedBytes() - source.sizeInBytes());
        QVERIFY(local.io.maximumRegionSize.width() <= 512); QCOMPARE(local.io.maximumRegionSize.height(), 1);
        const auto coarse = disk->readRegionDetailed(int(disk->levelSizes().size()) - 1, {0, 0, 1, 1});
        QVERIFY(coarse.succeeded()); QCOMPARE(coarse.image.pixelColor(0, 0), source.pixelColor(0, 0));
        QCOMPARE(coarse.io.pixelBytesRead, source.sizeInBytes());
        QCOMPARE(coarse.io.metadataBytesRead, local.io.metadataBytesRead);
        QCOMPARE(coarse.io.peakCacheBytes, qint64(64 * 1024));
        QVERIFY(coarse.workingBytesReserved <= 8ll * 1024 * 1024);
    }
    void invalidRegionsAndBudgetRejectBeforeIo() {
        const auto created = Backing::create(fixture({600, 600})); QVERIFY(created.succeeded());
        ExactImagePyramid::Options options; options.workingByteBudget = 200 * 1024;
        const auto disk = ExactImagePyramid::create(created.backing, options); QVERIFY(disk);
        const auto over = disk->readRegionDetailed(0, {0, 0, 512, 512});
        QCOMPARE(over.error, Error::LimitExceeded); QVERIFY(over.image.isNull()); QCOMPARE(over.io.metadataBytesRead, qint64(0));
        // The endpoint constructor preserves INT_MAX without overflowing x + width.
        const QPoint farRight(std::numeric_limits<int>::max(), 0);
        for (const auto region : {QRect{}, QRect(-1, 0, 1, 1), QRect(0, 0, 513, 1), QRect(599, 0, 2, 1),
                                 QRect(farRight, farRight)}) {
            const auto result = disk->readRegionDetailed(0, region);
            QCOMPARE(result.error, Error::InvalidInput); QVERIFY(result.image.isNull()); QCOMPARE(result.io.pixelBytesRead, qint64(0));
        }
        QCOMPARE(disk->readRegionDetailed(-1, {0, 0, 1, 1}).error, Error::InvalidInput);
        QCOMPARE(disk->readRegionDetailed(100, {0, 0, 1, 1}).error, Error::InvalidInput);
        options.workingByteBudget = 1; QVERIFY(!ExactImagePyramid::create(created.backing, options));
        options = {}; options.readerCacheBytes = -1; QVERIFY(!ExactImagePyramid::create(created.backing, options));
        QVERIFY(!ExactImagePyramid::create({}));
    }
    void factoryNeverScansAndOverviewIsBounded() {
        auto created = Backing::create(fixture()); QVERIFY(created.succeeded());
        const QString path = created.backing->filePath(); QVERIFY(QFile::remove(path));
        QImage overview(3072, 1792, QImage::Format_RGBA64); overview.fill(Qt::cyan); overview.setDevicePixelRatio(3);
        auto disk = ExactImagePyramid::create(created.backing, overview); QVERIFY(disk);
        QVERIFY(disk->overview().width() <= 1024); QVERIFY(disk->overview().height() <= 1024);
        QVERIFY(disk->overview().sizeInBytes() <= 4 * 1024 * 1024);
        QCOMPARE(disk->overview().devicePixelRatio(), 1.0);
        QCOMPARE(disk->overview().format(), QImage::Format_ARGB32_Premultiplied);
        QVERIFY(ExactImagePyramid::create(created.backing)->overview().isNull());
        QCOMPARE(disk->readRegionDetailed(0, {0, 0, 1, 1}).error, Error::Io);
    }
    void overviewCompactsExternalStrideAndDoesNotPinSource() {
        const auto created = Backing::create(fixture()); QVERIFY(created.succeeded());
        bool released = false;
        struct Pixels {
            bool* released;
            std::unique_ptr<uchar[]> bytes;
        };
        constexpr qsizetype stride = 4 * 1024 * 1024;
        auto* owned = new Pixels{&released, std::make_unique<uchar[]>(size_t(stride * 3))};
        QImage external(owned->bytes.get(), 16, 3, stride, QImage::Format_ARGB32_Premultiplied,
            [](void* pointer) {
                auto* pixels = static_cast<Pixels*>(pointer);
                *pixels->released = true;
                delete pixels;
            }, owned);
        external.fill(QColor(51, 91, 173, 57));
        const auto* inputPixels = external.constBits();
        const auto disk = ExactImagePyramid::create(created.backing, external); QVERIFY(disk);
        const auto compact = disk->overview();
        QCOMPARE(compact.size(), external.size()); QCOMPARE(compact.bytesPerLine(), qsizetype(64));
        QCOMPARE(compact.sizeInBytes(), qsizetype(192)); QVERIFY(compact.constBits() != inputPixels);
        QVERIFY(equalPixels(compact, external));
        external = {}; QVERIFY(released);
        QCOMPARE(disk->overview().pixel(0, 0), compact.pixel(0, 0));
        QImage ordinary(16, 3, QImage::Format_ARGB32_Premultiplied); ordinary.fill(Qt::magenta);
        const auto small = ExactImagePyramid::create(created.backing, ordinary); QVERIFY(small);
        QVERIFY(small->overview().constBits() != ordinary.constBits());
        QVERIFY(equalPixels(small->overview(), ordinary));
    }
    void providerOwnershipConcurrentReadsAndPreview() {
        const QImage source = fixture({1031, 517});
        auto created = Backing::create(source); QVERIFY(created.succeeded());
        const QString path = created.backing->filePath();
        auto disk = ExactImagePyramid::create(created.backing); QVERIFY(disk); created.backing.reset();
        auto a = std::async(std::launch::async, [disk] { return disk->readRegion(0, {501, 101, 512, 317}); });
        auto b = std::async(std::launch::async, [disk] { return disk->readRegion(2, {17, 9, 139, 83}); });
        QVERIFY(equalPixels(a.get(), source.copy(501, 101, 512, 317)));
        QVERIFY(equalPixels(b.get(), makeMemoryPyramid(source)->readRegion(2, {17, 9, 139, 83})));
        const auto preview = pyramidPreview(disk); QVERIFY(!preview.isNull());
        QVERIFY(preview.sizeInBytes() <= 16ll * 1024 * 1024); QCOMPARE(preview.colorSpace(), source.colorSpace());
        QVERIFY(disk->overview().isNull());
        disk.reset(); QVERIFY(!QFileInfo::exists(path));
    }
    void floatingPointFiniteAndExceptional_data() {
        QTest::addColumn<int>("format");
        for (int format = QImage::Format_RGBX16FPx4; format <= QImage::Format_RGBA32FPx4_Premultiplied; ++format)
            QTest::newRow(qPrintable(QString::number(format))) << format;
    }
    void floatingPointFiniteAndExceptional() {
        QFETCH(int, format);
        QImage source(7, 5, QImage::Format(format));
        auto set = [&](int x, int y, float r, float g, float b, float a) {
            if (source.depth() == 128) reinterpret_cast<QRgbaFloat32*>(source.scanLine(y))[x] = {r, g, b, a};
            else reinterpret_cast<QRgbaFloat16*>(source.scanLine(y))[x] = {qfloat16(r), qfloat16(g), qfloat16(b), qfloat16(a)};
        };
        for (int y = 0; y < source.height(); ++y) for (int x = 0; x < source.width(); ++x)
            set(x, y, -0.125f + x / 3.0f, 1.75f, 0.1234567f + y / 7.0f, x % 3 == 0 ? 0.0f : x / 7.0f);
        auto check = [&] {
            const auto created = Backing::create(source); QVERIFY(created.succeeded());
            const auto disk = ExactImagePyramid::create(created.backing); QVERIFY(disk);
            QVERIFY(equalPixels(disk->readRegion(0, {0, 0, 7, 5}), source));
            const auto actual = disk->readRegionDetailed(1, {0, 0, 4, 3});
            const auto expected = pyramid_reference::ReferenceMemoryPyramid(source).readRegion(1, {0, 0, 4, 3}, nullptr);
            if (expected.isNull()) { QCOMPARE(actual.error, Error::InvalidInput); QVERIFY(actual.image.isNull()); }
            else { QVERIFY(actual.succeeded()); QVERIFY(equalPixels(actual.image, expected)); }
        };
        check();
        for (float value : {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
            set(2, 2, value, .5f, .25f, 1.0f); check();
        }
    }
    void cancellationAndRecovery() {
        QImage image(4097, 2049, QImage::Format_ARGB32); image.fill(Qt::green);
        const auto created = Backing::create(image); QVERIFY(created.succeeded());
        const auto disk = ExactImagePyramid::create(created.backing); QVERIFY(disk);
        std::atomic_bool entered{false}, cancel{false};
        auto pending = std::async(std::launch::async, [&] {
            entered.store(true);
            return disk->readRegionDetailed(int(disk->levelSizes().size()) - 1, {0, 0, 1, 1}, &cancel);
        });
        while (!entered.load()) std::this_thread::yield();
        cancel.store(true);
        const auto result = pending.get();
        if (result.succeeded()) { QCOMPARE(result.image.size(), QSize(1, 1)); QCOMPARE(result.image.pixelColor(0, 0), QColor(Qt::green)); }
        else { QCOMPARE(result.error, Error::Canceled); QVERIFY(result.image.isNull()); }
        QVERIFY(disk->readRegionDetailed(1, {0, 0, 3, 3}).succeeded());
        QCOMPARE(disk->readRegionDetailed(0, {0, 0, 1, 1}, &cancel).error, Error::Canceled);
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ExactImagePyramid, ExactImagePyramidTest)
#include "ExactImagePyramidTest.moc"
