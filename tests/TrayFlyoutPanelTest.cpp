#include "TrayFlyoutPanel.h"

#include <QtTest>
#include <QApplication>
#include <QCursor>
#include <QLabel>
#include <QScreen>
#include <QSignalSpy>
#include <QToolButton>

#include <algorithm>

using namespace janus::ui;

// F14 片2:托盘快捷面板(Qt::Popup 自绘 HUD)。offscreen 可测:结构/信号/
// latch 因果/Esc 抑制/多屏定位夹取;Popup 焦点竞态留真机清单(设计 §5)。
class TrayFlyoutPanelTest : public QObject {
    Q_OBJECT
private slots:
    void popupFlagAndTranslucency();
    void recentsRenderCappedRowsAndSignal();
    void emptyRecentsHideSection();
    void clipboardCardTogglesAndSignals();
    void quickActionsAndFooterSignals();
    void statusLineShown();
    void escSuppressesLatchAndHides();
    void pointerHideInsideTrayRectSetsLatch();
    void pointerHideOutsideTrayRectNoLatch();
    void latchConsumedOnce();
    void popupAtBottomTrayStaysInsideScreenAboveTray();
    void popupAtInvalidRectFallsBackOnScreen();
    void autoDismissHides();
    void oversizedPanelGeometryPureFunctions();
    void repopupClearsStaleLatch();
    void brandHeaderDrawsLogo();
#ifdef Q_OS_LINUX
    void waylandEmptyTrayGeometryFallback();
#endif
};

void TrayFlyoutPanelTest::popupFlagAndTranslucency() {
    TrayFlyoutPanel panel;
    QVERIFY(panel.windowFlags().testFlag(Qt::Popup));
    QVERIFY(panel.windowFlags().testFlag(Qt::FramelessWindowHint));
    QVERIFY(panel.testAttribute(Qt::WA_TranslucentBackground));
    QVERIFY(!panel.isVisible());
}

void TrayFlyoutPanelTest::recentsRenderCappedRowsAndSignal() {
    TrayFlyoutPanel panel;
    QVector<TrayFlyoutPanel::RecentItem> items;
    for (int i = 0; i < 5; ++i)   // 超量供给:面板只呈现前 3(设计稿)
        items.append({QStringLiteral("C:/img/p%1.png").arg(i),
                      QStringLiteral("p%1.png").arg(i),
                      QStringLiteral("今天 09:41"), i});
    panel.setRecents(items);
    QVERIFY(panel.findChild<QWidget*>(QStringLiteral("flyRecentRow0")));
    QVERIFY(panel.findChild<QWidget*>(QStringLiteral("flyRecentRow2")));
    QVERIFY(!panel.findChild<QWidget*>(QStringLiteral("flyRecentRow3")));

    QSignalSpy spy(&panel, &TrayFlyoutPanel::recentActivated);
    auto* row1 = panel.findChild<QToolButton*>(QStringLiteral("flyRecentRow1"));
    QVERIFY(row1);
    row1->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("C:/img/p1.png"));
}

void TrayFlyoutPanelTest::emptyRecentsHideSection() {
    TrayFlyoutPanel panel;
    panel.setRecents({{QStringLiteral("C:/a.png"), QStringLiteral("a.png"),
                       QStringLiteral("昨天"), 0}});
    auto* header = panel.findChild<QWidget*>(QStringLiteral("flyRecentHeader"));
    QVERIFY(header);
    QVERIFY(!header->isHidden());
    panel.setRecents({});
    QVERIFY(header->isHidden());   // 空清单:整节收起,不留空标题
    QVERIFY(!panel.findChild<QWidget*>(QStringLiteral("flyRecentRow0")));
}

void TrayFlyoutPanelTest::clipboardCardTogglesAndSignals() {
    TrayFlyoutPanel panel;
    auto* card = panel.findChild<QWidget*>(QStringLiteral("flyClipboardCard"));
    QVERIFY(card);
    QVERIFY(card->isHidden());   // 缺省隐(弹出时由 controller 轻探后置位)
    panel.setClipboardAvailable(true);
    QVERIFY(!card->isHidden());

    QSignalSpy spy(&panel, &TrayFlyoutPanel::clipboardOpenRequested);
    auto* openBtn =
        panel.findChild<QToolButton*>(QStringLiteral("flyClipboardOpenBtn"));
    QVERIFY(openBtn);
    openBtn->click();
    QCOMPARE(spy.count(), 1);

    panel.setClipboardAvailable(false);
    QVERIFY(card->isHidden());
}

