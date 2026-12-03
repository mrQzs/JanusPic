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
    // 按 512 分块读,跨块边缘的结果与整图一次统计一致;取消时返回空。
    void tiledMatchesWholeImage() {
        QImage img(700, 600, QImage::Format_ARGB32);
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                img.setPixel(x, y, qRgb(x % 256, y % 256, (x + y) % 256));
        QList<int> seen;
        const auto tiled = janus::ui::computeRgbHistogramTiled(img.size(),
            [&img](const QRect& r, const std::atomic_bool*) { return img.copy(r); }, nullptr,
            [&seen](int p) { seen << p; });
        QVERIFY(tiled.has_value());
        const auto whole = janus::ui::computeRgbHistogram(img);
        QCOMPARE(tiled->total, whole.total);
        QVERIFY(tiled->r == whole.r && tiled->g == whole.g && tiled->b == whole.b);
        QCOMPARE(seen.last(), 100);
        std::atomic_bool cancel{true};
        QVERIFY(!janus::ui::computeRgbHistogramTiled(img.size(),
            [&img](const QRect& r, const std::atomic_bool*) { return img.copy(r); }, &cancel, {}).has_value());
    }

    void viewSetImageComputes() {
        HistogramView v;
        QImage img(8, 8, QImage::Format_ARGB32);
        img.fill(Qt::white);
        v.setImage(img);
        QCOMPARE(v.histogram().total, 64u);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageHistogram, ImageHistogramTest)
#include "ImageHistogramTest.moc"
