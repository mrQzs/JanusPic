// F14 片6:托盘常驻 E2E——真实 MainWindow + probe 注入(offscreen 无真托
// 盘;可用性双向、驻留往返、真退通道、热键切换、--tray-start 压制全在此;
// Popup 焦点/真图标/注销路径留真机清单,设计 §5)。
#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/ui/ApplicationTray.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/GlobalHotkeyManager.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/uikit/PinWindow.h"
#include "janus/uikit/PinWindowManager.h"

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

struct QuitPolicyGuard {
    bool previous = QApplication::quitOnLastWindowClosed();
    ~QuitPolicyGuard() { QApplication::setQuitOnLastWindowClosed(previous); }
};

}  // namespace

class MainWindowTrayTest : public QObject {
    Q_OBJECT
private slots:
    void closeToTrayResidencyRoundTrip();
    void repeatCloseKeepsSingleResidency();
    void requestQuitBypassesTray();
    void requestQuitExitsEventLoop();          // 片6 复核修正(中3):真退真循环
    void unavailableTrayDegradesToPlainClose();
    void degradedCloseExitsEventLoop();        // 同上:压 singleShot(0,quit) 降级路
    void hotkeyToggleEntersAndLeavesResidency();
    void hotkeyWhileBackgroundRaisesInsteadOfHiding();   // 片6 复核修正(中2)
    void hotkeyToggleWithoutTrayMinimizes();
    void trayStartSuppressesRestoreAndFolder();
    void normalStartupStillRestores();   // 对照:证明压制断言非假绿
    void trayStartDefersLaunchUpdateCheck();
    void assocHintArmsDeferredForEarlyWakeup();   // 片6 复核修正(中1)
    void applicationTrayRefreshesQuitPolicy();
    void applicationTrayEmitsResidencyOnlyOnEntry();
    void applicationTrayCanBeDestroyedByResidencyObserver();
    void pinWindowsSurviveTrayResidencyAndCloseOnExplicitQuit();
#ifdef Q_OS_WIN
    void applicationTrayRegistersCustomScreenshotHotkeyAndSuspendsDuringCapture();
#endif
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

void MainWindowTrayTest::requestQuitExitsEventLoop() {
    // 片6 审中3:无事件循环的用例证明不了 quit()——真 exec 循环:
    // requestQuit 的显式 quit 必须退出循环(rc=0);删掉 quit 则护栏 rc=7。
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return true; });
    qApp->setQuitOnLastWindowClosed(false);   // 模拟 applyTrayConfig(能力开)
    w.show();
    QTimer::singleShot(0, &w, &ui::MainWindow::requestQuit);
    QTimer guard;
    guard.setSingleShot(true);
    guard.setInterval(3000);
    QObject::connect(&guard, &QTimer::timeout, qApp,
                     []() { QCoreApplication::exit(7); });
    guard.start();
    const int rc = qApp->exec();
    guard.stop();
    qApp->setQuitOnLastWindowClosed(true);   // 恢复,防污染后续用例
    QCOMPARE(rc, 0);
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

void MainWindowTrayTest::degradedCloseExitsEventLoop() {
    // 片6 审中3 最危险路径:closeToTray 开(qOLWC 已被装配层置 false)期间
    // 托盘失效 → close 走 QuitNow,closeEvent 排队的 singleShot(0, quit) 是
    // **唯一**退出路——删掉它此用例必挂护栏 rc=7。
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return false; });
    qApp->setQuitOnLastWindowClosed(false);
    w.show();
    QTimer::singleShot(0, &w, [&w]() { w.close(); });
    QTimer guard;
    guard.setSingleShot(true);
    guard.setInterval(3000);
    QObject::connect(&guard, &QTimer::timeout, qApp,
                     []() { QCoreApplication::exit(7); });
    guard.start();
    const int rc = qApp->exec();
    guard.stop();
    qApp->setQuitOnLastWindowClosed(true);
    QCOMPARE(rc, 0);
}

void MainWindowTrayTest::hotkeyToggleEntersAndLeavesResidency() {
    Env env;
    ui::MainWindow w(env.ctx.get());   // 热键隐藏不依赖 closeToTray 设置
    w.setTrayAvailabilityProbe([]() { return true; });
    w.show();
    w.activateWindow();   // 契约=可见且前台才隐(片6 复核修正中2)
    QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 2000);
    w.toggleMainWindowVisibility();
    QVERIFY(!w.isVisible());
    QVERIFY(w.residentForTest());
    w.toggleMainWindowVisibility();
    QVERIFY(w.isVisible());
    QVERIFY(!w.residentForTest());
}

void MainWindowTrayTest::hotkeyWhileBackgroundRaisesInsteadOfHiding() {
    // 片6 审中2:主窗可见但**非前台**时按热键=想呼到前台,不得反手藏进驻留。
    Env env;
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return true; });
    w.show();
    QWidget other;   // 抢走前台的它窗
    other.show();
    other.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(!w.isActiveWindow(), 2000);
    w.toggleMainWindowVisibility();
    QVERIFY(w.isVisible());           // 呼出分支:仍可见
    QVERIFY(!w.residentForTest());    // 绝未进驻留
}

