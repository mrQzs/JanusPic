// P15 MosaicEngine：像素块 cell 取均值、黑块填充、高斯模糊降方差、区域外不变、
// 区域钳制、alpha 保持、退化输入安全。

#include "MosaicEngine.h"

#include <QtTest>

using mosaic::applyRegion;
using mosaic::Style;

namespace {

// 横向 4 色阶梯（每列均匀），纵向不变。便于断言像素块 cell 均值。
QImage stairs() {
    QImage img(4, 4, QImage::Format_ARGB32);
    const int col[4] = {0, 64, 128, 192};
    for (int x = 0; x < 4; ++x)
        for (int y = 0; y < 4; ++y)
            img.setPixelColor(x, y, QColor(col[x], col[x], col[x]));
    return img;
}

double regionVariance(const QImage& img, const QRect& r) {
    double sum = 0, sum2 = 0;
    int n = 0;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x) {
            const int v = qGray(img.pixel(x, y));
            sum += v; sum2 += double(v) * v; ++n;
        }
    return n ? sum2 / n - (sum / n) * (sum / n) : 0.0;
}

}  // namespace

class MosaicEngineTest : public QObject {
    Q_OBJECT
private slots:
    void pixelBlockAveragesCells();
    void blackBlockFillsRegion();
    void gaussianBlurReducesVariance();
    void outsideRegionUnchanged();
    void regionClampedToImage();
    void alphaPreserved();
    void degenerateInputsSafe();
    void hugeStrengthClampedNoOverflow();
    void brushStrokeMasksAlongPath();        // C3
    void brushSinglePointPaintsDot();        // C3
    void brushEmptyStrokeReturnsOriginal();  // C3
    void brushFeatherBlendsEdge();           // C3

    // ---- P15 扩容:纯色可配 / 磨砂 / 椭圆 / 羽化 ----
    void solidColorConfigurable() {
        QImage src(40, 40, QImage::Format_ARGB32);
        src.fill(QColor(50, 90, 130));
        mosaic::RegionSpec spec;
        spec.rect = QRect(10, 10, 20, 20);
        spec.style = mosaic::Style::SolidColor;
        spec.solidColor = QColor(220, 40, 60);
        const QImage out = mosaic::applyRegionSpec(src, spec);
        QCOMPARE(out.pixelColor(20, 20), QColor(220, 40, 60));
        QCOMPARE(out.pixelColor(5, 5), QColor(50, 90, 130));   // 区域外不变
    }
    void frostShufflesWithinRegionDeterministically() {
        // 渐变图:磨砂后区域内出现与原像素不同的值,区域外不变;两次一致。
        QImage src(60, 60, QImage::Format_ARGB32);
        for (int y = 0; y < 60; ++y)
            for (int x = 0; x < 60; ++x)
                src.setPixelColor(x, y, QColor((x * 4) % 256, (y * 4) % 256, 128));
        mosaic::RegionSpec spec;
        spec.rect = QRect(10, 10, 40, 40);
        spec.style = mosaic::Style::Frost;
        spec.strength = 8;
        const QImage a = mosaic::applyRegionSpec(src, spec);
        const QImage b = mosaic::applyRegionSpec(src, spec);
        QCOMPARE(a, b);                                        // 确定性
        QCOMPARE(a.pixelColor(5, 30), src.pixelColor(5, 30));  // 区域外
        int changed = 0;
        for (int y = 12; y < 48; ++y)
            for (int x = 12; x < 48; ++x)
                if (a.pixelColor(x, y) != src.pixelColor(x, y)) ++changed;
        QVERIFY(changed > 200);                                // 区域内明显重排
    }
    void ellipseMasksCorners() {
        QImage src(40, 40, QImage::Format_ARGB32);
        src.fill(QColor(200, 200, 200));
        mosaic::RegionSpec spec;
        spec.rect = QRect(0, 0, 40, 40);
        spec.shape = mosaic::Shape::Ellipse;
        spec.style = mosaic::Style::SolidColor;
        spec.solidColor = Qt::black;
        const QImage out = mosaic::applyRegionSpec(src, spec);
        QCOMPARE(out.pixelColor(20, 20), QColor(0, 0, 0));       // 椭圆内
        QCOMPARE(out.pixelColor(1, 1), QColor(200, 200, 200));   // 角落在椭圆外
    }
    void featherBlendsEdges() {
        QImage src(60, 60, QImage::Format_ARGB32);
        src.fill(QColor(255, 255, 255));
        mosaic::RegionSpec spec;
        spec.rect = QRect(10, 10, 40, 40);
        spec.style = mosaic::Style::SolidColor;
        spec.solidColor = Qt::black;
        spec.feather = 12;
        const QImage out = mosaic::applyRegionSpec(src, spec);
        QCOMPARE(out.pixelColor(30, 30), QColor(0, 0, 0));   // 中心全效果
        const int edge = out.pixelColor(12, 30).red();        // 距边 2px
        QVERIFY(edge > 100 && edge < 255);                    // 渐变带
    }
};

