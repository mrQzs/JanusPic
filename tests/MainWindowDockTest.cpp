// 主界面集成:缩略图坞控制条常驻尺寸步进器,启动同步默认尺寸,
// 调整经 setThumbnailSize 驱动真实缩略图网格大小。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QAbstractButton>
#include <QApplication>
#include <QDockWidget>
#include <QFrame>
#include <QEnterEvent>
#include <QLabel>
#include <QListView>
#include <QPushButton>
#include <QToolButton>
#include <QWidget>

using namespace janus;

class MainWindowDockTest : public QObject {
    Q_OBJECT
private slots:
    void dockHasSizeSelectorSyncedToDefault();
    void sizeSelectorDrivesThumbnailGrid();
    void dockToggleHandleRidesDockTopEdge();
    void dockToggleClickCollapsesAndRestores();
    void dockToggleHidesInFullScreen();
    void dockToggleFollowsFontScale();
    void dockToggleStartupHiddenSitsAtBottom();
    // S-SETTINGS 确认轮修正(低5):坞顶置后手柄镜像跟随(骑坞下缘/收起
    // 贴 central 顶缘),顶/底交互一致。
    void dockToggleFollowsTopDockedStrip();
    void controlsBarKeepsHeightWhenThumbsShrink();
    void collapsedStripPeeksOnHandleHover();
};

void MainWindowDockTest::dockHasSizeSelectorSyncedToDefault() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockSel1"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* sel = window.findChild<QWidget*>(QStringLiteral("thumbSizeSelector"));
    QVERIFY(sel);
    QVERIFY(sel->isVisible());                         // 控制条常驻可见
    auto* label = window.findChild<QLabel*>(QStringLiteral("thumbSizeLabel"));
    QVERIFY(label);
    QCOMPARE(label->text(), QStringLiteral("96 px"));  // 启动同步默认尺寸(96)
}

void MainWindowDockTest::sizeSelectorDrivesThumbnailGrid() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockSel2"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* inc = window.findChild<QPushButton*>(QStringLiteral("thumbSizeInc"));
    auto* label = window.findChild<QLabel*>(QStringLiteral("thumbSizeLabel"));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(inc && label && dock);
    auto* listView = dock->findChild<QListView*>();
    QVERIFY(listView);

    inc->click();                                      // 96 → 112(步长 16)
    QCOMPARE(label->text(), QStringLiteral("112 px")); // 步进器显示
    QCOMPARE(listView->gridSize().width(), 112);       // 真实缩略图网格随之变化
}

// app.html .dock-toggle:折叠手柄骑在坞上缘正中(底缘贴坞顶缘,水平居中)。
void MainWindowDockTest::dockToggleHandleRidesDockTopEdge() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockTgl1"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), true);   // 显式复位,防跨次自污染
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    QVERIFY(dock && handle);
    QVERIFY(dock->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);
    QVERIFY(!handle->property("collapsed").toBool());        // 坞展开:箭头朝下
    QVERIFY2(qAbs(handle->geometry().bottom() + 1 - dock->y()) <= 2,
             "手柄底缘应贴坞顶缘");
    QVERIFY2(qAbs(handle->geometry().center().x() - window.width() / 2)
                 <= handle->width(),
             "手柄应水平居中");
}

// 点击手柄 == Ctrl+T 同链路:坞收起/复原,状态经 ui/thumbStripVisible 持久化;
// 收起后手柄仍可见(贴 central 底缘)以便再展开,箭头翻转朝上。
void MainWindowDockTest::dockToggleClickCollapsesAndRestores() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockTgl2"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    QVERIFY(dock && handle);
    QVERIFY(dock->isVisible());

    const int centralBottomBefore = window.centralWidget()->geometry().bottom();
    QTest::mouseClick(handle, Qt::LeftButton);               // 收起
    QTRY_VERIFY_WITH_TIMEOUT(!dock->isVisible(), 3000);
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripVisible"), true).toBool(), false);
    QVERIFY(handle->isVisible());                            // 手柄留守可再展开
    QTRY_VERIFY_WITH_TIMEOUT(handle->property("collapsed").toBool(), 3000);
    // 位置跟随:坞隐后 central 扩张发生在下一轮布局,手柄须随之落到 central
    // 底缘,不能悬在原坞顶位置。先证 central 确已扩张(单比手柄与 central
    // 会在两者同为过期值时假绿——真机曾漏此 bug;比收起前底缘而非固定
    // 余量,极矮坞下也成立),再比对齐。
    QTRY_VERIFY2_WITH_TIMEOUT(
        window.centralWidget()->geometry().bottom() > centralBottomBefore,
        "坞收起后 central 应向下扩张(布局收敛)", 3000);
    QTRY_VERIFY2_WITH_TIMEOUT(
        qAbs(handle->geometry().bottom() + 1
             - (window.centralWidget()->geometry().bottom() + 1)) <= 2,
        "坞收起后手柄应贴 central 底缘", 3000);

    QTest::mouseClick(handle, Qt::LeftButton);               // 复原
    QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible(), 3000);
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripVisible"), true).toBool(), true);
    QVERIFY(!handle->property("collapsed").toBool());
    // 复原同理:等布局收敛后手柄回到坞顶缘。
    QTRY_VERIFY2_WITH_TIMEOUT(
        qAbs(handle->geometry().bottom() + 1 - dock->y()) <= 2,
        "坞复原后手柄应回骑坞顶缘", 3000);
}

