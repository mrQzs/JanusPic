// B2 跨层放映通道端到端:eventBus 发 slideshow.requested → MainWindow
// 订阅并起 SlideshowWindow;再次请求关旧开新;空列表忽略;startIndex
// 越界/负值钳制(经 ssCounter 文本断言);worker 线程 publish 也走
// queued 转发落 UI 线程;窗口销毁后 publish 不崩。
// SlideshowWindow 是 ui 私有类(无导出符号),按 className 匹配。

#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/plugin/EventBus.h"
#include "SlowImageSource.h"

#include <QtTest>
#include <QApplication>
#include <QAction>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QCheckBox>
#include <QListWidget>
#include <QSlider>
#include <QTemporaryDir>
#include <QPointer>

#include <future>
#include <memory>

using namespace janus;

namespace {

class MemoryConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

QString writePng(const QDir& dir, const QString& name) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("failed to write test image: %s", qPrintable(p));
    return p;
}

QList<QWidget*> slideshowWindows(QWidget& root) {
    QList<QWidget*> out;
    const auto widgets = root.findChildren<QWidget*>();
    for (QWidget* w : widgets)
        if (QByteArray(w->metaObject()->className())
                .endsWith("SlideshowWindow"))
            out << w;
    return out;
}

QString counterText(QWidget* slideshow) {
    auto* label = slideshow->findChild<QLabel*>(QStringLiteral("ssCounter"));
    return label ? label->text() : QString();
}

void publishRequest(core::CoreContext& ctx, const QStringList& paths,
                    int startIndex = INT_MIN) {
    QVariantMap payload{{QStringLiteral("paths"), paths}};
    if (startIndex != INT_MIN)
        payload.insert(QStringLiteral("startIndex"), startIndex);
    ctx.eventBus()->publish(
        QString::fromUtf8(core::topics::kSlideshowRequested), payload);
}

}  // namespace

