// 定制状态栏:坐标/颜色读出文本格式、十六进制大写补零、清空、缩放%、
// 色板边长随字体自适应(1080p/4K 不写死像素)。

#include "JanusStatusBar.h"
#include "MetalBar.h"

#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QPainter>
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

    // 金属栏实渲染:文字带(35%–65% 高)内逐列平均色,栏上文字与次要文字
    // 处处 ≥ 4.5:1——拉丝纹理、受光、镜面高光叠上去之后仍要可读。
    void metalBarTextBandStaysReadable() {
        using janus::core::MetalBar;
        using janus::plugin::ThemeMode;
        for (MetalBar bar : {MetalBar::Title, MetalBar::Status})
            for (ThemeMode mode : {ThemeMode::Light, ThemeMode::Dark}) {
                const auto pal = janus::core::metalBarPalette(bar, mode);
                const int h = bar == MetalBar::Title ? 40 : 24;
                QImage img(1400, h, QImage::Format_ARGB32_Premultiplied);
                img.fill(Qt::black);
                {
                    QPainter p(&img);
                    janus::ui::paintMetalBar(p, QRectF(0, 0, img.width(), h), pal,
                                             bar == MetalBar::Title ? janus::ui::MetalEdge::Bottom
                                                                    : janus::ui::MetalEdge::Top);
                }
                double worstInk = 99, worstInk2 = 99;
                for (int x = 0; x < img.width(); x += 7) {
                    qint64 r = 0, g = 0, b = 0, n = 0;
                    for (int y = h * 35 / 100; y <= h * 65 / 100; ++y, ++n) {
                        const QRgb px = img.pixel(x, y);
                        r += qRed(px); g += qGreen(px); b += qBlue(px);
                    }
                    const QColor avg(int(r / n), int(g / n), int(b / n));
                    worstInk = qMin(worstInk, janus::core::contrastRatio(pal.ink, avg));
                    worstInk2 = qMin(worstInk2, janus::core::contrastRatio(pal.ink2, avg));
                }
                QVERIFY2(worstInk >= 4.5, qPrintable(QStringLiteral("ink %1").arg(worstInk)));
                QVERIFY2(worstInk2 >= 4.5, qPrintable(QStringLiteral("ink2 %1").arg(worstInk2)));
            }
    }

    // 性能:底色按尺寸缓存,常态重绘只贴图;只有尺寸 / 色板变化才重建。
    // 投影条挂在父窗口里,只投在界面框架(坞)上,交界另一侧是画布时不投,
    // 随栏隐藏。
    void metalBarCachesBackgroundAndCastsOnHost() {
        QMainWindow host;
        host.setCentralWidget(new QWidget(&host));   // 画布替身
        auto* bar = new JanusStatusBar(&host);
        host.setStatusBar(bar);
        host.resize(800, 300);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto* decor = bar->findChild<janus::ui::MetalBarDecor*>();
        QVERIFY(decor);
        QTRY_VERIFY(decor->cacheBuilds() >= 1);
        const int built = decor->cacheBuilds();
        for (int i = 0; i < 5; ++i) bar->repaint();
        QCOMPARE(decor->cacheBuilds(), built);          // 同尺寸重绘不重建
        host.resize(900, 300);
        QTRY_VERIFY(decor->cacheBuilds() > built);      // 尺寸变化才重建
        QWidget* cast = decor->castStrip();
        QVERIFY(cast);
        QVERIFY(cast->testAttribute(Qt::WA_TransparentForMouseEvents));
        QTest::qWait(20);
        QVERIFY2(!cast->isVisible(), "栏上方是画布:不投影,舞台保持无彩");
        auto* dock = new QDockWidget(&host);
        dock->setWidget(new QWidget(dock));
        dock->setMinimumHeight(80);
        host.addDockWidget(Qt::BottomDockWidgetArea, dock);
        QTRY_VERIFY2(cast->isVisible(), "栏上方是坞(界面框架):投影");
        QCOMPARE(cast->geometry().bottom(), bar->geometry().top() - 1);   // 贴在栏上方
        dock->hide();
        QTRY_VERIFY2(!cast->isVisible(), "坞收起后栏上方又是画布:不投影");
        dock->show();
        QTRY_VERIFY(cast->isVisible());
        bar->hide();
        QTRY_VERIFY(!cast->isVisible());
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
    QCOMPARE(bar.zoomText(), QStringLiteral("缩放 64%"));   // B3-10「缩放 34%」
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
