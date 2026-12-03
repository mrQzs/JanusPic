#include "SlideshowWindow.h"
#include "SlideshowController.h"
#include "SlideshowImageLoader.h"
#include "SlideshowMusicController.h"
#include "SegmentedControl.h"        // 片2:顺序/转场段选
#include "SlowImageSource.h"
#include "janus/uikit/JanusSlider.h"    // 片2:药丸滑杆实体断言

#include "janus/core/CoreContext.h"
#include "janus/core/IImagePyramid.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/plugin/IFavoritesService.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorSpace>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QHash>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMutex>
#include <QPushButton>
#include <QPointer>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QSlider>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QVariantAnimation>
#include <QtTest/QtTest>

#include <thread>
#include <vector>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(Qt::blue);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}

SlideshowSettings defaults() { return SlideshowSettings{}; }

struct MusicCalls {
    QStringList loads;
    quint64 generation = 0;
    int plays = 0, pauses = 0, stops = 0, volume = -1;
    bool muted = false, destroyed = false;
};
class FakeMusicBackend final : public SlideshowMusicBackend {
public:
    explicit FakeMusicBackend(std::shared_ptr<MusicCalls> calls) : m_calls(std::move(calls)) {}
    ~FakeMusicBackend() override { m_calls->destroyed = true; }
    void load(const QString& path, quint64 generation) override {
        m_calls->loads.append(path); m_calls->generation = generation;
    }
    void play(quint64 generation) override {
        ++m_calls->plays; emit eventOccurred(generation, Event::Playing);
    }
    void pause(quint64 generation) override {
        ++m_calls->pauses; emit eventOccurred(generation, Event::Paused);
    }
    void stop() override { ++m_calls->stops; }
    void setVolume(int volume) override { m_calls->volume = volume; }
    void setMuted(bool muted) override { m_calls->muted = muted; }
    void notify(Event event) { emit eventOccurred(m_calls->generation, event); }
    void notifyOld(quint64 generation, Event event) { emit eventOccurred(generation, event); }
private:
    std::shared_ptr<MusicCalls> m_calls;
};

struct DecodeCalls {
    std::atomic_int full{0}, scaled{0}, targetWidth{0}, targetHeight{0};
    std::atomic_bool refreshed{false};
};
class DisplayOnlyImageStream final : public janus::core::IImageStream {
public:
    explicit DisplayOnlyImageStream(std::shared_ptr<DecodeCalls> calls) : m_calls(std::move(calls)) {}
    QSize size() const noexcept override { return {48000, 32000}; }
    QImage readFrame(int = 0) override { ++m_calls->full; return {}; }
    QImage readFrameScaled(int, const QSize& target) override {
        m_calls->targetWidth.store(target.width());
        m_calls->targetHeight.store(target.height());
        ++m_calls->scaled;
        QImage image(32, 24, QImage::Format_RGB32);
        image.fill(m_calls->refreshed.load() ? Qt::yellow : Qt::darkCyan);
        return image;
    }
private:
    std::shared_ptr<DecodeCalls> m_calls;
};
class DisplayOnlyImageRegistry final : public janus::core::IImageSourceRegistry {
public:
    explicit DisplayOnlyImageRegistry(std::shared_ptr<DecodeCalls> calls) : m_calls(std::move(calls)) {}
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString&) override {
        return std::make_unique<DisplayOnlyImageStream>(m_calls);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("tiff")}; }
    QStringList sourceNames() const override { return {QStringLiteral("display-only-test")}; }
private:
    std::shared_ptr<DecodeCalls> m_calls;
};

struct TiledDecodeCalls : DecodeCalls {
    std::atomic_int regions{0};
    std::atomic_bool entered{false}, receivedCancel{false}, observedCancel{false};
    std::atomic_bool oversizedRead{false}, release{false}, timedOut{false};
};
class DisplayPyramid final : public janus::core::IImagePyramid {
public:
    DisplayPyramid(std::shared_ptr<TiledDecodeCalls> calls, bool block)
        : m_calls(std::move(calls)), m_block(block) {}
    QList<QSize> levelSizes() const override {
        return {{48000, 32000}, {6000, 4000}, {1500, 1000}, {750, 500}};
    }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        ++m_calls->regions;
        if (cancel) m_calls->receivedCancel.store(true);
        const auto sizes = levelSizes();
        if (level < 0 || level >= sizes.size() || sizes[level].width() > 2048
            || sizes[level].height() > 2048 || region.width() > 512 || region.height() > 512) {
            m_calls->oversizedRead.store(true);
            return {};
        }
        if (m_block && region.size() != QSize(1, 1)) {
            m_calls->entered.store(true);
            QElapsedTimer elapsed; elapsed.start();
            while (!m_calls->release.load()) {
                if (cancel && cancel->load()) {
                    m_calls->observedCancel.store(true);
                    return {};
                }
                // A broken cancellation path must fail without hanging either
                // the test window destructor or the complete test executable.
                if (elapsed.elapsed() > 3000) {
                    m_calls->timedOut.store(true);
                    return {};
                }
                QThread::msleep(1);
            }
        }
        QImage tile(region.size(), QImage::Format_RGBA64);
        tile.fill(QColor(Qt::darkCyan));
        return tile;
    }
private:
    std::shared_ptr<TiledDecodeCalls> m_calls;
    bool m_block;
};
class TiledDisplayStream final : public janus::core::IImageStream, public janus::core::ITiledImageStream {
public:
    TiledDisplayStream(std::shared_ptr<TiledDecodeCalls> calls, bool block)
        : m_calls(std::move(calls)), m_pyramid(std::make_shared<DisplayPyramid>(m_calls, block)) {}
    QSize size() const noexcept override { return {48000, 32000}; }
    QImage readFrame(int = 0) override { ++m_calls->full; return {}; }
    QImage readFrameScaled(int, const QSize&) override { ++m_calls->scaled; return {}; }
    std::shared_ptr<const janus::core::IImagePyramid> pyramid(int = 0) const override { return m_pyramid; }
private:
    std::shared_ptr<TiledDecodeCalls> m_calls;
    std::shared_ptr<const DisplayPyramid> m_pyramid;
};
class TiledDisplayRegistry final : public janus::core::IImageSourceRegistry {
public:
    TiledDisplayRegistry(std::shared_ptr<TiledDecodeCalls> calls, bool block)
        : m_calls(std::move(calls)), m_block(block) {}
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString&) override {
        return std::make_unique<TiledDisplayStream>(m_calls, m_block);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("tiff")}; }
    QStringList sourceNames() const override { return {QStringLiteral("tiled-display-test")}; }
private:
    std::shared_ptr<TiledDecodeCalls> m_calls;
    bool m_block;
};

class HeldHeavyPermits {
public:
    HeldHeavyPermits() {
        for (int i = 0; i < janus::base::heavyWorkLimit(); ++i) {
            m_threads.emplace_back([this] {
                janus::base::HeavyWorkPermit permit;
                ++ready;
                m_release.acquire();
            });
        }
    }
    ~HeldHeavyPermits() { releaseAll(); }
    void releaseAll() {
        m_release.release(int(m_threads.size()));
        for (auto& thread : m_threads) thread.join();
        m_threads.clear();
    }
    std::atomic_int ready{0};
private:
    QSemaphore m_release;
    std::vector<std::thread> m_threads;
};

struct HeldSlideRead {
    std::atomic_int opens{0}, calls{0}, livePixels{0};
    std::atomic_bool release{true}, timedOut{false}, fail{false};
    QColor color;
};
struct HeldSlidePixels {
    std::shared_ptr<HeldSlideRead> state;
    uchar* data;
};
class HeldSlideStream final : public janus::core::IImageStream {
public:
    explicit HeldSlideStream(std::shared_ptr<HeldSlideRead> state) : m_state(std::move(state)) {}
    QSize size() const noexcept override { return {48000, 32000}; }
    QImage readFrame(int = 0) override { return {}; }
    QImage readFrameScaled(int, const QSize&) override {
        ++m_state->calls;
        if (m_state->fail.load()) return {};
        QElapsedTimer elapsed; elapsed.start();
        while (!m_state->release.load()) {
            if (elapsed.elapsed() > 5000) { m_state->timedOut.store(true); return {}; }
            QThread::msleep(1);
        }
        auto* allocation = new HeldSlidePixels{m_state, new uchar[32 * 24 * 8]};
        ++m_state->livePixels;
        QImage image(allocation->data, 32, 24, 32 * 8, QImage::Format_RGBA64,
            [](void* context) {
                auto* allocation = static_cast<HeldSlidePixels*>(context);
                --allocation->state->livePixels;
                delete[] allocation->data;
                delete allocation;
            }, allocation);
        image.fill(m_state->color);
        image.setColorSpace(QColorSpace::SRgb);
        return image;
    }
private:
    std::shared_ptr<HeldSlideRead> m_state;
};
class HeldSlideRegistry final : public janus::core::IImageSourceRegistry {
public:
    std::shared_ptr<HeldSlideRead> state(const QString& path) {
        QMutexLocker lock(&m_mutex);
        auto& value = m_states[path];
        if (!value) value = std::make_shared<HeldSlideRead>();
        return value;
    }
    void registerSource(std::shared_ptr<janus::core::IImageSource>) override {}
    std::unique_ptr<janus::core::IImageStream> open(const QString& path) override {
        const auto current = state(path);
        ++current->opens;
        return std::make_unique<HeldSlideStream>(current);
    }
    QStringList supportedExtensions() const override { return {"tiff"}; }
    QStringList sourceNames() const override { return {"held-slide-test"}; }
private:
    QMutex m_mutex;
    QHash<QString, std::shared_ptr<HeldSlideRead>> m_states;
};

