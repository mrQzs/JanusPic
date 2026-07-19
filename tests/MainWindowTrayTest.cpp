// F14 片6:托盘常驻 E2E——真实 MainWindow + probe 注入(offscreen 无真托
// 盘;可用性双向、驻留往返、真退通道、热键切换、--tray-start 压制全在此;
// Popup 焦点/真图标/注销路径留真机清单,设计 §5)。
#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <memory>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name) {
    QImage image(96, 64, QImage::Format_RGB32);
    image.fill(QColor(40, 90, 200));
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) qFatal("write %s failed", qPrintable(path));
    return path;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def = {}) const override {
        return values.value(k, def);
    }
    void set(const QString& k, const QVariant& v) override { values.insert(k, v); }
    void remove(const QString& k) override { values.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

struct Env {   // 每用例独立 config+ctx(FileOps 先例的最小化变体)
    FakeConfig cfg;
    std::unique_ptr<core::CoreContext> ctx;
    Env() {
        ctx = std::make_unique<core::CoreContext>(
            &base::Logger::instance(), &cfg);
        ctx->registerBuiltinImageSources();
    }
};

}  // namespace

class MainWindowTrayTest : public QObject {
    Q_OBJECT
private slots:
    void closeToTrayResidencyRoundTrip();
    void repeatCloseKeepsSingleResidency();
    void requestQuitBypassesTray();
    void unavailableTrayDegradesToPlainClose();
    void hotkeyToggleEntersAndLeavesResidency();
    void hotkeyToggleWithoutTrayMinimizes();
    void trayStartSuppressesRestoreAndFolder();
    void normalStartupStillRestores();   // 对照:证明压制断言非假绿
    void trayStartDefersLaunchUpdateCheck();
};

void MainWindowTrayTest::closeToTrayResidencyRoundTrip() {
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return true; });
    QSignalSpy spy(&w, &ui::MainWindow::residencyChanged);
    w.show();
    w.close();   // 无边框窗控/任务栏关闭同走 closeEvent
    QVERIFY(!w.isVisible());
    QVERIFY(w.residentForTest());
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toBool(), true);

    w.leaveResidencyAndShow();
    QVERIFY(w.isVisible());
    QVERIFY(!w.residentForTest());
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.at(1).at(0).toBool(), false);
}

void MainWindowTrayTest::repeatCloseKeepsSingleResidency() {
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return true; });
    QSignalSpy spy(&w, &ui::MainWindow::residencyChanged);
    w.show();
    w.close();
    w.close();   // 驻留中再 close:幂等,不重复广播(播放态快照不被覆盖)
    QCOMPARE(spy.count(), 1);
    QVERIFY(w.residentForTest());
}

void MainWindowTrayTest::requestQuitBypassesTray() {
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return true; });
    QSignalSpy spy(&w, &ui::MainWindow::residencyChanged);
    w.show();
    w.requestQuit();   // 「文件→退出」/托盘退出:驻留完全可行仍必须真退
    QVERIFY(!w.isVisible());
    QVERIFY(!w.residentForTest());
    QCOMPARE(spy.count(), 0);   // 未进驻留(qApp->quit 无事件循环时安全 no-op)
}

void MainWindowTrayTest::unavailableTrayDegradesToPlainClose() {
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return false; });   // 托盘不可达
    QSignalSpy spy(&w, &ui::MainWindow::residencyChanged);
    w.show();
    w.close();
    QVERIFY(!w.isVisible());
    QVERIFY(!w.residentForTest());   // 降级 QuitNow:绝不藏进程(设计 §6-1)
    QCOMPARE(spy.count(), 0);
}

void MainWindowTrayTest::hotkeyToggleEntersAndLeavesResidency() {
    Env env;
    ui::MainWindow w(env.ctx.get());   // 热键隐藏不依赖 closeToTray 设置
    w.setTrayAvailabilityProbe([]() { return true; });
    w.show();
    w.toggleMainWindowVisibility();
    QVERIFY(!w.isVisible());
    QVERIFY(w.residentForTest());
    w.toggleMainWindowVisibility();
    QVERIFY(w.isVisible());
    QVERIFY(!w.residentForTest());
}

