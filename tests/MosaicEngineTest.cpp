// P15 MosaicEngine：像素块 cell 取均值、黑块填充、高斯模糊降方差、区域外不变、
// 区域钳制、alpha 保持、退化输入安全。

#include "MosaicEngine.h"

#include <QElapsedTimer>
#include <QtTest>

#include <algorithm>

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

// ---- 片17 语义锁定 oracle:按定义直译的朴素 O(radius) 三趟盒式模糊 ----
// 语义:窗口 = [i-radius, i+radius] ∩ region(越界样本跳过,计数 n 随边界
// 动态收缩,非恒定 2r+1),RGB 取窗口整除均值,alpha 保留原像素;三趟迭代,
// 每趟输入为上一趟输出。引擎的滑动窗口实现是纯等价变换(整数和与求和顺序
// 无关),输出必须与本 oracle 逐位一致——含 radius ≥ 区域尺寸的全收缩窗口。

QImage naiveGaussOracle8(const QImage& src, const QRect& r, int radius) {
    QImage img = src;
    for (int pass = 0; pass < 3; ++pass) {
        const QImage snapshot = img;
        QImage tmp = snapshot;
        for (int y = r.top(); y <= r.bottom(); ++y) {
            const QRgb* in = reinterpret_cast<const QRgb*>(snapshot.constScanLine(y));
            QRgb* out = reinterpret_cast<QRgb*>(tmp.scanLine(y));
            for (int x = r.left(); x <= r.right(); ++x) {
                quint64 sr = 0, sg = 0, sb = 0; int n = 0;
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int xx = x + dx;
                    if (xx < r.left() || xx > r.right()) continue;
                    sr += qRed(in[xx]); sg += qGreen(in[xx]); sb += qBlue(in[xx]); ++n;
                }
                out[x] = qRgba(int(sr / n), int(sg / n), int(sb / n), qAlpha(in[x]));
            }
        }
        for (int y = r.top(); y <= r.bottom(); ++y) {
            QRgb* out = reinterpret_cast<QRgb*>(img.scanLine(y));
            const QRgb* keep = reinterpret_cast<const QRgb*>(tmp.constScanLine(y));
            for (int x = r.left(); x <= r.right(); ++x) {
                quint64 sr = 0, sg = 0, sb = 0; int n = 0;
                for (int dy = -radius; dy <= radius; ++dy) {
                    const int yy = y + dy;
                    if (yy < r.top() || yy > r.bottom()) continue;
                    const QRgb px = reinterpret_cast<const QRgb*>(tmp.constScanLine(yy))[x];
                    sr += qRed(px); sg += qGreen(px); sb += qBlue(px); ++n;
                }
                out[x] = qRgba(int(sr / n), int(sg / n), int(sb / n), qAlpha(keep[x]));
            }
        }
    }
    return img;
}

QImage naiveGaussOracle16(const QImage& src, const QRect& r, int radius) {
    QImage img = src;
    for (int pass = 0; pass < 3; ++pass) {
        const QImage snapshot = img;
        QImage tmp = snapshot;
        for (int y = r.top(); y <= r.bottom(); ++y) {
            const auto* in = reinterpret_cast<const QRgba64*>(snapshot.constScanLine(y));
            auto* out = reinterpret_cast<QRgba64*>(tmp.scanLine(y));
            for (int x = r.left(); x <= r.right(); ++x) {
                quint64 sr = 0, sg = 0, sb = 0; int n = 0;
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int xx = x + dx;
                    if (xx < r.left() || xx > r.right()) continue;
                    sr += in[xx].red(); sg += in[xx].green(); sb += in[xx].blue(); ++n;
                }
                out[x] = qRgba64(quint16(sr / n), quint16(sg / n), quint16(sb / n),
                                 in[x].alpha());
            }
        }
        for (int y = r.top(); y <= r.bottom(); ++y) {
            auto* out = reinterpret_cast<QRgba64*>(img.scanLine(y));
            const auto* keep = reinterpret_cast<const QRgba64*>(tmp.constScanLine(y));
            for (int x = r.left(); x <= r.right(); ++x) {
                quint64 sr = 0, sg = 0, sb = 0; int n = 0;
                for (int dy = -radius; dy <= radius; ++dy) {
                    const int yy = y + dy;
                    if (yy < r.top() || yy > r.bottom()) continue;
                    const QRgba64 px =
                        reinterpret_cast<const QRgba64*>(tmp.constScanLine(yy))[x];
                    sr += px.red(); sg += px.green(); sb += px.blue(); ++n;
                }
                out[x] = qRgba64(quint16(sr / n), quint16(sg / n), quint16(sb / n),
                                 keep[x].alpha());
            }
        }
    }
    return img;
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

    // ---- 片17:boxBlur 滑窗化(O(radius)/px → O(1)/px)语义锁定 + 复杂度红线 ----
    void blurMatchesNaiveOracle8();
    void blurMatchesNaiveOracle16();
    void blurCostIndependentOfRadius();

// ---- 16g:16-bit 分支(五方式 deep 版 + 混合行级统一)----

