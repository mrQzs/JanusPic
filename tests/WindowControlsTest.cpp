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
    void fixedTintOverridesPaletteChange();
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

// app.html 渐变顶栏:窗控图标恒白。setFixedTint 固定色后,PaletteChange 不再
// 覆写图标色(否则明主题切换会把白图标改回深色,在渐变底上不可见)。
void WindowControlsTest::fixedTintOverridesPaletteChange() {
    WindowControls wc;
    wc.setFixedTint(QColor(Qt::white));
    auto* close = wc.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(close);
    const QImage tinted = close->icon().pixmap(close->iconSize()).toImage();
    // 确为白色描边:转非预乘格式判色(offscreen 下图标小、描边细,预乘
    // ARGB 会把半透明白像素的 rgb 一并压低),白描边非预乘 rgb 恒 255。
    const QImage straight = tinted.convertToFormat(QImage::Format_ARGB32);
    bool hasWhite = false;
    for (int y = 0; y < straight.height() && !hasWhite; ++y)
        for (int x = 0; x < straight.width() && !hasWhite; ++x) {
            const QRgb px = straight.pixel(x, y);
            if (qAlpha(px) > 120 && qRed(px) >= 250 && qGreen(px) >= 250
                && qBlue(px) >= 250)
                hasWhite = true;
        }
    QVERIFY2(hasWhite, "固定白 tint 后图标应为白色描边");

    QPalette pal = wc.palette();
    pal.setColor(QPalette::WindowText, QColor(10, 200, 40));   // 触发 PaletteChange
    wc.setPalette(pal);
    const QImage after = close->icon().pixmap(close->iconSize()).toImage();
    QVERIFY2(after == tinted, "固定 tint 下调色板变化不应改写图标色");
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
}

QTEST_MAIN(WindowControlsTest)
#include "WindowControlsTest.moc"
