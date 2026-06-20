#include "ImageHistogram.h"

#include <QImage>
#include <QtTest/QtTest>

using namespace janus::ui;

class ImageHistogramTest : public QObject {
    Q_OBJECT
private slots:
    void solidRed() {
        QImage img(4, 4, QImage::Format_ARGB32);
        img.fill(QColor(255, 0, 0));
        const RgbHistogram h = computeRgbHistogram(img);
        QCOMPARE(h.r[255], 16u);
        QCOMPARE(h.g[0], 16u);
        QCOMPARE(h.b[0], 16u);
        QCOMPARE(h.total, 16u);
        QCOMPARE(h.peak(), 16u);
    }
    void emptyImage() {
        const RgbHistogram h = computeRgbHistogram(QImage());
        QCOMPARE(h.total, 0u);
        QCOMPARE(h.peak(), 0u);
    }
    void twoColors() {
        QImage img(4, 4, QImage::Format_ARGB32);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                img.setPixel(x, y, (y < 2) ? qRgb(255, 0, 0) : qRgb(0, 0, 255));
        const RgbHistogram h = computeRgbHistogram(img);
        QCOMPARE(h.r[255], 8u);
        QCOMPARE(h.b[255], 8u);
        QCOMPARE(h.g[0], 16u);
        QCOMPARE(h.total, 16u);
    }
    void viewSetImageComputes() {
        HistogramView v;
        QImage img(8, 8, QImage::Format_ARGB32);
        img.fill(Qt::white);
        v.setImage(img);
        QCOMPARE(v.histogram().total, 64u);
    }
};

QTEST_MAIN(ImageHistogramTest)
#include "ImageHistogramTest.moc"
