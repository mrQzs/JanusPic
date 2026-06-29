// 自绘窗口控制:点击发对应信号、最大化切换状态与图标、按钮有矢量图标、尺寸随字体自适应。

#include "WindowControls.h"

#include <QToolButton>
#include <QSignalSpy>
#include <QtTest>

using janus::ui::WindowControls;

class WindowControlsTest : public QObject {
    Q_OBJECT
private slots:
    void clicksEmitSignals();
    void maximizedTogglesStateAndIcon();
    void buttonsHaveIcons();
    void paletteChangeRetintsIcons();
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

void WindowControlsTest::maximizedTogglesStateAndIcon() {
    WindowControls wc;
    QVERIFY(!wc.isMaximizedState());
    wc.setMaximized(true);
    QVERIFY(wc.isMaximizedState());
    QVERIFY(!wc.findChild<QToolButton*>(QStringLiteral("winMaxBtn"))->icon().isNull());
    wc.setMaximized(false);
    QVERIFY(!wc.isMaximizedState());
}

void WindowControlsTest::buttonsHaveIcons() {
    WindowControls wc;
    for (const QString& name : {QStringLiteral("winMinBtn"), QStringLiteral("winMaxBtn"),
                                QStringLiteral("winCloseBtn")}) {
        auto* b = wc.findChild<QToolButton*>(name);
        QVERIFY2(b && !b->icon().isNull(), qPrintable(name));
    }
}

// Codex review P2 回归:调色板变化(主题切换)须自动重渲图标色,无需外部 retint。
void WindowControlsTest::paletteChangeRetintsIcons() {
    WindowControls wc;
    auto* close = wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(close);
    const QImage before = close->icon().pixmap(close->iconSize()).toImage();
    QPalette pal = wc.palette();
    pal.setColor(QPalette::WindowText, QColor(10, 200, 40));   // 触发 PaletteChange
    wc.setPalette(pal);
    const QImage after = close->icon().pixmap(close->iconSize()).toImage();
    QVERIFY(!before.isNull() && !after.isNull());
    QVERIFY2(before != after, "调色板变化后图标应按新色重渲");
}

void WindowControlsTest::sizeScalesWithFont() {
    WindowControls wc;
    auto* close = wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QFont small = wc.font(); small.setPointSize(8);  wc.setFont(small);
    const int w1 = close->width();
    QFont large = wc.font(); large.setPointSize(22); wc.setFont(large);
    const int w2 = close->width();
    QVERIFY2(w2 > w1, "窗口控制按钮宽度应随字号增大(自适应,非写死)");
}

QTEST_MAIN(WindowControlsTest)
#include "WindowControlsTest.moc"
