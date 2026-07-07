// 片G1(F04/P22) 画中画放大面板:采样对齐(聚焦点落面板中心)+ 倍数钳位 + 绘制不崩。
// MagnifierPanel 为 ui/src 私有控件,直接编译其源(依赖 janus-core 的 OklchColor 准星色)。

#include "MagnifierPanel.h"

#include <QImage>
#include <QPixmap>
#include <QtTest/QtTest>

using janus::ui::MagnifierPanel;

namespace {

// 左半红、右半蓝的大图:聚焦点落哪半,面板中心即那色。
QImage halves(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::blue);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x)
            img.setPixelColor(x, y, Qt::red);
    return img;
}

bool nearColor(QColor a, QColor b, int tol = 24) {
    return qAbs(a.red() - b.red()) <= tol && qAbs(a.green() - b.green()) <= tol
        && qAbs(a.blue() - b.blue()) <= tol;
}

QColor centerPixel(MagnifierPanel& panel) {
    return panel.grab().toImage().pixelColor(panel.rect().center());
}

}  // namespace

class MagnifierPanelTest : public QObject {
    Q_OBJECT
private slots:
    void defaults() {
        MagnifierPanel panel;
        QVERIFY(!panel.hasSource());
        QCOMPARE(panel.zoom(), 3);
    }

    void zoomClamps() {
        MagnifierPanel panel;
        panel.setZoom(1);   QCOMPARE(panel.zoom(), 2);    // 下限
        panel.setZoom(100); QCOMPARE(panel.zoom(), 16);   // 上限
        panel.setZoom(5);   QCOMPARE(panel.zoom(), 5);
    }

    void focusMapsToPanelCenter() {
        // 聚焦红区 → 面板中心为红;聚焦蓝区 → 中心为蓝。验证「聚焦点对准面板中心」。
        MagnifierPanel panel;
        panel.resize(200, 200);
        panel.setSource(halves(200, 200));
        QVERIFY(panel.hasSource());

        panel.setFocusPoint(QPoint(50, 100));    // 红区深处(x<100)
        QVERIFY2(nearColor(centerPixel(panel), Qt::red),
                 qPrintable(centerPixel(panel).name()));

        panel.setFocusPoint(QPoint(150, 100));   // 蓝区深处
        QVERIFY2(nearColor(centerPixel(panel), Qt::blue),
                 qPrintable(centerPixel(panel).name()));
    }

    void edgeFocusDoesNotCrash() {
        // 聚焦角点:源区被裁,聚焦点仍对准中心,绘制不崩。
        MagnifierPanel panel;
        panel.resize(200, 200);
        panel.setSource(halves(200, 200));
        panel.setFocusPoint(QPoint(0, 0));
        QVERIFY(!panel.grab().isNull());
        panel.setFocusPoint(QPoint(199, 199));
        QVERIFY(!panel.grab().isNull());
    }

    void emptySourcePaintsBareCrosshair() {
        // 无源图:只画深底 + 准星 + 边框,不崩。
        MagnifierPanel panel;
        panel.resize(200, 200);
        QVERIFY(!panel.hasSource());
        QVERIFY(!panel.grab().isNull());
    }
};

QTEST_MAIN(MagnifierPanelTest)
#include "MagnifierPanelTest.moc"
