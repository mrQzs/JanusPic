#include "PyramidRenderer.h"
#include <QColorSpace>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QSignalSpy>
#include <QThread>
#include <QtTest>

using janus::ui::PyramidRenderer;
namespace {
class Provider final : public janus::core::IImagePyramid {
public:
    QList<QSize> sizes{{1600, 1100}, {533, 367}, {180, 120}};
    mutable std::atomic_int active{0}, maximum{0}, calls{0}, cancelled{0};
    std::atomic_bool hold{false}, fail{false};
    mutable QMutex mutex;
    mutable QList<QPair<int, QRect>> reads;
    QList<QSize> levelSizes() const override { return sizes; }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        ++calls;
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
QTEST_MAIN(PyramidRendererTest)
#include "PyramidRendererTest.moc"