// Observe real loader work, rather than exposing the window's prediction state.
// A failed assertion still releases every gated codec before destroying its
// source registry. These small, independently owned RGBA64 frames also let the
// close tests verify actual pixel backing release, not just cache counters.
class PrefetchSlideFixture final {
public:
    explicit PrefetchSlideFixture(int start = 0, bool shuffle = false) {
        for (int i = 0; i < 12; ++i) {
            paths.append(QStringLiteral("prefetch-%1.tiff").arg(i));
            reads.append(registry.state(paths.last()));
            // Non-257 multiples exercise precision that an 8-bit roundtrip loses.
            reads.last()->color = QColor::fromRgba64(
                quint16(5131 + 1793 * i), quint16(17997 + 1283 * i),
                quint16(46271 - 1791 * i), quint16(20563 + 1795 * i));
        }
        auto settings = defaults();
        settings.kenBurns = false; settings.transition = 0;
        settings.musicEnabled = false; settings.shuffle = shuffle;
        window = new SlideshowWindow(&registry, paths, start, settings, nullptr,
            new FakeMusicBackend(std::make_shared<MusicCalls>()));
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->controllerForTest()->setPlaying(false);
        loader = window->findChild<SlideshowImageLoader*>();
    }
    ~PrefetchSlideFixture() {
        for (const auto& read : reads) read->release.store(true);
        if (window) delete window.data();
    }
    bool settled(int index) const {
        return window && loader && !loader->busy()
            && window->displayedPathForTest() == paths.at(index);
    }
    bool pixelsReleased() const {
        for (const auto& read : reads) if (read->livePixels.load()) return false;
        return true;
    }
    HeldSlideRegistry registry;
    QStringList paths;
    QList<std::shared_ptr<HeldSlideRead>> reads;
    QPointer<SlideshowWindow> window;
    QPointer<SlideshowImageLoader> loader;
};
}

class SlideshowWindowTest : public QObject {
    Q_OBJECT
private slots:
    void opaquePaintAttributePreservesExactPixels_data() {
        QTest::addColumn<QSize>("windowSize");
        QTest::addColumn<bool>("hudVisible");
        QTest::newRow("even-hud") << QSize(640, 480) << true;
        QTest::newRow("even-image-only") << QSize(640, 480) << false;
        QTest::newRow("odd-wide-hud") << QSize(641, 479) << true;
        QTest::newRow("odd-wide-image-only") << QSize(641, 479) << false;
        QTest::newRow("odd-tall-hud") << QSize(479, 641) << true;
        QTest::newRow("odd-tall-image-only") << QSize(479, 641) << false;
    }

    void opaquePaintAttributePreservesExactPixels() {
        QFETCH(QSize, windowSize);
        QFETCH(bool, hudVisible);
        // The fixture disables transitions, Ken Burns and music, pauses the
        // controller, and supplies real RGBA64
        // alpha pixels with low bits that an 8-bit roundtrip cannot preserve.
        PrefetchSlideFixture fixture;
        QVERIFY(fixture.loader);
        auto& window = *fixture.window;
        window.resize(windowSize);
        window.ensurePolished();
        const bool polishedOpaque = window.testAttribute(Qt::WA_OpaquePaintEvent);
        window.show();
        QTRY_COMPARE(window.size(), windowSize);
        QTRY_VERIFY(fixture.settled(0));
        const bool originalOpaque = window.testAttribute(Qt::WA_OpaquePaintEvent);
        const auto dpr = window.devicePixelRatioF();
        qInfo() << "opaque paint A/B" << QTest::currentDataTag()
                << "polished" << polishedOpaque << "shown" << originalOpaque
                << "DPR" << dpr << "platform" << QGuiApplication::platformName();
        // Compare both paint modes without enabling the experimental attribute
        // in the product. Its fast-navigation CPU regression is unresolved.
        QVERIFY(dpr > 0);
        const auto restoreAttribute = qScopeGuard([&] {
            window.setAttribute(Qt::WA_OpaquePaintEvent, originalOpaque);
        });
        auto* topBar = window.findChild<QWidget*>(QStringLiteral("ssTopBar"));
        auto* controls = window.findChild<QWidget*>(QStringLiteral("ssControls"));
        QVERIFY(topBar && controls);
        topBar->setVisible(hudVisible);
        controls->setVisible(hudVisible);
        QCOMPARE(topBar->isVisible(), hudVisible);
        QCOMPARE(controls->isVisible(), hudVisible);
        const auto sourceKey = window.currentImageForTest().cacheKey();
        QCOMPARE(window.currentImageForTest().format(), QImage::Format_RGBA64);
        QCOMPARE(window.currentImageForTest().colorSpace(), QColorSpace(QColorSpace::SRgb));
        QCOMPARE(window.currentImageForTest().pixelColor(0, 0).rgba64(),
                 fixture.reads[0]->color.rgba64());
        QVERIFY(fixture.reads[0]->color.alphaF() > 0 && fixture.reads[0]->color.alphaF() < 1);

        // No event pumping between paired renders: paused HUD text, image and
        // transition state remain identical. DPR comes from the test platform;
        // separate QT_SCALE_FACTOR runs exercise additional backing scales.
        const QSize pixels = window.size() * dpr;
        for (const auto format : {QImage::Format_ARGB32_Premultiplied,
                                  QImage::Format_RGBA64_Premultiplied}) {
            const auto render = [&](bool opaque, const QColor& sentinel) {
                window.setAttribute(Qt::WA_OpaquePaintEvent, opaque);
                QImage result(pixels, format);
                result.setDevicePixelRatio(dpr);
                result.fill(sentinel);
                window.render(&result);
                return result;
            };
            const QImage original = render(originalOpaque, QColor(231, 17, 123, 61));
            const QImage nonOpaque = render(false, QColor(17, 239, 57, 109));
            const QImage opaque = render(true, QColor(29, 43, 227, 193));
            QVERIFY(!original.isNull());
            QCOMPARE(original.size(), pixels);
            QCOMPARE(original.devicePixelRatio(), dpr);
            QCOMPARE(nonOpaque, original);
            QCOMPARE(opaque, original);
            // Distinct translucent sentinels above also detect an incomplete
            // repaint. The root remains fully opaque even for alpha sources.
            for (int y = 0; y < original.height(); ++y) {
                if (format == QImage::Format_RGBA64_Premultiplied) {
                    const auto* row = reinterpret_cast<const QRgba64*>(original.constScanLine(y));
                    for (int x = 0; x < original.width(); ++x)
                        QVERIFY(row[x].alpha() == 65535);
                } else {
                    const auto* row = reinterpret_cast<const QRgb*>(original.constScanLine(y));
                    for (int x = 0; x < original.width(); ++x)
                        QVERIFY(qAlpha(row[x]) == 255);
                }
            }
            if (hudVisible) {
                topBar->hide(); controls->hide();
                const QImage withoutHud = render(true, Qt::transparent);
                QVERIFY2(withoutHud != opaque, "The visible HUD must contribute pixels to the comparison");
                topBar->show(); controls->show();
            }
        }
        QCOMPARE(window.currentImageForTest().cacheKey(), sourceKey);
        QCOMPARE(window.currentImageForTest().format(), QImage::Format_RGBA64);
        QCOMPARE(window.currentImageForTest().pixelColor(0, 0).rgba64(),
                 fixture.reads[0]->color.rgba64());
    }

    void opaquePaintAttributeSurvivesChromeAndWindowChanges_data() {
        QTest::addColumn<bool>("imageAvailable");
        QTest::newRow("empty-image") << false;
        QTest::newRow("rgba64-alpha-image") << true;
    }