void MosaicEngineTest::pixelBlockAveragesCells() {
    // strength=2 → 2x2 cell。左 cell {0,64}=avg32，右 cell {128,192}=avg160。
    const QImage out = applyRegion(stairs(), QRect(0, 0, 4, 4), Style::PixelBlock, 2);
    QCOMPARE(out.size(), QSize(4, 4));
    QCOMPARE(out.pixelColor(0, 0).red(), 32);
    QCOMPARE(out.pixelColor(1, 1).red(), 32);
    QCOMPARE(out.pixelColor(2, 0).red(), 160);
    QCOMPARE(out.pixelColor(3, 3).red(), 160);
}

void MosaicEngineTest::blackBlockFillsRegion() {
    QImage src(8, 8, QImage::Format_ARGB32);
    src.fill(QColor(200, 100, 50));
    const QImage out = applyRegion(src, QRect(2, 2, 4, 4), Style::BlackBlock, 1);
    QCOMPARE(out.pixelColor(3, 3), QColor(0, 0, 0));
    QCOMPARE(out.pixelColor(5, 5), QColor(0, 0, 0));
    QCOMPARE(out.pixelColor(0, 0), QColor(200, 100, 50));   // 区域外不变
}

void MosaicEngineTest::gaussianBlurReducesVariance() {
    // 棋盘高频区域：模糊后方差应显著下降。
    QImage src(16, 16, QImage::Format_ARGB32);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            src.setPixelColor(x, y, ((x + y) & 1) ? Qt::white : Qt::black);
    const QRect region(0, 0, 16, 16);
    const double before = regionVariance(src, region);
    const QImage out = applyRegion(src, region, Style::GaussianBlur, 3);
    const double after = regionVariance(out, region);
    QVERIFY2(after < before * 0.6, "高斯模糊应显著降低区域方差");
}

void MosaicEngineTest::outsideRegionUnchanged() {
    QImage src(8, 8, QImage::Format_ARGB32);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            src.setPixelColor(x, y, QColor(x * 30, y * 30, 100));
    const QImage out = applyRegion(src, QRect(2, 2, 3, 3), Style::PixelBlock, 2);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            if (!QRect(2, 2, 3, 3).contains(x, y))
                QCOMPARE(out.pixelColor(x, y), src.pixelColor(x, y));
}

void MosaicEngineTest::regionClampedToImage() {
    QImage src(8, 8, QImage::Format_ARGB32);
    src.fill(Qt::white);
    // 越界矩形：只影响交集，不崩溃。
    const QImage out = applyRegion(src, QRect(6, 6, 100, 100), Style::BlackBlock, 1);
    QCOMPARE(out.pixelColor(7, 7), QColor(0, 0, 0));
    QCOMPARE(out.pixelColor(0, 0), QColor(255, 255, 255));
    QCOMPARE(out.size(), QSize(8, 8));
}

void MosaicEngineTest::alphaPreserved() {
    QImage src(8, 8, QImage::Format_ARGB32);
    src.fill(QColor(120, 120, 120, 88));
    const QImage out = applyRegion(src, QRect(0, 0, 8, 8), Style::PixelBlock, 4);
    QCOMPARE(out.pixelColor(4, 4).alpha(), 88);
}

void MosaicEngineTest::degenerateInputsSafe() {
    QImage src(8, 8, QImage::Format_ARGB32);
    src.fill(Qt::white);
    // 完全界外矩形 → 原样拷贝。
    QCOMPARE(applyRegion(src, QRect(20, 20, 4, 4), Style::BlackBlock, 1), src);
    // strength<1 钳制为 1（至少逐像素），不崩溃。
    QVERIFY(!applyRegion(src, QRect(0, 0, 8, 8), Style::PixelBlock, 0).isNull());
    QVERIFY(applyRegion(QImage(), QRect(0, 0, 4, 4), Style::BlackBlock, 1).isNull());
}

