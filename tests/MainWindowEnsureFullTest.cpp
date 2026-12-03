// R1/T2.4(规划R1):ensure-full 全尺寸保证通道——像素外流/进编辑的入口
// 在降采样态下必须拿到全尺寸帧(经 decodeCurrentFullSync 同步重解,helper
// 更新显示基+撤销基态);全尺寸不可得(文件损毁)时敏感入口中止且零输出,
// 现帧不受打扰(设计 §6.4 失败语义)。
// 降采样态构造:session 级 setViewportHint 直调(UI 喂 hint 由 T2.5 启用,
// 本片测保护通道本身)。

#include "janus/ui/MainWindow.h"
#include <QHash>
#include <QElapsedTimer>

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QGraphicsView>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

using namespace janus;

namespace {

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

QString writeBig(const QDir& dir, const QString& name) {
    QImage img(1600, 1200, QImage::Format_RGB32);
    img.fill(QColor(90, 60, 200));
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("写测试图失败");
    return p;
}

}  // namespace

class MainWindowEnsureFullTest : public QObject {
    Q_OBJECT

    struct Env {
        FakeConfig cfg;
        std::unique_ptr<core::CoreContext> ctx;
        std::unique_ptr<ui::MainWindow> window;
    };

    // 开图到已上屏,再构造降采样态(hint→invalidate→重开→帧为缩小版)。
    static bool makeDownscaled(Env& e, const QString& path) {
        e.ctx = std::make_unique<core::CoreContext>(&base::Logger::instance(), &e.cfg);
        e.ctx->registerBuiltinImageSources();
        e.window = std::make_unique<ui::MainWindow>(e.ctx.get());
        e.window->show();
        if (!QTest::qWaitForWindowExposed(e.window.get())) return false;

        auto* doc = e.ctx->document();
        doc->setViewportHint(QSize(200, 150));   // 1600×1200 → 400×300
        e.window->openImage(path);
        QElapsedTimer t; t.start();
        while (e.window->shownPathForTest() != path && t.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        return e.window->shownPathForTest() == path && doc->currentIsDownscaled();
    }

private slots:
    // 编辑服务取帧:降采样态返回全尺寸,显示基与撤销基态同步替换。
    void editFetchRestoresFullFrame() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writeBig(QDir(tmp.path()), QStringLiteral("a.png"));
        Env e;
        QVERIFY(makeDownscaled(e, path));
        QCOMPARE(e.ctx->document()->currentImage().size(), QSize(400, 300));

        auto* edit = e.ctx->services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        const QImage img = edit->currentImage();
        QCOMPARE(img.size(), QSize(1600, 1200));            // 全尺寸交付
        QVERIFY(!e.ctx->document()->currentIsDownscaled()); // 缓存/会话帧已覆盖
        QCOMPARE(e.ctx->document()->currentImage().size(), QSize(1600, 1200));
    }

    // 复制图像命令:降采样态剪贴板拿到全尺寸像素(offscreen 剪贴板隔离)。
    void copyImageDeliversFullPixels() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writeBig(QDir(tmp.path()), QStringLiteral("b.png"));
        Env e;
        QVERIFY(makeDownscaled(e, path));