void deepRegionKeepsDepthOutsideAndAverages() {
    QImage img(40, 20, QImage::Format_RGBA64);
    for (int y = 0; y < 20; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 40; ++x)
            row[x] = qRgba64(quint16(1000 + x * 1500), 30001, 9999, 65535);
    }
    const QImage out = mosaic::applyRegion(img, QRect(8, 4, 16, 8),
                                           mosaic::Style::PixelBlock, 8);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    // 区域外像素位级不变(非 257 倍数原值,证明未经过降 8 往返)。
    const QRgba64 outside = reinterpret_cast<const QRgba64*>(out.constScanLine(1))[2];
    QCOMPARE(outside.red(), quint16(1000 + 2 * 1500));
    QCOMPARE(outside.green(), quint16(30001));
    // 区域内块均值生效:同块两像素同值。
    const auto* r6 = reinterpret_cast<const QRgba64*>(out.constScanLine(6));
    QCOMPARE(r6[9].red(), r6[10].red());
}

void deepBlurAveragesInDeepDomain() {
    // 两值条纹模糊后出现 16-bit 精度中间值(非 257 倍数)=模糊在 16-bit
    // 域执行,消 8-bit 台阶(A1 主旨在 mosaic 的落点)。
    QImage img(32, 16, QImage::Format_RGBA64);
    for (int y = 0; y < 16; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 32; ++x) {
            const quint16 v = (x % 2) ? 30000 : 31000;
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    const QImage out = mosaic::applyRegion(img, QRect(4, 4, 24, 8),
                                           mosaic::Style::GaussianBlur, 3);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    bool sawMidValue = false;
    const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(8));
    for (int x = 8; x < 24 && !sawMidValue; ++x)
        sawMidValue = row[x].red() > 30000 && row[x].red() < 31000
                      && row[x].red() % 257 != 0;
    QVERIFY(sawMidValue);
}

void deepFrostBlackSolidRun() {
    QImage img(24, 24, QImage::Format_RGBA64);
    for (int y = 0; y < 24; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 24; ++x)
            row[x] = qRgba64(quint16(x * 2000), quint16(y * 2000), 5000, 51400);
    }
    const QRect r(4, 4, 16, 16);
    for (auto style : {mosaic::Style::Frost, mosaic::Style::BlackBlock,
                       mosaic::Style::SolidColor}) {
        const QImage out = mosaic::applyRegion(img, r, style, 4);
        QCOMPARE(out.format(), QImage::Format_RGBA64);
        // alpha 保真 + 区域外原值
        const QRgba64 o = reinterpret_cast<const QRgba64*>(out.constScanLine(12))[12];
        QCOMPARE(o.alpha(), quint16(51400));
        const QRgba64 outside = reinterpret_cast<const QRgba64*>(out.constScanLine(1))[1];
        QCOMPARE(outside.red(), quint16(1 * 2000));
    }
}

void deepEllipseFeatherBlendsInDeepDomain() {
    // 羽化过渡带在 16-bit 域混合:带内出现非 257 倍数值(行级 float 混合)。
    QImage img(48, 48, QImage::Format_RGBA64);
    for (int y = 0; y < 48; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 48; ++x) row[x] = qRgba64(51400, 51400, 51400, 65535);
    }
    mosaic::RegionSpec spec;
    spec.rect = QRect(8, 8, 32, 32);
    spec.shape = mosaic::Shape::Ellipse;
    spec.style = mosaic::Style::BlackBlock;
    spec.strength = 4;
    spec.feather = 6;
    const QImage out = mosaic::applyRegionSpec(img, spec);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    bool sawBlend = false;
    for (int y = 8; y < 40 && !sawBlend; ++y) {
        const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(y));
        for (int x = 8; x < 40 && !sawBlend; ++x) {
            const quint16 v = row[x].red();
            sawBlend = v > 0 && v < 51400 && v % 257 != 0;
        }
    }
    QVERIFY(sawBlend);
}

void deepBrushBlendsAndPreservesOutside() {
    QImage img(40, 40, QImage::Format_RGBA64);
    for (int y = 0; y < 40; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 40; ++x) row[x] = qRgba64(40001, 40001, 40001, 65535);
    }
    mosaic::RegionSpec spec;
    spec.shape = mosaic::Shape::Brush;
    spec.style = mosaic::Style::BlackBlock;
    spec.strength = 4;
    spec.brushRadius = 5;
    spec.feather = 3;
    spec.stroke = {QPointF(20, 20), QPointF(26, 20)};
    const QImage out = mosaic::applyRegionSpec(img, spec);
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    const QRgba64 center = reinterpret_cast<const QRgba64*>(out.constScanLine(20))[22];
    QVERIFY(center.red() < 5000);   // 笔画中心被遮蔽
    const QRgba64 corner = reinterpret_cast<const QRgba64*>(out.constScanLine(2))[2];
    QCOMPARE(corner.red(), quint16(40001));   // 远处原值位级保真
}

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

// ---- 片17:滑窗化语义锁定——引擎输出与朴素 oracle 逐位一致 ----

