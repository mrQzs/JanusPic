// 主界面集成:缩略图坞控制条常驻尺寸步进器,启动同步默认尺寸,
// 调整经 setThumbnailSize 驱动真实缩略图网格大小。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QApplication>
#include <QDockWidget>
#include <QLabel>
#include <QListView>
#include <QPushButton>
#include <QWidget>

using namespace janus;

class MainWindowDockTest : public QObject {
    Q_OBJECT
private slots:
    void dockHasSizeSelectorSyncedToDefault();
    void sizeSelectorDrivesThumbnailGrid();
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

QTEST_MAIN(MainWindowDockTest)
#include "MainWindowDockTest.moc"
