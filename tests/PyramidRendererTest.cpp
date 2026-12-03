#include "PyramidRenderer.h"
#include <QColorSpace>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QSignalSpy>
#include <QThread>
#include <QtTest>
#include <limits>

using janus::ui::PyramidRenderer;
namespace {
class Provider final : public janus::core::IImagePyramid {
public:
    QList<QSize> sizes{{1600, 1100}, {533, 367}, {180, 120}};
    mutable std::atomic_int active{0}, maximum{0}, calls{0}, cancelled{0}, fullReads{0};
    std::atomic_bool hold{false}, fail{false};
    mutable QMutex mutex;
    mutable QList<QPair<int, QRect>> reads;
    QList<QSize> levelSizes() const override { return sizes; }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        ++calls;
        if (level == 0 && region == QRect(QPoint(), sizes.first())) ++fullReads;
        const int count = ++active;
        int old = maximum.load();
        while (count > old && !maximum.compare_exchange_weak(old, count)) {}
        { QMutexLocker lock(&mutex); reads.append(qMakePair(level, region)); }
        while (hold.load() && !(cancel && cancel->load())) QThread::msleep(1);
        --active;
        if (cancel && cancel->load()) { ++cancelled; return {}; }
        if (fail.load()) return {};
        QImage result(region.size(), QImage::Format_RGBA64);
        result.setColorSpace(QColorSpace::SRgb);
        result.fill(QColor::fromRgba64(51401, quint16(2000 + level), 3000, 32768));
        return result;
    }
};
QImage paint(PyramidRenderer& renderer, const QRectF& visible, qreal zoom = 1.0) {
    QImage result(700, 500, QImage::Format_ARGB32_Premultiplied);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.scale(zoom, zoom);
    painter.translate(-visible.topLeft());
    renderer.paint(&painter, visible, zoom);
    return result;
}
}

