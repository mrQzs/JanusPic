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
    QVERIFY(corner);                                          // 右角有 qbar
    QCOMPARE(corner->objectName(), QStringLiteral("quickBar"));
    // 关键快捷动作按钮齐全。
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

QTEST_MAIN(MainWindowChromeTest)
#include "MainWindowChromeTest.moc"