        auto* act = e.window->findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(act);
        QGuiApplication::clipboard()->clear();
        act->trigger();
        const QImage copied = QGuiApplication::clipboard()->image();
        QCOMPARE(copied.size(), QSize(1600, 1200));
    }

    // R1/T2.5 端到端:UI 喂 hint 启用后大图自然降采样;放大(zoom>1)防抖
    // 400ms 后自动全尺寸重解,帧替换且视图经 P13 恢复。
    void zoomSharpenRestoresFullResolution() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writeBig(QDir(tmp.path()), QStringLiteral("z.png"));
        Env e;
        e.ctx = std::make_unique<core::CoreContext>(&base::Logger::instance(), &e.cfg);
        e.ctx->registerBuiltinImageSources();
        e.window = std::make_unique<ui::MainWindow>(e.ctx.get());
        e.window->resize(500, 400);   // 视口 ~480×300 → 1600×1200 必降采样
        e.window->show();
        QVERIFY(QTest::qWaitForWindowExposed(e.window.get()));

        e.window->openImage(path);
        QElapsedTimer t; t.start();
        while (e.window->shownPathForTest() != path && t.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QCOMPARE(e.window->shownPathForTest(), path);
        QVERIFY2(e.ctx->document()->currentIsDownscaled(),
                 "UI hint 启用后大图应降采样(viewport Resize 喂点)");

        // 放大到 2×(zoom>1)→ 防抖 400ms → requestFullResolution → 帧替换
        auto* canvas = qobject_cast<QGraphicsView*>(e.window->centralWidget());
        QVERIFY(canvas);
        QMetaObject::invokeMethod(canvas, "actualSize", Qt::DirectConnection);
        QMetaObject::invokeMethod(canvas, "zoomIn", Qt::DirectConnection);
        QTRY_VERIFY_WITH_TIMEOUT(
            e.ctx->document()->currentImage().size() == QSize(1600, 1200), 8000);
        QVERIFY(!e.ctx->document()->currentIsDownscaled());
    }

    // R1/T2.4 复核(高,数据丢失钉):全尺寸帧超单帧缓存预算(put 被拒)
    // 时,ensure 后 currentIsDownscaled 必须为 false(真值不依赖缓存条目)
    // ——修前误判为 true,保存时 helper 会再次从磁盘解原图覆盖用户编辑。
    void oversizedFullFrameClearsDownscaledFlag() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writeBig(QDir(tmp.path()), QStringLiteral("d.png"));
        Env e;
        QVERIFY(makeDownscaled(e, path));
        // 单帧上限 4MB < 1600×1200 ARGB32(~7.3MB):全尺寸帧无法入缓存
        e.ctx->document()->setCacheBudget(64LL * 1024 * 1024, 4LL * 1024 * 1024);

        auto* edit = e.ctx->services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QCOMPARE(edit->currentImage().size(), QSize(1600, 1200));
        QVERIFY2(!e.ctx->document()->currentIsDownscaled(),
                 "超预算帧不入缓存时真值误判=保存覆盖编辑的数据丢失链");
    }

    // R1/T2.4 复核(高):旋转态下 ensure 不得复位朝向——复制输出旋转后
    // 像素(P13 记忆包夹 setImage)。
    void rotatedCopyKeepsOrientation() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writeBig(QDir(tmp.path()), QStringLiteral("r.png"));
        Env e;
        QVERIFY(makeDownscaled(e, path));

        auto* canvas = qobject_cast<QGraphicsView*>(e.window->centralWidget());
        QVERIFY(canvas);
        QMetaObject::invokeMethod(canvas, "rotateRight", Qt::DirectConnection);

        auto* act = e.window->findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(act);
        QGuiApplication::clipboard()->clear();
        act->trigger();
        const QImage copied = QGuiApplication::clipboard()->image();
        QCOMPARE(copied.size(), QSize(1200, 1600));   // 旋转 90° 后的全尺寸
    }

    // 失败分支:降采样态源文件损毁 → ensure 失败 → 中止且零输出,现帧不动。
    void ensureFailureAbortsWithoutDowngrade() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = writeBig(QDir(tmp.path()), QStringLiteral("c.png"));
        Env e;
        QVERIFY(makeDownscaled(e, path));

        auto* canvas = qobject_cast<QGraphicsView*>(e.window->centralWidget());
        QVERIFY(canvas);
        QVERIFY(QMetaObject::invokeMethod(canvas, "rotateRight", Qt::DirectConnection));
        {   // 损毁源文件(全解必败;缓存中的降采样帧仍在显示)
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("broken");
        }
        auto* act = e.window->findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(act);
        QImage sentinel(7, 9, QImage::Format_RGB32);
        sentinel.fill(Qt::cyan);
        QGuiApplication::clipboard()->setImage(sentinel);
        act->trigger();
        QCOMPARE(QGuiApplication::clipboard()->image(), sentinel);
        const auto output = e.window->ensureFullOrientedCurrentImage();
        QVERIFY(!output.fullAvailable);
        QVERIFY2(output.image.isNull(), "全尺寸不可得时不得输出降采样帧");
        QVERIFY(e.ctx->document()->currentIsDownscaled());
        QCOMPARE(e.ctx->document()->currentImage().size(), QSize(400, 300));
        QVERIFY(e.window->canvasHasImageForTest());   // 现帧不受打扰
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MainWindowEnsureFull) {
    QApplication app(argc, argv);
    MainWindowEnsureFullTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowEnsureFullTest.moc"