void TrayFlyoutPanelTest::quickActionsAndFooterSignals() {
    TrayFlyoutPanel panel;
    QSignalSpy openSpy(&panel, &TrayFlyoutPanel::openImageRequested);
    QSignalSpy shotSpy(&panel, &TrayFlyoutPanel::screenshotRequested);
    QSignalSpy clipSpy(&panel, &TrayFlyoutPanel::clipboardOpenRequested);
    QSignalSpy settingsSpy(&panel, &TrayFlyoutPanel::settingsRequested);
    QSignalSpy quitSpy(&panel, &TrayFlyoutPanel::quitRequested);

    panel.findChild<QToolButton*>(QStringLiteral("flyOpenBtn"))->click();
    panel.findChild<QToolButton*>(QStringLiteral("flyScreenshotBtn"))->click();
    panel.findChild<QToolButton*>(QStringLiteral("flyClipboardBtn"))->click();
    panel.findChild<QToolButton*>(QStringLiteral("flySettingsBtn"))->click();
    panel.findChild<QToolButton*>(QStringLiteral("flyQuitBtn"))->click();

    QCOMPARE(openSpy.count(), 1);
    QCOMPARE(shotSpy.count(), 1);
    QCOMPARE(clipSpy.count(), 1);   // 快速操作「剪贴板」与卡「打开」同信号
    QCOMPARE(settingsSpy.count(), 1);
    QCOMPARE(quitSpy.count(), 1);
}

void TrayFlyoutPanelTest::statusLineShown() {
    TrayFlyoutPanel panel;
    panel.setStatusLine(QStringLiteral("后台运行中 · 2.0.0"));
    auto* label = panel.findChild<QLabel*>(QStringLiteral("flyStatusLine"));
    QVERIFY(label);
    QCOMPARE(label->text(), QStringLiteral("后台运行中 · 2.0.0"));
}

void TrayFlyoutPanelTest::escSuppressesLatchAndHides() {
    TrayFlyoutPanel panel;
    const QRect tray(20, 700, 32, 24);
    panel.popupAt(tray);
    QVERIFY(panel.isVisible());
    QCursor::setPos(tray.center());   // 即使鼠标恰在托盘上,Esc 也不置 latch
    QTest::keyClick(&panel, Qt::Key_Escape);
    QVERIFY(!panel.isVisible());
    QVERIFY(!panel.consumeTrayToggleLatch());   // 键盘隐藏 ≠ 托盘点击因果
}

void TrayFlyoutPanelTest::pointerHideInsideTrayRectSetsLatch() {
    TrayFlyoutPanel panel;
    const QRect tray(QCursor::pos() - QPoint(10, 8), QSize(32, 24));
    panel.popupAt(tray);   // 让当前鼠标位置落在 trayRect 内
    QVERIFY(panel.isVisible());
    // 裸 hide() 模拟 Qt Popup 点外自动关(我们自己的显式隐藏都走 suppress)。
    panel.hide();
    QVERIFY(panel.consumeTrayToggleLatch());   // 因果成立:随后的 Trigger 消费
}

void TrayFlyoutPanelTest::pointerHideOutsideTrayRectNoLatch() {
    TrayFlyoutPanel panel;
    const QRect tray(QCursor::pos() + QPoint(300, 200), QSize(32, 24));
    panel.popupAt(tray);   // 鼠标远离 trayRect
    panel.hide();
    QVERIFY(!panel.consumeTrayToggleLatch());   // 点外别处关闭 → 下次点击正常弹
}

void TrayFlyoutPanelTest::latchConsumedOnce() {
    TrayFlyoutPanel panel;
    const QRect tray(QCursor::pos() - QPoint(5, 5), QSize(32, 24));
    panel.popupAt(tray);
    panel.hide();
    QVERIFY(panel.consumeTrayToggleLatch());
    QVERIFY(!panel.consumeTrayToggleLatch());   // 读后清:一次因果只吞一次
}

void TrayFlyoutPanelTest::popupAtBottomTrayStaysInsideScreenAboveTray() {
    TrayFlyoutPanel panel;
    const QRect avail = QGuiApplication::primaryScreen()->availableGeometry();
    // 伪造右下角托盘(任务栏在底的典型位形)。
    const QRect tray(avail.right() - 40, avail.bottom() - 28, 32, 24);
    panel.popupAt(tray);
    QVERIFY(panel.isVisible());
    QVERIFY(avail.contains(panel.frameGeometry()));           // 整体在可用区内
    QVERIFY(panel.frameGeometry().bottom() <= tray.top());    // 弹在托盘上方
}

void TrayFlyoutPanelTest::popupAtInvalidRectFallsBackOnScreen() {
    TrayFlyoutPanel panel;
    panel.popupAt(QRect());   // 无效矩形:回退鼠标所在屏(设计 T8 回退链)
    QVERIFY(panel.isVisible());
    bool onSomeScreen = false;
    for (QScreen* s : QGuiApplication::screens())
        onSomeScreen |= s->availableGeometry().contains(panel.frameGeometry());
    QVERIFY(onSomeScreen);
}

