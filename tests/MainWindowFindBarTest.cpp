// 主界面集成:查找模式选择器为分段控件(替换下拉),3 段;切换持久化到配置、
// 启动时从配置恢复选中段。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QApplication>
#include <QPushButton>
#include <QWidget>

using namespace janus;

class MainWindowFindBarTest : public QObject {
    Q_OBJECT
private slots:
    void findModeIsSegmentedWithThreeSegments();
    void findModeClickPersistsToConfig();
    void findModeRestoredFromConfig();
};

void MainWindowFindBarTest::findModeIsSegmentedWithThreeSegments() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("FindSeg1"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* seg = window.findChild<QWidget*>(QStringLiteral("findModeSeg"));
    QVERIFY(seg);                                          // 查找模式=分段控件
    QCOMPARE(seg->findChildren<QPushButton*>().size(), 3); // 子串/通配符/正则
}

void MainWindowFindBarTest::findModeClickPersistsToConfig() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("FindSeg2"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* seg = window.findChild<QWidget*>(QStringLiteral("findModeSeg"));
    QVERIFY(seg);
    const auto buttons = seg->findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 3);
    buttons.at(2)->click();                               // 切到“正则”
    QCOMPARE(cfg.get(QStringLiteral("ui/findMode"), 0).toInt(), 2);
}

void MainWindowFindBarTest::findModeRestoredFromConfig() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("FindSeg3"));
    cfg.set(QStringLiteral("ui/findMode"), 2);            // 预置“正则”
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    auto* seg = window.findChild<QWidget*>(QStringLiteral("findModeSeg"));
    QVERIFY(seg);
    const auto buttons = seg->findChildren<QPushButton*>();
    QCOMPARE(buttons.size(), 3);
    QVERIFY(buttons.at(2)->isChecked());                 // 启动恢复选中第 2 段
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowFindBar, MainWindowFindBarTest)
#include "MainWindowFindBarTest.moc"
