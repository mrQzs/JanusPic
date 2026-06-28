// P15 马赛克插件端到端：插件装载 → "黑块（框选）"命令进入区域圈选 →
// 拖拽选区 → 区域变黑、区域外不变 → 撤销还原。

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
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;

namespace {

QString writeHalves(const QDir& dir, const QString& name) {
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(220, 30, 30));
    for (int y = 24; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            img.setPixelColor(x, y, QColor(30, 30, 220));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write probe image");
    return path;
}

QAction* findPluginActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        if (!menu->title().contains(QStringLiteral("插件"))) continue;
        const auto actions = menu->actions();
        for (QAction* action : actions) {
            if (action->text().contains(fragment)) return action;
        }
    }
    return nullptr;
}

}  // namespace

class MosaicPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void blackBlockRegionViaSelectionWithUndo();
    void workbenchAppliesRegionsWithUndo();
};

void MosaicPluginUiTest::blackBlockRegionViaSelectionWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeHalves(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MosaicPluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.mosaic"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "mosaic 插件未激活");

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* blackAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (blackAct = findPluginActionByText(&window, QStringLiteral("黑块"))) != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销马赛克"));
    QVERIFY(undoAct);

    auto* view = window.findChild<QGraphicsView*>();
    QVERIFY(view);

    blackAct->trigger();   // 进入区域圈选
    const auto sendMouse = [view](QEvent::Type type, const QPoint& pos,
                                  Qt::MouseButton btn, Qt::MouseButtons btns) {
        const QPointF fpos(pos);
        QMouseEvent e(type, fpos, fpos, fpos, btn, btns, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &e);
    };
    // 框选源图 (8,8)-(40,32)。
    sendMouse(QEvent::MouseButtonPress, view->mapFromScene(QPointF(8, 8)),
              Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, view->mapFromScene(QPointF(40, 32)),
              Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, view->mapFromScene(QPointF(40, 32)),
              Qt::LeftButton, Qt::NoButton);
    QCoreApplication::processEvents();

    // 选区内变黑，选区外保持原色。
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(20, 16), QColor(0, 0, 0), 5000);
    QCOMPARE(edit->currentImage().pixelColor(50, 10), QColor(220, 30, 30));   // 区域外上半红
    QCOMPARE(edit->currentImage().pixelColor(50, 40), QColor(30, 30, 220));   // 区域外下半蓝

    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(20, 16), QColor(220, 30, 30), 5000);
}

// 马赛克工作台端到端：触发命令打开模态对话框，singleShot 在 exec 嵌套事件循环里
// 选黑块、在画布上拖出覆盖全图的选区、点“应用”，合成图经 IImageEditUiService
// 应用并入撤销栈；撤销还原。
void MosaicPluginUiTest::workbenchAppliesRegionsWithUndo() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeHalves(dir, QStringLiteral("probe.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("MosaicPluginUiWorkbench"));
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
        (workbenchAct = findPluginActionByText(&window, QStringLiteral("马赛克工作台")))
            != nullptr, 5000);
    QAction* undoAct = findPluginActionByText(&window, QStringLiteral("撤销马赛克"));
    QVERIFY(undoAct);

    QTimer::singleShot(0, [] {
        QWidget* dlg = nullptr;
        for (int i = 0; i < 200 && !dlg; ++i) {
            dlg = QApplication::activeModalWidget();
            if (!dlg) QTest::qWait(5);
        }
        if (!dlg) return;
        if (auto* black = dlg->findChild<QPushButton*>(QStringLiteral("mzStyleBlack")))
            black->click();
        if (auto* cv = dlg->findChild<QWidget*>(QStringLiteral("mosaicCanvas"))) {
            const QRect r = cv->rect();
            auto send = [cv](QEvent::Type t, QPoint p, Qt::MouseButton b, Qt::MouseButtons bs) {
                QMouseEvent e(t, QPointF(p), QPointF(p), QPointF(cv->mapToGlobal(p)),
                              b, bs, Qt::NoModifier);
                QCoreApplication::sendEvent(cv, &e);
            };
            const QPoint a = r.topLeft() + QPoint(30, 30);
            const QPoint z = r.bottomRight() - QPoint(30, 30);
            send(QEvent::MouseButtonPress,   a, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove,          z, Qt::NoButton,   Qt::LeftButton);
            send(QEvent::MouseButtonRelease, z, Qt::LeftButton, Qt::NoButton);
        }
        if (auto* apply = dlg->findChild<QPushButton*>(QStringLiteral("mzApply")))
            apply->click();      // → accept()，exec 返回，插件应用合成图
    });
    workbenchAct->trigger();

    // 选区覆盖全图、黑块风格 → 中央像素变黑；撤销后还原为源（上半红）。
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(32, 24), QColor(0, 0, 0), 5000);
    QCOMPARE(edit->currentImage().size(), QSize(64, 48));
    undoAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().pixelColor(20, 10), QColor(220, 30, 30), 5000);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MosaicPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MosaicPluginUiTest.moc"
