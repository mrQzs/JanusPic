#include "TrayController.h"
#include "TrayFlyoutPanel.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/RecentFiles.h"

#include <QtTest>
#include <QApplication>
#include <QClipboard>
#include <QHash>
#include <QImage>
#include <QLabel>
#include <QMenu>
#include <QSignalSpy>
#include <QSystemTrayIcon>
#include <QToolButton>

using namespace janus;
using ui::TrayController;
using ui::TrayFlyoutPanel;

namespace {
class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def) const override {
        return m.value(k, def);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

QAction* findAction(QMenu* menu, const QString& textPart) {
    for (QAction* a : menu->actions())
        if (a->text().contains(textPart)) return a;
    return nullptr;
}
}  // namespace

// F14 片3:托盘胶水。offscreen:QSystemTrayIcon 构造/show 安全 no-op,
// 左键激活经 Q_INVOKABLE onActivated 直调(绕真托盘,设计 §5);
// 图标真可达性/气泡视效留真机清单。
class TrayControllerTest : public QObject {
    Q_OBJECT
private slots:
    void availabilityProbeInjected();
    void triggerPopupsFlyoutWithData();
    void triggerWhileVisibleDismisses();
    void latchSuppressesReopen();
    void contextClickDiscardsLatch();
    void clipboardCardFollowsProbeAndSetting();
    void contextMenuEmitsSignals();
    void recentSubmenuBuildsAndActivates();
    void flyoutSignalsForwarded();
    void balloonShownOnce();
    void residentStateUpdatesStatusAndTooltip();
    void iconVisibilityAccounting();
};

void TrayControllerTest::availabilityProbeInjected() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController on(&cfg, &recents, []() { return true; });
    TrayController off(&cfg, &recents, []() { return false; });
    QVERIFY(on.isAvailable());
    QVERIFY(!off.isAvailable());
}

void TrayControllerTest::triggerPopupsFlyoutWithData() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    recents.add(QStringLiteral("C:/img/a.png"));
    recents.add(QStringLiteral("C:/img/b.png"));
    TrayController tc(&cfg, &recents, []() { return true; });
    tc.onActivated(QSystemTrayIcon::Trigger);
    auto* fly = tc.flyoutForTest();
    QVERIFY(fly->isVisible());
    // 弹出时现读 RecentFiles(由近到远:b 在前)。
    auto* row0 = fly->findChild<QToolButton*>(QStringLiteral("flyRecentRow0"));
    QVERIFY(row0);
    QVERIFY(row0->text().contains(QStringLiteral("b.png")));
    fly->dismiss();
}

void TrayControllerTest::triggerWhileVisibleDismisses() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(tc.flyoutForTest()->isVisible());
    // offscreen 无真「点外自关」:面板仍可见时再次 Trigger → 显式收起。
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(!tc.flyoutForTest()->isVisible());
}

void TrayControllerTest::latchSuppressesReopen() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    tc.onActivated(QSystemTrayIcon::Trigger);
    auto* fly = tc.flyoutForTest();
    QVERIFY(fly->isVisible());
    // 真机时序模拟:点托盘 → popup 因点外先自隐(裸 hide,鼠标在 trayRect
    // 内 → latch 置)→ Trigger 到达 → 消费 latch,不重弹。
    // offscreen 下 tray geometry 无效,popupAt 已回退鼠标位;直接用面板
    // 内部 latch:popupAt 记录的 trayRect 即回退矩形(含鼠标点)。
    fly->hide();   // 模拟 Qt Popup 自动关(非程序化)
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(!fly->isVisible());   // latch 消费:本次点击=toggle-off
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(fly->isVisible());    // latch 已清:下次点击正常弹
    fly->dismiss();
}

void TrayControllerTest::contextClickDiscardsLatch() {
    // 复核修正回归(片3低1):flyout 开着时右击托盘——点外自隐置 latch,
    // Context 到达须消费丢弃,否则 2s 内下一次左键被误吞不弹。
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    tc.onActivated(QSystemTrayIcon::Trigger);
    auto* fly = tc.flyoutForTest();
    fly->hide();                                  // 模拟右键按下时点外自隐
    tc.onActivated(QSystemTrayIcon::Context);     // 右键:清 latch
    tc.onActivated(QSystemTrayIcon::Trigger);     // 随后的左键必须正常弹出
    QVERIFY(fly->isVisible());
    fly->dismiss();
}

void TrayControllerTest::clipboardCardFollowsProbeAndSetting() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    auto* fly = tc.flyoutForTest();
    auto* card = fly->findChild<QWidget*>(QStringLiteral("flyClipboardCard"));

    QImage img(8, 8, QImage::Format_ARGB32);
    img.fill(Qt::red);
    QGuiApplication::clipboard()->setImage(img);
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(!card->isHidden());   // 有图 + 设置默认开 → 卡显
    fly->dismiss();

    cfg.set(QStringLiteral("ui/tray/clipboardCard"), false);
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(card->isHidden());    // 设置关:连轻探都不做(设计 T4)
    fly->dismiss();

    cfg.set(QStringLiteral("ui/tray/clipboardCard"), true);
    QGuiApplication::clipboard()->setText(QStringLiteral("not an image"));
    tc.onActivated(QSystemTrayIcon::Trigger);
    QVERIFY(card->isHidden());    // 无图:卡隐
    fly->dismiss();
}

