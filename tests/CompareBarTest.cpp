// 片F6b:前后对比悬浮控制条。CompareBar 为 ui/src 私有类,直接编译其源 + SegmentedControl。
// 验:控件齐全 + 默认值 + 样式切换的方向段/不透明度滑杆显隐 + 变更发信号 + syncFrom 防回环 +
// 贴底居中定位。offscreen,纯 API/信号驱动(可视性用 isVisibleTo 免依赖 host 曝光)。

#include "CompareBar.h"
#include "SegmentedControl.h"

#include <QLabel>
#include <QSignalSpy>
#include <QSlider>
#include <QWidget>
#include <QtTest/QtTest>

using janus::ui::CompareBar;
using janus::ui::SegmentedControl;

class CompareBarTest : public QObject {
    Q_OBJECT
private slots:
    void constructsWithControls() {
        QWidget host; host.resize(800, 600);
        CompareBar bar(&host);
        QVERIFY(bar.findChild<SegmentedControl*>(QStringLiteral("cmpBarStyle")));
        QVERIFY(bar.findChild<SegmentedControl*>(QStringLiteral("cmpBarAxis")));
        QVERIFY(bar.findChild<QLabel*>(QStringLiteral("cmpBarFadeLabel")));
        QVERIFY(bar.findChild<QSlider*>(QStringLiteral("cmpBarFade")));
    }

    void defaults() {
        QWidget host; host.resize(800, 600);
        CompareBar bar(&host);
        QCOMPARE(bar.styleIndex(), 0);   // 分屏
        QCOMPARE(bar.axisIndex(),  0);   // 竖
        QCOMPARE(bar.fadeValue(), 50);
    }

    void styleSwitchTogglesAxisAndFadeVisibility() {
        QWidget host; host.resize(800, 600);
        CompareBar bar(&host);
        auto* style = bar.findChild<SegmentedControl*>(QStringLiteral("cmpBarStyle"));
        auto* axis  = bar.findChild<SegmentedControl*>(QStringLiteral("cmpBarAxis"));
        auto* fade  = bar.findChild<QSlider*>(QStringLiteral("cmpBarFade"));
        QVERIFY(style && axis && fade);
        // 分屏(默认):显方向段、隐不透明度滑杆。
        QVERIFY(axis->isVisibleTo(&bar));
        QVERIFY(!fade->isVisibleTo(&bar));
        // 切淡入淡出:隐方向段、显不透明度滑杆。
        style->setCurrentIndex(1);
        QVERIFY(!axis->isVisibleTo(&bar));
        QVERIFY(fade->isVisibleTo(&bar));
        // 切回分屏还原。
        style->setCurrentIndex(0);
        QVERIFY(axis->isVisibleTo(&bar));
        QVERIFY(!fade->isVisibleTo(&bar));
    }

    void controlsEmitSignals() {
        QWidget host; host.resize(800, 600);
        CompareBar bar(&host);
        auto* style = bar.findChild<SegmentedControl*>(QStringLiteral("cmpBarStyle"));
        auto* axis  = bar.findChild<SegmentedControl*>(QStringLiteral("cmpBarAxis"));
        auto* fade  = bar.findChild<QSlider*>(QStringLiteral("cmpBarFade"));
        QSignalSpy styleSpy(&bar, &CompareBar::styleChanged);
        QSignalSpy axisSpy(&bar, &CompareBar::axisChanged);
        QSignalSpy fadeSpy(&bar, &CompareBar::fadeChanged);
        style->setCurrentIndex(1);
        QCOMPARE(styleSpy.count(), 1);
        QCOMPARE(styleSpy.takeFirst().at(0).toInt(), 1);
        axis->setCurrentIndex(1);
        QCOMPARE(axisSpy.count(), 1);
        fade->setValue(30);
        QCOMPARE(fadeSpy.count(), 1);
        QCOMPARE(fadeSpy.takeFirst().at(0).toInt(), 30);
    }

    void syncFromDoesNotEmit() {
        QWidget host; host.resize(800, 600);
        CompareBar bar(&host);
        QSignalSpy styleSpy(&bar, &CompareBar::styleChanged);
        QSignalSpy axisSpy(&bar, &CompareBar::axisChanged);
        QSignalSpy fadeSpy(&bar, &CompareBar::fadeChanged);
        bar.syncFrom(1, 1, 30);   // ImageView→bar 回写不得回发(防回环)
        QCOMPARE(styleSpy.count(), 0);
        QCOMPARE(axisSpy.count(),  0);
        QCOMPARE(fadeSpy.count(),  0);
        QCOMPARE(bar.styleIndex(), 1);
        QCOMPARE(bar.axisIndex(),  1);
        QCOMPARE(bar.fadeValue(), 30);
    }

    void relayoutBottomCenter() {
        QWidget host; host.resize(800, 600);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        CompareBar bar(&host);
        bar.relayout();
        // 贴下缘:底边在 host 下部;水平居中(允许自适应尺寸的容差)。
        QVERIFY(bar.geometry().bottom() < host.height());
        QVERIFY(bar.geometry().bottom() > host.height() - host.height() / 3);
        const int cx = bar.geometry().center().x();
        QVERIFY2(qAbs(cx - host.width() / 2) <= 4,
                 qPrintable(QStringLiteral("居中偏差 %1").arg(cx - host.width() / 2)));
    }
};

QTEST_MAIN(CompareBarTest)
#include "CompareBarTest.moc"