void MainWindowTrayTest::hotkeyToggleWithoutTrayMinimizes() {
    Env env;
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return false; });
    w.show();
    w.toggleMainWindowVisibility();
    QVERIFY(w.isMinimized());          // 退化最小化:窗口仍可从任务栏找回
    QVERIFY(!w.residentForTest());
}

void MainWindowTrayTest::trayStartSuppressesRestoreAndFolder() {
    QTemporaryDir dir;
    const QString img = writeImage(QDir(dir.path()), QStringLiteral("a.png"));
    {   // restore 模式:上次文档存在,TrayStart 仍不得后台解码(二审高1)
        Env env;
        env.cfg.set(QStringLiteral("ui/general/startupMode"),
                    QStringLiteral("restore"));
        env.cfg.set(QStringLiteral("session/lastDocument"), img);
        ui::MainWindow w(env.ctx.get());
        w.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
        w.setTrayAvailabilityProbe([]() { return true; });
        w.startInTrayResidency();
        QTest::qWait(200);   // 容 singleShot(0) 启动三选回调跑过
        QVERIFY(w.shownPathForTest().isEmpty());
        QVERIFY(!env.ctx->document() || !env.ctx->document()->isOpen());
    }
    {   // folder 模式:目录扫描同样让位
        Env env;
        env.cfg.set(QStringLiteral("ui/general/startupMode"),
                    QStringLiteral("folder"));
        env.cfg.set(QStringLiteral("ui/general/startupFolder"), dir.path());
        ui::MainWindow w(env.ctx.get());
        w.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
        w.setTrayAvailabilityProbe([]() { return true; });
        w.startInTrayResidency();
        QTest::qWait(300);
        QVERIFY(w.shownPathForTest().isEmpty());
    }
}

void MainWindowTrayTest::normalStartupStillRestores() {
    // 对照组:同配置、Normal intent → restore 必须发生,证明上一用例的
    // 「空」断言测的是压制而非恢复机制本身失效(假绿防护)。
    QTemporaryDir dir;
    const QString img = writeImage(QDir(dir.path()), QStringLiteral("b.png"));
    Env env;
    env.cfg.set(QStringLiteral("ui/general/startupMode"),
                QStringLiteral("restore"));
    env.cfg.set(QStringLiteral("session/lastDocument"), img);
    ui::MainWindow w(env.ctx.get());
    w.show();
    QTRY_COMPARE_WITH_TIMEOUT(w.shownPathForTest(), img, 5000);
}

void MainWindowTrayTest::trayStartDefersLaunchUpdateCheck() {
    QTemporaryDir dir;
    // 空清单文件端点:补跑真建 UpdateChecker 但零外网(file:// 先例)。
    const QString manifest = dir.filePath(QStringLiteral("empty.json"));
    { QFile f(manifest); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("{}"); }
    Env env;
    env.cfg.set(QStringLiteral("update/checkOnLaunch"), true);
    env.cfg.set(QStringLiteral("update/endpoint"),
                QUrl::fromLocalFile(manifest).toString());
    ui::MainWindow w(env.ctx.get());
    w.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
    w.setTrayAvailabilityProbe([]() { return true; });
    w.startInTrayResidency();
    // 驻留期直接触发检查槽(绕 3s 定时):必须挂起,不得建 checker(孤儿
    // 模态防护,三审中2)。
    QMetaObject::invokeMethod(&w, "onLaunchUpdateCheck");
    QVERIFY(!w.findChild<QObject*>(QStringLiteral("launchUpdateChecker")));
    // 首次呼出补跑一次。
    w.leaveResidencyAndShow();
    QTRY_VERIFY_WITH_TIMEOUT(
        w.findChild<QObject*>(QStringLiteral("launchUpdateChecker")) != nullptr,
        3000);
}

QTEST_MAIN(MainWindowTrayTest)
#include "MainWindowTrayTest.moc"