void MosaicEngineTest::blurMatchesNaiveOracle8() {
    // 每像素 RGBA 全不同的确定性图案:变化 alpha 一并锁定"alpha 保留原像素"。
    QImage src(61, 47, QImage::Format_ARGB32);
    for (int y = 0; y < 47; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(src.scanLine(y));
        for (int x = 0; x < 61; ++x)
            row[x] = qRgba((x * 7 + y * 13) & 0xFF, (x * 3 + y * 5) & 0xFF,
                           (x * 11 + y) & 0xFF, (x + y * 9) & 0xFF);
    }
    const struct { QRect r; int radius; } cases[] = {
        {QRect(7, 5, 30, 24), 1},     // 最小半径
        {QRect(7, 5, 30, 24), 8},     // 常规:窗口含完整段与边缘收缩段
        {QRect(7, 5, 30, 24), 29},    // radius ≥ 区域高:窗口全程收缩,动态 n 全程生效
        {QRect(0, 0, 20, 16), 5},     // 区域贴图左上角
        {QRect(41, 27, 20, 20), 6},   // 区域贴图右下角
    };
    for (const auto& c : cases) {
        const QImage out = applyRegion(src, c.r, Style::GaussianBlur, c.radius);
        const QImage want = naiveGaussOracle8(src, c.r, c.radius);
        QVERIFY2(out == want,
                 qPrintable(QStringLiteral("region=(%1,%2 %3x%4) radius=%5 与朴素语义不一致")
                                .arg(c.r.x()).arg(c.r.y()).arg(c.r.width())
                                .arg(c.r.height()).arg(c.radius)));
    }
}

void MosaicEngineTest::blurMatchesNaiveOracle16() {
    // 16-bit 值覆盖高低区间(含 >32767),alpha 逐像素变化。
    QImage src(53, 41, QImage::Format_RGBA64);
    for (int y = 0; y < 41; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(src.scanLine(y));
        for (int x = 0; x < 53; ++x)
            row[x] = qRgba64(quint16(x * 1259 + y * 2477),
                             quint16(65535 - x * 907 - y * 353),
                             quint16(x * 5501 + y * 131),
                             quint16(30000 + x * 401 + y * 577));
    }
    const struct { QRect r; int radius; } cases[] = {
        {QRect(6, 4, 28, 22), 3},     // 常规
        {QRect(6, 4, 28, 22), 27},    // radius ≥ 区域高(22)且接近宽:全收缩窗口
        {QRect(0, 0, 53, 41), 9},     // 整图区域
    };
    for (const auto& c : cases) {
        const QImage out = applyRegion(src, c.r, Style::GaussianBlur, c.radius);
        const QImage want = naiveGaussOracle16(src, c.r, c.radius);
        QVERIFY2(out == want,
                 qPrintable(QStringLiteral("region=(%1,%2 %3x%4) radius=%5 与朴素语义不一致")
                                .arg(c.r.x()).arg(c.r.y()).arg(c.r.width())
                                .arg(c.r.height()).arg(c.radius)));
    }
}

// 片17 性能回归红线(Codex 审核中级项修正:原墙钟阈值在 Debug/慢机/CI 虚拟机
// 上会环境性误红,改为复杂度特征断言;灾难性墙钟上界移入 tPerfBenchmark)。
// 滑动窗口 O(1)/像素的耗时与 radius 无关,朴素 O(radius)/像素则近似线性:
// radius 8→128 采样量 17→257 约 15 倍。断言大半径耗时 ≤ 小半径 4 倍 + 200ms
// 容差(大半径取两次最小值,单次调度突发不误红)——对机器绝对速度不敏感,
// 仅对复杂度回归敏感,回退为朴素实现必红(实测朴素比值 >10)。
void MosaicEngineTest::blurCostIndependentOfRadius() {
    QImage src(768, 768, QImage::Format_RGBA64);
    for (int y = 0; y < 768; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(src.scanLine(y));
        for (int x = 0; x < 768; ++x)
            row[x] = qRgba64(quint16(x * 85), quint16(y * 85),
                             quint16((x + y) * 42), 65535);
    }
    const QRect all(0, 0, 768, 768);
    auto timeBlur = [&](int radius) -> qint64 {
        QElapsedTimer t;
        t.start();
        const QImage out = applyRegion(src, all, Style::GaussianBlur, radius);
        return out.isNull() ? -1 : t.elapsed();
    };
    const qint64 tSmall = timeBlur(8);
    const qint64 tLarge = std::min(timeBlur(128), timeBlur(128));
    QVERIFY(tSmall >= 0 && tLarge >= 0);
    QVERIFY2(tLarge <= tSmall * 4 + 200,
             qPrintable(QStringLiteral("radius=128 耗时 %1ms vs radius=8 耗时 %2ms:"
                                       "耗时随半径增长,疑似滑窗退化为朴素 O(radius)")
                            .arg(tLarge).arg(tSmall)));
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(MosaicEngine, MosaicEngineTest)
#include "MosaicEngineTest.moc"
