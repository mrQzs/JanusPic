// P13 切片 3：HistogramWidget —— setImage 重算并存储直方图、空图清空、
// 实际绘制柱条（in-process 直接编译，故可按类型访问）。

#include "HistogramWidget.h"

#include <QtTest>
#include <QImage>
#include <QPainter>

class HistogramWidgetTest : public QObject {
    Q_OBJECT
private slots:
    void setImageComputesStoredHistogram();
    void emptyImageClearsHistogram();
    void paintsBarsForNonEmptyImage();
};

void HistogramWidgetTest::setImageComputesStoredHistogram() {
    HistogramWidget w;
    QImage img(8, 8, QImage::Format_ARGB32);
    img.fill(QColor(120, 60, 30));
    w.setImage(img);
    QCOMPARE(w.histogram().total, 64u);
    QCOMPARE(w.histogram().r[120], 64u);
    QCOMPARE(w.histogram().g[60], 64u);
    QCOMPARE(w.histogram().b[30], 64u);
}

void HistogramWidgetTest::emptyImageClearsHistogram() {
    HistogramWidget w;
    QImage img(4, 4, QImage::Format_ARGB32);
    img.fill(Qt::white);
    w.setImage(img);
    QCOMPARE(w.histogram().total, 16u);
    w.setImage(QImage());
    QCOMPARE(w.histogram().total, 0u);
    QCOMPARE(w.histogram().peak(), 0u);
}

void HistogramWidgetTest::paintsBarsForNonEmptyImage() {
    HistogramWidget w;
    w.resize(256, 100);
    QImage img(64, 64, QImage::Format_ARGB32);
    img.fill(QColor(200, 100, 50));
    w.setImage(img);

    QImage shot(w.size(), QImage::Format_ARGB32);
    shot.fill(Qt::transparent);
    w.render(&shot);
    bool painted = false;
    for (int y = 0; y < shot.height() && !painted; ++y)
        for (int x = 0; x < shot.width(); ++x)
            if (shot.pixelColor(x, y) != QColor(24, 24, 24)
                && shot.pixelColor(x, y).alpha() > 0) { painted = true; break; }
    QVERIFY2(painted, "非空图应绘制柱条");
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(HistogramWidget, HistogramWidgetTest)
#include "HistogramWidgetTest.moc"