// 全屏 chrome 让位沉浸(app.css .app.fs .dock{display:none}):手柄一并隐藏,退出恢复。
void MainWindowDockTest::dockToggleHidesInFullScreen() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockTgl3"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    auto* full = window.findChild<QToolButton*>(QStringLiteral("qbFull"));
    QVERIFY(handle && full);
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);

    full->click();                                           // 进全屏
    QTRY_VERIFY_WITH_TIMEOUT(window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!handle->isVisible(), 3000);

    full->click();                                           // 退出 → 手柄复位
    QTRY_VERIFY_WITH_TIMEOUT(!window.isFullScreen(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);
}

// 片2 Codex 复核低级:字体缩放(设置页 applyFontScale / 任意 FontChange)后
// 手柄尺寸由字高派生应同步长大,无需等下一次窗口 resize/坞移动。
void MainWindowDockTest::dockToggleFollowsFontScale() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockTgl4"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    QVERIFY(handle);
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);
    const int w1 = handle->width();
    QFont f = window.font();
    f.setPointSize(f.pointSize() + 8);
    window.setFont(f);                       // FontChange → 手柄几何应跟随
    QTRY_VERIFY2_WITH_TIMEOUT(handle->width() > w1,
                              "字体变大后手柄应随字高长大", 3000);
}

// 启动即坞隐藏(上次收起后重启):构造期 central 几何未经布局,手柄先被摆到
// 无效位置;show 后布局收敛(central Resize)须把手柄拉到 central 底缘,
// 不能滞留窗口上部。
void MainWindowDockTest::dockToggleStartupHiddenSitsAtBottom() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockTgl5"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), false);   // 启动即隐藏
    // 显式复位坞位置(防跨次自污染:曾有同名 store 写入 top 的历史残留)。
    cfg.set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
    cfg.remove(QStringLiteral("ui/windowState"));   // 陈旧布局快照一并清
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    QVERIFY(dock && handle);
    QVERIFY(!dock->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(handle->property("collapsed").toBool(), 3000);
    // central 已占满至状态栏上缘,手柄贴其底缘(窗口下部,而非上部)。
    QTRY_VERIFY2_WITH_TIMEOUT(
        window.centralWidget()->geometry().bottom() > window.height() / 2,
        "启动布局收敛后 central 应占据窗口下半", 3000);
    QTRY_VERIFY2_WITH_TIMEOUT(
        qAbs(handle->geometry().bottom() + 1
             - (window.centralWidget()->geometry().bottom() + 1)) <= 2,
        "启动即隐藏时手柄应贴 central 底缘", 3000);
}