    void opaquePaintAttributeSurvivesChromeAndWindowChanges() {
        QFETCH(bool, imageAvailable);
        HeldSlideRegistry registry;
        const QString path = QStringLiteral("opaque-lifecycle.tiff");
        const auto source = registry.state(path);
        source->color = QColor::fromRgba64(61681, 7717, 15427, 32641);
        auto settings = defaults();
        settings.transition = 0; settings.kenBurns = false; settings.musicEnabled = false;
        SlideshowWindow window(&registry, imageAvailable ? QStringList{path} : QStringList{},
            0, settings, nullptr, new FakeMusicBackend(std::make_shared<MusicCalls>()));
        // This is an opt-in rendering contract check, independent of the
        // production default. Keep the rejected performance candidate covered.
        window.setAttribute(Qt::WA_OpaquePaintEvent);
        window.controllerForTest()->setPlaying(false);
        window.resize(640, 480);
        window.ensurePolished();
        QVERIFY(window.testAttribute(Qt::WA_OpaquePaintEvent));
        window.show();
        auto* loader = window.findChild<SlideshowImageLoader*>();
        QVERIFY(loader);
        QTRY_VERIFY(!loader->busy() && window.currentImageForTest().isNull() != imageAvailable);
        const QStringList stages{QStringLiteral("initial"), QStringLiteral("font-change"),
                                 QStringLiteral("resize"), QStringLiteral("hide-reopen")};
        for (const auto& stage : stages) {
            if (stage == QStringLiteral("font-change")) {
                QFont font = window.font();
                font.setPointSizeF(qMax(12.0, font.pointSizeF()) + 3.0);
                window.setFont(font); // FontChange reapplies the HUD stylesheet.
            } else if (stage == QStringLiteral("resize")) {
                window.resize(641, 479); // Resize also calls refreshHudMetrics.
            } else if (stage == QStringLiteral("hide-reopen")) {
                window.hide();
                QVERIFY(!window.isVisible());
                QVERIFY(window.testAttribute(Qt::WA_OpaquePaintEvent));
                window.show();
            }
            QCoreApplication::processEvents();
            QTRY_VERIFY(!loader->busy() && window.currentImageForTest().isNull() != imageAvailable);
            QVERIFY(window.isVisible());
            QVERIFY2(window.testAttribute(Qt::WA_OpaquePaintEvent), qPrintable(stage));
            QCOMPARE(window.currentImageForTest().isNull(), !imageAvailable);
            // A viewport change may legitimately install new display backing.
            // Only painting itself must retain the settled stage's source.
            const auto sourceKey = window.currentImageForTest().cacheKey();
            const auto dpr = window.devicePixelRatioF();
            qInfo() << "opaque paint lifecycle" << QTest::currentDataTag()
                    << stage << "DPR" << dpr;
            const QSize pixels = window.size() * dpr;
            for (const auto format : {QImage::Format_ARGB32_Premultiplied,
                                      QImage::Format_RGBA64_Premultiplied}) {
                const auto render = [&](bool opaque, const QColor& sentinel) {
                    window.setAttribute(Qt::WA_OpaquePaintEvent, opaque);
                    QImage result(pixels, format);
                    result.setDevicePixelRatio(dpr);
                    result.fill(sentinel);
                    window.render(&result);
                    return result;
                };
                // Paired renders have no event pump. Distinct translucent
                // sentinels expose any unpainted pixels, especially with no
                // current image, while the false attribute is the old oracle.
                const QImage nonOpaque = render(false, QColor(211, 37, 83, 71));
                const QImage opaque = render(true, QColor(23, 173, 241, 149));
                QVERIFY(!opaque.isNull());
                QCOMPARE(opaque, nonOpaque);
                for (int y = 0; y < opaque.height(); ++y) {
                    if (format == QImage::Format_RGBA64_Premultiplied) {
                        const auto* row = reinterpret_cast<const QRgba64*>(opaque.constScanLine(y));
                        for (int x = 0; x < opaque.width(); ++x)
                            QVERIFY(row[x].alpha() == 65535);
                    } else {
                        const auto* row = reinterpret_cast<const QRgb*>(opaque.constScanLine(y));
                        for (int x = 0; x < opaque.width(); ++x)
                            QVERIFY(qAlpha(row[x]) == 255);
                    }
                }
                QVERIFY(window.testAttribute(Qt::WA_OpaquePaintEvent));
            }
            QCOMPARE(window.currentImageForTest().cacheKey(), sourceKey);
            if (imageAvailable) {
                QCOMPARE(window.currentImageForTest().format(), QImage::Format_RGBA64);
                QCOMPARE(window.currentImageForTest().colorSpace(), QColorSpace(QColorSpace::SRgb));
                QCOMPARE(window.currentImageForTest().pixelColor(0, 0).rgba64(), source->color.rgba64());
            }
        }
    }

