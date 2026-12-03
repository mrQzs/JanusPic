// F18 片1:MainWindow 动画集成 E2E——固化既有语义(88ebf2e/FR-IO-4 落地,
// 此前只有 ImageView 级测试,集成层零回归网)。观察面:QMovie 经
// findChild 探测(setMovie 将其 parent 到 ImageView,stopMovie 会 delete,
// 存在性=动画通道活跃);像素经 IImageEditUiService::currentImage;动作经
// objectName。覆盖:动画 GIF/WebP 开→播;切静态图停播;动画开图清编辑
// 历史;动画态编辑冻结为静帧(首个编辑为不可撤基态);单帧 GIF 保持
// 静态可编辑(探测优化的行为兼容闸)。

#include "janus/ui/MainWindow.h"
#include <QHash>
#include <QElapsedTimer>
#include "janus/uikit/IImageEditUiService.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"

#include "AnimFixtures.h"

#include <QtTest>
#include <QDialog>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QMovie>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSlider>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color) {
    QImage image(64, 48, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("写测试图失败: %s", qPrintable(path));
    return path;
}

QImage tile(QColor c) {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return values.value(k, d);
    }
    void set(const QString& k, const QVariant& v) override { values.insert(k, v); }
    void remove(const QString& k) override { values.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

}  // namespace

class MainWindowAnimationTest : public QObject {
    Q_OBJECT

    // 环境与等待惯例复用 MainWindowUndoTest(openedProbe=actFileRename,
    // 像素+探针合取判就绪;详见该文件注释与记忆 mainwindow-open-then-act-test-race)。
    struct Env {
        FakeConfig cfg;
        std::unique_ptr<core::CoreContext> ctx;
        std::unique_ptr<ui::MainWindow> window;
        uikit::IImageEditUiService* edit = nullptr;
        QAction* undoAct = nullptr;
        QAction* redoAct = nullptr;
        QAction* openedProbe = nullptr;
    };

    bool makeEnv(Env& e, const QString& firstImage) {
        e.ctx = std::make_unique<core::CoreContext>(&base::Logger::instance(), &e.cfg);
        e.ctx->registerBuiltinImageSources();
        e.window = std::make_unique<ui::MainWindow>(e.ctx.get());
        e.edit = e.ctx->services()->get<uikit::IImageEditUiService>();
        e.undoAct = e.window->findChild<QAction*>(QStringLiteral("actEditUndo"));
        e.redoAct = e.window->findChild<QAction*>(QStringLiteral("actEditRedo"));
        e.openedProbe = e.window->findChild<QAction*>(QStringLiteral("actFileRename"));
        if (!e.edit || !e.undoAct || !e.redoAct || !e.openedProbe) return false;
        e.window->openImage(firstImage);
        return true;
    }

    // 动画通道就绪 = opened 处理器已创建 QMovie 且起播。窗口内唯一 QMovie
    // 即画布动画(MainWindow 及其子部件不再有其他 QMovie 使用点)。
    static QMovie* movieOf(Env& e) { return e.window->findChild<QMovie*>(); }

