#include "janus/core/IImagePyramid.h"
#include "janus/core/FrameCache.h"
#include "ImagePyramidReference.h"

#include <QtTest>
#include <QColorSpace>
#include <QtGui/qrgbafloat.h>
#include <cstring>
#include <future>
#include <limits>
#include <thread>

using namespace janus::core;

namespace {
class SyntheticPyramid final : public IImagePyramid {
public:
    QList<QSize> sizes{{100000, 75000}, {2048, 1536}, {1024, 768}, {512, 384}};
    QImage::Format format = QImage::Format_RGBA64;
    bool broken = false;
    mutable std::atomic_int reads{0};
    std::atomic_bool* stopAfterRead = nullptr;
    QList<QSize> levelSizes() const override { return sizes; }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        if (cancel && cancel->load()) return {};
        ++reads;
        if (level < 0 || level >= sizes.size() || region.width() > 512 || region.height() > 512) return {};
        QImage image(broken ? QSize(1, 2) : region.size(), format);
        image.fill(QColor::fromRgba64(1234, 23456, 34567, 45678));
        image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        if (stopAfterRead) stopAfterRead->store(true);
        return image;
    }
};
}

class ImagePyramidTest : public QObject {
    Q_OBJECT
private slots:
    void sourceLifetimeAndOriginalPrecision();
    void regionsAreGlobalAndSeamFree();
    void areaFilterPreservesAlphaAndSixteenBitValues();
    void floatingPointLevelsKeepSubSixteenBitPrecision();
    void invalidRegionsAndCancellation();
    void boundedPreviewChoosesDepthAwareLevel();
    void rejectsBrokenProviderAndNeverReturnsPartialPreview();
    void concurrentReadsHaveIndependentBuffers();
    void frameCacheChargesRetainedStorage();
    void scanlinesMatchOriginalKernel_data();
    void scanlinesMatchOriginalKernel();
    void floatingPointExceptionalValuesMatchOriginal_data();
    void floatingPointExceptionalValuesMatchOriginal();
    void cancellationRaceMaintainsResultContract();
};

void ImagePyramidTest::scanlinesMatchOriginalKernel_data() {
    QTest::addColumn<int>("format");
    for (int format = QImage::Format_Mono; format < QImage::NImageFormats; ++format)
        QTest::newRow(qPrintable(QString::number(format))) << format;
}

void ImagePyramidTest::scanlinesMatchOriginalKernel() {
    QFETCH(int, format);
    QImage original(73, 47, QImage::Format_RGBA64);
    for (int y = 0; y < original.height(); ++y) {
        auto* row = reinterpret_cast<QRgba64*>(original.scanLine(y));
        for (int x = 0; x < original.width(); ++x) {
            const quint16 alpha[] = {0, 1, 257, 1001, 32001, 65534, 65535};
            row[x] = qRgba64(quint16(x * 2331 + y * 719), quint16(x * 919 + y * 3557),
                            quint16(x * 7919 + y * 331), alpha[(x + y) % 7]);
        }
    }
    QImage source = original.convertToFormat(QImage::Format(format));
    QVERIFY(!source.isNull());
    source.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    source.setDevicePixelRatio(2.0);
    source.setDotsPerMeterX(3781);
    source.setDotsPerMeterY(3779);
    source.setText(QStringLiteral("reference"), QStringLiteral("old area kernel"));
    const auto actual = makeMemoryPyramid(source);
    const pyramid_reference::ReferenceMemoryPyramid reference(source);
    const auto sizes = reference.levelSizes();
    QCOMPARE(actual->levelSizes(), sizes);
    for (int level = 1; level < sizes.size(); ++level) {
        const auto whole = actual->readRegion(level, QRect(QPoint{}, sizes[level]));
        const auto expected = reference.readRegion(level, QRect(QPoint{}, sizes[level]), nullptr);
        QCOMPARE(whole.size(), expected.size());
        QCOMPARE(whole.format(), expected.format());
        QCOMPARE(whole.colorSpace(), source.colorSpace());
        QCOMPARE(whole.devicePixelRatio(), 1.0);
        QCOMPARE(whole.dotsPerMeterX(), source.dotsPerMeterX());
        QCOMPARE(whole.dotsPerMeterY(), source.dotsPerMeterY());
        QCOMPARE(whole.text(QStringLiteral("reference")), source.text(QStringLiteral("reference")));
        QCOMPARE(whole.colorTable(), expected.colorTable());
        for (int y = 0; y < whole.height(); ++y)
            QCOMPARE(std::memcmp(whole.constScanLine(y), expected.constScanLine(y), size_t(whole.width() * whole.depth() / 8)), 0);
        for (int y = 0; y < sizes[level].height(); y += 7) for (int x = 0; x < sizes[level].width(); x += 11) {
            const QRect region(x, y, qMin(11, sizes[level].width() - x), qMin(7, sizes[level].height() - y));
            const auto tile = actual->readRegion(level, region);
            const auto expectedTile = reference.readRegion(level, region, nullptr);
            QCOMPARE(tile.size(), region.size());
            QCOMPARE(tile.format(), expectedTile.format());
            for (int row = 0; row < tile.height(); ++row) {
                const size_t bytes = size_t(tile.width() * tile.depth() / 8);
                QCOMPARE(std::memcmp(tile.constScanLine(row), expectedTile.constScanLine(row), bytes), 0);
                QCOMPARE(std::memcmp(tile.constScanLine(row), whole.constScanLine(y + row) + x * tile.depth() / 8, bytes), 0);
            }
        }
    }
}

