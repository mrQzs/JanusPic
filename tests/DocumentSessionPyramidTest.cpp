#include "DocumentSession.h"
#include "janus/core/IImagePyramid.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QColorSpace>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <memory>

using namespace janus;

namespace {
struct Counters {
    std::atomic_int fullReads{0}, regionReads{0}, cancelledReads{0}, opens{0};
    std::atomic_bool blockSlow{false};
    std::atomic_bool failPageZero{false};
};
class StubPyramid final : public core::IImagePyramid {
public:
    StubPyramid(std::shared_ptr<Counters> counters, int page, bool slow, bool shallow, bool small)
        : m_counters(std::move(counters)), m_page(page), m_slow(slow), m_shallow(shallow), m_small(small) {}
    QList<QSize> levelSizes() const override {
        if (m_small) return {{512, 256}, {256, 128}};
        return m_page == 0 ? QList<QSize>{{20000, 12000}, {1000, 600}, {500, 300}}
                           : QList<QSize>{{40000, 10000}, {1000, 250}, {500, 125}};
    }
    QImage readRegion(int level, const QRect& rectangle, const std::atomic_bool* cancel) const override {
        ++m_counters->regionReads;
        while (m_slow && m_counters->blockSlow.load()) {
            if (cancel && cancel->load()) { ++m_counters->cancelledReads; return {}; }
            QThread::msleep(1);
        }
        if (cancel && cancel->load()) { ++m_counters->cancelledReads; return {}; }
        if (m_page == 0 && m_counters->failPageZero.load()) return {};
        const auto sizes = levelSizes();
        if (level < 0 || level >= sizes.size() || rectangle.width() > 512 || rectangle.height() > 512
            || !QRect(QPoint{}, sizes[level]).contains(rectangle)) return {};
        QImage tile(rectangle.size(), m_shallow ? QImage::Format_ARGB32 : QImage::Format_RGBA64);
        tile.fill(QColor::fromRgba64(m_page ? 34567 : 12345, 23456, 45678, 54321));
        tile.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        return tile;
    }
private:
    std::shared_ptr<Counters> m_counters;
    int m_page;
    bool m_slow, m_shallow, m_small;
};
class StubStream final : public core::IImageStream, public core::ITiledImageStream {
public:
    StubStream(std::shared_ptr<Counters> counters, QString path) : m_counters(std::move(counters)), m_path(std::move(path)) {}
    QSize size() const noexcept override { return m_path.contains("small") ? QSize(512, 256) : QSize(20000, 12000); }
    int frameCount() const noexcept override { return 2; }
    QImage readFrame(int) override {
        ++m_counters->fullReads;
        QImage image(m_path.contains("small") ? QSize(512, 256) : QSize(8, 8), QImage::Format_ARGB32);
        image.fill(Qt::green); return image;
    }
    std::shared_ptr<const core::IImagePyramid> pyramid(int page) const override {
        if (m_path.contains("broken") || page < 0 || page > 1) return {};
        return std::make_shared<StubPyramid>(m_counters, page, m_path.contains("slow"),
                                              m_path.contains("shallow"), m_path.contains("small"));
    }
private:
    std::shared_ptr<Counters> m_counters;
    QString m_path;
};
class StubRegistry final : public core::IImageSourceRegistry {
public:
    std::shared_ptr<Counters> counters = std::make_shared<Counters>();
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString& path) override {
        ++counters->opens;
        return std::make_unique<StubStream>(counters, path);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {QStringLiteral("pyramid-stub")}; }
};
}

class DocumentSessionPyramidTest : public QObject {
    Q_OBJECT
private slots:
    void largeImageUsesOnlyRegionsAndKeepsFullDecodeGuard();
    void pageAndCacheCommitPyramidTogether();
    void failedReturnToPageZeroKeepsCommittedPageAndProvider();
    void cacheRejectionDoesNotLoseCurrentProvider();
    void nativeSmallImageKeepsExistingFullPath();
    void colorAndPrecisionPolicyMatchesPreview_data();
    void colorAndPrecisionPolicyMatchesPreview();
    void navigationCancelsPreviewAndDropsOldResult();
    void navigationCancelsPrefetchPromotedToCurrent();
    void closeAndDestructionCancelPreview();
    void invalidationRevokesPreviouslyReturnedProvider();
    void changedFileRejectsLaterRegions();
    void failedOpenClearsPreviousProvider();
    void forceFullSuccessClearsProvider();
};

