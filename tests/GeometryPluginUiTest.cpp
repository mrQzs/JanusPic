// P11 几何变换插件端到端：插件装载 → 旋转/翻转命令出现在菜单 → 触发后
// 当前显示图（经 IImageEditUiService 读取）像素级变换 → 撤销/重做往返。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IDocumentChangeUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QGraphicsView>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QScopeGuard>

using namespace janus;

namespace {

class DocumentChangeGuard final : public uikit::IDocumentChangeUiService {
public:
    bool allow = false;
    int calls = 0;
    bool confirmDocumentChange() override { ++calls; return allow; }
};

// 64x48，上半红下半蓝：旋转/翻转后可按象限断言。
QString writeProbeImage(const QDir& dir, const QString& name) {
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(220, 30, 30));
    for (int y = 24; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            img.setPixelColor(x, y, QColor(30, 30, 220));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write probe image");
    return path;
}

// 仅在"插件"菜单内找：内核视图菜单有同名"水平/垂直翻转"（显示级，不改源图），
// 插件的像素级命令锚定在 main_menu/plugins。
using janus::test::findPluginActionByText;

bool hasJpegtran() {
#ifdef Q_OS_WIN
    const QString bundled = QDir(QCoreApplication::applicationDirPath())
                                .absoluteFilePath(QStringLiteral("jpegtran.exe"));
    if (QFileInfo::exists(bundled)) return true;
#  ifdef JANUS_JPEGTRAN_EXECUTABLE
    const QString configured = QString::fromUtf8(JANUS_JPEGTRAN_EXECUTABLE);
    if (!configured.isEmpty() && QFileInfo::exists(configured)) return true;
#  endif
    return false;
#else
    const QString appLocal = QDir(QCoreApplication::applicationDirPath())
                                 .absoluteFilePath(QStringLiteral("jpegtran"));
    if (QFileInfo(appLocal).isExecutable()) return true;
    const QString pluginLocal = QDir(QCoreApplication::applicationDirPath())
                                    .absoluteFilePath(QStringLiteral("plugins/com.janus.geometry/jpegtran"));
    if (QFileInfo(pluginLocal).isExecutable()) return true;
    if (!QStandardPaths::findExecutable(QStringLiteral("jpegtran")).isEmpty()) return true;
#  ifdef JANUS_JPEGTRAN_EXECUTABLE
    const QString configured = QString::fromUtf8(JANUS_JPEGTRAN_EXECUTABLE);
    if (!configured.isEmpty()) {
        const QFileInfo fi(configured);
        if (fi.exists() && fi.isExecutable()) return true;
    }
#  endif
    return false;
#endif
}

}  // namespace

class GeometryPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void rotateFlipUndoRedoRoundTrip();
    void cropViaRubberBandAppliesWithUndo();
    void cropRotateWorkbenchAppliesWithUndo();
    void cropRotateWorkbenchApplySaveAsPublishes();
    void losslessJpegRotateRewritesFile();
};

void GeometryPluginUiTest::rotateFlipUndoRedoRoundTrip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeProbeImage(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("GeometryPluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.geometry"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "geometry 插件未激活");

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY2(edit, "IImageEditUiService 未注册");

    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);
    QCOMPARE(edit->currentImage().size(), QSize(64, 48));

    QAction* rotateAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rotateAct = findPluginActionByText(&window, QStringLiteral("顺时针旋转 90°"))) != nullptr, 5000);
    QAction* flipHAct = findPluginActionByText(&window, QStringLiteral("水平翻转"));
    QAction* undoAct  = findPluginActionByText(&window, QStringLiteral("撤销编辑"));
    QAction* redoAct  = findPluginActionByText(&window, QStringLiteral("重做编辑"));
    QVERIFY(flipHAct);
    QVERIFY(undoAct);
    QVERIFY(redoAct);

    // 旋转 90°：尺寸换边；原上半红 → 右半红。
    rotateAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(48, 64), 5000);
    QCOMPARE(edit->currentImage().pixelColor(40, 32), QColor(220, 30, 30));   // 右侧红
    QCOMPARE(edit->currentImage().pixelColor(8, 32),  QColor(30, 30, 220));   // 左侧蓝

    // 水平翻转：红蓝换边。
    flipHAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(8, 32),
                              QColor(220, 30, 30), 5000);
    QCOMPARE(edit->currentImage().pixelColor(40, 32), QColor(30, 30, 220));

    // 撤销翻转 → 撤销旋转 → 重做旋转。
    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(40, 32),
                              QColor(220, 30, 30), 5000);
    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(64, 48), 5000);
    QCOMPARE(edit->currentImage().pixelColor(32, 8), QColor(220, 30, 30));    // 复原：上红
    redoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(48, 64), 5000);
}