void ImagePyramidTest::floatingPointExceptionalValuesMatchOriginal_data() {
    QTest::addColumn<int>("format");
    for (int format = QImage::Format_RGBX16FPx4; format <= QImage::Format_RGBA32FPx4_Premultiplied; ++format)
        QTest::newRow(qPrintable(QString::number(format))) << format;
}

void ImagePyramidTest::floatingPointExceptionalValuesMatchOriginal() {
    QFETCH(int, format);
    QImage source(7, 5, QImage::Format(format));
    auto set = [&](int x, int y, float r, float g, float b, float a) {
        if (source.depth() == 128) reinterpret_cast<QRgbaFloat32*>(source.scanLine(y))[x] = {r, g, b, a};
        else reinterpret_cast<QRgbaFloat16*>(source.scanLine(y))[x] = {qfloat16(r), qfloat16(g), qfloat16(b), qfloat16(a)};
    };
    for (int y = 0; y < source.height(); ++y) for (int x = 0; x < source.width(); ++x)
        set(x, y, -0.125f + x / 3.0f, 1.75f, 0.1234567f + y / 7.0f, x % 3 == 0 ? 0.0f : x / 7.0f);
    auto check = [&] {
        const auto actual = makeMemoryPyramid(source)->readRegion(1, QRect(0, 0, 4, 3));
        const auto expected = pyramid_reference::ReferenceMemoryPyramid(source).readRegion(1, QRect(0, 0, 4, 3), nullptr);
        QCOMPARE(actual.isNull(), expected.isNull());
        if (!expected.isNull()) for (int y = 0; y < actual.height(); ++y)
            QCOMPARE(std::memcmp(actual.constScanLine(y), expected.constScanLine(y), size_t(actual.width() * actual.depth() / 8)), 0);
    };
    check();
    for (float value : {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        set(2, 2, value, 0.5f, 0.25f, 1.0f);
        check();
    }
}

void ImagePyramidTest::cancellationRaceMaintainsResultContract() {
    QImage source(4097, 4099, QImage::Format_ARGB32);
    source.fill(Qt::green);
    const auto pyramid = makeMemoryPyramid(source);
    std::atomic_bool entered{false}, cancel{false};
    auto pending = std::async(std::launch::async, [&] {
        entered.store(true);
        return pyramid->readRegion(int(pyramid->levelSizes().size()) - 1, QRect(0, 0, 1, 1), &cancel);
    });
    while (!entered.load()) std::this_thread::yield();
    cancel.store(true);
    const auto result = pending.get();
    // The read may win the race on a machine that deschedules this thread.
    // A completed image must still be whole; cancellation may never leak a
    // partially accumulated result or poison a later independent request.
    if (!result.isNull()) {
        QCOMPARE(result.size(), QSize(1, 1));
        QCOMPARE(result.pixelColor(0, 0), QColor(Qt::green));
    }
    QVERIFY(!pyramid->readRegion(1, QRect(0, 0, 3, 3)).isNull());
}

void ImagePyramidTest::sourceLifetimeAndOriginalPrecision() {
    std::shared_ptr<const IImagePyramid> pyramid;
    QImage expected;
    {
        QImage source(35, 19, QImage::Format_RGBA64);
        source.fill(QColor::fromRgba64(1234, 34567, 65534, 30001));
        source.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        source.setDevicePixelRatio(2.0);
        source.setText(QStringLiteral("fixture"), QStringLiteral("original precision"));
        expected = source.copy(QRect(4, 3, 17, 9));
        expected.setDevicePixelRatio(1.0);
        pyramid = makeMemoryPyramid(source);
        source.fill(Qt::red); // COW must not mutate the provider's immutable source.
    }
    QVERIFY(pyramid);
    QCOMPARE(pyramid->levelSizes().first(), QSize(35, 19));
    QCOMPARE(pyramid->levelSizes().last(), QSize(1, 1));
    const auto region = pyramid->readRegion(0, QRect(4, 3, 17, 9));
    QCOMPARE(region, expected);
    QCOMPARE(region.colorSpace(), expected.colorSpace());
    QCOMPARE(region.devicePixelRatio(), 1.0);
    QCOMPARE(pyramidPreview(pyramid).devicePixelRatio(), 1.0);
    QCOMPARE(region.text(QStringLiteral("fixture")), QStringLiteral("original precision"));
    QVERIFY(!makeMemoryPyramid({}));
}

void ImagePyramidTest::regionsAreGlobalAndSeamFree() {
    QImage source(513, 257, QImage::Format_RGBA64);
    for (int y = 0; y < source.height(); ++y) {
        auto* row = reinterpret_cast<QRgba64*>(source.scanLine(y));
        for (int x = 0; x < source.width(); ++x)
            row[x] = qRgba64((x * 233 + y * 17) % 65536, (x * 79 + y * 231) % 65536,
                            (x * 197 + y * 131) % 65536, (x * 123 + y * 81) % 65536);
    }
    source.setColorSpace(QColorSpace(QColorSpace::SRgb));
    const auto pyramid = makeMemoryPyramid(source);
    const auto size = pyramid->levelSizes()[1];
    const auto whole = pyramid->readRegion(1, QRect(QPoint{}, size));
    QVERIFY(!whole.isNull());
    QImage stitched(size, whole.format()); stitched.fill(Qt::transparent);
    for (int y = 0; y < size.height(); y += 37) {
        for (int x = 0; x < size.width(); x += 63) {
            const QRect rectangle(x, y, qMin(63, size.width() - x), qMin(37, size.height() - y));
            const auto tile = pyramid->readRegion(1, rectangle);
            QCOMPARE(tile.size(), rectangle.size());
            for (int row = 0; row < tile.height(); ++row)
                std::memcpy(stitched.scanLine(y + row) + x * 8, tile.constScanLine(row), size_t(tile.width() * 8));
        }
    }
    stitched.setColorSpace(whole.colorSpace());
    QCOMPARE(stitched, whole);
}

void ImagePyramidTest::areaFilterPreservesAlphaAndSixteenBitValues() {
    QImage source(2, 2, QImage::Format_RGBA64);
    source.fill(QColor::fromRgba64(65535, 0, 0, 0));
    reinterpret_cast<QRgba64*>(source.scanLine(0))[0] = qRgba64(12345, 34567, 54321, 65535);
    const auto result = makeMemoryPyramid(source)->readRegion(1, QRect(0, 0, 1, 1));
    const auto value = reinterpret_cast<const QRgba64*>(result.constScanLine(0))[0];
    QCOMPARE(value.red(), quint16(12345)); QCOMPARE(value.green(), quint16(34567));
    QCOMPARE(value.blue(), quint16(54321)); QCOMPARE(value.alpha(), quint16(16384));
    QImage gray(2, 2, QImage::Format_Grayscale16);
    reinterpret_cast<quint16*>(gray.scanLine(0))[0] = 1000;
    reinterpret_cast<quint16*>(gray.scanLine(0))[1] = 1001;
    reinterpret_cast<quint16*>(gray.scanLine(1))[0] = 1002;
    reinterpret_cast<quint16*>(gray.scanLine(1))[1] = 1003;
    const auto grayResult = makeMemoryPyramid(gray)->readRegion(1, QRect(0, 0, 1, 1));
    QCOMPARE(grayResult.format(), QImage::Format_Grayscale16);
    QCOMPARE(reinterpret_cast<const quint16*>(grayResult.constScanLine(0))[0], quint16(1002));
}

void ImagePyramidTest::invalidRegionsAndCancellation() {
    QImage source(1025, 33, QImage::Format_ARGB32); source.fill(Qt::green);
    const auto pyramid = makeMemoryPyramid(source);
    for (const auto& rectangle : {QRect{}, QRect(-1, 0, 3, 3), QRect(0, 0, 513, 1), QRect(0, 0, 1, 513),
                                 QRect(1024, 0, 2, 1),
                                 QRect(QPoint(std::numeric_limits<int>::max(), 0), QPoint(std::numeric_limits<int>::max(), 0))})
        QVERIFY(pyramid->readRegion(0, rectangle).isNull());
    QVERIFY(pyramid->readRegion(-1, QRect(0, 0, 1, 1)).isNull());
    QVERIFY(pyramid->readRegion(99, QRect(0, 0, 1, 1)).isNull());
    std::atomic_bool cancel{true};
    QVERIFY(pyramid->readRegion(0, QRect(0, 0, 1, 1), &cancel).isNull());
    QVERIFY(pyramidPreview(pyramid, &cancel).isNull());
}

void ImagePyramidTest::floatingPointLevelsKeepSubSixteenBitPrecision() {
    QImage source(2, 2, QImage::Format_RGBA32FPx4);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
            reinterpret_cast<QRgbaFloat32*>(source.scanLine(y))[x] = {0.1234567f, 1.25f, 0.654321f, 1.0f};
    const auto result = makeMemoryPyramid(source)->readRegion(1, QRect(0, 0, 1, 1));
    QCOMPARE(result.format(), QImage::Format_RGBA32FPx4);
    const auto value = reinterpret_cast<const QRgbaFloat32*>(result.constScanLine(0))[0];
    QCOMPARE(value.red(), 0.1234567f); QCOMPARE(value.green(), 1.25f); QCOMPARE(value.blue(), 0.654321f);
}

void ImagePyramidTest::boundedPreviewChoosesDepthAwareLevel() {
    const auto provider = std::make_shared<SyntheticPyramid>();
    const auto deep = pyramidPreview(provider);
    QCOMPARE(deep.size(), QSize(1024, 768));
    QCOMPARE(deep.format(), QImage::Format_RGBA64);
    QCOMPARE(deep.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
    QVERIFY(deep.sizeInBytes() <= 16LL * 1024 * 1024);
    QCOMPARE(reinterpret_cast<const QRgba64*>(deep.constScanLine(700))[1000].red(), quint16(1234));
    provider->format = QImage::Format_ARGB32;
    const auto shallow = pyramidPreview(provider);
    QCOMPARE(shallow.size(), QSize(2048, 1536));
    QVERIFY(shallow.sizeInBytes() <= 16LL * 1024 * 1024);
}

void ImagePyramidTest::rejectsBrokenProviderAndNeverReturnsPartialPreview() {
    auto provider = std::make_shared<SyntheticPyramid>();
    provider->broken = true;
    QVERIFY(pyramidPreview(provider).isNull());
    provider->broken = false;
    std::atomic_bool cancel{false}; provider->stopAfterRead = &cancel;
    QVERIFY(pyramidPreview(provider, &cancel).isNull());
    provider->stopAfterRead = nullptr;
    provider->sizes = {{100, 100}, {101, 50}};
    QVERIFY(pyramidPreview(provider).isNull());
    provider->sizes = {{100000, 100000}};
    const int before = provider->reads.load();
    QVERIFY(pyramidPreview(provider).isNull());
    QCOMPARE(provider->reads.load(), before);
}

void ImagePyramidTest::concurrentReadsHaveIndependentBuffers() {
    QImage source(257, 129, QImage::Format_ARGB32); source.fill(QColor(23, 87, 149, 201));
    const auto provider = makeMemoryPyramid(source);
    auto first = std::async(std::launch::async, [provider] { return provider->readRegion(1, QRect(0, 0, 100, 50)); });
    auto second = std::async(std::launch::async, [provider] { return provider->readRegion(1, QRect(17, 11, 100, 50)); });
    auto a = first.get(); auto b = second.get();
    QCOMPARE(a, b); a.fill(Qt::red); QVERIFY(a != b);
}

void ImagePyramidTest::frameCacheChargesRetainedStorage() {
    QImage image(16, 16, QImage::Format_ARGB32); image.fill(Qt::blue);
    FrameEntry frame{image}; frame.pyramid = makeMemoryPyramid(image); frame.retainedBytes = 2 * 1024 * 1024;
    FrameCache cache(4 * 1024 * 1024, 1024 * 1024);
    cache.put(QStringLiteral("too-big"), frame); QVERIFY(!cache.contains(QStringLiteral("too-big")));
    cache.setBudget(4 * 1024 * 1024, 4 * 1024 * 1024);
    cache.put(QStringLiteral("fits"), frame); QVERIFY(cache.contains(QStringLiteral("fits")));
    QVERIFY(cache.usedBytes() >= frame.retainedBytes);
    QCOMPARE(cache.entry(QStringLiteral("fits")).pyramid, frame.pyramid);
    frame.retainedBytes = std::numeric_limits<qint64>::max();
    cache.put(QStringLiteral("overflow"), frame); QVERIFY(!cache.contains(QStringLiteral("overflow")));
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ImagePyramid, ImagePyramidTest)
#include "ImagePyramidTest.moc"
