// 定制状态栏:坐标/颜色读出文本格式、十六进制大写补零、清空、缩放%、
// 色板边长随字体自适应(1080p/4K 不写死像素)。

#include "JanusStatusBar.h"

#include <QLabel>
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

    // F04 片2:画中画镜像段——「画中画 4× · x,y · #HEX」,关面板即隐。
    void magnifierSegmentFormatsAndClears() {
        janus::ui::JanusStatusBar bar;
        auto* seg = bar.findChild<QLabel*>(QStringLiteral("sbMagnifier"));
        QVERIFY(seg);
        QVERIFY(!seg->isVisibleTo(&bar));               // 初始隐藏
        bar.setMagnifierInfo(4, QPoint(2184, 1130), QColor(74, 138, 162));
        QVERIFY(seg->isVisibleTo(&bar));
        QCOMPARE(bar.magnifierText(),
                 QStringLiteral("画中画 4× · 2184,1130 · #4A8AA2"));
        // 终轮低4:独立采样色小块随段显示。
        auto* sw = bar.findChild<QLabel*>(QStringLiteral("sbMagSwatch"));
        QVERIFY(sw && sw->isVisibleTo(&bar));
        QCOMPARE(bar.magnifierSwatchColor(), QColor(74, 138, 162));
        bar.clearMagnifier();
        QVERIFY(!seg->isVisibleTo(&bar));
        QVERIFY(!sw->isVisibleTo(&bar));
        QVERIFY(!bar.magnifierSwatchColor().isValid());
        QVERIFY(bar.magnifierText().isEmpty());        // 隐藏时空串口径
    }

    // 「相机 · 日期」常驻组:空隐藏,非空显示。
    void cameraInfoGroupVisibility() {
        janus::ui::JanusStatusBar bar;
        auto* cam = bar.findChild<QLabel*>(QStringLiteral("sbCamera"));
        QVERIFY(cam);
        QVERIFY(!cam->isVisibleTo(&bar));               // 初始隐藏
        bar.setCameraInfo(QStringLiteral("X-T5 · 2024-06-01"));
        QVERIFY(cam->isVisibleTo(&bar));
        QCOMPARE(cam->text(), QStringLiteral("X-T5 · 2024-06-01"));
        bar.setCameraInfo(QString());
        QVERIFY(!cam->isVisibleTo(&bar));
    }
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