void GeometryPluginUiTest::cropViaRubberBandAppliesWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeProbeImage(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("GeometryPluginUiCrop"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* cropAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (cropAct = findPluginActionByText(&window, QStringLiteral("裁剪（自由）"))) != nullptr,
        5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销编辑"));
    QVERIFY(undoAct);

    // 中央画布是 QGraphicsView（基类公开 API 足够驱动拖拽）。
    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);

    cropAct->trigger();   // 进入圈选模式
    const auto sendMouse = [view](QEvent::Type type, const QPoint& pos,
                                  Qt::MouseButton btn, Qt::MouseButtons btns) {
        const QPointF fpos(pos);
        QMouseEvent e(type, fpos, fpos, fpos, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &e);
    };
    // 圈选源图 (8,8)-(40,32) → 裁出 33x25。
    sendMouse(QEvent::MouseButtonPress, view->mapFromScene(QPointF(8, 8)),
              Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, view->mapFromScene(QPointF(40, 32)),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, view->mapFromScene(QPointF(40, 32)),
              Qt::LeftButton, Qt::NoButton);
    QCoreApplication::processEvents();

    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(33, 25), 5000);
    // 裁剪区起于 (8,8)：左上像素应为红（原上半区）。
    QCOMPARE(edit->currentImage().pixelColor(0, 0), QColor(220, 30, 30));

    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(64, 48), 5000);
}

// 裁剪/旋转工作台端到端：触发命令打开模态对话框，singleShot 在 exec 的嵌套
// 事件循环里点“应用裁剪”，合成图经 IImageEditUiService 应用并入撤销栈。
void GeometryPluginUiTest::cropRotateWorkbenchAppliesWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeProbeImage(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("GeometryPluginUiWorkbench"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* workbenchAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (workbenchAct = findPluginActionByText(&window, QStringLiteral("裁剪 / 旋转工作台")))
            != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销编辑"));
    QVERIFY(undoAct);

    // exec() 模态阻塞：先排队一个任务进它的嵌套事件循环，找到对话框点“应用裁剪”。
    QTimer::singleShot(0, [] {
        QWidget* dlg = nullptr;
        for (int i = 0; i < 200 && !dlg; ++i) {
            dlg = QApplication::activeModalWidget();
            if (!dlg) QTest::qWait(5);
        }
        if (!dlg) return;
        if (auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("cropApply")))
            apply->click();          // → accept()，exec 返回，插件应用合成图
        else
            dlg->close();            // 兜底：避免挂起
    });
    workbenchAct->trigger();

    // 默认框对 64x48 源裁出 54x38（rot=(5,5,54,38)）；左上像素取自源 (5,5) 红区。
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(54, 38), 5000);
    QCOMPARE(edit->currentImage().pixelColor(0, 0), QColor(220, 30, 30));

    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(64, 48), 5000);
}

