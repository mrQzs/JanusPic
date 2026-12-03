// P13 切片 3：Histogram 分通道直方图 —— 纯色集中单 bin、计数守恒、Rec.601
// 亮度通道、peak 归一化基准、空图全零、alpha 忽略。

#include "Histogram.h"

#include <QtTest>

#include <numeric>

using color_adjust::computeHistogram;
using color_adjust::Histogram;

namespace {

QImage solid(int r, int g, int b, int w = 8, int h = 8) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(QColor(r, g, b));
    return img;
}

uint32_t sum(const std::array<uint32_t, 256>& bins) {
    return std::accumulate(bins.begin(), bins.end(), uint32_t{0});
}

}  // namespace

class HistogramTest : public QObject {
    Q_OBJECT
private slots:
    void solidColorConcentratesInOneBin();
    void countsSumToPixelCount();
    void lumaUsesRec601();
    void peakIsMaxRgbBin();
    void gradientSpreadsAcrossBins();
    void emptyImageIsAllZero();
    void alphaIgnoredCountsAllPixels();
};

void HistogramTest::solidColorConcentratesInOneBin() {
    const Histogram h = computeHistogram(solid(200, 60, 20));
    QCOMPARE(h.r[200], 64u);   // 8x8 全部落在各自 bin
    QCOMPARE(h.g[60], 64u);
    QCOMPARE(h.b[20], 64u);
    QCOMPARE(h.r[199], 0u);
    QCOMPARE(h.r[201], 0u);
}

void HistogramTest::countsSumToPixelCount() {
    const Histogram h = computeHistogram(solid(10, 20, 30, 16, 4));
    QCOMPARE(h.total, 64u);
    QCOMPARE(sum(h.r), 64u);
    QCOMPARE(sum(h.g), 64u);
    QCOMPARE(sum(h.b), 64u);
    QCOMPARE(sum(h.luma), 64u);
}

void HistogramTest::lumaUsesRec601() {
    // luma = round(0.299*200 + 0.587*60 + 0.114*20) = round(97.16) = 97
    const Histogram h = computeHistogram(solid(200, 60, 20));
    QCOMPARE(h.luma[97], 64u);
}

void HistogramTest::peakIsMaxRgbBin() {
    // 两区共享 r=200（→ r[200]=64），g/b 各自分裂为 40/24。
    // 峰值取通道间最大单 bin = r 的 64；验证跨通道取 max，且 luma 不参与。
    QImage img(8, 8, QImage::Format_ARGB32);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            const int idx = y * 8 + x;
            img.setPixelColor(x, y, idx < 40 ? QColor(200, 100, 50) : QColor(200, 80, 60));
        }
    const Histogram h = computeHistogram(img);
    QCOMPARE(h.r[200], 64u);
    QCOMPARE(h.g[100], 40u);
    QCOMPARE(h.g[80], 24u);
    QCOMPARE(h.peak(), 64u);
}

void HistogramTest::gradientSpreadsAcrossBins() {
    QImage img(256, 1, QImage::Format_ARGB32);
    for (int x = 0; x < 256; ++x) img.setPixelColor(x, 0, QColor(x, x, x));
    const Histogram h = computeHistogram(img);
    QCOMPARE(h.total, 256u);
    int nonZero = 0;
    for (uint32_t c : h.r) if (c > 0) ++nonZero;
    QCOMPARE(nonZero, 256);          // 每个灰阶恰一像素
    QCOMPARE(h.peak(), 1u);
}

void HistogramTest::emptyImageIsAllZero() {
    const Histogram h = computeHistogram(QImage());
    QCOMPARE(h.total, 0u);
    QCOMPARE(sum(h.r), 0u);
    QCOMPARE(h.peak(), 0u);
}

void HistogramTest::alphaIgnoredCountsAllPixels() {
    QImage img(4, 4, QImage::Format_ARGB32);
    img.fill(QColor(80, 80, 80, 0));   // 全透明但 RGB=80
    const Histogram h = computeHistogram(img);
    QCOMPARE(h.total, 16u);
    QCOMPARE(h.r[80], 16u);            // alpha 不影响计数
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(Histogram, HistogramTest)
#include "HistogramTest.moc"
