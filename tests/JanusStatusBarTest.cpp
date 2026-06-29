// 定制状态栏:坐标/颜色读出文本格式、十六进制大写补零、清空、缩放%、
// 色板边长随字体自适应(1080p/4K 不写死像素)。

#include "JanusStatusBar.h"

#include <QtTest>

using janus::ui::JanusStatusBar;

class JanusStatusBarTest : public QObject {
    Q_OBJECT
private slots:
    void readoutFormatsText();
    void hexIsUppercaseZeroPadded();
    void clearBlanksReadout();
    void zoomPercentText();
    void clearZoomBlanksLabel();
    void swatchSideAdaptsToFont();
};

void JanusStatusBarTest::readoutFormatsText() {
    JanusStatusBar bar;
    bar.setReadout(QPoint(2184, 1130), QColor(74, 138, 162));
    QCOMPARE(bar.readoutText(), QStringLiteral("2184,1130 · #4A8AA2 · rgb(74,138,162)"));
    QCOMPARE(bar.swatchColor(), QColor(74, 138, 162));
}

void JanusStatusBarTest::hexIsUppercaseZeroPadded() {
    JanusStatusBar bar;
    bar.setReadout(QPoint(0, 0), QColor(4, 8, 12));
    QVERIFY(bar.readoutText().contains(QStringLiteral("#04080C")));
}

void JanusStatusBarTest::clearBlanksReadout() {
    JanusStatusBar bar;
    bar.setReadout(QPoint(10, 20), QColor(30, 40, 50));
    bar.clearReadout();
    QVERIFY(bar.readoutText().isEmpty());
    QVERIFY(!bar.swatchColor().isValid());
}

void JanusStatusBarTest::zoomPercentText() {
    JanusStatusBar bar;
    bar.setZoomPercent(64);
    QCOMPARE(bar.zoomText(), QStringLiteral("64%"));
}

void JanusStatusBarTest::clearZoomBlanksLabel() {
    JanusStatusBar bar;
    bar.setZoomPercent(100);
    bar.clearZoom();
    QVERIFY(bar.zoomText().isEmpty());   // 无图时不残留旧缩放值
}

void JanusStatusBarTest::swatchSideAdaptsToFont() {
    JanusStatusBar bar;
    QFont small = bar.font(); small.setPointSize(8);  bar.setFont(small);
    QCoreApplication::processEvents();
    const int sSmall = bar.swatchSide();
    QFont large = bar.font(); large.setPointSize(24); bar.setFont(large);
    QCoreApplication::processEvents();
    const int sLarge = bar.swatchSide();
    QVERIFY2(sLarge > sSmall, "色板边长应随字号增大而增大(自适应,非写死)");
}

QTEST_MAIN(JanusStatusBarTest)
#include "JanusStatusBarTest.moc"
