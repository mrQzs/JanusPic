#include "GestureOverlay.h"

#include <QtTest>
#include <QApplication>
#include <QLabel>

using janus::ui::GestureOverlay;

// F35 片3:手势反馈覆盖层(设计 T4)。offscreen:状态/文案/几何/定时全可测;
// 渐变视觉留真机。
class GestureOverlayTest : public QObject {
    Q_OBJECT
private slots:
    void transparentForMouseAndInitiallyIdle();
    void hudShowsSequenceAndActionWhenMatched();
    void hudShowsUnrecognizedWhenNotMatched();
    void hudHiddenBeforeFirstSegment();
    void finishMatchedShowsPopThenAutoHides();
    void finishFadedClearsWithoutPop();
    void cancelClearsImmediately();
    void trailPointsCapped();
    void bottomInsetLiftsHud();
    void foldedStrokeGradientAxisUsesFarthestPoint();
    void fadeRespectsContractWindow();
};

void GestureOverlayTest::transparentForMouseAndInitiallyIdle() {
    GestureOverlay ov;
    QVERIFY(ov.testAttribute(Qt::WA_TransparentForMouseEvents));
    auto* hud = ov.findChild<QWidget*>(QStringLiteral("gestureHud"));
    auto* pop = ov.findChild<QWidget*>(QStringLiteral("gesturePop"));
    QVERIFY(hud); QVERIFY(pop);
    QVERIFY(hud->isHidden());
    QVERIFY(pop->isHidden());
    QCOMPARE(ov.trailPointCountForTest(), 0);
}

void GestureOverlayTest::hudShowsSequenceAndActionWhenMatched() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("RU"), QStringLiteral("顺时针旋转"), true);
    auto* seq = ov.findChild<QLabel*>(QStringLiteral("gestureHudSeq"));
    auto* act = ov.findChild<QLabel*>(QStringLiteral("gestureHudAction"));
    QVERIFY(!ov.findChild<QWidget*>(QStringLiteral("gestureHud"))->isHidden());
    QCOMPARE(seq->text(), QStringLiteral("→ ↑"));   // U↑ D↓ L← R→
    QCOMPARE(act->text(), QStringLiteral("顺时针旋转"));
}

void GestureOverlayTest::hudShowsUnrecognizedWhenNotMatched() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("RLR"), QString(), false);
    auto* act = ov.findChild<QLabel*>(QStringLiteral("gestureHudAction"));
    QCOMPARE(act->text(), QStringLiteral("未识别的手势"));   // B3-08
}

void GestureOverlayTest::hudHiddenBeforeFirstSegment() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({100, 100});
    ov.extendStroke({110, 100}, QString(), QString(), false);   // 未达首段
    QVERIFY(ov.findChild<QWidget*>(QStringLiteral("gestureHud"))->isHidden());
}

void GestureOverlayTest::finishMatchedShowsPopThenAutoHides() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.setTimingsForTest(60, 40);   // pop 60ms / 淡出步进 40ms(缩 1.1s/300ms)
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("R"), QStringLiteral("下一张"), true);
    ov.finishMatched(QStringLiteral("next"), QStringLiteral("下一张"));
    auto* pop = ov.findChild<QWidget*>(QStringLiteral("gesturePop"));
    QVERIFY(!pop->isHidden());
    QCOMPARE(ov.findChild<QLabel*>(QStringLiteral("gesturePopLabel"))->text(),
             QStringLiteral("下一张"));
    QVERIFY(ov.findChild<QWidget*>(QStringLiteral("gestureHud"))->isHidden());
    QTRY_VERIFY_WITH_TIMEOUT(pop->isHidden(), 3000);          // pop 自隐
    QTRY_COMPARE_WITH_TIMEOUT(ov.trailPointCountForTest(), 0, 3000);   // 轨迹淡尽清点
}

void GestureOverlayTest::finishFadedClearsWithoutPop() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.setTimingsForTest(60, 40);
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("RLR"), QString(), false);
    ov.finishFaded();
    QVERIFY(ov.findChild<QWidget*>(QStringLiteral("gesturePop"))->isHidden());
    QVERIFY(ov.findChild<QWidget*>(QStringLiteral("gestureHud"))->isHidden());
    QTRY_COMPARE_WITH_TIMEOUT(ov.trailPointCountForTest(), 0, 3000);
}

void GestureOverlayTest::cancelClearsImmediately() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("R"), QStringLiteral("下一张"), true);
    ov.cancelStroke();
    QCOMPARE(ov.trailPointCountForTest(), 0);   // 立即清,无淡出
    QVERIFY(ov.findChild<QWidget*>(QStringLiteral("gestureHud"))->isHidden());
    QVERIFY(ov.findChild<QWidget*>(QStringLiteral("gesturePop"))->isHidden());
}

void GestureOverlayTest::trailPointsCapped() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({0, 0});
    for (int i = 1; i <= 5000; ++i)
        ov.extendStroke({i % 600, (i / 600) * 3}, QStringLiteral("R"),
                        QStringLiteral("下一张"), true);
    QVERIFY(ov.trailPointCountForTest() <= 4096);   // 丢最老,防无界内存
}

void GestureOverlayTest::bottomInsetLiftsHud() {
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("R"), QStringLiteral("下一张"), true);
    auto* hud = ov.findChild<QWidget*>(QStringLiteral("gestureHud"));
    const int y0 = hud->geometry().bottom();
    ov.setBottomInset(80);   // 全屏工具条让位(真实几何由 MainWindow 喂,片5)
    ov.extendStroke({210, 100}, QStringLiteral("R"), QStringLiteral("下一张"), true);
    QCOMPARE(hud->geometry().bottom(), y0 - 80);
}

void GestureOverlayTest::foldedStrokeGradientAxisUsesFarthestPoint() {
    // 复核修正回归(片2/3中):UD 折返首尾重合,first→last 渐变退化整条
    // 单色——渐变轴改 first→最远点(折返拐点),增量维护。
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.beginStroke({100, 200});
    ov.extendStroke({100, 120}, QStringLiteral("U"), QStringLiteral("放大"), true);
    ov.extendStroke({100, 60},  QStringLiteral("U"), QStringLiteral("放大"), true);
    ov.extendStroke({100, 210}, QStringLiteral("UD"), QStringLiteral("刷新 / 重载"), true);
    QCOMPARE(ov.trailFarthestForTest(), QPoint(100, 60));   // 拐点非终点
}

void GestureOverlayTest::fadeRespectsContractWindow() {
    // 复核修正回归(片2/3低1):0.12 步进 270ms 早清——0.1×10 步契约整。
    // 40ms 步进 → 400ms:200ms 时必仍有点(未提前清),其后清尽。
    GestureOverlay ov;
    ov.resize(600, 400);
    ov.setTimingsForTest(60, 40);
    ov.beginStroke({100, 100});
    ov.extendStroke({200, 100}, QStringLiteral("R"), QStringLiteral("下一张"), true);
    ov.finishFaded();
    QTest::qWait(200);
    QVERIFY(ov.trailPointCountForTest() > 0);   // 半程未清
    QTRY_COMPARE_WITH_TIMEOUT(ov.trailPointCountForTest(), 0, 3000);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(GestureOverlay, GestureOverlayTest)
#include "GestureOverlayTest.moc"
