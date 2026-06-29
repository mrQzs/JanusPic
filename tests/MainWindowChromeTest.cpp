// 主界面集成:品牌徽标装入菜单栏左角(对齐设计稿 .brand),字标为 JanusPic。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QToolButton>
#include <QWidget>

using namespace janus;

class MainWindowChromeTest : public QObject {
    Q_OBJECT
private slots:
    void brandBadgeInMenuBarLeftCorner();
    void quickBarInMenuBarRightCorner();
    void quickBarFindButtonTogglesFindBar();
    void windowControlsInRightCluster();
    void maximizeButtonTogglesWindowState();
    void closeButtonClosesWindow();
};

void MainWindowChromeTest::brandBadgeInMenuBarLeftCorner() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome1"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    QWidget* corner = window.menuBar()->cornerWidget(Qt::TopLeftCorner);
    QVERIFY(corner);                                          // 左角有品牌徽标
    QCOMPARE(corner->objectName(), QStringLiteral("brandBadge"));
    auto* j = corner->findChild<QLabel*>(QStringLiteral("brandJanus"));
    auto* p = corner->findChild<QLabel*>(QStringLiteral("brandPic"));
    QVERIFY(j && p);
    QCOMPARE(j->text() + p->text(), QStringLiteral("JanusPic"));
}

void MainWindowChromeTest::quickBarInMenuBarRightCorner() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome2"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);

    QWidget* corner = window.menuBar()->cornerWidget(Qt::TopRightCorner);
    QVERIFY(corner);   // Windows: 右簇(qbar+窗口控制);其它平台:qbar 本体
    QVERIFY(corner->objectName() == QStringLiteral("quickBar")
            || corner->findChild<QWidget*>(QStringLiteral("quickBar")));
    // 关键快捷动作按钮齐全(在簇内递归查找)。
    for (const QString& name : {QStringLiteral("qbOpen"), QStringLiteral("qbPrev"),
                                QStringLiteral("qbNext"), QStringLiteral("qbFit"),
                                QStringLiteral("qbZoomIn"), QStringLiteral("qbRotR"),
                                QStringLiteral("qbFind"), QStringLiteral("qbFull"),
                                QStringLiteral("qbTheme")}) {
        auto* b = corner->findChild<QToolButton*>(name);
        QVERIFY2(b, qPrintable(name));
        QVERIFY2(!b->icon().isNull(), qPrintable(name + " 应有矢量图标"));   // 非 Unicode 字形
    }
}

void MainWindowChromeTest::quickBarFindButtonTogglesFindBar() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome3"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* find = window.findChild<QToolButton*>(QStringLiteral("qbFind"));
    auto* edit = window.findChild<QLineEdit*>(QStringLiteral("findEdit"));
    QVERIFY(find && edit);
    QVERIFY(!edit->isVisible());            // 查找栏默认隐藏
    find->click();                          // qbar 查找键 → 唤出查找栏
    QVERIFY(edit->isVisible());
}

void MainWindowChromeTest::windowControlsInRightCluster() {
#ifndef Q_OS_WIN
    QSKIP("自绘窗口控制仅在无边框平台(Windows)启用");
#endif
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome4"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    QWidget* corner = window.menuBar()->cornerWidget(Qt::TopRightCorner);
    QVERIFY(corner);
    auto* wc = corner->findChild<QWidget*>(QStringLiteral("windowControls"));
    QVERIFY(wc);                                              // 右簇含自绘窗口控制
    QVERIFY(wc->findChild<QToolButton*>(QStringLiteral("winMinBtn")));
    QVERIFY(wc->findChild<QToolButton*>(QStringLiteral("winMaxBtn")));
    QVERIFY(wc->findChild<QToolButton*>(QStringLiteral("winCloseBtn")));
    QVERIFY(corner->findChild<QToolButton*>(QStringLiteral("qbOpen")));   // qbar 仍在同簇
}

void MainWindowChromeTest::maximizeButtonTogglesWindowState() {
#ifndef Q_OS_WIN
    QSKIP("自绘窗口控制仅在无边框平台(Windows)启用");
#endif
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome5"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 640);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* maxBtn = window.findChild<QToolButton*>(QStringLiteral("winMaxBtn"));
    QVERIFY(maxBtn);
    maxBtn->click();
    QTRY_VERIFY_WITH_TIMEOUT(window.isMaximized(), 3000);     // 最大化键 → 窗口最大化
    maxBtn->click();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isMaximized(), 3000);    // 再点 → 还原
}

void MainWindowChromeTest::closeButtonClosesWindow() {
#ifndef Q_OS_WIN
    QSKIP("自绘窗口控制仅在无边框平台(Windows)启用");
#endif
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Chrome6"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 640);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    auto* closeBtn = window.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(closeBtn);
    closeBtn->click();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 3000);      // 关闭键 → 窗口关闭
}

QTEST_MAIN(MainWindowChromeTest)
#include "MainWindowChromeTest.moc"