class PyramidRendererTest : public QObject {
    Q_OBJECT
private slots:
    void emptyAndNonfiniteViewportsDoNotReadOrPaint() {
        auto provider = std::make_shared<Provider>();
        PyramidRenderer renderer;
        renderer.setSource(provider);
        const qreal inf = std::numeric_limits<qreal>::infinity();
        const qreal nan = std::numeric_limits<qreal>::quiet_NaN();
        const qreal huge = std::numeric_limits<qreal>::max();
        const QList<QRectF> invalid{{}, {0, 0, 0, 10}, {-100, -100, 1, 1},
            {nan, 0, 10, 10}, {0, inf, 10, 10}, {0, 0, inf, 10},
            {0, 0, 10, nan}, {huge, 0, huge, 10}, {0, huge, 10, huge}};
        const QImage blank(32, 32, QImage::Format_ARGB32_Premultiplied);
        for (const QRectF& viewport : invalid) {
            renderer.requestViewport(viewport, 1.0);
            QVERIFY(renderer.visibleTiles().isEmpty());
            QImage painted = blank;
            painted.fill(Qt::transparent);
            {
                QPainter painter(&painted);
                renderer.paint(&painter, viewport, 1.0);
            }
            QCOMPARE(painted.pixelColor(16, 16).alpha(), 0);
            QCOMPARE(renderer.inFlight(), 0);
            QCOMPARE(provider->calls.load(), 0);
        }
    }
    void sourceChangesPublishOnlyFinalState() {
        PyramidRenderer renderer;
        QSignalSpy changed(&renderer, &PyramidRenderer::sourceChanged);
        QList<QSize> observedSizes;
        connect(&renderer, &PyramidRenderer::sourceChanged, &renderer,
            [&](quint64 generation) {
                QCOMPARE(generation, renderer.generation());
                observedSizes.append(renderer.sourceSize());
            });
        auto valid = std::make_shared<Provider>();
        renderer.setSource(valid);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(observedSizes.last(), valid->sizes.first());
        renderer.requestViewport(QRectF(-100, -100, 10, 10), 1.0);
        QCOMPARE(changed.size(), 1);
        auto invalid = std::make_shared<Provider>();
        invalid->sizes = {{20, 10}, {30, 10}};
        renderer.setSource(invalid);
        QCOMPARE(changed.size(), 2);
        QVERIFY(observedSizes.last().isEmpty());
        renderer.clear();
        QCOMPARE(changed.size(), 3);
        QVERIFY(observedSizes.last().isEmpty());
        renderer.setSource({});
        QCOMPARE(changed.size(), 4);
        QVERIFY(observedSizes.last().isEmpty());
        for (int i = 1; i < changed.size(); ++i)
            QVERIFY(changed[i][0].toULongLong() > changed[i - 1][0].toULongLong());
    }
    void viewportRequestsScheduleLargeSourceWithoutPainter() {
        auto provider = std::make_shared<Provider>();
        provider->sizes = {{48000, 32000}, {4000, 2667}, {800, 533}};
        provider->hold = true;
        PyramidRenderer renderer;
        renderer.setSource(provider);
        const quint64 generation = renderer.generation();
        const QRect viewport(23000, 15000, 1200, 900);
        renderer.requestViewport(viewport, 1.0);
        QTRY_COMPARE(provider->active.load(), 3);
        const auto tiles = renderer.visibleTiles();
        QVERIFY(tiles.size() > 3);
        QCOMPARE(renderer.cacheCount(), 0);
        qint64 previousDistance = -1;
        for (const auto& tile : tiles) {
            QCOMPARE(tile.key.level, 0);
            QVERIFY(tile.coreRect.width() <= 256 && tile.coreRect.height() <= 256);
            QVERIFY(tile.sampleRect.width() <= 258 && tile.sampleRect.height() <= 258);
            QVERIFY(tile.sampleRect.contains(tile.coreRect));
            QCOMPARE(tile.sourceRect, QRectF(tile.coreRect));
            QCOMPARE(tile.sampleSourceRect, QRectF(tile.sampleRect));
            const qint64 dx = qint64(tile.key.x) * 256 + 128 - viewport.center().x();
            const qint64 dy = qint64(tile.key.y) * 256 + 128 - viewport.center().y();
            const qint64 distance = dx * dx + dy * dy;
            QVERIFY(distance >= previousDistance);
            previousDistance = distance;
            QVERIFY(renderer.cachedDisplayTile(generation, tile.key).isNull());
        }
        provider->hold = false;
        QTRY_COMPARE(renderer.inFlight(), 0);
        QCOMPARE(renderer.generation(), generation);
        QVERIFY(provider->maximum.load() <= 3);
        QCOMPARE(provider->fullReads.load(), 0);
        QVERIFY(renderer.cacheBytes() <= 96ll * 1024 * 1024);
        const auto& first = tiles.first();
        const QImage display = renderer.cachedDisplayTile(generation, first.key);
        QVERIFY(!display.isNull());
        QCOMPARE(display.size(), first.sampleRect.size());
        QCOMPARE(display.format(), QImage::Format_ARGB32_Premultiplied);
        QCOMPARE(display.colorSpace(), QColorSpace(QColorSpace::SRgb));
        QCOMPARE(display.constBits(), renderer.cachedDisplayTile(generation, first.key).constBits());
        QCOMPARE(renderer.cachedRegion(QRect(first.coreRect.topLeft(), QSize(1, 1)))
                     .pixelColor(0, 0).rgba64().red(), quint16(51401));
        const int calls = provider->calls;
        renderer.requestViewport(viewport, 1.0);
        QCoreApplication::processEvents();
        QCOMPARE(provider->calls.load(), calls);
        QMutexLocker lock(&provider->mutex);
        for (const auto& read : provider->reads) {
            QVERIFY(read.second.width() <= 258 && read.second.height() <= 258);
            QVERIFY(QRect(QPoint(), provider->sizes[read.first]).contains(read.second));
        }
    }
    void visibleMetadataUsesActualLevelRatiosAndClippedHalo() {
        auto provider = std::make_shared<Provider>();
        PyramidRenderer renderer;
        renderer.setSource(provider);
        renderer.requestViewport(QRectF(0, 0, 1600, 1100), 0.3);
        const auto tiles = renderer.visibleTiles();
        QCOMPARE(tiles.size(), 6);
        bool foundEdge = false, foundInterior = false;
        const qreal rx = 533.0 / 1600, ry = 367.0 / 1100;
        for (const auto& tile : tiles) {
            QCOMPARE(tile.key.level, 1);
            QCOMPARE(tile.sourceRect, QRectF(tile.coreRect.x() / rx, tile.coreRect.y() / ry,
                                             tile.coreRect.width() / rx, tile.coreRect.height() / ry));
            QCOMPARE(tile.sampleSourceRect, QRectF(tile.sampleRect.x() / rx, tile.sampleRect.y() / ry,
                tile.sampleRect.width() / rx, tile.sampleRect.height() / ry));
            if (tile.key.x == 2 && tile.key.y == 1) {
                foundEdge = true;
                QCOMPARE(tile.coreRect, QRect(512, 256, 21, 111));
                QCOMPARE(tile.sampleRect, QRect(511, 255, 22, 112));
                QVERIFY(qAbs(tile.sourceRect.right() - 1600) < 0.000001);
                QVERIFY(qAbs(tile.sourceRect.bottom() - 1100) < 0.000001);
            }
            if (tile.key.x == 1 && tile.key.y == 0) {
                foundInterior = true;
                QCOMPARE(tile.sampleRect, QRect(255, 0, 258, 257));
            }
        }
        QVERIFY(foundEdge && foundInterior);
        QTRY_COMPARE(renderer.inFlight(), 0);
    }
    void viewportGenerationRejectsOldDisplayKeys() {
        auto old = std::make_shared<Provider>();
        old->hold = true;
        PyramidRenderer renderer;
        renderer.setSource(old);
        const quint64 oldGeneration = renderer.generation();
        renderer.requestViewport(QRectF(0, 0, 650, 400), 1.0);
        QTRY_COMPARE(old->active.load(), 3);
        auto fresh = std::make_shared<Provider>();
        fresh->sizes = {{40, 30}};
        renderer.setSource(fresh);
        QVERIFY(renderer.generation() > oldGeneration);
        QVERIFY(renderer.visibleTiles().isEmpty());
        const quint64 currentGeneration = renderer.generation();
        renderer.requestViewport(QRectF(0, 0, 40, 30), 1.0);
        const PyramidRenderer::TileKey key{0, 0, 0};
        QTRY_VERIFY(!renderer.cachedDisplayTile(currentGeneration, key).isNull());
        QVERIFY(renderer.cachedDisplayTile(oldGeneration, key).isNull());
        QVERIFY(renderer.cachedDisplayTile(currentGeneration, {0, 1, 0}).isNull());
        QVERIFY(old->cancelled.load() > 0);
        QCOMPARE(renderer.generation(), currentGeneration);
        renderer.clear();
        QVERIFY(renderer.generation() > currentGeneration);
        QVERIFY(renderer.visibleTiles().isEmpty());
        QVERIFY(renderer.cachedDisplayTile(currentGeneration, key).isNull());
    }
    void sparseViewportDoesNotEnumerateSourceButKeepsPrecisionInterests() {
        auto provider = std::make_shared<Provider>();
        provider->sizes = {{48000, 32000}, {1, 1}};
        PyramidRenderer renderer;
        renderer.setSource(provider);
        renderer.requestViewport(QRectF(0, 0, 48000, 32000), 0.01);
        QVERIFY(renderer.visibleTiles().isEmpty());
        QCOMPARE(renderer.inFlight(), 0);
        QCOMPARE(provider->calls.load(), 0);
        renderer.requestRegion(QRect(10, 10, 1, 1), 2);
        QTRY_VERIFY(!renderer.cachedRegion(QRect(10, 10, 1, 1)).isNull());
        QCOMPARE(provider->calls.load(), 1);
        QCOMPARE(provider->fullReads.load(), 0);
        renderer.requestViewport(QRectF(-500, -500, 20, 20), 1.0);
        QVERIFY(renderer.visibleTiles().isEmpty());
    }
    void viewportSmallBudgetDoesNotRefetchEvictedTiles() {
        auto provider = std::make_shared<Provider>();
        PyramidRenderer renderer;
        renderer.setCacheBudget(2ll * 1024 * 1024);
        renderer.setSource(provider);
        const QRectF viewport(0, 0, 1400, 1000);
        renderer.requestViewport(viewport, 1.0);
        QTRY_COMPARE(renderer.inFlight(), 0);
        QVERIFY(renderer.cacheBytes() <= 2ll * 1024 * 1024);
        const auto tiles = renderer.visibleTiles();
        QVERIFY(renderer.cacheCount() < tiles.size());
        const int calls = provider->calls;
        for (int i = 0; i < 3; ++i) {
            for (const auto& tile : tiles)
                renderer.cachedDisplayTile(renderer.generation(), tile.key);
            renderer.requestViewport(viewport, 1.0);
            QCoreApplication::processEvents();
        }
        QCOMPARE(provider->calls.load(), calls);
        renderer.requestRegion(QRect(10, 10, 1, 1), 2);
        QTRY_VERIFY(!renderer.cachedRegion(QRect(10, 10, 1, 1)).isNull());
    }
    void levelsUseActualRatiosAndPhysicalPixels() {
        const QList<QSize> sizes{{1600, 1100}, {533, 367}, {180, 120}};
        QCOMPARE(PyramidRenderer::chooseLevel(sizes, 0.3), 1);
        QCOMPARE(PyramidRenderer::chooseLevel(sizes, 0.1), 2);
        QCOMPARE(PyramidRenderer::chooseLevel(sizes, 0.2 * 2), 0); // DPR 2
        QCOMPARE(PyramidRenderer::chooseLevel(sizes, 1.0), 0);
        QCOMPARE(PyramidRenderer::chooseLevel({}, 1.0), -1);
    }
    void boundsConcurrencyAndOriginalPrecision() {
        auto provider = std::make_shared<Provider>();
        provider->hold = true;
        PyramidRenderer renderer;
        renderer.setSource(provider);
        paint(renderer, QRectF(0, 0, 1100, 1000));
        QTRY_COMPARE(provider->active.load(), 3);
        QCOMPARE(renderer.inFlight(), 3);
        provider->hold = false;
        QTRY_COMPARE(renderer.inFlight(), 0);
        QVERIFY(provider->maximum.load() <= 3);
        renderer.requestRegion(QRect(255, 255, 4, 4));
        QTRY_VERIFY(!renderer.cachedRegion(QRect(255, 255, 4, 4)).isNull());
        const QImage patch = renderer.cachedRegion(QRect(255, 255, 4, 4));
        QCOMPARE(patch.format(), QImage::Format_RGBA64);
        QCOMPARE(patch.pixelColor(3, 3).rgba64().red(), quint16(51401));
        QCOMPARE(patch.colorSpace(), QColorSpace(QColorSpace::SRgb));
        QMutexLocker lock(&provider->mutex);
        QVERIFY(!provider->reads.isEmpty());
        for (const auto& read : provider->reads) {
            QVERIFY(read.second.width() <= 258);
            QVERIFY(read.second.height() <= 258);
            QVERIFY(QRect(QPoint(), provider->sizes[read.first]).contains(read.second));
        }
    }
    void alphaAndTileEdgesDoNotDoubleComposite() {
        auto provider = std::make_shared<Provider>();
        PyramidRenderer renderer;
        QImage proxy(80, 55, QImage::Format_ARGB32_Premultiplied);
        proxy.fill(QColor(255, 0, 0, 128));
        renderer.setSource(provider, proxy);
        paint(renderer, QRectF(0, 0, 650, 400), 0.91);
        QTRY_COMPARE(renderer.inFlight(), 0);
        const QImage result = paint(renderer, QRectF(0, 0, 650, 400), 0.91);
        for (int x = 229; x < 238; ++x) {
            const auto color = result.pixelColor(x, 120);
            QVERIFY2(qAbs(color.alpha() - 128) <= 1, qPrintable(QString::number(color.alpha())));
            QVERIFY(qAbs(color.red() - 200) <= 2);
        }
    }
    void cacheBudgetDoesNotRefetchEvictedTilesForever() {
        auto provider = std::make_shared<Provider>();
        PyramidRenderer renderer;
        renderer.setCacheBudget(2ll * 1024 * 1024);
        renderer.setSource(provider);
        paint(renderer, QRectF(0, 0, 1400, 1000));
        QTRY_COMPARE(renderer.inFlight(), 0);
        QVERIFY(renderer.cacheBytes() <= 2ll * 1024 * 1024);
        const int completed = provider->calls;
        paint(renderer, QRectF(0, 0, 1400, 1000));
        QCoreApplication::processEvents();
        QCOMPARE(provider->calls.load(), completed);
        renderer.requestRegion(QRect(10, 10, 1, 1), 2);
        QTRY_VERIFY(!renderer.cachedRegion(QRect(10, 10, 1, 1)).isNull());
    }
    void replacementCancelsAndDiscardsOldReplies() {
        auto old = std::make_shared<Provider>(); old->hold = true;
        PyramidRenderer renderer;
        renderer.setSource(old);
        paint(renderer, QRectF(0, 0, 650, 400));
        QTRY_COMPARE(old->active.load(), 3);
        auto fresh = std::make_shared<Provider>();
        fresh->sizes = {{40, 30}};
        renderer.setSource(fresh);
        renderer.requestRegion(QRect(0, 0, 40, 30));
        QTRY_VERIFY(!renderer.cachedRegion(QRect(0, 0, 40, 30)).isNull());
        QCOMPARE(renderer.sourceSize(), QSize(40, 30));
        QVERIFY(old->cancelled.load() > 0);
        QCOMPARE(renderer.cacheCount(), 1);
        renderer.clear();
        QCOMPARE(renderer.cacheBytes(), 0);
        QVERIFY(renderer.sourceSize().isEmpty());
    }
    void errorsAreNotRetriedOnEveryRepaintAndDestroyDrains() {
        auto provider = std::make_shared<Provider>(); provider->fail = true;
        {
            PyramidRenderer renderer;
            renderer.setSource(provider);
            renderer.requestRegion(QRect(1, 1, 1, 1));
            QTRY_COMPARE(renderer.inFlight(), 0);
            QCOMPARE(provider->calls.load(), 1);
            renderer.requestRegion(QRect(1, 1, 1, 1));
            QCOMPARE(provider->calls.load(), 1);
        }
        provider->fail = false; provider->hold = true;
        {
            PyramidRenderer renderer;
            renderer.setSource(provider);
            renderer.requestRegion(QRect(1, 1, 1, 1));
            QTRY_COMPARE(provider->active.load(), 1);
        }
        QCOMPARE(provider->active.load(), 0);
        QVERIFY(provider->cancelled.load() > 0);
    }
    void gpuResidencyAndReadbackHaveExplicitCpuFallback() {
        PyramidRenderer renderer;
        QCOMPARE(renderer.gpuResidencyState(), PyramidRenderer::GpuResidencyState::Unavailable);
        const auto noSource = renderer.requestReadback(QRect(0, 0, 4, 4));
        QCOMPARE(noSource.source, PyramidRenderer::ReadbackSource::None);
        QVERIFY(!noSource.succeeded());
        QVERIFY(noSource.error.contains(QStringLiteral("source"), Qt::CaseInsensitive));

        auto provider = std::make_shared<Provider>();
        renderer.setSource(provider);
        QCOMPARE(renderer.gpuResidencyState(), PyramidRenderer::GpuResidencyState::CpuFallback);
        const QRect region(10, 11, 4, 4);
        const auto incomplete = renderer.requestReadback(region);
        QCOMPARE(incomplete.source, PyramidRenderer::ReadbackSource::None);
        QVERIFY(!incomplete.succeeded());
        QVERIFY(incomplete.error.contains(QStringLiteral("CPU")));

        renderer.requestRegion(region, 2);
        QTRY_VERIFY(!renderer.cachedRegion(region).isNull());
        const auto fallback = renderer.requestReadback(region);
        QCOMPARE(fallback.source, PyramidRenderer::ReadbackSource::CpuFallback);
        QVERIFY(fallback.succeeded());
        QCOMPARE(fallback.image.size(), region.size());
        QCOMPARE(fallback.image.pixelColor(0, 0).rgba64().red(), quint16(51401));
    }
};
#include "SuiteRunner.h"
JANUS_TEST_MAIN(PyramidRenderer, PyramidRendererTest)
#include "PyramidRendererTest.moc"
