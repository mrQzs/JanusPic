// 主界面集成:品牌徽标装入菜单栏左角(对齐设计稿 .brand),字标为 JanusPic。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QApplication>
#include <QLabel>
#include <QMenuBar>
#include <QWidget>

using namespace janus;

class MainWindowChromeTest : public QObject {
    Q_OBJECT
private slots:
    void brandBadgeInMenuBarLeftCorner();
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

QTEST_MAIN(MainWindowChromeTest)
#include "MainWindowChromeTest.moc"
