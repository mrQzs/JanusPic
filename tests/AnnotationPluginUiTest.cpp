// P17 标注插件端到端：插件装载 → "标注：矩形（框选）"进入区域圈选 →
// 拖拽框选 → 矩形标注画到显示图 → 撤销还原。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QGraphicsView>
#include <QImage>
#include <QLabel>
#include <QCheckBox>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
#include <QPointer>
#include <QScopeGuard>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;

namespace {

QString writeSolid(const QDir& dir, const QString& name, QColor c) {
    QImage img(80, 60, QImage::Format_RGB32);
    img.fill(c);
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class AnnotationPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void rectAnnotationViaSelectionWithUndo();
    void workbenchAppliesWithUndo();
    void workbenchSurvivesLaterClassicAnnotation();
    void repeatedWorkbenchCopyKeepsHostAndSourceUnchanged();
};

void AnnotationPluginUiTest::rectAnnotationViaSelectionWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("base.png"), QColor(255, 255, 255));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("AnnotationPluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.annotation"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "annotation 插件未激活");

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* rectAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rectAct = findPluginActionByText(&window, QStringLiteral("标注：矩形"))) != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销编辑"));
    QVERIFY(undoAct);

    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);

    rectAct->trigger();
    const auto sendMouse = [view](QEvent::Type type, const QPoint& pos,
                                  Qt::MouseButton btn, Qt::MouseButtons btns) {
        const QPointF fpos(pos);
        QMouseEvent e(type, fpos, fpos, fpos, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &e);
    };
    // 框选源图 (10,10)-(50,40)，填充默认 false → 描边红框。
    sendMouse(QEvent::MouseButtonPress, view->mapFromScene(QPointF(10, 10)),
              Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, view->mapFromScene(QPointF(50, 40)),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, view->mapFromScene(QPointF(50, 40)),
              Qt::LeftButton, Qt::NoButton);
    QCoreApplication::processEvents();

    // 红框描边落在 (10,10) 附近：该处应出现偏红像素。
    QTRY_VERIFY_WITH_TIMEOUT([edit]() {
        const QImage cur = edit->currentImage();
        for (int y = 8; y <= 14; ++y)
            for (int x = 8; x <= 52; ++x) {
                const QColor c = cur.pixelColor(x, y);
                if (c.red() > 150 && c.green() < 100 && c.blue() < 100) return true;
            }
        return false;
    }(), 5000);
    // 框中心（描边内部）应仍为白底（矩形未填充）。
    QCOMPARE(edit->currentImage().pixelColor(30, 25), QColor(255, 255, 255));

    undoAct->trigger();
    QTRY_VERIFY_WITH_TIMEOUT([edit]() {
        const QImage cur = edit->currentImage();
        for (int y = 0; y < cur.height(); ++y)
            for (int x = 0; x < cur.width(); ++x)
                if (cur.pixelColor(x, y) != QColor(255, 255, 255)) return false;
        return true;   // 撤销后全白
    }(), 5000);
}

// 标注工作台端到端：触发命令打开模态对话框，singleShot 在 exec 嵌套循环里选黑色+
// 填充矩形、在画布拖出覆盖大部分的选区、点应用，扁平化结果经 IImageEditUiService
// 应用并入撤销栈；撤销还原。
void AnnotationPluginUiTest::workbenchAppliesWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("base.png"), QColor(255, 255, 255));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("AnnotationPluginUiWorkbench"));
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
        (workbenchAct = findPluginActionByText(&window, QStringLiteral("标注工作台")))
            != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销编辑"));
    QVERIFY(undoAct);

    QTimer::singleShot(0, [] {
        QWidget* dlg = nullptr;
        for (int i = 0; i < 200 && !dlg; ++i) {
            dlg = QApplication::activeModalWidget();
            if (!dlg) QTest::qWait(5);
        }
        if (!dlg) return;
        if (auto* rectTool = dlg->findChild<QToolButton*>(QStringLiteral("anToolRect")))
            rectTool->click();
        if (auto* black = dlg->findChild<QPushButton*>(QStringLiteral("anColorBlack")))
            black->click();
        if (auto* fill = dlg->findChild<QPushButton*>(QStringLiteral("anFillSolid")))
            fill->click();
        if (auto* cv = dlg->findChild<QWidget*>(QStringLiteral("annotationCanvas"))) {
            const QRect r = cv->rect();
            auto send = [cv](QEvent::Type t, QPoint p, Qt::MouseButton b, Qt::MouseButtons bs) {
                QMouseEvent e(t, QPointF(p), QPointF(p), QPointF(cv->mapToGlobal(p)),
                              b, bs, Qt::NoModifier);
                QCoreApplication::sendEvent(cv, &e);
            };
            const QPoint a = r.topLeft() + QPoint(40, 40);
            const QPoint z = r.bottomRight() - QPoint(40, 40);
            send(QEvent::MouseButtonPress,   a, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove,          z, Qt::NoButton,   Qt::LeftButton);
            send(QEvent::MouseButtonRelease, z, Qt::LeftButton, Qt::NoButton);
        }
        if (auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("anApply")))
            apply->click();
    });
    workbenchAct->trigger();

    // 黑色填充矩形覆盖中心 → 中心像素变黑；撤销后全白还原。
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(40, 30), QColor(0x1d, 0x23, 0x30), 5000);
    QCOMPARE(edit->currentImage().size(), QSize(80, 60));
    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(40, 30), QColor(255, 255, 255), 5000);
}