// 回归（Codex review P2）：超大 strength 必须钳制到区域尺寸，既不溢出坐标
// 也不令模糊路径迭代爆炸。像素块超大 → 整区一格 = 区域均值。
void MosaicEngineTest::hugeStrengthClampedNoOverflow() {
    const QImage out = applyRegion(stairs(), QRect(0, 0, 4, 4),
                                   Style::PixelBlock, 1000000000);
    QCOMPARE(out.size(), QSize(4, 4));
    // 整区一格：均值 = (0+64+128+192)/4 = 96，全区统一。
    QCOMPARE(out.pixelColor(0, 0).red(), 96);
    QCOMPARE(out.pixelColor(3, 3).red(), 96);
    QCOMPARE(out.pixelColor(1, 2).red(), 96);

    // 模糊路径超大 strength 不挂起（钳制后有界），快速返回有效图。
    QImage big(32, 32, QImage::Format_ARGB32);
    big.fill(Qt::white);
    QVERIFY(!applyRegion(big, QRect(0, 0, 32, 32),
                         Style::GaussianBlur, 2000000000).isNull());
}

// ---- C3 画笔:笔画内覆盖/笔画外原样/单点圆斑/空笔画原图/羽化渐变 ----
void MosaicEngineTest::brushStrokeMasksAlongPath() {
    QImage src(80, 60, QImage::Format_ARGB32);
    src.fill(QColor(200, 40, 40));
    mosaic::RegionSpec spec;
    spec.shape = mosaic::Shape::Brush;
    spec.style = mosaic::Style::SolidColor;
    spec.solidColor = Qt::blue;
    spec.brushRadius = 6;
    spec.stroke = {QPointF(15, 30), QPointF(60, 30)};   // 水平一笔
    const QImage out = mosaic::applyRegionSpec(src, spec);
    QCOMPARE(out.pixelColor(38, 30), QColor(Qt::blue));      // 笔迹中心
    QCOMPARE(out.pixelColor(38, 30 - 4), QColor(Qt::blue));  // 半径内
    QCOMPARE(out.pixelColor(38, 5), QColor(200, 40, 40));    // 远离笔迹原样
    QCOMPARE(out.pixelColor(5, 55), QColor(200, 40, 40));
}

void MosaicEngineTest::brushSinglePointPaintsDot() {
    QImage src(40, 40, QImage::Format_ARGB32);
    src.fill(QColor(10, 200, 10));
    mosaic::RegionSpec spec;
    spec.shape = mosaic::Shape::Brush;
    spec.style = mosaic::Style::BlackBlock;
    spec.brushRadius = 5;
    spec.stroke = {QPointF(20, 20)};
    const QImage out = mosaic::applyRegionSpec(src, spec);
    QCOMPARE(out.pixelColor(20, 20), QColor(Qt::black));     // 圆斑中心
    QCOMPARE(out.pixelColor(20, 32), QColor(10, 200, 10));   // 圆外原样
}

void MosaicEngineTest::brushEmptyStrokeReturnsOriginal() {
    QImage src(20, 20, QImage::Format_ARGB32);
    src.fill(QColor(1, 2, 3));
    mosaic::RegionSpec spec;
    spec.shape = mosaic::Shape::Brush;
    spec.stroke = {};
    const QImage out = mosaic::applyRegionSpec(src, spec);
    QCOMPARE(out.pixelColor(10, 10), QColor(1, 2, 3));
}

void MosaicEngineTest::brushFeatherBlendsEdge() {
    QImage src(80, 60, QImage::Format_ARGB32);
    src.fill(QColor(255, 0, 0));
    mosaic::RegionSpec spec;
    spec.shape = mosaic::Shape::Brush;
    spec.style = mosaic::Style::SolidColor;
    spec.solidColor = Qt::blue;
    spec.brushRadius = 8;
    spec.feather = 6;
    spec.stroke = {QPointF(20, 30), QPointF(60, 30)};
    const QImage out = mosaic::applyRegionSpec(src, spec);
    // 中心仍近全效果;半径边缘外的羽化带出现红蓝混合(非纯红非纯蓝)。
    const QColor center = out.pixelColor(40, 30);
    QVERIFY(center.blue() > 200 && center.red() < 60);
    const QColor edge = out.pixelColor(40, 30 - (8 + 3));   // 羽化带
    QVERIFY(edge.red() > 40 && edge.blue() > 10);           // 混合而非二值
}

QTEST_MAIN(MosaicEngineTest)
#include "MosaicEngineTest.moc"
