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
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>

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

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    AnnotationPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "AnnotationPluginUiTest.moc"