    static bool waitMovieRunning(Env& e, int timeoutMs = 5000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            QMovie* m = movieOf(e);
            if (m && m->state() == QMovie::Running) return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

    static bool waitMovieGone(Env& e, int timeoutMs = 5000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            if (!movieOf(e)) return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

    // 静态图就绪(像素+opened 探针合取;动画帧像素交替,勿用于动画)。
    static bool waitPixel(Env& e, QColor expect, int timeoutMs = 5000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            const QImage img = e.edit->currentImage();
            if (!img.isNull() && img.pixelColor(0, 0) == expect
                && e.openedProbe && e.openedProbe->isEnabled())
                return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

    static bool waitUndoDisabled(Env& e, int timeoutMs = 5000) {
        QElapsedTimer t; t.start();
        while (t.elapsed() < timeoutMs) {
            if (!e.undoAct->isEnabled()) return true;
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        }
        return false;
    }

private slots:
    void frameCountPoolApplicationExitIsClean() {
        // The child really destroys QApplication and unloads janus-ui.dll.
        // A wait added only to this test's cleanup would hide the product bug.
        QProcess child;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("QT_FORCE_STDERR_LOGGING"), QStringLiteral("1"));
        child.setProcessEnvironment(environment);
        QStringList childArgs;
#ifdef JANUS_SUITE_BUILD
        childArgs << QStringLiteral("--suite") << QStringLiteral("MainWindowAnimation");
#endif
        childArgs << QStringLiteral("openAnimatedGifPlaysAndDisablesUndo");
        child.start(QCoreApplication::applicationFilePath(), childArgs);
        QVERIFY(child.waitForStarted(5000));
        QVERIFY(child.waitForFinished(15000));
        const QByteArray diagnostics = child.readAllStandardOutput() + child.readAllStandardError();
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QVERIFY2(child.exitCode() == 0, diagnostics.constData());
        QVERIFY2(!diagnostics.contains("QWaitCondition: Destroyed while threads are still waiting"),
                 diagnostics.constData());
        QVERIFY2(!diagnostics.contains("QThread: Destroyed while thread"), diagnostics.constData());
    }
    void openAnimatedGifPlaysAndDisablesUndo() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, animfx::writeAnimGif(QDir(tmp.path()))));
        QVERIFY(waitMovieRunning(e));
        QVERIFY(e.openedProbe->isEnabled());     // opened 接线已完成
        QVERIFY(!e.undoAct->isEnabled());        // 动画不参与编辑撤销
        QVERIFY(!e.redoAct->isEnabled());

