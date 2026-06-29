// P17 标注插件端到端：插件装载 → "标注：矩形（框选）"进入区域圈选 →
// 拖拽框选 → 矩形标注画到显示图 → 撤销还原。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QGraphicsView>
#include <QImage>
#include <QCheckBox>
#include <QMenu>
#include <QMouseEvent>
#include <QPushButton>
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

QAction* findPluginActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        if (!menu->title().contains(QStringLiteral("插件"))) continue;
        const auto actions = menu->actions();
        for (QAction* action : actions)
            if (action->text().contains(fragment)) return action;
    }
    return nullptr;
}

}  // namespace

class AnnotationPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void rectAnnotationViaSelectionWithUndo();
    void workbenchAppliesWithUndo();
    void workbenchSurvivesLaterClassicAnnotation();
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

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* rectAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rectAct = findPluginActionByText(&window, QStringLiteral("标注：矩形"))) != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销标注"));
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

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* workbenchAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (workbenchAct = findPluginActionByText(&window, QStringLiteral("标注工作台")))
            != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销标注"));
    QVERIFY(undoAct);

    QTimer::singleShot(0, [] {
        QWidget* dlg = nullptr;
        for (int i = 0; i < 200 && !dlg; ++i) {
            dlg = QApplication::activeModalWidget();
            if (!dlg) QTest::qWait(5);
        }
        if (!dlg) return;
        if (auto* black = dlg->findChild<QPushButton*>(QStringLiteral("anColorBlack")))
            black->click();
        if (auto* fill = dlg->findChild<QCheckBox*>(QStringLiteral("anFill")))
            fill->setChecked(true);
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
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(40, 30), QColor(20, 20, 20), 5000);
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

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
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
        if (auto* black = dlg->findChild<QPushButton*>(QStringLiteral("anColorBlack"))) black->click();
        if (auto* fill = dlg->findChild<QCheckBox*>(QStringLiteral("anFill"))) fill->setChecked(true);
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
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(40, 30), QColor(20, 20, 20), 5000);

    // 3) 再加经典椭圆（远离中心）。工作台像素必须存活。
    QAction* ellipseAct = findPluginActionByText(&window, QStringLiteral("标注：椭圆"));
    QVERIFY(ellipseAct);
    ellipseAct->trigger();
    selectRegion(QPointF(62, 46), QPointF(76, 56));

    QCOMPARE(edit->currentImage().pixelColor(40, 30), QColor(20, 20, 20));   // 工作台黑块未被抹掉
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    AnnotationPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "AnnotationPluginUiTest.moc"
