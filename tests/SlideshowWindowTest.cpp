#include "SlideshowWindow.h"
#include "SlideshowController.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IFavoritesService.h"

#include <QApplication>
#include <QDir>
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

        // 顺序段"随机"→ 控制条随机钮 → 控制器乱序。
        auto* shuffleSeg = w.findChild<QPushButton*>(QStringLiteral("ssOrderShuffle"));
        QVERIFY(shuffleSeg);
        shuffleSeg->click();
        QCOMPARE(w.controllerForTest()->order(),
                 SlideshowController::Order::Shuffle);
        auto* shuffleBtn = w.findChild<QPushButton*>(QStringLiteral("ssShuffle"));
        QVERIFY(shuffleBtn);
        QVERIFY(shuffleBtn->isChecked());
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
        auto* shuffleSeg = w.findChild<QPushButton*>(QStringLiteral("ssOrderShuffle"));
        QVERIFY(shuffleSeg);
        QVERIFY(shuffleSeg->isChecked());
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