void MainWindowTrayTest::hotkeyToggleWithoutTrayMinimizes() {
    Env env;
    ui::MainWindow w(env.ctx.get());
    w.setTrayAvailabilityProbe([]() { return false; });
    w.show();
    w.activateWindow();   // 隐藏分支要求前台(片6 复核修正中2)
    QTRY_VERIFY_WITH_TIMEOUT(w.isActiveWindow(), 2000);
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

void MainWindowTrayTest::assocHintArmsDeferredForEarlyWakeup() {
    // 片6 审中1:main.cpp 静默分支若不调 scheduleAssocOnboardingHint,3s
    // 定时器前的首呼出会永久漏引导。修复=装配即调一次(驻留态让位并置
    // deferred)。断言面:仅调 hint(不调 onLaunchUpdateCheck)也足以武装
    // deferred 补跑——呼出后 update check 出现,证明标志由 hint 置位。
    QTemporaryDir dir;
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
    w.scheduleAssocOnboardingHint();   // = main.cpp 静默分支的修复行
    QVERIFY(!w.findChild<QObject*>(QStringLiteral("launchUpdateChecker")));
    w.leaveResidencyAndShow();         // 3s 定时器远未到,早呼出
    QTRY_VERIFY_WITH_TIMEOUT(
        w.findChild<QObject*>(QStringLiteral("launchUpdateChecker")) != nullptr,
        3000);
}

void MainWindowTrayTest::applicationTrayRefreshesQuitPolicy() {
    QuitPolicyGuard restorePolicy;
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/alwaysShowIcon"), false);
    ui::MainWindow window(env.ctx.get());
    ui::ApplicationTray tray(window, *env.ctx);
    QVERIFY(QApplication::quitOnLastWindowClosed());

    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    emit window.trayConfigChanged();
    QCOMPARE(QApplication::quitOnLastWindowClosed(), !tray.isAvailable());
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), false);
    emit window.trayConfigChanged();
    QVERIFY(QApplication::quitOnLastWindowClosed());
}

void MainWindowTrayTest::applicationTrayEmitsResidencyOnlyOnEntry() {
    QuitPolicyGuard restorePolicy;
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/alwaysShowIcon"), false);
    ui::MainWindow window(env.ctx.get());
    window.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
    ui::ApplicationTray tray(window, *env.ctx);
    QSignalSpy entered(&tray, &ui::ApplicationTray::residencyEntered);
    window.startInTrayResidency();
    QVERIFY(window.isResident());
    QCOMPARE(entered.count(), 1);
    window.startInTrayResidency();
    QCOMPARE(entered.count(), 1);
    window.leaveResidencyAndShow();
    QVERIFY(!window.isResident());
    QCOMPARE(entered.count(), 1);
}

void MainWindowTrayTest::applicationTrayCanBeDestroyedByResidencyObserver() {
    QuitPolicyGuard restorePolicy;
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/alwaysShowIcon"), false);
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow window(env.ctx.get());
    window.setStartupIntent(ui::MainWindow::StartupIntent::TrayStart);
    auto tray = std::make_unique<ui::ApplicationTray>(window, *env.ctx);
    connect(tray.get(), &ui::ApplicationTray::residencyEntered, &window,
            [&tray] { tray.reset(); });
    window.startInTrayResidency();
    QVERIFY(!tray);
    QVERIFY(window.isResident());
    window.leaveResidencyAndShow();
    window.close();
    // The destroyed integration removed its availability callback; closing the
    // surviving window must not call a dangling capture or enter residency.
    QVERIFY(!window.isResident());
}