void DocumentSessionPyramidTest::largeImageUsesOnlyRegionsAndKeepsFullDecodeGuard() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    QVERIFY(dynamic_cast<core::IPyramidDocumentSession*>(&session));
    QVERIFY(session.open(QStringLiteral("large")));
    QTRY_VERIFY(session.currentPyramid());
    QCOMPARE(session.currentImage().size(), QSize(1000, 600));
    QVERIFY(session.currentImage().sizeInBytes() <= 16LL * 1024 * 1024);
    QVERIFY(session.currentIsDownscaled()); QCOMPARE(registry.counters->fullReads.load(), 0);
    const auto previous = session.currentPyramid(); const auto image = session.currentImage();
    QVERIFY(session.decodeCurrentFullSync().isNull());
    QCOMPARE(session.currentPyramid(), previous); QCOMPARE(session.currentImage(), image);
    const auto finished = session.statsForTest().decodeFinished;
    session.requestFullResolution();
    QTRY_VERIFY(session.statsForTest().decodeFinished > finished);
    QCoreApplication::processEvents();
    QCOMPARE(session.currentPyramid(), previous); QCOMPARE(session.currentImage(), image);
    QCOMPARE(registry.counters->fullReads.load(), 0);
}

void DocumentSessionPyramidTest::pageAndCacheCommitPyramidTogether() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    session.prefetch({QStringLiteral("pages")});
    QTRY_VERIFY(session.cacheUsedBytes() > 0);
    const int opened = registry.counters->opens.load();
    QVERIFY(session.open(QStringLiteral("pages")));
    QVERIFY(session.currentPyramid()); QCOMPARE(registry.counters->opens.load(), opened);
    const auto first = session.currentPyramid();
    QCOMPARE(first->levelSizes().first(), QSize(20000, 12000));
    session.setCurrentPage(1);
    QTRY_COMPARE(session.currentPage(), 1);
    const auto second = session.currentPyramid(); QVERIFY(second != first);
    QCOMPARE(second->levelSizes().first(), QSize(40000, 10000));
    QCOMPARE(session.currentImage().size(), QSize(1000, 250));
    QVERIFY(session.decodeCurrentFullSync().isNull());
    QCOMPARE(registry.counters->fullReads.load(), 0);
    session.setCurrentPage(0);
    QCOMPARE(session.currentPyramid(), first); QCOMPARE(session.currentPage(), 0);
    session.close(); QVERIFY(!session.currentPyramid()); QVERIFY(session.currentImage().isNull());
    QVERIFY(session.open(QStringLiteral("pages"))); QCOMPARE(session.currentPyramid(), first);
}

void DocumentSessionPyramidTest::cacheRejectionDoesNotLoseCurrentProvider() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    session.setCacheBudget(1024, 1024);
    QVERIFY(session.open(QStringLiteral("uncached")));
    QTRY_VERIFY(session.currentPyramid());
    QCOMPARE(session.cacheUsedBytes(), qint64(0));
    QVERIFY(session.currentIsDownscaled());
    const auto provider = session.currentPyramid();
    QVERIFY(session.decodeCurrentFullSync().isNull());
    QCOMPARE(session.currentPyramid(), provider);
    QVERIFY(!provider->readRegion(0, QRect(9, 17, 64, 64)).isNull());
}

void DocumentSessionPyramidTest::failedReturnToPageZeroKeepsCommittedPageAndProvider() {
    StubRegistry registry;
    QVariantMap failure;
    plugin::EventBus bus;
    bus.subscribe(QString::fromUtf8(core::topics::kDocumentError), [&](const QVariantMap& payload) { failure = payload; });
    core::DocumentSession session(&registry, &bus, nullptr);
    QVERIFY(session.open(QStringLiteral("pages"))); QTRY_VERIFY(session.currentPyramid());
    session.setCurrentPage(1); QTRY_COMPARE(session.currentPage(), 1);
    const auto image = session.currentImage(); const auto provider = session.currentPyramid();
    // Evict page zero without invalidating the immutable displayed page.
    session.setCacheBudget(1024, 1024);
    registry.counters->failPageZero.store(true);
    session.setCurrentPage(0);
    QTRY_VERIFY(failure.contains(QStringLiteral("page")));
    QCOMPARE(failure.value(QStringLiteral("page")).toInt(), 0);
    QCOMPARE(session.currentPage(), 1); QCOMPARE(session.currentImage(), image);
    QCOMPARE(session.currentPyramid(), provider); QVERIFY(session.currentIsDownscaled());
    QCOMPARE(session.failCacheSizeForTest(), 0);
    QVERIFY(!provider->readRegion(0, QRect(0, 0, 16, 16)).isNull());
}