// Codex review P2 回归（混合序列）：经典矩形 → 工作台(黑色填充覆盖中心) → 再加经典椭圆。
// 工作台应用会重定会话基线,故后续经典标注不应抹掉工作台像素(修复前 (40,30) 会回白)。
void AnnotationPluginUiTest::workbenchSurvivesLaterClassicAnnotation() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("base.png"), QColor(255, 255, 255));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("AnnotationPluginUiMixed"));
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

    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);
    const auto selectRegion = [view](QPointF a, QPointF b) {
        const auto send = [view](QEvent::Type t, QPoint p, Qt::MouseButton btn, Qt::MouseButtons btns) {
            const QPointF fp(p);
            QMouseEvent e(t, fp, fp, fp, btn, btns, Qt::NoModifier);
            QCoreApplication::sendEvent(view->viewport(), &e);
        };
        send(QEvent::MouseButtonPress,   view->mapFromScene(a), Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove,          view->mapFromScene(b), Qt::NoButton,   Qt::LeftButton);
        send(QEvent::MouseButtonRelease, view->mapFromScene(b), Qt::LeftButton, Qt::NoButton);
        QCoreApplication::processEvents();
    };

    // 1) 经典矩形标注（角落，描边红框）。
    QAction* rectAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rectAct = findPluginActionByText(&window, QStringLiteral("标注：矩形"))) != nullptr, 5000);
    rectAct->trigger();
    selectRegion(QPointF(5, 5), QPointF(20, 18));

    // 2) 工作台：黑色填充矩形覆盖中心。
    QAction* workbenchAct = findPluginActionByText(&window, QStringLiteral("标注工作台"));
    QVERIFY(workbenchAct);
    QTimer::singleShot(0, [] {
        QWidget* dlg = nullptr;
        for (int i = 0; i < 200 && !dlg; ++i) {
            dlg = QApplication::activeModalWidget();
            if (!dlg) QTest::qWait(5);
        }
        if (!dlg) return;
        if (auto* rectTool = dlg->findChild<QToolButton*>(QStringLiteral("anToolRect"))) rectTool->click();
        if (auto* black = dlg->findChild<QPushButton*>(QStringLiteral("anColorBlack"))) black->click();
        if (auto* fill = dlg->findChild<QPushButton*>(QStringLiteral("anFillSolid"))) fill->click();
        if (auto* cv = dlg->findChild<QWidget*>(QStringLiteral("annotationCanvas"))) {
            const QRect r = cv->rect();
            auto send = [cv](QEvent::Type t, QPoint p, Qt::MouseButton b, Qt::MouseButtons bs) {
                QMouseEvent e(t, QPointF(p), QPointF(p), QPointF(cv->mapToGlobal(p)), b, bs, Qt::NoModifier);
                QCoreApplication::sendEvent(cv, &e);
            };
            send(QEvent::MouseButtonPress,   r.topLeft() + QPoint(40, 40),     Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove,          r.bottomRight() - QPoint(40, 40), Qt::NoButton,   Qt::LeftButton);
            send(QEvent::MouseButtonRelease, r.bottomRight() - QPoint(40, 40), Qt::LeftButton, Qt::NoButton);
        }
        if (auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("anApply"))) apply->click();
    });
    workbenchAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(40, 30), QColor(0x1d, 0x23, 0x30), 5000);

    // 3) 再加经典椭圆（远离中心）。工作台像素必须存活。
    QAction* ellipseAct = findPluginActionByText(&window, QStringLiteral("标注：椭圆"));
    QVERIFY(ellipseAct);
    ellipseAct->trigger();
    selectRegion(QPointF(62, 46), QPointF(76, 56));

    QCOMPARE(edit->currentImage().pixelColor(40, 30), QColor(0x1d, 0x23, 0x30));   // 工作台黑块未被抹掉
}