void MainWindowTrayTest::pinWindowsSurviveTrayResidencyAndCloseOnExplicitQuit() {
    QuitPolicyGuard restorePolicy;
    auto& pinMgr = uikit::PinWindowManager::instance();
    pinMgr.closeAllPins();
    const auto cleanupPins = qScopeGuard([&pinMgr] { pinMgr.closeAllPins(); });

    Env env;
    env.cfg.set(QStringLiteral("ui/tray/closeToTray"), true);
    ui::MainWindow window(env.ctx.get());
    window.setTrayAvailabilityProbe([]() { return true; });
    qApp->setQuitOnLastWindowClosed(false);
    QSignalSpy residencySpy(&window, &ui::MainWindow::residencyChanged);

    window.show();
    QVERIFY(window.isVisible());

    QImage img(QSize(96, 64), QImage::Format_RGBA8888);
    img.fill(QColor(32, 118, 210, 255));
    uikit::PinWindow* pin1 = pinMgr.pinImage(img, {}, QPoint(40, 40), &env.cfg);
    uikit::PinWindow* pin2 = pinMgr.pinImage(img, {}, QPoint(160, 40), &env.cfg);
    QVERIFY(pin1 != nullptr && pin1->isVisible());
    QVERIFY(pin2 != nullptr && pin2->isVisible());
    QVERIFY(!pin1->testAttribute(Qt::WA_QuitOnClose));
    pin1->setAnnotating(true);
    pin2->setClickThrough(true);
    QCOMPARE(pinMgr.pinCount(), 2);

    // 1. Closing MainWindow ('×') enters tray residency WITHOUT killing active PinWindows or companion bars.
    window.close();
    QVERIFY(!window.isVisible());
    QVERIFY(window.residentForTest());
    QCOMPARE(residencySpy.count(), 1);
    QCOMPARE(residencySpy.at(0).at(0).toBool(), true);
    QCOMPARE(pinMgr.pinCount(), 2);
    QVERIFY(pin1->isVisible());
    QVERIFY(pin2->isVisible());

    // 2. Closing one PinWindow while MainWindow is resident in tray must not terminate the event loop.
    pin2->setClickThrough(false);
    pin2->close();
    QCoreApplication::processEvents();
    QCOMPARE(pinMgr.pinCount(), 1);
    QVERIFY(window.residentForTest());

    // 3. Implicit show() while resident (e.g. screenshot "Open in Viewer" calling host->show() directly)
    //    must cleanly clear resident state so a subsequent '×' close hides back to tray residency.
    window.show();
    QVERIFY(window.isVisible());
    QVERIFY(!window.residentForTest());
    QCOMPARE(residencySpy.count(), 2);
    QCOMPARE(residencySpy.at(1).at(0).toBool(), false);

    window.close();
    QVERIFY(!window.isVisible());
    QVERIFY(window.residentForTest());
    QCOMPARE(residencySpy.count(), 3);
    QCOMPARE(residencySpy.at(2).at(0).toBool(), true);
    QCOMPARE(pinMgr.pinCount(), 1);
    QVERIFY(pin1->isVisible());

    // 4. Explicit application quit (Tray -> Quit / requestQuit) tears down remaining PinWindows cleanly.
    window.requestQuit();
    QVERIFY(!window.residentForTest());
    QCOMPARE(pinMgr.pinCount(), 0);
}

#ifdef Q_OS_WIN
void MainWindowTrayTest::applicationTrayRegistersCustomScreenshotHotkeyAndSuspendsDuringCapture() {
    QuitPolicyGuard restorePolicy;
    Env env;
    env.cfg.set(QStringLiteral("ui/tray/alwaysShowIcon"), false);
    env.cfg.set(QStringLiteral("screenshot/globalHotkeyEnabled"), true);
    env.cfg.set(QStringLiteral("screenshot/globalHotkeyPreset"), QStringLiteral("custom"));
    env.cfg.set(QStringLiteral("screenshot/globalHotkeySequence"), QStringLiteral("Ctrl+Alt+F13"));

    QVariantMap lastStatus;
    const auto subId = env.ctx->eventBus()->subscribe(
        QStringLiteral("screenshot.hotkeyStatus"),
        [&lastStatus](const QVariantMap& payload) { lastStatus = payload; });
    const auto unsub = qScopeGuard([&] { env.ctx->eventBus()->unsubscribe(subId); });

    ui::MainWindow window(env.ctx.get());
    ui::ApplicationTray tray(window, *env.ctx);
    QCOMPARE(lastStatus.value(QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(lastStatus.value(QStringLiteral("ok")).toBool(), true);
    QCOMPARE(lastStatus.value(QStringLiteral("portableText")).toString(),
             QStringLiteral("Ctrl+Alt+F13"));

    // While ApplicationTray holds Ctrl+Alt+F13, an external process cannot register it.
    base::GlobalHotkeyManager external;
    QVERIFY(!external.registerHotkey(
        1, 0x7C /*VK_F13*/,
        base::GlobalHotkeyManager::Control | base::GlobalHotkeyManager::Alt));

    // Suspending capture temporarily unregisters the OS hotkey so keystroke recording is never hijacked.
    env.ctx->eventBus()->publish(QStringLiteral("screenshot.hotkeySuspend"),
                                 QVariantMap{{QStringLiteral("suspended"), true}});
    QVERIFY(external.registerHotkey(
        1, 0x7C /*VK_F13*/,
        base::GlobalHotkeyManager::Control | base::GlobalHotkeyManager::Alt));
    external.unregisterHotkey(1);

    env.ctx->eventBus()->publish(QStringLiteral("screenshot.hotkeySuspend"),
                                 QVariantMap{{QStringLiteral("suspended"), false}});
    QCOMPARE(lastStatus.value(QStringLiteral("ok")).toBool(), true);

    // Negative path: if another app already owns Ctrl+Alt+F14, ApplicationTray reports ok=false.
    QVERIFY(external.registerHotkey(
        2, 0x7D /*VK_F14*/,
        base::GlobalHotkeyManager::Control | base::GlobalHotkeyManager::Alt));
    env.cfg.set(QStringLiteral("screenshot/globalHotkeySequence"), QStringLiteral("Ctrl+Alt+F14"));
    emit window.trayConfigChanged();
    QCOMPARE(lastStatus.value(QStringLiteral("ok")).toBool(), false);
    QCOMPARE(lastStatus.value(QStringLiteral("portableText")).toString(),
             QStringLiteral("Ctrl+Alt+F14"));
    external.unregisterHotkey(2);
}
#endif

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowTray, MainWindowTrayTest)
#include "MainWindowTrayTest.moc"