void DocumentSessionPyramidTest::nativeSmallImageKeepsExistingFullPath() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    QVERIFY(session.open(QStringLiteral("small")));
    QTRY_VERIFY(!session.currentImage().isNull());
    QVERIFY(!session.currentPyramid()); QVERIFY(!session.currentIsDownscaled());
    QCOMPARE(session.currentImage().size(), QSize(512, 256));
    QCOMPARE(registry.counters->fullReads.load(), 1); QCOMPARE(registry.counters->regionReads.load(), 0);
}

void DocumentSessionPyramidTest::colorAndPrecisionPolicyMatchesPreview_data() {
    QTest::addColumn<bool>("precision");
    QTest::newRow("retain-sixteen-bit") << true;
    QTest::newRow("eight-bit-escape-hatch") << false;
}
void DocumentSessionPyramidTest::colorAndPrecisionPolicyMatchesPreview() {
    QFETCH(bool, precision);
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr, precision);
    QVERIFY(session.open(QStringLiteral("color")));
    QTRY_VERIFY(session.currentPyramid());
    const auto preview = session.currentImage();
    const auto tile = session.currentPyramid()->readRegion(0, QRect(17, 23, 11, 13));
    QCOMPARE(preview.colorSpace(), QColorSpace(QColorSpace::SRgb));
    QCOMPARE(tile.colorSpace(), preview.colorSpace());
    QCOMPARE(tile.format(), precision ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
    QCOMPARE(tile.pixelColor(5, 5).rgba64(), preview.pixelColor(5, 5).rgba64());
    QImage expected(1, 1, QImage::Format_RGBA64); expected.fill(QColor::fromRgba64(12345, 23456, 45678, 54321));
    expected.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    if (!precision) expected = expected.convertToFormat(QImage::Format_ARGB32);
    expected.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    QCOMPARE(tile.pixelColor(5, 5).rgba64(), expected.pixelColor(0, 0).rgba64());
}

void DocumentSessionPyramidTest::navigationCancelsPreviewAndDropsOldResult() {
    StubRegistry registry; registry.counters->blockSlow.store(true);
    core::DocumentSession session(&registry, nullptr, nullptr);
    session.setDecodeThreads(1);
    QVERIFY(session.open(QStringLiteral("slow")));
    QTRY_VERIFY(registry.counters->regionReads.load() > 0);
    QVERIFY(session.open(QStringLiteral("new")));
    QTRY_VERIFY(session.currentPyramid());
    QCOMPARE(session.currentPath(), QStringLiteral("new"));
    QVERIFY(registry.counters->cancelledReads.load() > 0);
    const auto newProvider = session.currentPyramid();
    registry.counters->blockSlow.store(false);
    QTest::qWait(30);
    QCOMPARE(session.currentPyramid(), newProvider);
    QCOMPARE(session.failCacheSizeForTest(), 0);
}

void DocumentSessionPyramidTest::closeAndDestructionCancelPreview() {
    StubRegistry registry; registry.counters->blockSlow.store(true);
    auto session = std::make_unique<core::DocumentSession>(&registry, nullptr, nullptr);
    QVERIFY(session->open(QStringLiteral("slow")));
    QTRY_VERIFY(registry.counters->regionReads.load() > 0);
    session->close();
    QTRY_VERIFY(registry.counters->cancelledReads.load() > 0);
    QVERIFY(!session->currentPyramid()); QVERIFY(session->currentImage().isNull());
    const int reads = registry.counters->regionReads.load();
    QVERIFY(session->open(QStringLiteral("slow-again")));
    QTRY_VERIFY(registry.counters->regionReads.load() > reads);
    QElapsedTimer timer; timer.start(); session.reset();
    QVERIFY(timer.elapsed() < 2000);
    QVERIFY(registry.counters->cancelledReads.load() >= 2);
}