void TrayFlyoutPanelTest::autoDismissHides() {
    TrayFlyoutPanel panel;
    panel.setAutoDismissForTest(80);   // 缩 15s 兜底为 80ms 以便测试
    panel.popupAt(QRect(100, 100, 32, 24));
    QVERIFY(panel.isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!panel.isVisible(), 2000);
    QVERIFY(!panel.consumeTrayToggleLatch());   // 超时收起是程序化隐藏,无 latch
}

void TrayFlyoutPanelTest::oversizedPanelGeometryPureFunctions() {
    // 复核修正回归(片2中3):300% 缩放/小屏下面板>可用区,原 std::clamp
    // lo>hi 是 UB——纯函数缝直接喂极端值。
    const QRect avail(0, 0, 300, 200);
    const QSize bounded = TrayFlyoutPanel::boundedPanelSize(
        QSize(340, 560), avail.size());
    QCOMPARE(bounded, QSize(300, 200));   // 尺寸钳进可用区
    // 面板恰占满可用区:位置必须恰为左上角,无 UB 无越界。
    const QPoint p = TrayFlyoutPanel::clampedPopupPosition(
        avail, QRect(280, 180, 16, 16), bounded);
    QCOMPARE(p, avail.topLeft());
    // 常规尺寸(底部任务栏):在界内且弹在托盘上方。
    const QPoint q = TrayFlyoutPanel::clampedPopupPosition(
        avail, QRect(260, 180, 16, 16), QSize(120, 90));
    QVERIFY(avail.contains(QRect(q, QSize(120, 90))));
    QVERIFY(q.y() + 90 <= 180);
}

void TrayFlyoutPanelTest::repopupClearsStaleLatch() {
    // 复核修正回归(片2低):新一轮弹出作废旧因果,过期兜底不误清后轮。
    TrayFlyoutPanel panel;
    const QRect tray(QCursor::pos() - QPoint(5, 5), QSize(32, 24));
    panel.popupAt(tray);
    panel.hide();                              // latch 置
    panel.popupAt(tray);                       // 重新弹出:旧 latch 作废
    QVERIFY(!panel.consumeTrayToggleLatch());
    panel.dismiss();
}

// 用户反馈(2026-10-22):头部是自绘青 / 品红双色环,不是品牌 Logo。现画金属版
// Logo(与标题栏徽标同源):自绘环中心是面板底色的空心,Logo 中心是双人头剪影——
// 以品牌格中心 1/5 区域里的彩色像素判定。
void TrayFlyoutPanelTest::brandHeaderDrawsLogo() {
    TrayFlyoutPanel panel;
    panel.adjustSize();
    auto* dot = panel.findChild<QWidget*>(QStringLiteral("flyBrandDot"));
    QVERIFY(dot);
    const QImage img = panel.grab().toImage().convertToFormat(QImage::Format_RGB32);
    const qreal dpr = img.devicePixelRatio();
    const QRect g = dot->geometry();
    int colored = 0;
    for (int y = g.top() + g.height() * 2 / 5; y <= g.top() + g.height() * 3 / 5; ++y)
        for (int x = g.left() + g.width() * 2 / 5; x <= g.left() + g.width() * 3 / 5; ++x) {
            const QColor c = img.pixelColor(qRound(x * dpr), qRound(y * dpr));
            const int hi = std::max({c.red(), c.green(), c.blue()});
            const int lo = std::min({c.red(), c.green(), c.blue()});
            if (hi - lo > 60) ++colored;
        }
    QVERIFY2(colored >= 3, qPrintable(QStringLiteral("品牌格中心彩色像素 %1").arg(colored)));
    if (const QByteArray dir = qgetenv("JANUS_SNAP_DIR"); !dir.isEmpty())
        panel.grab().save(QString::fromLocal8Bit(dir) + QStringLiteral("/tray-flyout.png"));
}

#ifdef Q_OS_LINUX
void TrayFlyoutPanelTest::waylandEmptyTrayGeometryFallback() {
    qputenv("JANUS_TEST_WAYLAND_TRAY_EMPTY_GEOM", "1");
    struct EnvRestore {
        ~EnvRestore() { qunsetenv("JANUS_TEST_WAYLAND_TRAY_EMPTY_GEOM"); }
    } restore;
    TrayFlyoutPanel panel;
    panel.popupAt(QRect());
    QVERIFY(!panel.isVisible());
    panel.dismiss();
}
#endif

#include "SuiteRunner.h"
JANUS_TEST_MAIN(TrayFlyoutPanel, TrayFlyoutPanelTest)
#include "TrayFlyoutPanelTest.moc"
