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

    QTest::mouseClick(handle, Qt::LeftButton);               // 收起
    QTRY_VERIFY_WITH_TIMEOUT(!dock->isVisible(), 3000);
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripVisible"), true).toBool(), false);
    QVERIFY(handle->isVisible());                            // 手柄留守可再展开
    QTRY_VERIFY_WITH_TIMEOUT(handle->property("collapsed").toBool(), 3000);

    QTest::mouseClick(handle, Qt::LeftButton);               // 复原
    QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible(), 3000);
    QCOMPARE(cfg.get(QStringLiteral("ui/thumbStripVisible"), true).toBool(), true);
    QVERIFY(!handle->property("collapsed").toBool());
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

QTEST_MAIN(MainWindowDockTest)
#include "MainWindowDockTest.moc"