void DocumentSessionPyramidTest::navigationCancelsPrefetchPromotedToCurrent() {
    StubRegistry registry; registry.counters->blockSlow.store(true);
    core::DocumentSession session(&registry, nullptr, nullptr);
    session.setDecodeThreads(1);
    session.prefetch({QStringLiteral("slow-prefetch")});
    QTRY_VERIFY(registry.counters->regionReads.load() > 0);
    QCOMPARE(registry.counters->opens.load(), 1);
    QVERIFY(session.open(QStringLiteral("slow-prefetch")));
    QCOMPARE(registry.counters->opens.load(), 1); // Reuses, rather than duplicates, the prefetch.
    QVERIFY(session.open(QStringLiteral("next")));
    QTRY_VERIFY(session.currentPyramid());
    QCOMPARE(session.currentPath(), QStringLiteral("next"));
    QVERIFY(registry.counters->cancelledReads.load() > 0);
    QCOMPARE(registry.counters->opens.load(), 2);
    QCOMPARE(session.failCacheSizeForTest(), 0);
}

void DocumentSessionPyramidTest::invalidationRevokesPreviouslyReturnedProvider() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    QVERIFY(session.open(QStringLiteral("invalidate")));
    QTRY_VERIFY(session.currentPyramid());
    const auto provider = session.currentPyramid();
    QVERIFY(!provider->readRegion(0, QRect(0, 0, 16, 16)).isNull());
    session.invalidate(QStringLiteral("invalidate"));
    QVERIFY(provider->readRegion(0, QRect(0, 0, 16, 16)).isNull());
    session.close(); QVERIFY(session.open(QStringLiteral("invalidate")));
    QTRY_VERIFY(session.currentPyramid());
    QVERIFY(session.currentPyramid() != provider);
}

void DocumentSessionPyramidTest::changedFileRejectsLaterRegions() {
    QTemporaryDir temporary; QVERIFY(temporary.isValid());
    const QString path = temporary.filePath(QStringLiteral("source.tif"));
    QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write("old"), qint64(3)); file.close();
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    QVERIFY(session.open(path)); QTRY_VERIFY(session.currentPyramid());
    const auto provider = session.currentPyramid();
    QVERIFY(!provider->readRegion(0, QRect(0, 0, 16, 16)).isNull());
    QVERIFY(file.open(QIODevice::WriteOnly)); QCOMPARE(file.write("new-content"), qint64(11)); file.close();
    QVERIFY(provider->readRegion(0, QRect(0, 0, 16, 16)).isNull());
}

void DocumentSessionPyramidTest::failedOpenClearsPreviousProvider() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    QVERIFY(session.open(QStringLiteral("good"))); QTRY_VERIFY(session.currentPyramid());
    QVERIFY(session.open(QStringLiteral("broken")));
    QVERIFY(!session.currentPyramid());
    QTRY_COMPARE(session.failCacheSizeForTest(), 1);
    QVERIFY(session.currentImage().isNull()); QVERIFY(!session.currentPyramid());
    QCOMPARE(registry.counters->fullReads.load(), 0);
}

void DocumentSessionPyramidTest::forceFullSuccessClearsProvider() {
    StubRegistry registry;
    core::DocumentSession session(&registry, nullptr, nullptr);
    session.setViewportHint(QSize(32, 16));
    QVERIFY(session.open(QStringLiteral("small"))); QTRY_VERIFY(session.currentPyramid());
    // The most detailed bounded level is already full resolution here. The
    // explicit synchronous full path still replaces the provider with pixels.
    const auto image = session.decodeCurrentFullSync();
    QCOMPARE(image.size(), QSize(512, 256)); QVERIFY(!session.currentPyramid());
    QVERIFY(!session.currentIsDownscaled()); QCOMPARE(registry.counters->fullReads.load(), 1);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(DocumentSessionPyramid, DocumentSessionPyramidTest)
#include "DocumentSessionPyramidTest.moc"