// 缩略图从 96 调到 48:坞跟着变矮,顶上的控制条高度不变(不被撑高、也不被压扁)。
void MainWindowDockTest::controlsBarKeepsHeightWhenThumbsShrink() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockCtl1"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), true);
    cfg.set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
    cfg.remove(QStringLiteral("ui/windowState"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QWidget* controls = nullptr;
    for (QWidget* w : dock->findChildren<QWidget*>())
        if (w->property("janusDockControls").toBool()) controls = w;
    QVERIFY(dock && controls);
    QTest::qWait(50);
    const int barHeight = controls->height();
    const int dockHeight = dock->height();
    auto* dec = window.findChild<QPushButton*>(QStringLiteral("thumbSizeDec"));
    auto* inc = window.findChild<QPushButton*>(QStringLiteral("thumbSizeInc"));
    QVERIFY(dec && inc);
    for (int i = 0; i < 3; ++i) dec->click();                  // 96 → 48
    QTRY_VERIFY_WITH_TIMEOUT(dock->height() < dockHeight, 3000);
    QCOMPARE(controls->height(), barHeight);
    for (int i = 0; i < 7; ++i) inc->click();                  // 48 → 160
    QTRY_VERIFY_WITH_TIMEOUT(dock->height() > dockHeight, 3000);
    QCOMPARE(controls->height(), barHeight);
}

// 收起后指针停到手柄上:缩略图栏浮出盖在画布上(画布不变小),移开收回;浮出时点手柄 = 钉住。
void MainWindowDockTest::collapsedStripPeeksOnHandleHover() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockPeek"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), false);
    cfg.set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("bottom"));
    cfg.remove(QStringLiteral("ui/windowState"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    QVERIFY(dock && handle);
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);
    const QRect central = window.centralWidget()->geometry();

    QEnterEvent enter(QPointF(4, 4), handle->mapTo(&window, QPointF(4, 4)), handle->mapToGlobal(QPointF(4, 4)));
    QApplication::sendEvent(handle, &enter);
    QFrame* peek = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((peek = window.findChild<QFrame*>(QStringLiteral("thumbnailPeek"))) && peek->isVisible(), 2000);
    QVERIFY(!dock->isVisible());                                // 坞仍是收起态
    QCOMPARE(window.centralWidget()->geometry(), central);      // 浮在画布上,不挤画布
    QVERIFY(peek->findChild<QListView*>());                     // 缩略图条借到浮层里
    QVERIFY(qAbs(peek->geometry().bottom() - central.bottom()) <= 1);
    QVERIFY(qAbs(handle->geometry().bottom() + 1 - peek->y()) <= 2);   // 手柄骑浮层上缘

    QCursor::setPos(window.mapToGlobal(QPoint(10, 10)));        // 指针离开
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(handle, &leave);
    QTRY_VERIFY_WITH_TIMEOUT(!peek->isVisible(), 2000);
    QVERIFY(dock->findChild<QListView*>());                     // 内容还回坞里

    // 再浮出一次,点手柄钉住:坞展开并记下。
    QApplication::sendEvent(handle, &enter);
    QTRY_VERIFY_WITH_TIMEOUT(peek->isVisible(), 2000);
    QTest::mouseClick(handle, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible(), 3000);
    QVERIFY(!peek->isVisible());
    QVERIFY(dock->findChild<QListView*>());
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripVisible"), false).toBool(), true);
}

void MainWindowDockTest::dockToggleFollowsTopDockedStrip() {
    // 独立 store(DockTgl6):本例写 top,勿与他例共名跨次串味。
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DockTgl6"));
    cfg.set(QStringLiteral("ui/thumbStripVisible"), true);
    cfg.set(QStringLiteral("ui/thumbStripArea"), QStringLiteral("top"));
    cfg.remove(QStringLiteral("ui/windowState"));   // 防跨次陈旧布局干扰
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    auto* handle = window.findChild<QAbstractButton*>(QStringLiteral("dockToggle"));
    QVERIFY(dock && handle);
    QCOMPARE(window.dockWidgetArea(dock), Qt::TopDockWidgetArea);
    QTRY_VERIFY_WITH_TIMEOUT(handle->isVisible(), 3000);
    QVERIFY(handle->property("inverted").toBool());          // 镜像形态
    QVERIFY(!handle->property("collapsed").toBool());
    QTRY_VERIFY2_WITH_TIMEOUT(
        qAbs(handle->geometry().top() - (dock->geometry().bottom() + 1)) <= 2,
        "顶置展开:手柄顶缘应贴坞下缘", 3000);

    QTest::mouseClick(handle, Qt::LeftButton);               // 收起
    QTRY_VERIFY_WITH_TIMEOUT(!dock->isVisible(), 3000);
    QVERIFY(handle->isVisible());                            // 留守可再展开
    QTRY_VERIFY_WITH_TIMEOUT(handle->property("collapsed").toBool(), 3000);
    QTRY_VERIFY2_WITH_TIMEOUT(
        qAbs(handle->geometry().top()
             - window.centralWidget()->geometry().top()) <= 2,
        "顶置收起:手柄应贴 central 顶缘留守", 3000);

    QTest::mouseClick(handle, Qt::LeftButton);               // 复原
    QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible(), 3000);
    QVERIFY(!handle->property("collapsed").toBool());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowDock, MainWindowDockTest)
#include "MainWindowDockTest.moc"
