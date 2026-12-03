// 自绘窗口控制:点击发对应信号、最大化切换状态与读屏名、三颗圆钮(悬停提亮)、尺寸随字体自适应。

#include "WindowControls.h"

#include <QToolButton>
#include <QSignalSpy>
#include <QtTest>

using janus::ui::WindowControls;

class WindowControlsTest : public QObject {
    Q_OBJECT
private slots:
    void clicksEmitSignals();
    void maximizedTogglesStateAndLabel();
    void buttonsHaveIcons();
    void hoverLightsTheBall();
    void dprChangeRetintsIcons();
    void sizeScalesWithFont();
};

void WindowControlsTest::clicksEmitSignals() {
    WindowControls wc;
    QSignalSpy minSpy(&wc, &WindowControls::minimizeRequested);
    QSignalSpy maxSpy(&wc, &WindowControls::maximizeToggleRequested);
    QSignalSpy closeSpy(&wc, &WindowControls::closeRequested);
    wc.findChild<QToolButton*>(QStringLiteral("winMinBtn"))->click();
    wc.findChild<QToolButton*>(QStringLiteral("winMaxBtn"))->click();
    wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"))->click();
    QCOMPARE(minSpy.count(), 1);
    QCOMPARE(maxSpy.count(), 1);
    QCOMPARE(closeSpy.count(), 1);
}

void WindowControlsTest::maximizedTogglesStateAndLabel() {
    WindowControls wc;
    auto* max = wc.findChild<QToolButton*>(QStringLiteral("winMaxBtn"));
    QVERIFY(!wc.isMaximizedState());
    QCOMPARE(max->accessibleName(), QStringLiteral("最大化"));
    wc.setMaximized(true);
    QVERIFY(wc.isMaximizedState());
    QCOMPARE(max->accessibleName(), QStringLiteral("还原"));
    QCOMPARE(max->toolTip(), QStringLiteral("还原"));
    QVERIFY(!max->icon().isNull());
    wc.setMaximized(false);
    QVERIFY(!wc.isMaximizedState());
    QCOMPARE(max->accessibleName(), QStringLiteral("最大化"));
}

void WindowControlsTest::buttonsHaveIcons() {
    WindowControls wc;
    for (const QString& name : {QStringLiteral("winMinBtn"), QStringLiteral("winMaxBtn"),
                                QStringLiteral("winCloseBtn")}) {
        auto* b = wc.findChild<QToolButton*>(name);
        QVERIFY2(b && !b->icon().isNull(), qPrintable(name));
    }
}

// 圆钮自带颜色;悬停(QIcon::Active)是提亮的同一颗圆钮。
void WindowControlsTest::hoverLightsTheBall() {
    WindowControls wc;
    auto* close = wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(close);
    const QImage normal = close->icon().pixmap(close->iconSize(), QIcon::Normal).toImage();
    const QImage lit = close->icon().pixmap(close->iconSize(), QIcon::Active).toImage();
    QVERIFY(!normal.isNull() && !lit.isNull());
    QVERIFY2(normal != lit, "悬停应换成提亮的圆钮");
    const QPoint mid(normal.width() / 2, normal.height() / 3);
    QVERIFY2(qGray(lit.pixel(mid)) >= qGray(normal.pixel(mid)), "提亮不应变暗");
}

// F16/P58 回归:跨屏/热插拔更高 DPI 屏(DevicePixelRatioChange)须重渲图标,
// 令 IconRepository 按新最高屏 DPR 供给保持锐利。清空图标后发事件,验证回填
// (若无 DevicePixelRatioChange 分支则图标保持为空 → 用例失败)。
void WindowControlsTest::dprChangeRetintsIcons() {
    WindowControls wc;
    auto* close = wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(close);
    close->setIcon(QIcon());
    QVERIFY(close->icon().isNull());
    QEvent ev(QEvent::DevicePixelRatioChange);
    QCoreApplication::sendEvent(&wc, &ev);
    QVERIFY2(!close->icon().isNull(), "DevicePixelRatioChange 应重渲图标(F16/P58)");
}

void WindowControlsTest::sizeScalesWithFont() {
    WindowControls wc;
    auto* close = wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QFont small = wc.font(); small.setPointSize(8);  wc.setFont(small);
    const int w1 = close->width();
    QFont large = wc.font(); large.setPointSize(22); wc.setFont(large);
    const int w2 = close->width();
    QVERIFY2(w2 > w1, "窗口控制按钮宽度应随字号增大(自适应,非写死)");
    QVERIFY2(close->iconSize().width() == qRound(close->height() / 2.0), "圆钮约为栏高一半");
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(WindowControls, WindowControlsTest)
#include "WindowControlsTest.moc"