class SlideshowRequestE2ETest : public QObject {
    Q_OBJECT
private slots:
    void parentDestructionSavesMusicPreferences() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QStringList pictures{writePng(QDir(tmp.path()), QStringLiteral("parent.png"))};
        MemoryConfig cfg;
        cfg.set(QStringLiteral("ui/slideshow/musicEnabled"), false);
        core::CoreContext ctx(&base::Logger::instance(), &cfg); ctx.registerBuiltinImageSources();
        auto window = std::make_unique<ui::MainWindow>(&ctx);
        publishRequest(ctx, pictures);
        QTRY_COMPARE(slideshowWindows(*window).size(), 1);
        QPointer<QWidget> show = slideshowWindows(*window).first();
        auto* volume = show->findChild<QSlider*>(QStringLiteral("ssMusicVolume")); QVERIFY(volume);
        volume->setValue(61);
        window.reset();
        QVERIFY(show.isNull());
        QCOMPARE(cfg.get(QStringLiteral("ui/slideshow/musicVolume")).toInt(), 61);
    }
    void closingDuringDecodeAllowsImmediateF5Restart() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writePng(QDir(tmp.path()), QStringLiteral("slow-restart.png"));
        MemoryConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg); ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx); window.resize(800, 600); window.show();
        window.openImage(path);
        QTRY_COMPARE(window.shownPathForTest(), path);
        QTRY_VERIFY(!ctx.navigator()->isScanning());
        ctx.imageSources()->registerSource(std::make_shared<test::SlowImageSource>(QStringLiteral("slow-restart.png"), 500, QSize(32, 24)));
        publishRequest(ctx, {path});
        QTRY_COMPARE(slideshowWindows(window).size(), 1);
        QPointer<QWidget> old = slideshowWindows(window).first();
        old->close(); // Still owns an asynchronous decode watcher.
        QVERIFY(old && !old->isVisible());
        QAction* f5 = nullptr;
        for (auto* action : window.findChildren<QAction*>())
            if (action->shortcut() == QKeySequence(Qt::Key_F5)) { f5 = action; break; }
        QVERIFY(f5); f5->trigger();
        bool freshVisible = false;
        for (auto* show : slideshowWindows(window))
            if (show != old && show->isVisible()) { freshVisible = true; show->close(); }
        QVERIFY(freshVisible);
        QTRY_COMPARE(slideshowWindows(window).size(), 0);
    }
    void musicSettingsPersistAndRestoreAcrossWindows() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QDir dir(tmp.path());
        const QStringList pictures{writePng(dir, QStringLiteral("music-slide.png"))};
        const QString first = dir.filePath(QStringLiteral("散步.wav"));
        const QString second = dir.filePath(QStringLiteral("evening.flac"));
        MemoryConfig cfg;
        cfg.set(QStringLiteral("ui/slideshow/musicFiles"), QStringList{first, first, QStringLiteral("relative.wav"), second});
        cfg.set(QStringLiteral("ui/slideshow/musicEnabled"), false);
        cfg.set(QStringLiteral("ui/slideshow/musicVolume"), 999);
        cfg.set(QStringLiteral("ui/slideshow/musicMuted"), true);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx); window.resize(800, 600); window.show();
        publishRequest(ctx, pictures);
        QTRY_COMPARE(slideshowWindows(window).size(), 1);
        QWidget* show = slideshowWindows(window).first();
        auto* list = show->findChild<QListWidget*>(QStringLiteral("ssMusicList"));
        auto* enabled = show->findChild<QCheckBox*>(QStringLiteral("ssMusicEnabled"));
        auto* volume = show->findChild<QSlider*>(QStringLiteral("ssMusicVolume"));
        auto* muted = show->findChild<QCheckBox*>(QStringLiteral("ssMusicMuted"));
        auto* loop = show->findChild<QCheckBox*>(QStringLiteral("ssMusicLoop"));
        QVERIFY(list && enabled && volume && muted && loop);
        QCOMPARE(list->count(), 2); // Missing files remain visible; duplicates/relative paths do not.
        QVERIFY(!enabled->isChecked()); QCOMPARE(volume->value(), 100); QVERIFY(muted->isChecked());
        volume->setValue(23); muted->setChecked(false); loop->setChecked(false);
        show->close();
        QTRY_COMPARE(slideshowWindows(window).size(), 0);
        QCOMPARE(cfg.get(QStringLiteral("ui/slideshow/musicFiles")).toStringList(), (QStringList{first, second}));
        QCOMPARE(cfg.get(QStringLiteral("ui/slideshow/musicVolume")).toInt(), 23);
        QVERIFY(!cfg.get(QStringLiteral("ui/slideshow/musicEnabled")).toBool());
        QVERIFY(!cfg.get(QStringLiteral("ui/slideshow/musicMuted")).toBool());
        QVERIFY(!cfg.get(QStringLiteral("ui/slideshow/musicLoop")).toBool());
        publishRequest(ctx, pictures);
        QTRY_COMPARE(slideshowWindows(window).size(), 1);
        show = slideshowWindows(window).first();
        QCOMPARE(show->findChild<QListWidget*>(QStringLiteral("ssMusicList"))->count(), 2);
        QCOMPARE(show->findChild<QSlider*>(QStringLiteral("ssMusicVolume"))->value(), 23);
        QVERIFY(!show->findChild<QCheckBox*>(QStringLiteral("ssMusicEnabled"))->isChecked());
        QVERIFY(!show->findChild<QCheckBox*>(QStringLiteral("ssMusicMuted"))->isChecked());
        QVERIFY(!show->findChild<QCheckBox*>(QStringLiteral("ssMusicLoop"))->isChecked());
        show->close(); QTRY_COMPARE(slideshowWindows(window).size(), 0);
    }
    void requestOpensReplacesClampsAndIgnoresEmpty() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QStringList setA{writePng(dir, QStringLiteral("a1.png")),
                               writePng(dir, QStringLiteral("a2.png"))};
        const QStringList setB{writePng(dir, QStringLiteral("b1.png")),
                               writePng(dir, QStringLiteral("b2.png"))};

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("SlideshowRequest"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.resize(800, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // 越界 startIndex:钳到末张(2 张 → "2 / 2")。
        publishRequest(ctx, setA, 99);
        QTRY_COMPARE(slideshowWindows(window).size(), 1);
        QWidget* first = slideshowWindows(window).first();
        QTRY_COMPARE(counterText(first), QStringLiteral("2 / 2"));

        // 第二次请求(新列表,负 startIndex 钳到首张):关旧开新。
        publishRequest(ctx, setB, -5);
        QTRY_VERIFY([&] {
            const auto shows = slideshowWindows(window);
            return shows.size() == 1 && shows.first() != first;
        }());
        QTRY_COMPARE(counterText(slideshowWindows(window).first()),
                     QStringLiteral("1 / 2"));

        // 空列表:忽略,已开的放映窗保持。
        publishRequest(ctx, QStringList{});
        QTest::qWait(80);
        QCOMPARE(slideshowWindows(window).size(), 1);

        // worker 线程 publish:经 queued 转发仍应落 UI 线程关旧开新。
        QWidget* second = slideshowWindows(window).first();
        auto done = std::async(std::launch::async,
                               [&] { publishRequest(ctx, setA, 0); });
        done.get();
        QTRY_VERIFY([&] {
            const auto shows = slideshowWindows(window);
            return shows.size() == 1 && shows.first() != second;
        }());
        QTRY_COMPARE(counterText(slideshowWindows(window).first()),
                     QStringLiteral("1 / 2"));

        slideshowWindows(window).first()->close();
        QTRY_COMPARE(slideshowWindows(window).size(), 0);
    }

    void publishAfterWindowDestroyedIsSafe() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QStringList paths{writePng(dir, QStringLiteral("c1.png"))};

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("SlideshowRequestGone"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        auto window = std::make_unique<ui::MainWindow>(&ctx);
        window->resize(800, 600);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        publishRequest(ctx, paths);
        QTRY_COMPARE(slideshowWindows(*window).size(), 1);

        window.reset();               // 窗口先于 ctx 销毁(与 main 同序)
        publishRequest(ctx, paths);   // 订阅 lambda 里 QPointer 判空兜底
        QTest::qWait(50);             // 跑一轮事件循环:不崩即通过
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(SlideshowRequestE2E, SlideshowRequestE2ETest)
#include "SlideshowRequestE2ETest.moc"