void AnnotationPluginUiTest::repeatedWorkbenchCopyKeepsHostAndSourceUnchanged() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeSolid(dir, QStringLiteral("base.png"), Qt::white);
    QFile sourceFile(path);
    QVERIFY(sourceFile.open(QIODevice::ReadOnly));
    const QByteArray sourceBytes = sourceFile.readAll();
    sourceFile.close();

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("AnnotationPluginUiCopy"));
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
    QVERIFY(ctx.navigator()->setCurrent(path));
    QVERIFY(ctx.document()->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);
    const auto baseline = edit->captureSnapshot();
    QVERIFY(baseline.isValid());
    QAction* workbench = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (workbench = findPluginActionByText(&window, QStringLiteral("标注工作台")))
            != nullptr, 5000);

    for (int cycle = 0; cycle < 24; ++cycle) {
        QApplication::clipboard()->clear();
        QPointer<QWidget> lastDialog;
        QString error;
        bool copied = false;
        const bool red = cycle % 2 == 0;
        const QColor expected = red ? QColor(0xe8, 0x48, 0x3c)
                                    : QColor(0x1d, 0x23, 0x30);
        QTimer exercise;
        exercise.setInterval(10);
        connect(&exercise, &QTimer::timeout, &window, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != QStringLiteral("annotationDialog"))
                return;
            exercise.stop();
            lastDialog = dialog;
            const auto closeDialog = qScopeGuard([dialog] { dialog->reject(); });
            auto* rect = dialog->findChild<QToolButton*>(QStringLiteral("anToolRect"));
            auto* color = dialog->findChild<QPushButton*>(
                red ? QStringLiteral("anColorRed") : QStringLiteral("anColorBlack"));
            auto* fill = dialog->findChild<QPushButton*>(QStringLiteral("anFillSolid"));
            auto* copy = dialog->findChild<QPushButton*>(QStringLiteral("anCopyImage"));
            auto* canvas = dialog->findChild<QWidget*>(QStringLiteral("annotationCanvas"));
            auto* count = dialog->findChild<QLabel*>(QStringLiteral("anLayerCount"));
            if (!rect || !color || !fill || !copy || !canvas || !count) {
                error = QStringLiteral("Workbench controls missing");
                return;
            }
            if (count->text() != QStringLiteral("0 层")) {   // B4-03 图层计数「N 层」
                error = QStringLiteral("A reopened workbench retained old layers");
                return;
            }
            rect->click();
            color->click();
            fill->click();
            const auto send = [canvas](QEvent::Type type, QPoint pos,
                                       Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent event(type, QPointF(pos), QPointF(pos),
                                  QPointF(canvas->mapToGlobal(pos)),
                                  button, buttons, Qt::NoModifier);
                QCoreApplication::sendEvent(canvas, &event);
            };
            const QPoint center = canvas->rect().center();
            const QPoint delta(canvas->width() / 4, canvas->height() / 4);
            send(QEvent::MouseButtonPress, center - delta, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, center + delta, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, center + delta, Qt::LeftButton, Qt::NoButton);
            copy->click();
            const QImage image = QApplication::clipboard()->image();
            copied = image.size() == QSize(80, 60)
                && image.pixelColor(40, 30) == expected;
            if (!dialog->isVisible() || count->text() != QStringLiteral("1 层"))
                error = QStringLiteral("Copy closed the editor or changed its layers");
            else if (!edit->isCurrent(baseline.version)
                     || edit->currentImage() != baseline.image)
                error = QStringLiteral("Copy changed the host image before cancel");
        });
        QTimer deadline;
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, &window, [&] {
            error = QStringLiteral("Timed out locating the workbench");
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                dialog->reject();
        });
        exercise.start();
        deadline.start(3000);
        workbench->trigger();
        exercise.stop();
        deadline.stop();
        QVERIFY2(error.isEmpty(), qPrintable(QStringLiteral("Cycle %1: %2").arg(cycle).arg(error)));
        QVERIFY2(copied, qPrintable(QStringLiteral("Cycle %1 did not copy fresh pixels").arg(cycle)));
        QVERIFY(lastDialog.isNull());
        QVERIFY(edit->isCurrent(baseline.version));
        QCOMPARE(edit->currentImage(), baseline.image);
        // Let pending cleanup run before the next workbench is constructed.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    QVERIFY(sourceFile.open(QIODevice::ReadOnly));
    QCOMPARE(sourceFile.readAll(), sourceBytes);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(AnnotationPluginUi) {
    QApplication app(argc, argv);
    AnnotationPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "AnnotationPluginUiTest.moc"