void TrayControllerTest::contextMenuEmitsSignals() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    QMenu* menu = tc.contextMenuForTest();
    QVERIFY(menu);

    QSignalSpy openMain(&tc, &TrayController::openMainRequested);
    QSignalSpy openImage(&tc, &TrayController::openImageRequested);
    QSignalSpy shot(&tc, &TrayController::screenshotRequested);
    QSignalSpy clip(&tc, &TrayController::clipboardOpenRequested);
    QSignalSpy settings(&tc, &TrayController::settingsRequested);
    QSignalSpy quit(&tc, &TrayController::quitRequested);

    findAction(menu, QStringLiteral("打开主窗口"))->trigger();
    findAction(menu, QStringLiteral("打开图片"))->trigger();
    findAction(menu, QStringLiteral("截图"))->trigger();
    findAction(menu, QStringLiteral("剪贴板"))->trigger();
    findAction(menu, QStringLiteral("设置"))->trigger();
    findAction(menu, QStringLiteral("退出"))->trigger();

    QCOMPARE(openMain.count(), 1);
    QCOMPARE(openImage.count(), 1);
    QCOMPARE(shot.count(), 1);
    QCOMPARE(clip.count(), 1);
    QCOMPARE(settings.count(), 1);
    QCOMPARE(quit.count(), 1);
}

void TrayControllerTest::recentSubmenuBuildsAndActivates() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    recents.add(QStringLiteral("C:/img/one.png"));
    recents.add(QStringLiteral("C:/img/two.png"));
    TrayController tc(&cfg, &recents, []() { return true; });
    QMenu* menu = tc.contextMenuForTest();
    QAction* recentAct = findAction(menu, QStringLiteral("最近打开"));
    QVERIFY(recentAct);
    QMenu* sub = recentAct->menu();
    QVERIFY(sub);
    emit sub->aboutToShow();   // 惰性重建(弹出现读)
    QCOMPARE(sub->actions().size(), 2);
    QVERIFY(sub->actions().first()->text().contains(QStringLiteral("two.png")));

    QSignalSpy spy(&tc, &TrayController::recentActivated);
    sub->actions().first()->trigger();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("C:/img/two.png"));
}

void TrayControllerTest::flyoutSignalsForwarded() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    recents.add(QStringLiteral("C:/img/fwd.png"));
    TrayController tc(&cfg, &recents, []() { return true; });
    tc.onActivated(QSystemTrayIcon::Trigger);
    auto* fly = tc.flyoutForTest();

    QSignalSpy openImage(&tc, &TrayController::openImageRequested);
    QSignalSpy shot(&tc, &TrayController::screenshotRequested);
    QSignalSpy recent(&tc, &TrayController::recentActivated);
    QSignalSpy settings(&tc, &TrayController::settingsRequested);
    QSignalSpy quit(&tc, &TrayController::quitRequested);

    fly->findChild<QToolButton*>(QStringLiteral("flyOpenBtn"))->click();
    tc.onActivated(QSystemTrayIcon::Trigger);
    fly->findChild<QToolButton*>(QStringLiteral("flyScreenshotBtn"))->click();
    tc.onActivated(QSystemTrayIcon::Trigger);
    fly->findChild<QToolButton*>(QStringLiteral("flyRecentRow0"))->click();
    tc.onActivated(QSystemTrayIcon::Trigger);
    fly->findChild<QToolButton*>(QStringLiteral("flySettingsBtn"))->click();
    tc.onActivated(QSystemTrayIcon::Trigger);
    fly->findChild<QToolButton*>(QStringLiteral("flyQuitBtn"))->click();

    QCOMPARE(openImage.count(), 1);
    QCOMPARE(shot.count(), 1);
    QCOMPARE(recent.count(), 1);
    QCOMPARE(recent.at(0).at(0).toString(), QStringLiteral("C:/img/fwd.png"));
    QCOMPARE(settings.count(), 1);
    QCOMPARE(quit.count(), 1);
}

void TrayControllerTest::balloonShownOnce() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    QVERIFY(!cfg.m.value(QStringLiteral("ui/tray/balloonShown"), false).toBool());
    tc.showFirstResidencyBalloonOnce();
    QVERIFY(cfg.m.value(QStringLiteral("ui/tray/balloonShown")).toBool());
    tc.showFirstResidencyBalloonOnce();   // 二次:no-op(不重置不重弹)
    QVERIFY(cfg.m.value(QStringLiteral("ui/tray/balloonShown")).toBool());
}

void TrayControllerTest::residentStateUpdatesStatusAndTooltip() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    tc.setResident(true);
    QVERIFY(tc.trayIconForTest()->toolTip().contains(QStringLiteral("后台运行中")));
    tc.onActivated(QSystemTrayIcon::Trigger);
    auto* status =
        tc.flyoutForTest()->findChild<QLabel*>(QStringLiteral("flyStatusLine"));
    QVERIFY(status->text().contains(QStringLiteral("后台运行中")));
    tc.flyoutForTest()->dismiss();

    tc.setResident(false);
    QVERIFY(!tc.trayIconForTest()->toolTip().contains(QStringLiteral("后台运行中")));
}

void TrayControllerTest::iconVisibilityAccounting() {
    FakeConfig cfg;
    core::RecentFiles recents(&cfg);
    TrayController tc(&cfg, &recents, []() { return true; });
    QVERIFY(!tc.isIconVisible());   // 构造不自显(显隐策略在装配层,片6)
    tc.setIconVisible(true);
    QVERIFY(tc.isIconVisible());
    tc.setIconVisible(false);
    QVERIFY(!tc.isIconVisible());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(TrayController, TrayControllerTest)
#include "TrayControllerTest.moc"