        // 帧确实在推进(非仅显示首帧——F18 痛点的直接断言)。
        QMovie* m = movieOf(e);
        QVERIFY(m);
        QSignalSpy frames(m, &QMovie::frameChanged);
        QVERIFY(frames.isValid());
        QTRY_VERIFY_WITH_TIMEOUT(frames.count() >= 2, 5000);
        // 显示源随帧推进(设计一审低9:证 ImageView 集成而非仅 QMovie 在动):
        // 夹具第 2 帧为黑,当前帧真值必在某时刻翻黑。
        QTRY_VERIFY_WITH_TIMEOUT(
            e.edit->currentImage().pixelColor(0, 0) == QColor(Qt::black), 5000);
    }

    // F18 HUD 片2:动画态 HUD 追加 格式/帧率/帧数/时长/循环 行 + 播放中
    // live 绿点;暂停点灭;切静态图动画行消失(回常规字段)。
    void hudShowsAnimationRowsAndLiveDot() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        e.cfg.set(QStringLiteral("ui/hudEnabled"), true);   // 建窗前置 HUD 开
        QVERIFY(makeEnv(e, animfx::writeAnimGif(QDir(tmp.path()))));
        QVERIFY(waitMovieRunning(e));
        auto* hud = e.window->findChild<QLabel*>(QStringLiteral("hudLabel"));
        QVERIFY(hud);
        // B3-01:动图行并成「格式 GIF · N fps」「帧 N 帧 · 时长 · 循环」;播放状态在状态栏帧段。
        QTRY_VERIFY_WITH_TIMEOUT(hud->text().contains(QStringLiteral("GIF")), 5000);
        // 帧数后台计数(复核 高1),就绪后经 playStateChanged 刷新 HUD。
        QTRY_VERIFY_WITH_TIMEOUT(hud->text().contains(QStringLiteral("2 帧")),
                                 5000);
        QVERIFY(hud->text().contains(QStringLiteral("fps")));
        QVERIFY(hud->text().contains(QStringLiteral("循环")));
        QVERIFY(!hud->isHidden());
        // 播放中 / 暂停(经 QMovie 原生 API,适配器转发状态)写在状态栏帧段。
        auto* frameSeg = e.window->findChild<QLabel*>(QStringLiteral("sbFrame"));
        QVERIFY(frameSeg);
        QTRY_VERIFY_WITH_TIMEOUT(frameSeg->text().contains(QStringLiteral("播放中")), 5000);
        QMovie* m = movieOf(e);
        QVERIFY(m);
        m->setPaused(true);
        QTRY_VERIFY_WITH_TIMEOUT(frameSeg->text().contains(QStringLiteral("已暂停")), 5000);
        // 切静态图 → 动画行消失,HUD 回常规字段。
        const QString png =
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("still.png"));
        QVERIFY(tile(Qt::green).save(png, "PNG"));
        e.window->openImage(png);
        QVERIFY(waitPixel(e, Qt::green));
        QTRY_VERIFY_WITH_TIMEOUT(
            !hud->text().contains(QStringLiteral("GIF")), 5000);
        QVERIFY(!hud->text().contains(QStringLiteral("fps")));
    }

    // F18 片3:playbar 显隐与控制——动画在场即显;播放键暂停;帧数后台
    // 就绪后 scrub 可用;逐帧步进推帧;切静态图隐藏。
    void playbackBarShowsAndControls() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, animfx::writeAnimGif(QDir(tmp.path()))));
        QVERIFY(waitMovieRunning(e));
        auto* bar = e.window->findChild<QWidget*>(
            QStringLiteral("playbackBar"));
        QVERIFY(bar);
        QTRY_VERIFY_WITH_TIMEOUT(!bar->isHidden(), 5000);
        auto* play = bar->findChild<QToolButton*>(
            QStringLiteral("playbarPlay"));
        QVERIFY(play);
        play->click();
        QMovie* m = movieOf(e);
        QVERIFY(m);
        QTRY_VERIFY_WITH_TIMEOUT(m->state() == QMovie::Paused, 5000);
        // 帧数后台就绪 → scrub 解锁;逐帧步进推帧(末帧回卷)。
        auto* scrub = bar->findChild<QSlider*>(QStringLiteral("playbarScrub"));
        QVERIFY(scrub);
        QTRY_VERIFY_WITH_TIMEOUT(scrub->isEnabled(), 5000);
        const int at = m->currentFrameNumber();
        bar->findChild<QToolButton*>(QStringLiteral("playbarStepFwd"))->click();
        QTRY_COMPARE_WITH_TIMEOUT(m->currentFrameNumber(), (at + 1) % 2, 5000);
        // 播放键图标随态:此刻应显「播放」名(暂停态)。
        QCOMPARE(play->accessibleName(), QStringLiteral("播放"));
        // B3-06:键位提示丸不再显示(规则 6,键位在按钮提示里)。
        auto* hint = e.window->findChild<QLabel*>(
            QStringLiteral("playbarKbdHint"));
        QVERIFY(hint);
        QVERIFY(hint->isHidden());
        // 片5:离屏视觉快照(人工目检用,设 JANUS_SNAP_DIR 才导出)。
        if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR");
            !snapDir.isEmpty()) {
            e.window->resize(900, 640);
            e.window->show();   // 显示后 viewport Resize 才会触发 relayout
            QVERIFY(QTest::qWaitForWindowExposed(e.window.get()));
            QTest::qWait(200);
            e.window->grab().save(QString::fromLocal8Bit(snapDir)
                                  + QStringLiteral("/anim_playbar.png"));
        }
        // 切静态图 → playbar 隐藏。
        const QString png =
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("s2.png"));
        QVERIFY(tile(Qt::green).save(png, "PNG"));
        e.window->openImage(png);
        QVERIFY(waitPixel(e, Qt::green));
        QTRY_VERIFY_WITH_TIMEOUT(bar->isHidden(), 5000);
    }

    // F18 片4:动图键位(空格/,/. 仅动画在场)+ 状态栏帧读数段。
    void animKeysAndStatusFrameReadout() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, animfx::writeAnimGif(QDir(tmp.path()))));
        QVERIFY(waitMovieRunning(e));
        auto* sbFrame = e.window->findChild<QLabel*>(QStringLiteral("sbFrame"));
        QVERIFY(sbFrame);
        QTRY_VERIFY_WITH_TIMEOUT(!sbFrame->isHidden(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(sbFrame->text().startsWith(QStringLiteral("帧")),
                                 5000);
        // 帧数后台就绪 → 总数补齐「/ 2」。
        QTRY_VERIFY_WITH_TIMEOUT(sbFrame->text().contains(QStringLiteral("/ 2")),
                                 5000);
        auto* toggle = e.window->findChild<QAction*>(
            QStringLiteral("actAnimTogglePlay"));
        auto* fwd = e.window->findChild<QAction*>(
            QStringLiteral("actAnimStepFwd"));
        QVERIFY(toggle && fwd);
        QVERIFY(toggle->isEnabled());
        toggle->trigger();                       // 空格语义:暂停
        QMovie* m = movieOf(e);
        QVERIFY(m);
        QTRY_VERIFY_WITH_TIMEOUT(m->state() == QMovie::Paused, 5000);
        const int at = m->currentFrameNumber();
        fwd->trigger();                          // 「.」逐帧
        QTRY_COMPARE_WITH_TIMEOUT(m->currentFrameNumber(), (at + 1) % 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(
            sbFrame->text().startsWith(
                QStringLiteral("帧 %1").arg((at + 1) % 2 + 1)), 5000);
        // 切静态图 → 键位禁用、帧段隐藏。
        const QString png =
            QDir(tmp.path()).absoluteFilePath(QStringLiteral("s3.png"));
        QVERIFY(tile(Qt::green).save(png, "PNG"));
        e.window->openImage(png);
        QVERIFY(waitPixel(e, Qt::green));
        QTRY_VERIFY_WITH_TIMEOUT(!toggle->isEnabled(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(sbFrame->isHidden(), 5000);
    }

    void openAnimatedWebpPlays() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = animfx::writeAnimatedWebp(QDir(tmp.path()));
        QVERIFY2(!path.isEmpty(), "动画 WebP 夹具组装失败");
        Env e;
        QVERIFY(makeEnv(e, path));
        QVERIFY(waitMovieRunning(e));
        QVERIFY(!e.undoAct->isEnabled());
    }

    void switchToStaticStopsMovie() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString stat = writeImage(dir, QStringLiteral("a.png"), Qt::green);
        Env e;
        QVERIFY(makeEnv(e, animfx::writeAnimGif(dir)));
        QVERIFY(waitMovieRunning(e));

        e.window->openImage(stat);               // 切静态图
        QVERIFY(waitPixel(e, Qt::green));
        QVERIFY(waitMovieGone(e));               // stopMovie 已销毁动画体
    }

    void animatedOpenClearsEditHistory() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        Env e;
        QVERIFY(makeEnv(e, writeImage(dir, QStringLiteral("a.png"), Qt::blue)));
        QVERIFY(waitPixel(e, Qt::blue));
        QVERIFY(e.edit->applyImage(tile(Qt::red)));   // 静态图上有历史
        QVERIFY(e.undoAct->isEnabled());

        QTimer::singleShot(0, e.window.get(), [&e] {
            auto* box = e.window->findChild<QDialog*>(QStringLiteral("unsavedEditsBox"));
            auto* discard = box ? box->findChild<QPushButton*>(QStringLiteral("discardEdits")) : nullptr;
            if (!discard) qFatal("Expected unsaved-edit confirmation");
            discard->click();
        });
        e.window->openImage(animfx::writeAnimGif(dir));
        QVERIFY(waitMovieRunning(e));
        QVERIFY(waitUndoDisabled(e));            // 换动画图历史作废
        QVERIFY(!e.redoAct->isEnabled());
    }

    void editDuringAnimationFreezesFrame() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, animfx::writeAnimGif(QDir(tmp.path()))));
        QVERIFY(waitMovieRunning(e));

        // 动画态编辑:冻结为编辑结果静帧,动画体销毁(applyImage 对 QMovie
        // 帧语义未定义,产品语义=取当前帧编辑,详见 kDocumentOpened 注释)。
        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(waitMovieGone(e));
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
        // 首个编辑成为不可撤基态(EditUndoStack::pushState 无基态起链)。
        QVERIFY(!e.undoAct->isEnabled());

        // 第二次编辑起可撤,撤回到冻结帧——语义闭环。
        QVERIFY(e.edit->applyImage(tile(Qt::yellow)));
        QVERIFY(e.undoAct->isEnabled());
        e.undoAct->trigger();
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }

    void singleFrameGifIsStaticAndEditable() {
        // 探测优化(qgif 去 imageCount 全扫)的行为兼容闸:单帧 GIF 仍走
        // 静态通道——不建 QMovie、开图即有撤销基态、编辑可撤销。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        Env e;
        QVERIFY(makeEnv(e, animfx::writeSingleGif(QDir(tmp.path()))));
        QVERIFY(waitPixel(e, Qt::white));
        QVERIFY(!movieOf(e));                    // 未进动画通道

        QVERIFY(e.edit->applyImage(tile(Qt::red)));
        QVERIFY(e.undoAct->isEnabled());         // 有基态:首个编辑即可撤
        e.undoAct->trigger();
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::white));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowAnimation, MainWindowAnimationTest)
#include "MainWindowAnimationTest.moc"