    void singleTurnCloseKeepsOriginalPrefetchAndReleasesPixels() {
        PrefetchSlideFixture fixture;
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(0));
        QCOMPARE(fixture.reads[0]->calls.load(), 1);
        QCOMPARE(fixture.reads[1]->calls.load(), 1);
        QCOMPARE(fixture.reads[2]->calls.load(), 0);
        fixture.window->controllerForTest()->next();
        QCOMPARE(fixture.window->displayedPathForTest(), fixture.paths[1]);
        // Cached delivery stays synchronous; close in the same stack, before
        // the existing deferred neighbor-dispatch callback gets a GUI turn.
        fixture.window->close();
        QTRY_VERIFY(fixture.window.isNull());
        QVERIFY(fixture.pixelsReleased());
        for (int i = 2; i < fixture.reads.size(); ++i)
            QCOMPARE(fixture.reads[i]->opens.load(), 0);
    }

    void twoForwardTurnsPrefetchSecondAheadAndCloseDrainsGatedWork() {
        // Keep callback state alive through fixture cleanup on failed asserts.
        int drained = 0;
        bool drainedWithPixels = false;
        PrefetchSlideFixture fixture;
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(0));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(1));
        QCOMPARE(fixture.reads[2]->calls.load(), 1);
        QCOMPARE(fixture.reads[3]->calls.load(), 0);
        fixture.reads[4]->release.store(false);
        fixture.window->controllerForTest()->next();
        QCOMPARE(fixture.window->displayedPathForTest(), fixture.paths[2]);
        QTRY_COMPARE(fixture.reads[3]->calls.load(), 1);
        QTRY_COMPARE(fixture.reads[4]->calls.load(), 1);
        QCOMPARE(fixture.reads[5]->calls.load(), 0);
        {
            const auto image = fixture.window->currentImageForTest();
            QCOMPARE(image.format(), QImage::Format_RGBA64);
            QCOMPARE(image.colorSpace(), QColorSpace(QColorSpace::SRgb));
            QCOMPARE(image.pixelColor(0, 0).rgba64(), fixture.reads[2]->color.rgba64());
        }
        connect(fixture.loader, &SlideshowImageLoader::drained, this, [&] {
            ++drained; drainedWithPixels = !fixture.pixelsReleased();
        });
        fixture.window->close();
        QVERIFY(fixture.window);
        QVERIFY(fixture.loader->busy());
        QVERIFY(fixture.window->currentImageForTest().isNull());
        QCOMPARE(drained, 0);
        fixture.reads[4]->release.store(true);
        QTRY_VERIFY(fixture.window.isNull());
        QCOMPARE(drained, 1);
        QVERIFY(!drainedWithPixels && fixture.pixelsReleased());
        QCOMPARE(fixture.reads[5]->opens.load(), 0);
        for (const auto& read : fixture.reads) QVERIFY(!read->timedOut.load());
    }

    void reversePrefetchRequiresTwoNewDirectionalTurns() {
        PrefetchSlideFixture fixture(5);
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(5));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(6));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(7));
        QCOMPARE(fixture.reads[9]->calls.load(), 1);
        fixture.window->controllerForTest()->previous();
        QTRY_VERIFY(fixture.settled(6));
        QCOMPARE(fixture.reads[3]->calls.load(), 0);
        fixture.window->controllerForTest()->previous();
        QTRY_VERIFY(fixture.settled(5));
        QCOMPARE(fixture.reads[3]->calls.load(), 1);
        QCOMPARE(fixture.reads[2]->calls.load(), 0);
        fixture.window->close();
        QTRY_VERIFY(fixture.window.isNull());
        QVERIFY(fixture.pixelsReleased());
    }

    void repeatedOrJumpedIndexRestartsPrefetchEvidence_data() {
        QTest::addColumn<int>("restartIndex");
        QTest::newRow("same-index") << 2;
        QTest::newRow("jump") << 7;
    }
    void repeatedOrJumpedIndexRestartsPrefetchEvidence() {
        QFETCH(int, restartIndex);
        PrefetchSlideFixture fixture;
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(0));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(1));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(2));
        QCOMPARE(fixture.reads[4]->calls.load(), 1);
        fixture.window->controllerForTest()->start(fixture.paths, restartIndex);
        QTRY_VERIFY(fixture.settled(restartIndex));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(restartIndex + 1));
        QCOMPARE(fixture.reads[restartIndex + 3]->calls.load(), 0);
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(restartIndex + 2));
        QCOMPARE(fixture.reads[restartIndex + 4]->calls.load(), 1);
    }

    void wraparoundRestartsDirectionalPrefetchEvidence() {
        PrefetchSlideFixture fixture(9);
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(9));
        for (const int index : {10, 11, 0, 1}) {
            fixture.window->controllerForTest()->next();
            QTRY_VERIFY(fixture.settled(index));
        }
        QCOMPARE(fixture.reads[3]->calls.load(), 0);
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(2));
        QCOMPARE(fixture.reads[3]->calls.load(), 1);
        QCOMPARE(fixture.reads[4]->calls.load(), 1);
    }

    void shuffleNeverInfersDirectionFromConsecutiveNaturalIndices() {
        PrefetchSlideFixture fixture(0, true);
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(0));
        // Start preserves Shuffle and puts the requested image first. This
        // supplies deterministic adjacent real indices without changing the
        // randomized order or relying on a favorable random permutation.
        for (const int index : {1, 2}) {
            fixture.window->controllerForTest()->start(fixture.paths, index);
            QTRY_VERIFY(fixture.settled(index));
            QCOMPARE(fixture.window->controllerForTest()->order(), SlideshowController::Order::Shuffle);
            QCOMPARE(fixture.window->controllerForTest()->playOrderPos(), 0);
        }
        QCOMPARE(fixture.reads[3]->calls.load(), 1);
        QCOMPARE(fixture.reads[4]->calls.load(), 0);
    }

    void modeToggleWithoutNavigationRestartsDirectionalPrefetchEvidence() {
        PrefetchSlideFixture fixture;
        QVERIFY(fixture.loader);
        QTRY_VERIFY(fixture.settled(0));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(1));
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(2));
        auto* shuffle = fixture.window->findChild<QPushButton*>(QStringLiteral("ssShuffle"));
        QVERIFY(shuffle);
        shuffle->setChecked(true); shuffle->setChecked(false);
        QCOMPARE(fixture.window->controllerForTest()->index(), 2);
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(3));
        QCOMPARE(fixture.reads[5]->calls.load(), 0);
        fixture.window->controllerForTest()->next();
        QTRY_VERIFY(fixture.settled(4));
        QCOMPARE(fixture.reads[6]->calls.load(), 1);
    }

    void slowNextSlidePreservesCurrentUntilDeliveryAndCloseReleasesTransition_data() {
        QTest::addColumn<int>("transition");
        QTest::newRow("none") << 0;
        QTest::newRow("fade") << 1;
        QTest::newRow("slide") << 2;
        QTest::newRow("zoom") << 3;
    }

    void slowNextSlidePreservesCurrentUntilDeliveryAndCloseReleasesTransition() {
        QFETCH(int, transition);
        HeldSlideRegistry registry;
        const auto first = registry.state("first.tiff");
        const auto next = registry.state("next.tiff");
        const auto unused = registry.state("unused.tiff");
        first->color = QColor::fromRgba64(61681, 7717, 15427, 32641);
        next->color = QColor::fromRgba64(5141, 41123, 59117, 49103);
        // A failed optional prefetch must be retryable as the requested slide.
        // Let it return before blocking the real turn, so one heavy-work slot
        // cannot be held by a neighbor ahead of the first image.
        next->fail.store(true);
        auto settings = defaults(); settings.kenBurns = false; settings.transition = transition;
        auto music = std::make_shared<MusicCalls>();
        QPointer<SlideshowWindow> window = new SlideshowWindow(&registry,
            {"first.tiff", "next.tiff", "unused.tiff"}, 0, settings, nullptr, new FakeMusicBackend(music));
        auto* loader = window->findChild<SlideshowImageLoader*>();
        auto* animation = window->findChild<QVariantAnimation*>(QString(), Qt::FindDirectChildrenOnly);
        int readyCount = 0, drainCount = 0;
        bool currentPreserved = false, transitionStarted = false, imageContract = false;
        bool closeClearedCurrent = false, closeWaitedForDelivery = false, drainedWithPixels = false;
        // Callback state must outlive cleanup: shutdown may synchronously emit
        // drained when an assertion exits this test before normal close.
        const auto cleanup = qScopeGuard([&] {
            next->release.store(true);
            if (window) delete window.data();
        });
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->controllerForTest()->setPlaying(false);
        QVERIFY(loader && animation);
        connect(loader, &SlideshowImageLoader::imageReady, this,
            [&](const QString& path, const QImage&, const QString&) {
                ++readyCount;
                if (path == "next.tiff") {
                    transitionStarted = animation->state() == (transition == 0
                        ? QAbstractAnimation::Stopped : QAbstractAnimation::Running);
                    // Drop this test holder before closing; the cleanup check
                    // must measure the window, cache and delivery's ownership.
                    {
                        const QImage image = window->currentImageForTest();
                        imageContract = window->displayedPathForTest() == "next.tiff"
                            && image.format() == QImage::Format_RGBA64
                            && image.colorSpace() == QColorSpace(QColorSpace::SRgb)
                            && image.pixelColor(0, 0).rgba64() == next->color.rgba64();
                    }
                    window->close();
                    closeClearedCurrent = window->currentImageForTest().isNull()
                        && animation->state() == QAbstractAnimation::Stopped;
                    closeWaitedForDelivery = loader->busy() && drainCount == 0;
                }
            });
        connect(loader, &SlideshowImageLoader::drained, this, [&] {
            ++drainCount;
            drainedWithPixels = first->livePixels.load() != 0 || next->livePixels.load() != 0
                || unused->livePixels.load() != 0;
        });
        QTRY_COMPARE(window->displayedPathForTest(), QStringLiteral("first.tiff"));
        QTRY_VERIFY(!loader->busy());
        QCOMPARE(next->calls.load(), 1);
        next->fail.store(false);
        next->release.store(false);
        const auto originalKey = window->currentImageForTest().cacheKey();
        window->controllerForTest()->next();
        currentPreserved = window->displayedPathForTest() == "first.tiff"
            && window->currentImageForTest().cacheKey() == originalKey
            && animation->state() == QAbstractAnimation::Stopped;
        QVERIFY(currentPreserved);
        QTRY_COMPARE(next->calls.load(), 2);
        QVERIFY(window);
        QCOMPARE(window->displayedPathForTest(), QStringLiteral("first.tiff"));
        QCOMPARE(window->currentImageForTest().pixelColor(0, 0).rgba64(), first->color.rgba64());
        QCOMPARE(animation->state(), QAbstractAnimation::Stopped);
        next->release.store(true);
        QTRY_VERIFY(window.isNull());
        QCOMPARE(readyCount, 2);
        QVERIFY(transitionStarted);
        QVERIFY(imageContract);
        QVERIFY(closeClearedCurrent);
        QVERIFY(closeWaitedForDelivery);
        QCOMPARE(drainCount, 1);
        QVERIFY(!drainedWithPixels);
        QCOMPARE(first->livePixels.load(), 0);
        QCOMPARE(next->livePixels.load(), 0);
        QCOMPARE(unused->livePixels.load(), 0);
        QCOMPARE(first->calls.load(), 1);
        QCOMPARE(next->calls.load(), 2);
        QVERIFY(!next->timedOut.load());
        QVERIFY(music->destroyed);
    }

    void refreshedFrameForSamePathReplacesDisplayedPixels() {
        auto calls = std::make_shared<DecodeCalls>();
        DisplayOnlyImageRegistry registry(calls);
        auto settings = defaults(); settings.kenBurns = false; settings.transition = 0;
        SlideshowWindow window(&registry, {"same-path.tiff"}, 0, settings);
        window.controllerForTest()->setPlaying(false);
        QTRY_VERIFY(!window.currentImageForTest().isNull());
        QCOMPARE(window.currentImageForTest().pixelColor(0, 0), QColor(Qt::darkCyan));
        auto* loader = window.findChild<SlideshowImageLoader*>();
        QVERIFY(loader);
        calls->refreshed.store(true);
        loader->request("same-path.tiff", {}, QSize(123, 79));
        QTRY_COMPARE(window.currentImageForTest().pixelColor(0, 0), QColor(Qt::yellow));
        QCOMPARE(calls->full.load(), 0);
        QCOMPARE(calls->scaled.load(), 2);
        window.close();
        QTRY_VERIFY(!loader->busy());
        QVERIFY(window.currentImageForTest().isNull());
    }

    void initTestCase() {
        // 显式注册自定义元类型,消除 queued/字符串连接下的捕获风险。
        qRegisterMetaType<SlideshowSettings>();
        if (!qEnvironmentVariableIsEmpty("JANUS_SLIDESHOW_UI_SCREENSHOT")) {
            QStringList directories = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_WIN
            directories.prepend(QDir(qEnvironmentVariable("WINDIR", QStringLiteral("C:/Windows")))
                                    .filePath(QStringLiteral("Fonts")));
#endif
            for (const auto& directory : directories) {
                const QString path = QDir(directory).filePath(QStringLiteral("msyh.ttc"));
                if (!QFileInfo::exists(path)) continue;
                const int id = QFontDatabase::addApplicationFont(path);
                const auto families = QFontDatabase::applicationFontFamilies(id);
                if (id < 0 || families.isEmpty()) continue;
                QFont font; font.setFamilies(families); font.setPointSize(10);
                QApplication::setFont(font);
                break;
            }
        }
    }
    void showsCounterAndNameAndAdvances() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png")),
                          writePng(dir, QStringLiteral("c.png"))};

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Slideshow"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();

        auto* counter = w.findChild<QLabel*>(QStringLiteral("ssCounter"));
        auto* name    = w.findChild<QLabel*>(QStringLiteral("ssName"));
        QVERIFY(counter && name);
        QCOMPARE(counter->text(), QStringLiteral("1 / 3"));
        QVERIFY(name->text().contains(QStringLiteral("a.png")));

        w.controllerForTest()->next();
        QCOMPARE(counter->text(), QStringLiteral("2 / 3"));
        QVERIFY(name->text().contains(QStringLiteral("b.png")));
    }

    void slowDecodeIsAsyncAndLatestSlideWins() {
        janus::test::SlowImageSourceRegistry sources(600, QSize(32, 24));
        QElapsedTimer elapsed;
        elapsed.start();
        SlideshowWindow w(&sources,
                          {QStringLiteral("slow-a.png"),
                           QStringLiteral("slow-b.png")},
                          0, defaults());
        QVERIFY2(elapsed.elapsed() < 300,
                 qPrintable(QStringLiteral("constructor blocked %1 ms")
                                .arg(elapsed.elapsed())));
        QVERIFY(w.displayedPathForTest().isEmpty());
        w.controllerForTest()->next();
        QTRY_COMPARE_WITH_TIMEOUT(w.displayedPathForTest(),
                                  QStringLiteral("slow-b.png"), 3000);
    }

    void displayDecodeUsesBoundedScaledFrameForGiantSources() {
        auto calls = std::make_shared<DecodeCalls>();
        DisplayOnlyImageRegistry sources(calls);
        SlideshowWindow window(&sources, {QStringLiteral("giant.tiff")}, 0, defaults());
        QTRY_COMPARE(window.displayedPathForTest(), QStringLiteral("giant.tiff"));
        QCOMPARE(calls->full.load(), 0);
        QCOMPARE(calls->scaled.load(), 1);
        QVERIFY(calls->targetWidth.load() > 0 && calls->targetWidth.load() <= 4096);
        QVERIFY(calls->targetHeight.load() > 0 && calls->targetHeight.load() <= 4096);
    }

    void closeCancelsDecodeWaitingForHeavyWorkBudget() {
        HeldHeavyPermits held;
        QTRY_COMPARE(held.ready.load(), janus::base::heavyWorkLimit());
        auto decode = std::make_shared<DecodeCalls>();
        DisplayOnlyImageRegistry sources(decode);
        auto music = std::make_shared<MusicCalls>();
        QPointer<SlideshowWindow> window = new SlideshowWindow(
            &sources, {QStringLiteral("waiting.tiff")}, 0, defaults(), nullptr, new FakeMusicBackend(music));
        // Always release permits before destroying a surviving window, including
        // assertion failures: a regression must fail instead of hanging the suite.
        const auto cleanup = qScopeGuard([&] {
            held.releaseAll();
            if (window) delete window.data();
        });
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        QTest::qWait(100);
        const int stops = music->stops;
        window->close();
        QVERIFY(music->stops > stops);
        QTRY_VERIFY_WITH_TIMEOUT(window.isNull(), 1500);
        QCOMPARE(decode->scaled.load(), 0);
        QCOMPARE(decode->full.load(), 0);
        QCOMPARE(held.ready.load(), janus::base::heavyWorkLimit());
        QVERIFY(music->destroyed);
    }

    void tiledDisplayUsesBoundedOverviewWithoutFullOrScaledDecode() {
        auto calls = std::make_shared<TiledDecodeCalls>();
        TiledDisplayRegistry sources(calls, false);
        SlideshowWindow window(&sources, {QStringLiteral("tiled-giant.tiff")}, 0, defaults());
        QTRY_COMPARE(window.displayedPathForTest(), QStringLiteral("tiled-giant.tiff"));
        QVERIFY(calls->regions.load() > 1);
        QVERIFY(calls->receivedCancel.load());
        QVERIFY(!calls->oversizedRead.load());
        QCOMPARE(calls->full.load(), 0);
        QCOMPARE(calls->scaled.load(), 0);
    }

    void closeCancelsAnActiveTiledRegionRead() {
        auto calls = std::make_shared<TiledDecodeCalls>();
        TiledDisplayRegistry sources(calls, true);
        QPointer<SlideshowWindow> window = new SlideshowWindow(
            &sources, {QStringLiteral("active-tiled.tiff")}, 0, defaults());
        const auto cleanup = qScopeGuard([&] {
            calls->release.store(true);
            if (window) delete window.data();
        });
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
        QTRY_VERIFY_WITH_TIMEOUT(calls->entered.load(), 1500);
        QVERIFY(calls->receivedCancel.load());
        window->close();
        QTRY_VERIFY_WITH_TIMEOUT(window.isNull(), 1500);
        QVERIFY(calls->observedCancel.load());
        QVERIFY(!calls->timedOut.load());
        QVERIFY(!calls->oversizedRead.load());
        QCOMPARE(calls->full.load(), 0);
        QCOMPARE(calls->scaled.load(), 0);
    }

    void musicPauseResumeAndHudRefreshDoNotReload() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        auto calls = std::make_shared<MusicCalls>();
        auto* backend = new FakeMusicBackend(calls);
        janus::test::SlowImageSourceRegistry sources(1, QSize(32, 24));
        auto settings = defaults();
        settings.musicFiles = {tmp.filePath(QStringLiteral("first.wav")), tmp.filePath(QStringLiteral("second.wav"))};
        SlideshowWindow window(&sources, {QStringLiteral("a.png"), QStringLiteral("b.png")}, 0, settings, nullptr, backend);
        QCOMPARE(calls->loads.size(), 1);
        backend->notify(SlideshowMusicBackend::Event::Ready);
        QTRY_COMPARE(calls->plays, 1);
        window.controllerForTest()->setPlaying(false);
        QTRY_COMPARE(calls->pauses, 1);
        QCOMPARE(calls->loads.size(), 1);
        window.controllerForTest()->setPlaying(true);
        QTRY_COMPARE(calls->plays, 2);
        window.controllerForTest()->next();
        window.controllerForTest()->previous();
        QFont larger = window.font(); larger.setPointSize(larger.pointSize() + 2); window.setFont(larger);
        QEvent dpr(QEvent::DevicePixelRatioChange); QApplication::sendEvent(&window, &dpr);
        QCoreApplication::processEvents();
        QCOMPARE(calls->loads.size(), 1);
        QCOMPARE(calls->plays, 2);
        QCOMPARE(calls->pauses, 1);
        auto* status = window.findChild<QLabel*>(QStringLiteral("ssMusicStatus"));
        auto* current = window.findChild<QLabel*>(QStringLiteral("ssMusicCurrent"));
        QVERIFY(status && current);
        QCOMPARE(status->textFormat(), Qt::PlainText); QCOMPARE(current->textFormat(), Qt::PlainText);
        QVERIFY(current->text().contains(QStringLiteral("first.wav")));
        window.controllerForTest()->setLoop(false);
        window.controllerForTest()->next();
        const int stops = calls->stops;
        window.controllerForTest()->advanceForTest();
        QVERIFY(calls->stops > stops);
        QVERIFY(!window.controllerForTest()->playing());
    }

    void musicPlaylistEditingAndSettingsSnapshot() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        auto calls = std::make_shared<MusicCalls>();
        auto* backend = new FakeMusicBackend(calls);
        janus::test::SlowImageSourceRegistry sources(1, QSize(16, 16));
        auto settings = defaults(); settings.musicEnabled = false; settings.musicVolume = 900;
        settings.musicMuted = true; settings.musicLoop = false;
        const QString a = tmp.filePath(QStringLiteral("missing-a.wav"));
        const QString b = tmp.filePath(QStringLiteral("missing-b.mp3"));
        settings.musicFiles = {a, b, a, QStringLiteral("https://example.invalid/song.mp3")};
        SlideshowWindow window(&sources, {QStringLiteral("a.png")}, 0, settings, nullptr, backend);
        auto* list = window.findChild<QListWidget*>(QStringLiteral("ssMusicList"));
        auto* volume = window.findChild<QSlider*>(QStringLiteral("ssMusicVolume"));
        auto* enabled = window.findChild<QCheckBox*>(QStringLiteral("ssMusicEnabled"));
        auto* muted = window.findChild<QCheckBox*>(QStringLiteral("ssMusicMuted"));
        auto* loop = window.findChild<QCheckBox*>(QStringLiteral("ssMusicLoop"));
        QVERIFY(list && volume && enabled && muted && loop);
        QCOMPARE(list->count(), 2); QCOMPARE(volume->value(), 100);
        QVERIFY(!enabled->isChecked()); QVERIFY(muted->isChecked()); QVERIFY(!loop->isChecked());
        QVERIFY(calls->loads.isEmpty()); // disabled music does not start loading
        list->setCurrentRow(1);
        window.findChild<QPushButton*>(QStringLiteral("ssMusicUp"))->click();
        QCOMPARE(window.currentSettingsForTest().musicFiles, QStringList({b, a}));
        window.findChild<QPushButton*>(QStringLiteral("ssMusicDown"))->click();
        QCOMPARE(window.currentSettingsForTest().musicFiles, QStringList({a, b}));
        window.findChild<QPushButton*>(QStringLiteral("ssMusicRemove"))->click();
        QCOMPARE(window.currentSettingsForTest().musicFiles, QStringList({a}));
        window.addMusicFiles({b, a});
        QCOMPARE(window.currentSettingsForTest().musicFiles, QStringList({a, b}));
        volume->setValue(63); muted->setChecked(false); loop->setChecked(true);
        QCOMPARE(calls->volume, 63); QVERIFY(!calls->muted);
        QVERIFY(window.controllerForTest()->loop()); // independent image loop
        window.controllerForTest()->setLoop(false);
        QVERIFY(loop->isChecked());
        QStringList many;
        for (int i = 0; i < 80; ++i) many.append(tmp.filePath(QStringLiteral("track-%1.wav").arg(i)));
        window.addMusicFiles(many);
        QCOMPARE(list->count(), 64);
        QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("ssMusicAdd"))->isEnabled());
        window.show();
        QSignalSpy closing(&window, &SlideshowWindow::closing);
        window.close(); QCOMPARE(closing.size(), 1);
        const auto snapshot = closing.first().first().value<SlideshowSettings>();
        QCOMPARE(snapshot.musicFiles.size(), 64);
        QCOMPARE(snapshot.musicFiles.first(), a);
        QCOMPARE(snapshot.musicVolume, 63); QVERIFY(!snapshot.musicMuted);
        QVERIFY(!snapshot.musicEnabled); QVERIFY(snapshot.musicLoop);
    }

    void musicCloseStopsBeforeSlowImageDecodeDrains() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        auto calls = std::make_shared<MusicCalls>();
        auto* backend = new FakeMusicBackend(calls);
        janus::test::SlowImageSourceRegistry sources(600, QSize(32, 24));
        auto settings = defaults(); settings.musicFiles = {tmp.filePath(QStringLiteral("music.wav"))};
        SlideshowWindow window(&sources, {QStringLiteral("slow.png")}, 0, settings, nullptr, backend);
        window.show();
        backend->notify(SlideshowMusicBackend::Event::Ready);
        QTRY_COMPARE(calls->plays, 1);
        const quint64 obsolete = calls->generation;
        const int stops = calls->stops;
        QElapsedTimer elapsed; elapsed.start(); window.close();
        QVERIFY(elapsed.elapsed() < 300);
        QVERIFY(calls->stops > stops);
        QVERIFY(!window.isVisible());
        backend->notifyOld(obsolete, SlideshowMusicBackend::Event::Ready);
        backend->notifyOld(obsolete, SlideshowMusicBackend::Event::Ended);
        window.controllerForTest()->setPlaying(true);
        QCoreApplication::processEvents();
        QCOMPARE(calls->plays, 1);
        QCOMPARE(calls->loads.size(), 1);
    }

    void hiddenChromeSkipsTicksAndRefreshesOnWake() {
        // The frame timer must keep the image animation contract, but hidden
        // HUD widgets do not need a 100ms progress/layout update. Waking the
        // window must publish the current second immediately.
        PrefetchSlideFixture fixture;
        auto& window = *fixture.window;
        auto* controls = window.findChild<QWidget*>(QStringLiteral("ssControls"));
        auto* time = window.findChild<QLabel*>(QStringLiteral("ssTime"));
        QVERIFY(controls && time);
        window.show();
        QTRY_VERIFY(fixture.settled(0));
        window.controllerForTest()->setPlaying(true);
        QTRY_VERIFY(controls->isVisible());
        // Keep the idle timeout from racing this focused timer test.
        for (auto* timer : window.findChildren<QTimer*>())
            if (timer->interval() == 3000) timer->stop();
        const QString beforeHide = time->text();
        controls->hide();
        QTest::qWait(1200);
        QCOMPARE(time->text(), beforeHide);

        QMouseEvent wake(QEvent::MouseMove, QPointF(8, 8), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &wake);
        QVERIFY(controls->isVisible());
        QVERIFY2(time->text() != beforeHide,
                 qPrintable(QStringLiteral("stale time label: %1").arg(time->text())));
    }

    void musicFailureDoesNotStopImagesAndCanRetry() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        auto calls = std::make_shared<MusicCalls>();
        auto* backend = new FakeMusicBackend(calls);
        janus::test::SlowImageSourceRegistry sources(1, QSize(32, 24));
        auto settings = defaults(); settings.musicFiles = {tmp.filePath(QStringLiteral("missing.wav"))};
        SlideshowWindow window(&sources, {QStringLiteral("a.png"), QStringLiteral("b.png")}, 0, settings, nullptr, backend);
        backend->notify(SlideshowMusicBackend::Event::Failed);
        auto* status = window.findChild<QLabel*>(QStringLiteral("ssMusicStatus")); QVERIFY(status);
        QTRY_VERIFY(status->text().contains(QStringLiteral("无法播放")));
        QVERIFY(window.controllerForTest()->playing());
        window.controllerForTest()->next();
        QTRY_COMPARE(window.displayedPathForTest(), QStringLiteral("b.png"));
        QCOMPARE(calls->loads.size(), 1);
        window.findChild<QPushButton*>(QStringLiteral("ssMusicRetry"))->click();
        QCOMPARE(calls->loads.size(), 2);
        backend->notify(SlideshowMusicBackend::Event::Ready);
        QTRY_COMPARE(calls->plays, 1);
        QTRY_VERIFY(!status->text().contains(QStringLiteral("无法播放")));
    }

    void musicPopoverClampsAndScrollsOnSmallWindowAndLargeFont() {
        auto calls = std::make_shared<MusicCalls>();
        auto* backend = new FakeMusicBackend(calls);
        janus::test::SlowImageSourceRegistry sources(1, QSize(32, 24));
        SlideshowWindow window(&sources, {QStringLiteral("a.png")}, 0, defaults(), nullptr, backend);
        const QFont initialFont = window.font();
        window.resize(640, 480); window.show();
        auto* settings = window.findChild<QPushButton*>(QStringLiteral("ssSettings"));
        auto* controls = window.findChild<QWidget*>(QStringLiteral("ssControls"));
        QVERIFY(settings && controls);
        settings->click();
        auto* pop = window.findChild<QFrame*>(QStringLiteral("ssSetPop"));
        auto* scroll = window.findChild<QScrollArea*>(QStringLiteral("ssSettingsScroll"));
        auto* retry = window.findChild<QPushButton*>(QStringLiteral("ssMusicRetry"));
        QVERIFY(pop && scroll && retry);
        QTRY_COMPARE(window.size(), QSize(640, 480));
        QTRY_VERIFY(window.rect().contains(pop->geometry()));
        QTRY_VERIFY(!pop->geometry().intersects(controls->geometry()));
        QTRY_VERIFY(scroll->verticalScrollBar()->maximum() > 0);
        scroll->ensureWidgetVisible(retry);
        QTRY_VERIFY(scroll->viewport()->rect().intersects(QRect(retry->mapTo(scroll->viewport(), QPoint()), retry->size())));
        QFont larger = window.font(); larger.setPointSize(18); window.setFont(larger);
        QCoreApplication::processEvents();
        QTRY_COMPARE(window.size(), QSize(640, 480));
        QTRY_VERIFY(window.rect().contains(controls->geometry()));
        QTRY_VERIFY(window.rect().contains(pop->geometry()));
        QTRY_VERIFY(!pop->geometry().intersects(controls->geometry()));
        scroll->ensureWidgetVisible(retry);
        QTRY_VERIFY(scroll->viewport()->rect().intersects(QRect(retry->mapTo(scroll->viewport(), QPoint()), retry->size())));
        const QPoint settingsCenter = settings->mapTo(&window, settings->rect().center());
        QCOMPARE(window.childAt(settingsCenter), static_cast<QWidget*>(settings));
        QTest::mouseClick(settings, Qt::LeftButton);
        QVERIFY(!pop->isVisible());
        QTest::mouseClick(settings, Qt::LeftButton);
        QVERIFY(pop->isVisible());
        QVERIFY(calls->loads.isEmpty());
        const QString screenshot = qEnvironmentVariable("JANUS_SLIDESHOW_UI_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            window.addMusicFiles({QDir::temp().absoluteFilePath(QStringLiteral("舒缓钢琴.wav")),
                                  QDir::temp().absoluteFilePath(QStringLiteral("海边晚风.flac"))});
            backend->notify(SlideshowMusicBackend::Event::Ready);
            QTRY_COMPARE(calls->plays, 1);
            scroll->ensureWidgetVisible(retry);
            QCoreApplication::processEvents();
            const QFileInfo output(screenshot);
            QVERIFY(QDir().mkpath(output.absolutePath()));
            const QString small = output.dir().filePath(output.completeBaseName() + QStringLiteral("-small.png"));
            QVERIFY(window.grab().save(small));
            window.setFont(initialFont);
            window.resize(1000, 800);
            QCoreApplication::processEvents();
            scroll->ensureWidgetVisible(retry);
            QCoreApplication::processEvents();
            QVERIFY(window.grab().save(screenshot));
            scroll->verticalScrollBar()->setValue(0);
            QCoreApplication::processEvents();
            const QString top = output.dir().filePath(output.completeBaseName() + QStringLiteral("-top.png"));
            QVERIFY(window.grab().save(top));
        }
    }

    // S-SLIDE 片1:控制条键全图标化(设计 .cbtn/.opt/.cbtn.play)——
    // 无文字、有图标;播放键图标随播放态切换;开关组与设置间有分隔线。
    void controlBarIsIconOnly() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("SlideIcons"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();
        const QStringList names{
            QStringLiteral("ssPrev"),    QStringLiteral("ssPlay"),
            QStringLiteral("ssNext"),    QStringLiteral("ssLoop"),
            QStringLiteral("ssShuffle"), QStringLiteral("ssInfo"),
            QStringLiteral("ssSettings"), QStringLiteral("ssClose")};
        for (const QString& n : names) {
            auto* b = w.findChild<QPushButton*>(n);
            QVERIFY2(b, qPrintable(n));
            QVERIFY2(b->text().isEmpty(), qPrintable(n + b->text()));
            QVERIFY2(!b->icon().isNull(), qPrintable(n));
        }
        // 播放态切换 → 播放键图标重渲(cacheKey 变化)。
        auto* play = w.findChild<QPushButton*>(QStringLiteral("ssPlay"));
        const auto key = play->icon().cacheKey();
        w.controllerForTest()->togglePlay();
        QVERIFY(play->icon().cacheKey() != key);
        // 勾选态图标重渲(循环钮 toggle → cacheKey 变化)。
        auto* loop = w.findChild<QPushButton*>(QStringLiteral("ssLoop"));
        const auto lk = loop->icon().cacheKey();
        loop->toggle();
        QVERIFY(loop->icon().cacheKey() != lk);
        QVERIFY(w.findChild<QFrame*>(QStringLiteral("ssSep")));
        // 实心白播放键(设计 .cbtn.play):像素取样验白底——QSS 特异度坑
        // (#ssControls QPushButton 会盖裸 #ssPlay)的回归钉子。
        QImage pimg(play->size(), QImage::Format_ARGB32_Premultiplied);
        pimg.fill(Qt::transparent);
        play->render(&pimg);
        const QColor c = pimg.pixelColor(qRound(play->width() * 0.18),
                                         play->height() / 2);
        QVERIFY2(c.red() > 200 && c.green() > 200 && c.blue() > 200,
                 qPrintable(c.name()));
    }

    // 回归:mono 标签(计数器/间隔)字体栈含 CJK 回退,避免中文场景豆腐块。
    void monoLabelsHaveCjkFallback() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SlideFont"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        // CJK 回退换系统雅黑(片F1:NotoSansSC 不再打包,内存 ~186MB)
        QVERIFY(w.styleSheet().contains(QStringLiteral("'Microsoft YaHei'")));
    }

    void escClosesAndEmitsFullSettings() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Slideshow2"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowSettings in;
        in.intervalSec = 7;
        in.loop = false;
        in.transition = 3;
        in.kenBurns = false;
        in.showInfo = false;
        SlideshowWindow w(ctx.imageSources(), paths, 0, in);
        w.showFullScreen();
        QSignalSpy closeSpy(&w, &SlideshowWindow::closing);

        QKeyEvent ev(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&w, &ev);

        QVERIFY(!w.isVisible());
        QCOMPARE(closeSpy.count(), 1);
        const auto out = closeSpy.first().at(0).value<SlideshowSettings>();
        QCOMPARE(out.intervalSec, 7);        // 设置全量回传持久化
        QCOMPARE(out.loop, false);
        QCOMPARE(out.transition, 3);
        QCOMPARE(out.kenBurns, false);
        QCOMPARE(out.showInfo, false);
    }

    // P15 设置浮层:间隔滑杆 2-15 联动控制器;转场段选;顺序段联动随机钮。
    void settingsPopoverDrivesControllerAndTransition() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SlidePop"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();

        auto* setBtn = w.findChild<QPushButton*>(QStringLiteral("ssSettings"));
        auto* pop = w.findChild<QFrame*>(QStringLiteral("ssSetPop"));
        QVERIFY(setBtn && pop);
        QVERIFY(!pop->isVisible());
        setBtn->click();
        QVERIFY(pop->isVisible());

        auto* slider = w.findChild<QSlider*>(QStringLiteral("ssIntervalSlider"));
        QVERIFY(slider);
        QCOMPARE(slider->minimum(), 1);    // 统一设置页 1-30
        QCOMPARE(slider->maximum(), 30);
        slider->setValue(9);
        QCOMPARE(w.controllerForTest()->intervalSec(), 9);

        // 顺序段选「随机」(片2:SegmentedControl)→ 控制条随机钮 → 控制器乱序。
        auto* orderSeg = w.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("ssOrderSeg"));
        QVERIFY(orderSeg);
        orderSeg->setCurrentIndex(1);
        QCOMPARE(w.controllerForTest()->order(),
                 SlideshowController::Order::Shuffle);
        auto* shuffleBtn = w.findChild<QPushButton*>(QStringLiteral("ssShuffle"));
        QVERIFY(shuffleBtn);
        QVERIFY(shuffleBtn->isChecked());
        // 转场段选联动 kind(片2:换 SegmentedControl 后语义不变)。
        auto* transSeg = w.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("ssTransitionSeg"));
        QVERIFY(transSeg);
        QCOMPARE(transSeg->count(), 4);
        transSeg->setCurrentIndex(3);
        QCOMPARE(w.currentSettingsForTest().transition, 3);
    }

    // 回归(Codex review):持久化 shuffle=true 读入后控制条随机钮应勾选,
    // 设置浮层顺序段同步。
    void persistedShuffleSyncsUi() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("SlideShufflePersist"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowSettings in;
        in.shuffle = true;
        SlideshowWindow w(ctx.imageSources(), paths, 0, in);
        QCOMPARE(w.controllerForTest()->order(),
                 SlideshowController::Order::Shuffle);
        auto* shuffleBtn = w.findChild<QPushButton*>(QStringLiteral("ssShuffle"));
        QVERIFY(shuffleBtn);
        QVERIFY(shuffleBtn->isChecked());
        auto* orderSeg = w.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("ssOrderSeg"));
        QVERIFY(orderSeg);
        QCOMPARE(orderSeg->currentIndex(), 1);
    }

    // S-SLIDE 片2:浮层 UI-Kit 收编——间隔滑杆实体为 JanusSlider;
    // Ken Burns/循环/信息为 JanusSwitch 胶囊;镜像开关与控制条钮双向同步。
    void popoverUsesUiKitAndMirrorsControlBar() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("SlideKit"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();
        // 间隔滑杆:objectName/QSlider 契约保持,实体为 JanusSlider。
        auto* slider = w.findChild<QSlider*>(QStringLiteral("ssIntervalSlider"));
        QVERIFY(slider);
        QVERIFY(qobject_cast<janus::uikit::JanusSlider*>(slider));
        // Ken Burns:JanusSwitch(QCheckBox 契约)。
        auto* kb = w.findChild<QCheckBox*>(QStringLiteral("ssKenBurns"));
        QVERIFY(kb);
        QVERIFY(kb->isChecked());   // 设计默认开
        kb->setChecked(false);
        QVERIFY(!w.currentSettingsForTest().kenBurns);
        // 循环镜像开关 ↔ 控制条循环钮双向同步。
        auto* loopSw = w.findChild<QCheckBox*>(QStringLiteral("ssLoopSwitch"));
        auto* loopBtn = w.findChild<QPushButton*>(QStringLiteral("ssLoop"));
        QVERIFY(loopSw && loopBtn);
        QCOMPARE(loopSw->isChecked(), loopBtn->isChecked());
        loopSw->setChecked(!loopSw->isChecked());
        QCOMPARE(loopBtn->isChecked(), loopSw->isChecked());
        loopBtn->toggle();
        QCOMPARE(loopSw->isChecked(), loopBtn->isChecked());
        // 信息镜像开关 → 顶栏显隐(走控制条钮既有语义)。
        auto* infoSw = w.findChild<QCheckBox*>(QStringLiteral("ssInfoSwitch"));
        auto* top = w.findChild<QWidget*>(QStringLiteral("ssTopBar"));
        QVERIFY(infoSw && top);
        QVERIFY(top->isVisible());
        infoSw->setChecked(false);
        QVERIFY(!top->isVisible());
        // 复核修正 H1:HUD 调色板必须直达自绘件(样式表在场时不向子树可靠
        // 传播)——滑杆/开关的 Highlight 是青锚点、Window 是浮层深底。
        QVERIFY(slider->palette().color(QPalette::Highlight)
                != QApplication::palette().color(QPalette::Highlight)
                || slider->palette().color(QPalette::Window)
                       == QColor(18, 20, 26));
        QCOMPARE(slider->palette().color(QPalette::Window), QColor(18, 20, 26));
        QCOMPARE(kb->palette().color(QPalette::Window), QColor(18, 20, 26));
        // 复核修正 M2:分段选中钮须有可见底(局部 QSS 曾把 janusSegment
        // 盖成纯透明)——渲染选中段,中心像素亮于未选段。
        auto* orderSeg2 = w.findChild<janus::ui::SegmentedControl*>(
            QStringLiteral("ssOrderSeg"));
        QVERIFY(orderSeg2);
        const auto segBtns = orderSeg2->findChildren<QPushButton*>();
        QVERIFY(segBtns.size() >= 2);
        QPushButton* on = nullptr;
        QPushButton* off = nullptr;
        for (auto* b : segBtns) (b->isChecked() ? on : off) = b;
        QVERIFY(on && off);
        const auto centerLuma = [](QPushButton* b) {
            QImage img(b->size(), QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(18, 20, 26));   // 浮层深底作底色
            b->render(&img);
            const QColor c = img.pixelColor(b->width() / 2, b->height() / 2);
            return c.red() + c.green() + c.blue();
        };
        QVERIFY2(centerLuma(on) > centerLuma(off) + 24,
                 qPrintable(QStringLiteral("on=%1 off=%2")
                                .arg(centerLuma(on)).arg(centerLuma(off))));
    }

    // 复核修正 H2/M1:图标键读屏名齐备;字号变化经 refreshHudMetrics 重施
    // 尺寸(FontChange 钩子)。
    void hudAccessibleNamesAndFontRefresh() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("SlideA11y"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();
        for (const char* n : {"ssPrev", "ssPlay", "ssNext", "ssLoop",
                              "ssShuffle", "ssInfo", "ssSettings", "ssClose"}) {
            auto* b = w.findChild<QPushButton*>(QLatin1String(n));
            QVERIFY2(b, n);
            QVERIFY2(!b->accessibleName().isEmpty(), n);
        }
        for (const char* n : {"ssKenBurns", "ssLoopSwitch", "ssInfoSwitch"}) {
            auto* sw = w.findChild<QCheckBox*>(QLatin1String(n));
            QVERIFY2(sw, n);
            QVERIFY2(!sw->accessibleName().isEmpty(), n);
        }
        // 字号放大 → 播放键按新字高重算(旧值 2.78×fh 同步变大)。
        auto* play = w.findChild<QPushButton*>(QStringLiteral("ssPlay"));
        const int before = play->width();
        QFont f = w.font();
        if (f.pixelSize() > 0) f.setPixelSize(f.pixelSize() * 2);
        else f.setPointSizeF(f.pointSizeF() * 2);
        w.setFont(f);
        QCoreApplication::processEvents();
        QVERIFY2(play->width() > before,
                 qPrintable(QStringLiteral("%1 -> %2")
                                .arg(before).arg(play->width())));
    }

    // 信息浮层:EXIF 行控件存在;信息开关隐藏顶栏。
    void infoOverlayToggle() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SlideInfo"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();
        QVERIFY(w.findChild<QLabel*>(QStringLiteral("ssExif")));
        auto* infoBtn = w.findChild<QPushButton*>(QStringLiteral("ssInfo"));
        auto* top = w.findChild<QWidget*>(QStringLiteral("ssTopBar"));
        QVERIFY(infoBtn && top);
        QVERIFY(top->isVisible());
        infoBtn->click();
        QVERIFY(!top->isVisible());

        // 分段进度条与时间读数存在(0:00 / 0:05 形态)。
        QVERIFY(w.findChild<QWidget*>(QStringLiteral("ssTicks")));
        auto* time = w.findChild<QLabel*>(QStringLiteral("ssTime"));
        QVERIFY(time);
        QVERIFY(time->text().contains(QStringLiteral(" / ")));

        // 离屏视觉核对。
        if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
            infoBtn->click();   // 恢复顶栏
            QTest::qWait(200);
            w.grab().save(QString::fromLocal8Bit(snapDir)
                          + QStringLiteral("/slideshow_offscreen.png"));
        }
    }

    // D9 放映中收藏:服务注入前按钮隐藏;注入后可见,点击/F 键 toggle
    // 并随换片刷新收藏态。
    void favoriteButtonToggleAndFollowsIndex() {
        struct FakeFavorites final : janus::plugin::IFavoritesService {
            QStringList starred;
            bool contains(const QString& p) const override { return starred.contains(p); }
            bool toggle(const QString& p) override {
                if (starred.removeAll(p) > 0) return false;
                starred << p;
                return true;
            }
            QStringList allPaths() const override { return starred; }
        };

        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png"))};
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("SlideFav"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowWindow w(ctx.imageSources(), paths, 0, defaults());
        w.showFullScreen();
        auto* favBtn = w.findChild<QPushButton*>(QStringLiteral("ssFavorite"));
        QVERIFY(favBtn);
        QVERIFY(!favBtn->isVisible());   // 无服务:隐藏

        FakeFavorites fake;
        fake.starred << paths.at(1);     // b.png 预置收藏
        bool serviceUp = true;           // 模拟插件装载/卸载
        w.setFavoritesProvider([&fake, &serviceUp]() {
            return serviceUp ? &fake : nullptr;
        });
        QVERIFY(favBtn->isVisible());
        QVERIFY(favBtn->toolTip().contains(QStringLiteral("收藏")));

        favBtn->click();                 // 收藏 a.png
        QVERIFY(fake.starred.contains(paths.at(0)));
        QVERIFY(favBtn->toolTip().contains(QStringLiteral("取消收藏")));

        w.controllerForTest()->next();   // 换到 b.png:预置收藏态回显
        QVERIFY(favBtn->toolTip().contains(QStringLiteral("取消收藏")));

        QTest::keyClick(&w, Qt::Key_F);  // F 键取消收藏 b.png
        QVERIFY(!fake.starred.contains(paths.at(1)));
        QVERIFY(favBtn->toolTip().contains(QStringLiteral("收藏 (F)")));

        // 服务注销(插件运行时卸载):换片触发的刷新使按钮隐藏,不悬空。
        serviceUp = false;
        w.controllerForTest()->next();
        QVERIFY(!favBtn->isVisible());

        // 服务注销后的 F 键:不 toggle、顺手隐藏残留 ★(外部刷新兜底)。
        serviceUp = true;
        w.controllerForTest()->next();     // 重新可见
        QVERIFY(favBtn->isVisible());
        serviceUp = false;                 // 模拟此刻插件卸载(无广播到达)
        QTest::keyClick(&w, Qt::Key_F);
        QVERIFY(!favBtn->isVisible());
        // 外部刷新入口(MainWindow 订阅 favorites.changed 转调)同效。
        serviceUp = true;
        w.refreshFavoritesState();
        QVERIFY(favBtn->isVisible());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(SlideshowWindow, SlideshowWindowTest)
#include "SlideshowWindowTest.moc"