// B3 apply-more:工作台点「应用并另存为…」→ 图已应用 + 插件发
// save-as.requested → MainWindow 弹另存为(offscreen 非原生,由关闭器取消)。
void GeometryPluginUiTest::cropRotateWorkbenchApplySaveAsPublishes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeProbeImage(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("GeometryPluginUiSaveAs"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* workbenchAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (workbenchAct = findPluginActionByText(&window, QStringLiteral("裁剪 / 旋转工作台")))
            != nullptr, 5000);

    int saveAsRequests = 0;
    ctx.eventBus()->subscribe(
        QString::fromUtf8(core::topics::kSaveAsRequested),
        [&saveAsRequests](const QVariantMap&) { ++saveAsRequests; });

    // 关闭器:MainWindow 收到事件后会弹模态另存为对话框(offscreen 用
    // Qt 版 QFileDialog),重复定时器逮到即取消,防测试挂起。sawFileDialog
    // 记录确实弹过,排除"从未弹窗"的假绿。
    bool sawFileDialog = false;
    auto* closer = new QTimer(&window);
    closer->setInterval(50);
    QObject::connect(closer, &QTimer::timeout, closer, [closer, &sawFileDialog] {
        QWidget* m = QApplication::activeModalWidget();
        if (m && QByteArray(m->metaObject()->className()).contains("QFileDialog")) {
            sawFileDialog = true;
            m->close();
            closer->stop();
            closer->deleteLater();
        }
    });
    closer->start();

    // exec() 模态阻塞:排队进嵌套事件循环点「应用并另存为…」。
    QTimer::singleShot(0, [] {
        QWidget* dlg = nullptr;
        for (int i = 0; i < 200 && !dlg; ++i) {
            QWidget* m = QApplication::activeModalWidget();
            if (m && m->findChild<QPushButton*>(QStringLiteral("cropApplySaveAs")))
                dlg = m;
            if (!dlg) QTest::qWait(5);
        }
        if (!dlg) return;
        dlg->findChild<QPushButton*>(QStringLiteral("cropApplySaveAs"))->click();
    });
    workbenchAct->trigger();

    // 合成已移至 worker；只有结果在 GUI 线程应用成功后才发布。
    QTRY_COMPARE_WITH_TIMEOUT(saveAsRequests, 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(54, 38), 5000);
    // 另存为对话框确实弹过且已被关闭器消化,不残留模态窗。
    QTRY_VERIFY_WITH_TIMEOUT(sawFileDialog, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(QApplication::activeModalWidget() == nullptr, 5000);
}

// P11 切片 4：无损 JPEG 旋转（jpegtran，文件级）。源文件被原子替换为旋转后
// 的 JPEG（尺寸换边），文档自动重载。jpegtran.exe 随 geometry 插件部署。
void GeometryPluginUiTest::losslessJpegRotateRewritesFile() {
    // jpegtran 是可选依赖（CMake JANUS_HAS_JPEGTRAN）：未部署的构建跳过本用例。
    if (!hasJpegtran())
        QSKIP("jpegtran 未部署（可选依赖），跳过无损旋转用例");

    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString jpg = dir.absoluteFilePath(QStringLiteral("photo.jpg"));
    {
        QImage img(64, 48, QImage::Format_RGB32);
        img.fill(QColor(180, 90, 40));
        QVERIFY(img.save(jpg, "JPEG"));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("GeometryPluginUiLossless"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(jpg));
    QVERIFY(ctx.document()->open(jpg));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* losslessAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (losslessAct = findPluginActionByText(
             &window, QStringLiteral("无损旋转 JPEG 90°"))) != nullptr, 5000);
    auto* originalGuard = ctx.services()->get<uikit::IDocumentChangeUiService>();
    DocumentChangeGuard guard;
    ctx.services()->registerService<uikit::IDocumentChangeUiService>(&guard);
    const auto restoreGuard = qScopeGuard([&] {
        ctx.services()->registerService<uikit::IDocumentChangeUiService>(originalGuard);
    });
    const quint64 beforeRevision = ctx.document()->stateRevision();
    losslessAct->trigger();
    QCOMPARE(guard.calls, 1);
    QVERIFY(ctx.document()->isOpen());
    QCOMPARE(ctx.document()->stateRevision(), beforeRevision);
    QCOMPARE(ctx.document()->currentPath(), jpg);
    QCOMPARE(QImage(jpg).size(), QSize(64, 48));
    guard.allow = true;
    losslessAct->trigger();
    QCOMPARE(guard.calls, 2);

    // 文件本体被无损旋转：磁盘上的 JPEG 尺寸换边，文档重载后显示图同步。
    QTRY_COMPARE_WITH_TIMEOUT(QImage(jpg).size(), QSize(48, 64), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(48, 64), 10000);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(GeometryPluginUi) {
    QApplication app(argc, argv);
    GeometryPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "GeometryPluginUiTest.moc"
