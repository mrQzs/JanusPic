// 窗口悬浮工具栏:竖向可拖拽浮条(设计稿 .float-tools)。
// 按钮/图标齐全、8 信号、拖拽移动+画布内钳制、双击把手复位、
// 相对位置随父 resize 保持、随字体自适应(offscreen)。

#include "FloatToolbar.h"

#include <QSignalSpy>
#include <QToolButton>
#include <QtTest>

using janus::ui::FloatToolbar;

class FloatToolbarTest : public QObject {
    Q_OBJECT
private slots:
    void buttonsAndIconsPresent();
    void clicksEmitSignals();
    void dragMovesWithinParent();
    void doubleClickGripResets();
    void relativePosSurvivesParentResize();
    void widthScalesWithFont();
};

void FloatToolbarTest::buttonsAndIconsPresent() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    for (const char* name : {"ftFit", "ftActual", "ftZoomIn", "ftZoomOut",
                             "ftRotateL", "ftRotateR", "ftInfo", "ftFullscreen"}) {
        auto* b = bar.findChild<QToolButton*>(QLatin1String(name));
        QVERIFY2(b, name);
        QVERIFY2(!b->icon().isNull(), name);
    }
    QVERIFY(!bar.gripRect().isEmpty());   // 拖拽把手区存在
    // 设计稿:旋转钮气泡标注 Ctrl+L / Ctrl+R。
    QCOMPARE(bar.findChild<QToolButton*>(QStringLiteral("ftRotateL"))
                 ->toolTip(), QStringLiteral("向左旋转 90° (Ctrl+L)"));
    QCOMPARE(bar.findChild<QToolButton*>(QStringLiteral("ftRotateR"))
                 ->toolTip(), QStringLiteral("向右旋转 90° (Ctrl+R)"));
}

void FloatToolbarTest::clicksEmitSignals() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    const struct { const char* btn; const char* sig; } wiring[] = {
        {"ftFit",        SIGNAL(fitRequested())},
        {"ftActual",     SIGNAL(actualRequested())},
        {"ftZoomIn",     SIGNAL(zoomInRequested())},
        {"ftZoomOut",    SIGNAL(zoomOutRequested())},
        {"ftRotateL",    SIGNAL(rotateLeftRequested())},
        {"ftRotateR",    SIGNAL(rotateRightRequested())},
        {"ftInfo",       SIGNAL(infoRequested())},
        {"ftFullscreen", SIGNAL(fullscreenRequested())},
    };
    for (const auto& w : wiring) {
        QSignalSpy spy(&bar, w.sig);
        QVERIFY2(spy.isValid(), w.btn);
        auto* b = bar.findChild<QToolButton*>(QLatin1String(w.btn));
        QVERIFY2(b, w.btn);
        b->click();
        QCOMPARE(spy.count(), 1);
    }
}

void FloatToolbarTest::dragMovesWithinParent() {
    QWidget host; host.resize(800, 600); host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    const QPoint before = bar.pos();
    QSignalSpy moved(&bar, SIGNAL(placementChanged()));

    const QPoint grip = bar.gripRect().center();
    QTest::mousePress(&bar, Qt::LeftButton, {}, grip);
    QTest::mouseMove(&bar, grip + QPoint(120, 60));
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, grip + QPoint(120, 60));
    QVERIFY2(bar.pos() != before, "拖拽应移动浮条");
    QCOMPARE(moved.count(), 1);
    QVERIFY(bar.hasCustomPos());

    // 向左上极端拖拽:钳制在画布内(不越出、留边距)。
    const QPoint g2 = bar.gripRect().center();
    QTest::mousePress(&bar, Qt::LeftButton, {}, g2);
    QTest::mouseMove(&bar, g2 + QPoint(-2000, -2000));
    QTest::mouseRelease(&bar, Qt::LeftButton, {}, g2 + QPoint(-2000, -2000));
    QVERIFY(bar.pos().x() >= 0);
    QVERIFY(bar.pos().y() >= 0);
    QVERIFY(bar.geometry().right()  <= host.width());
    QVERIFY(bar.geometry().bottom() <= host.height());
}

void FloatToolbarTest::doubleClickGripResets() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.relayout(); bar.show();
    const QPoint defaultPos = bar.pos();

    bar.setRelativePos(QPointF(0.8, 0.2));   // 拖到别处
    QVERIFY(bar.hasCustomPos());
    QVERIFY(bar.pos() != defaultPos);

    QTest::mouseDClick(&bar, Qt::LeftButton, {}, bar.gripRect().center());
    QVERIFY2(!bar.hasCustomPos(), "双击把手应复位默认位");
    QCOMPARE(bar.pos(), defaultPos);
}

void FloatToolbarTest::relativePosSurvivesParentResize() {
    QWidget host; host.resize(800, 600); host.show();
    FloatToolbar bar(&host);
    bar.setRelativePos(QPointF(1.0, 0.5));   // 靠右垂直居中
    bar.relayout();
    const double relX1 = double(bar.x()) / (host.width() - bar.width());

    host.resize(1200, 900);
    bar.relayout();
    const double relX2 = double(bar.x()) / (host.width() - bar.width());
    QVERIFY2(qAbs(relX1 - relX2) < 0.02, "父 resize 后应按比例保持位置");
    QVERIFY(bar.geometry().right() <= host.width());
}

void FloatToolbarTest::widthScalesWithFont() {
    QWidget host; host.resize(800, 600);
    FloatToolbar bar(&host);
    QFont small = bar.font(); small.setPointSize(8);  bar.setFont(small);
    const int w1 = bar.sizeHint().width();
    QFont large = bar.font(); large.setPointSize(20); bar.setFont(large);
    const int w2 = bar.sizeHint().width();
    QVERIFY(w1 > 0);
    QVERIFY2(w2 > w1, "条宽应随字号增大(自适应,非写死)");
}

QTEST_MAIN(FloatToolbarTest)
#include "FloatToolbarTest.moc"
