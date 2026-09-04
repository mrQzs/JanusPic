#include "SlideshowWindow.h"
#include "SlideshowController.h"
#include "SegmentedControl.h"        // 片2:顺序/转场段选
#include "SlowImageSource.h"
#include "janus/ui/JanusSlider.h"    // 片2:药丸滑杆实体断言

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IFavoritesService.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFrame>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QTemporaryDir>
#include <QtTest/QtTest>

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
}

class SlideshowWindowTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        // 显式注册自定义元类型,消除 queued/字符串连接下的捕获风险。
        qRegisterMetaType<SlideshowSettings>();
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
