// P20 红眼插件端到端：插件装载 → "红眼消除（框选眼睛）"进入区域圈选 →
// 框选红斑 → 圆内红被去除（区域外红保留）→ 撤销还原。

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
#include <QDir>
#include <QGraphicsView>
#include <QImage>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>

using namespace janus;

namespace {

// 全红眼红的图（便于断言去红）。
QString writeRed(const QDir& dir, const QString& name) {
    QImage img(60, 60, QImage::Format_RGB32);
    img.fill(QColor(210, 35, 35));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

bool isRedish(const QColor& c) {
    return c.red() > 150 && c.green() < 90 && c.blue() < 90;
}

}  // namespace

class RedEyePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void fixViaSelectionWithUndo();
};

void RedEyePluginUiTest::fixViaSelectionWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeRed(dir, QStringLiteral("eye.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RedEyePluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.redeye"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "redeye 插件未激活");

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* fixAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (fixAct = findPluginActionByText(&window, QStringLiteral("红眼消除（框选"))) != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销编辑"));
    QVERIFY(undoAct);

    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);

    fixAct->trigger();
    const auto sendMouse = [view](QEvent::Type type, const QPoint& pos,
                                  Qt::MouseButton btn, Qt::MouseButtons btns) {
        const QPointF fpos(pos);
        QMouseEvent e(type, fpos, fpos, fpos, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &e);
    };
    // 框选源图 (20,20)-(40,40)，内切圆半径 10 居中 (30,30)。
    sendMouse(QEvent::MouseButtonPress, view->mapFromScene(QPointF(20, 20)),
              Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, view->mapFromScene(QPointF(40, 40)),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, view->mapFromScene(QPointF(40, 40)),
              Qt::LeftButton, Qt::NoButton);
    QCoreApplication::processEvents();

    // 圆心红被去除；角落（圆外）保持红。
    QTRY_VERIFY_WITH_TIMEOUT(!isRedish(edit->currentImage().pixelColor(30, 30)), 5000);
    QVERIFY(isRedish(edit->currentImage().pixelColor(2, 2)));
    // B7-T4:记成参数步骤(卡片亮着、不是像素步骤的暗卡),但没有可调参数,不给「调整…」。
    auto* history = window.findChild<QAction*>(QStringLiteral("actEditHistory"));
    QVERIFY(history);
    history->setChecked(true);
    QWidget* card = nullptr;
    QTRY_VERIFY((card = window.findChild<QWidget*>(QStringLiteral("editStep0"))) != nullptr);
    QCOMPARE(card->property("janusEditStep").toString(), QStringLiteral("on"));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("editStepAdjust0")));
    history->setChecked(false);

    undoAct->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(isRedish(edit->currentImage().pixelColor(30, 30)), 5000);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(RedEyePluginUi) {
    QApplication app(argc, argv);
    RedEyePluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "RedEyePluginUiTest.moc"
