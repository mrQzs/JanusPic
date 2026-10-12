#include "SlideshowWindow.h"
#include "SlideshowController.h"
#include "SlideshowImageLoader.h"
#include "SlideshowMusicController.h"
#include "SegmentedControl.h"        // 片2:顺序/转场段选
#include "SlowImageSource.h"
#include "janus/ui/JanusSlider.h"    // 片2:药丸滑杆实体断言

#include "janus/core/CoreContext.h"
#include "janus/core/IImagePyramid.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/plugin/IFavoritesService.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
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
}

class SlideshowWindowTest : public QObject {
    Q_OBJECT
private slots:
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
        QVERIFY(qobject_cast<janus::ui::JanusSlider*>(slider));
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

QTEST_MAIN(SlideshowWindowTest)
#include "SlideshowWindowTest.moc"
