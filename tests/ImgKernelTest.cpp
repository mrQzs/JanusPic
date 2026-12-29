// T11 片0:imgkernel 库骨架契约——Kernel 枚举面、支撑半径、Nearest 坐标口径。
// 半径是分离重采样窗口的唯一真值(片1/2 的 tap 数=2*radius),先契约锁定防
// 实现片各写各的常量漂移;Nearest 口径按设计门一审高①钉死为 cv INTER_NEAREST
// 的 floor 映射(非 half-pixel round),含非整数比例序列(二审低4 长期锁)。
// T11 片1:resample() 机制片——Nearest 图像级 floor 映射(8U/16U 位级)、
// Bilinear 分离两趟(8U 11-bit 定点末 tap 补差保 DC=1、16U float)、手算行
// 精确断言、边缘复制无过冲、16U 域插值证据、大比缩小(环缓冲滑动)。
// T11 片2:增核 Bicubic(cv A=-0.75)+Lanczos4(浮点归一后量化,cv
// interpolateLanczos4 同款)——同尺寸恒等、DC=1、阶跃振铃(负瓣证据,
// 区分双线性冒充)、棋盘放大中间调、16U 域两核插值证据。
// T12 片1:行块并行——plannedChunks 决策全分支(hw 注入,设计 §2.4)、
// parallelForRows 行域互斥完整覆盖、rotate 多档 workers 逐位一致(小图
// 显式档确定性逼多条带 + 大图 auto 档默认路径烟雾,设计 §5.1)。

#include "ParallelFor.h"   // T12:internal 决策缝直测(src 私有头,不进公共面)

#include "janus/base/SimdDispatch.h"
#include "janus/imgkernel/Clahe.h"
#include "janus/imgkernel/Kmeans.h"
#include "janus/imgkernel/Resample.h"
#include "janus/imgkernel/Retinex.h"
#include "janus/imgkernel/Warp.h"

#include <QtMath>
#include <QtTest>

#include <atomic>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

using janus::imgkernel::Kernel;
using janus::imgkernel::nearestSourceIndex;
using janus::imgkernel::resample;
using janus::imgkernel::supportRadius;

namespace {

// 5px 唯一色 × 5 行唯一色:图像级 floor 映射可逐点对源。
QImage makeUniquePremul5x5() {
    QImage img(5, 5, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < 5; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < 5; ++x)
            line[x] = qRgba(x * 40, y * 40, 10 + x + y, 255);
    }
    return img;
}

}  // namespace

class ImgKernelTest : public QObject {
    Q_OBJECT
private slots:
    void supportRadiusPerKernel();
    void radiusIsCompileTimeUsable();
    void nearestFloorMappingNonIntegerRatios();
    void nearestClampsToSourceBounds();
    // ---- 片1:resample ----
    void resampleRejectsUnsupportedFormatAndSize();
    void resampleNearestImageLevelFloorMap();
    void resampleNearest16UBitExact();
    void resampleBilinearHandComputedRow();
    void resampleBilinearPureColorExactAllSizes();
    void resampleBilinearNoOvershootAndEdgeClamp();
    void resampleBilinear16UDeepInterpolation();
    void resampleBilinearLargeDownscaleRingBuffer();
    // ---- 片2:增核 ----
    void resampleSameSizeIdentityAllSmoothKernels();
    void resampleCubicLanczosPureColorDC();
    void resampleStepOvershootProvesNegativeLobes();
    void resampleUpscaleCheckerHasMidtones();
    void resampleCubicLanczos16UDeepInterpolation();
    // ---- 片2 顺手:片1 实现门盲区补齐(1px 源/plateau 复用/16U 凸包)----
    void resampleOnePixelSourceReplicates();
    void resampleTallUpscalePlateauRingReuse();
    void resampleBilinear16UNoOvershoot();
    // ---- 片5:kmeans++ ----
    void kmeansSeparableClustersExactAndNoisy();
    void kmeansDeterministicAndClamped();
    // ---- 片4 复核低1:warp 非有限入参防御 ----
    void warpRejectsNonFiniteInputs();
    // ---- 片6+7:CLAHE / Retinex ----
    void claheFlatStaysNearFlatAndExpandsLowContrast();
    void claheRejectsInvalidInputs();
    void ssrMultiplicativeIlluminationInvariance();
    void ssrFlatInputSafeAndRejectsInvalid();
    // ---- T12 片1:行块并行(决策 + helper + rotate)----
    void parallelPlannedChunksAllBranches();
    void parallelForRowsCoversAllRowsExactlyOnce();
    void rotateParallelBitExactAcrossWorkers();
    void rotateParallelAutoLargeAndDegenerate();
    // ---- T12 片2:resample 三核行块并行 ----
    void resampleParallelBitExactAcrossWorkers();
    void resampleParallelAutoLargeAndDegenerate();
    // ---- M9: 5-kernel boundary & negative matrix ----
    void resampleBoundaryAndNegativeMatrix();
    void warpBoundaryAndNegativeMatrix();
    void claheBoundaryAndNegativeMatrix();
    void ssrBoundaryAndNegativeMatrix();
    void claheAndRetinexMultiIsaParityAndUnalignedStride();
    void kmeansBoundaryAndNegativeMatrix();
};

void ImgKernelTest::supportRadiusPerKernel() {
    QCOMPARE(supportRadius(Kernel::Nearest), 0);
    QCOMPARE(supportRadius(Kernel::Bilinear), 1);
    QCOMPARE(supportRadius(Kernel::Bicubic), 2);
    QCOMPARE(supportRadius(Kernel::Lanczos4), 4);
}

void ImgKernelTest::radiusIsCompileTimeUsable() {
    static_assert(supportRadius(Kernel::Lanczos4) == 4, "constexpr 契约");
    constexpr int taps = 2 * supportRadius(Kernel::Lanczos4);
    QCOMPARE(taps, 8);
}

void ImgKernelTest::nearestFloorMappingNonIntegerRatios() {
    // 缩小 5→3(invScale=5/3):floor(0)=0, floor(1.67)=1, floor(3.33)=3。
    const double down = 5.0 / 3.0;
    QCOMPARE(nearestSourceIndex(0, down, 5), 0);
    QCOMPARE(nearestSourceIndex(1, down, 5), 1);
    QCOMPARE(nearestSourceIndex(2, down, 5), 3);
    // 放大 3→5(invScale=0.6):0,0,1,1,2 —— floor 口径特征序列;
    // half-pixel round 口径会得 0,0,1,2,2,与此可区分(一审高①防倒退)。
    const double up = 3.0 / 5.0;
    QCOMPARE(nearestSourceIndex(0, up, 3), 0);
    QCOMPARE(nearestSourceIndex(1, up, 3), 0);
    QCOMPARE(nearestSourceIndex(2, up, 3), 1);
    QCOMPARE(nearestSourceIndex(3, up, 3), 1);
    QCOMPARE(nearestSourceIndex(4, up, 3), 2);
}

void ImgKernelTest::nearestClampsToSourceBounds() {
    // 浮点累计误差可能把末像素映射推到 srcSize,须 clamp 到 srcSize-1。
    QCOMPARE(nearestSourceIndex(9, 0.5, 5), 4);       // floor(4.5)=4=边界
    QCOMPARE(nearestSourceIndex(10, 0.5, 5), 4);      // floor(5.0)=5→clamp 4
    QCOMPARE(nearestSourceIndex(0, 2.0, 1), 0);       // 单像素源恒 0
}

// ---- 片1:resample ----

void ImgKernelTest::resampleRejectsUnsupportedFormatAndSize() {
    QVERIFY(resample(QImage(), QSize(4, 4), Kernel::Bilinear).isNull());

    QImage straight(4, 4, QImage::Format_ARGB32);   // 非预乘:调用方契约违约
    straight.fill(Qt::white);
    QVERIFY(resample(straight, QSize(2, 2), Kernel::Bilinear).isNull());
    QImage rgb(4, 4, QImage::Format_RGB32);
    rgb.fill(Qt::white);
    QVERIFY(resample(rgb, QSize(2, 2), Kernel::Bilinear).isNull());

    QImage ok(4, 4, QImage::Format_ARGB32_Premultiplied);
    ok.fill(Qt::white);
    QVERIFY(resample(ok, QSize(0, 2), Kernel::Bilinear).isNull());
    QVERIFY(resample(ok, QSize(2, -1), Kernel::Nearest).isNull());
    const QImage smoke = resample(ok, QSize(3, 3), Kernel::Bilinear);
    QCOMPARE(smoke.size(), QSize(3, 3));
    QCOMPARE(smoke.format(), QImage::Format_ARGB32_Premultiplied);
}

void ImgKernelTest::resampleNearestImageLevelFloorMap() {
    const QImage src = makeUniquePremul5x5();
    // 5→3 双轴:映射序列 {0,1,3}(片0 口径的图像级复验)。
    const QImage down = resample(src, QSize(3, 3), Kernel::Nearest);
    QCOMPARE(down.size(), QSize(3, 3));
    const int map3[3] = {0, 1, 3};
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
            QCOMPARE(down.pixel(x, y), src.pixel(map3[x], map3[y]));
    // 5→7 双轴:floor(x·5/7) 序列 {0,0,1,2,2,3,4}。
    const QImage up = resample(src, QSize(7, 7), Kernel::Nearest);
    const int map7[7] = {0, 0, 1, 2, 2, 3, 4};
    for (int y = 0; y < 7; ++y)
        for (int x = 0; x < 7; ++x)
            QCOMPARE(up.pixel(x, y), src.pixel(map7[x], map7[y]));
}

void ImgKernelTest::resampleNearest16UBitExact() {
    QImage src(4, 2, QImage::Format_RGBA64_Premultiplied);
    for (int y = 0; y < 2; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(src.scanLine(y));
        for (int x = 0; x < 4; ++x)
            row[x] = qRgba64(quint16(12345 + x * 1111 + y * 7), 22222, 331,
                             65535);   // 非 257 倍数,位级可辨
    }
    const QImage out = resample(src, QSize(2, 1), Kernel::Nearest);
    QCOMPARE(out.format(), QImage::Format_RGBA64_Premultiplied);
    const auto* o = reinterpret_cast<const QRgba64*>(out.constScanLine(0));
    const auto* s = reinterpret_cast<const QRgba64*>(src.constScanLine(0));
    QCOMPARE(quint64(o[0]), quint64(s[0]));   // floor(0*2)=0
    QCOMPARE(quint64(o[1]), quint64(s[2]));   // floor(1*2)=2
}

void ImgKernelTest::resampleBilinearHandComputedRow() {
    // [0,255] 两像素 → 3 像素,采样中心口径 (d+0.5)·(2/3)−0.5:
    // dst0 窗口全 clamp 到 px0 → 0;dst1 相位 0.5 → (0+255)/2 定点舍入 128;
    // dst2 对称 → 255。逐位断言把「连续核中心对齐 + 边缘复制 + 定点舍入」
    // 三件事一次锁死。
    QImage src(2, 1, QImage::Format_ARGB32_Premultiplied);
    reinterpret_cast<QRgb*>(src.scanLine(0))[0] = qRgba(0, 0, 0, 255);
    reinterpret_cast<QRgb*>(src.scanLine(0))[1] = qRgba(255, 255, 255, 255);
    const QImage out = resample(src, QSize(3, 1), Kernel::Bilinear);
    QCOMPARE(out.size(), QSize(3, 1));
    QCOMPARE(out.pixelColor(0, 0), QColor(0, 0, 0, 255));
    QCOMPARE(out.pixelColor(1, 0), QColor(128, 128, 128, 255));
    QCOMPARE(out.pixelColor(2, 0), QColor(255, 255, 255, 255));
}

void ImgKernelTest::resampleBilinearPureColorExactAllSizes() {
    // DC 增益=1 契约:定点权重末 tap 补差 → 纯色(含半透明预乘)任意
    // 目标尺寸逐位不变。8U 与 16U 双路径。
    QImage src8(7, 5, QImage::Format_ARGB32_Premultiplied);
    src8.fill(QColor(37, 130, 200, 200));
    const QRgb ref8 = src8.pixel(0, 0);
    for (const QSize& t : {QSize(3, 9), QSize(14, 2), QSize(1, 1), QSize(13, 13)}) {
        const QImage out = resample(src8, t, Kernel::Bilinear);
        QCOMPARE(out.size(), t);
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x)
                QCOMPARE(out.pixel(x, y), ref8);
    }
    QImage src16(6, 4, QImage::Format_RGBA64_Premultiplied);
    src16.fill(QColor::fromRgba64(30001, 44444, 7, 65535));
    const auto ref16 = reinterpret_cast<const QRgba64*>(src16.constScanLine(0))[0];
    const QImage out16 = resample(src16, QSize(9, 3), Kernel::Bilinear);
    for (int y = 0; y < out16.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgba64*>(out16.constScanLine(y));
        for (int x = 0; x < out16.width(); ++x)
            QCOMPARE(quint64(row[x]), quint64(ref16));
    }
}

void ImgKernelTest::resampleBilinearNoOvershootAndEdgeClamp() {
    // 双线性是凸组合:输出不得越出输入值域(定点权重和恒 2^11,舍入后仍
    // ≤max);放大时角像素窗口整体 clamp 到源角 → 逐位等于源角。
    QImage src(2, 2, QImage::Format_ARGB32_Premultiplied);
    reinterpret_cast<QRgb*>(src.scanLine(0))[0] = qRgba(10, 10, 10, 255);
    reinterpret_cast<QRgb*>(src.scanLine(0))[1] = qRgba(20, 20, 20, 255);
    reinterpret_cast<QRgb*>(src.scanLine(1))[0] = qRgba(30, 30, 30, 255);
    reinterpret_cast<QRgb*>(src.scanLine(1))[1] = qRgba(40, 40, 40, 255);
    const QImage out = resample(src, QSize(8, 8), Kernel::Bilinear);
    QCOMPARE(out.pixelColor(0, 0).red(), 10);
    QCOMPARE(out.pixelColor(7, 0).red(), 20);
    QCOMPARE(out.pixelColor(0, 7).red(), 30);
    QCOMPARE(out.pixelColor(7, 7).red(), 40);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            const int v = out.pixelColor(x, y).red();
            QVERIFY2(v >= 10 && v <= 40, qPrintable(QStringLiteral(
                "(%1,%2)=%3 越出凸包 [10,40]").arg(x).arg(y).arg(v)));
        }
}

void ImgKernelTest::resampleBilinear16UDeepInterpolation() {
    // 16U 渐变缩小:输出保持 16-bit 域(非 257 倍数)且出现输入集合
    // {20000+300k} 之外的新值 = 真实混合(tResizeEngine deep 同手法,
    // 此处锁库层,引擎切换片(片3)前先立住)。
    QImage img(32, 4, QImage::Format_RGBA64_Premultiplied);
    for (int y = 0; y < 4; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 32; ++x) {
            const quint16 v = quint16(20000 + x * 300);
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    const QImage out = resample(img, QSize(20, 4), Kernel::Bilinear);
    QCOMPARE(out.format(), QImage::Format_RGBA64_Premultiplied);
    bool sawDeep = false, sawInterpolated = false;
    const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(2));
    for (int x = 1; x < 20; ++x) {
        QVERIFY(row[x].red() >= row[x - 1].red());   // 单调
        if (row[x].red() % 257 != 0) sawDeep = true;
        if (row[x].red() > 20000 && (row[x].red() - 20000) % 300 != 0)
            sawInterpolated = true;
    }
    QVERIFY(sawDeep);
    QVERIFY(sawInterpolated);
}

void ImgKernelTest::resampleBilinearLargeDownscaleRingBuffer() {
    // 64→3 大步进:垂直窗口起点跨行跳跃 ~21 行,环缓冲槽大幅滑动;
    // 纯色逐位 + 渐变单调把「跳行后槽内容新鲜性」锁死(槽陈旧会混入
    // 错误行,单调性/纯色立刻破)。
    QImage flat(64, 64, QImage::Format_ARGB32_Premultiplied);
    flat.fill(QColor(90, 60, 30, 255));
    const QImage outFlat = resample(flat, QSize(3, 3), Kernel::Bilinear);
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
            QCOMPARE(outFlat.pixel(x, y), flat.pixel(0, 0));

    QImage grad(64, 64, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < 64; ++y) {
        auto* line = reinterpret_cast<QRgb*>(grad.scanLine(y));
        for (int x = 0; x < 64; ++x) {
            const int v = y * 4;   // 纵向渐变
            line[x] = qRgba(v, v, v, 255);
        }
    }
    const QImage outGrad = resample(grad, QSize(3, 3), Kernel::Bilinear);
    for (int x = 0; x < 3; ++x) {
        QVERIFY(outGrad.pixelColor(x, 0).red() < outGrad.pixelColor(x, 1).red());
        QVERIFY(outGrad.pixelColor(x, 1).red() < outGrad.pixelColor(x, 2).red());
    }
}

// ---- 片2:增核 ----

void ImgKernelTest::resampleSameSizeIdentityAllSmoothKernels() {
    // 同尺寸 → 整数相位:Bilinear [1,0]、Bicubic [0,1,0,0]、Lanczos4
    // sinc 零点 → 单位窗口;定点 round 后精确 [.. 2048 ..] → 逐位恒等。
    // 锁「浮点归一+定点量化不破恒等」。
    const QImage src8 = makeUniquePremul5x5();
    QImage src16(4, 3, QImage::Format_RGBA64_Premultiplied);
    for (int y = 0; y < 3; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(src16.scanLine(y));
        for (int x = 0; x < 4; ++x)
            row[x] = qRgba64(quint16(11111 + x * 997 + y * 31), 40000, 5, 65535);
    }
    for (Kernel k : {Kernel::Bilinear, Kernel::Bicubic, Kernel::Lanczos4}) {
        QCOMPARE(resample(src8, src8.size(), k), src8);
        QCOMPARE(resample(src16, src16.size(), k), src16);
    }
}

void ImgKernelTest::resampleCubicLanczosPureColorDC() {
    QImage src8(9, 7, QImage::Format_ARGB32_Premultiplied);
    src8.fill(QColor(37, 130, 200, 200));
    const QRgb ref8 = src8.pixel(0, 0);
    QImage src16(9, 7, QImage::Format_RGBA64_Premultiplied);
    src16.fill(QColor::fromRgba64(30001, 44444, 7, 65535));
    const auto ref16 = reinterpret_cast<const QRgba64*>(src16.constScanLine(0))[0];
    for (Kernel k : {Kernel::Bicubic, Kernel::Lanczos4}) {
        for (const QSize& t : {QSize(4, 11), QSize(15, 3), QSize(2, 2)}) {
            const QImage o8 = resample(src8, t, k);
            QCOMPARE(o8.size(), t);
            for (int y = 0; y < o8.height(); ++y)
                for (int x = 0; x < o8.width(); ++x)
                    QCOMPARE(o8.pixel(x, y), ref8);
            const QImage o16 = resample(src16, t, k);
            QCOMPARE(o16.size(), t);                                    // 片2 审核盲区:
            QCOMPARE(o16.format(), QImage::Format_RGBA64_Premultiplied); // 显式 size/format
            for (int y = 0; y < o16.height(); ++y) {
                const auto* row = reinterpret_cast<const QRgba64*>(o16.constScanLine(y));
                for (int x = 0; x < o16.width(); ++x)
                    QCOMPARE(quint64(row[x]), quint64(ref16));
            }
        }
    }
}

void ImgKernelTest::resampleStepOvershootProvesNegativeLobes() {
    // 中间值阶跃 [64|192] 放大 2×:负瓣核在边沿两侧产生上下过冲
    // (min<64 且 max>192)——设计 §2.3「振铃=负瓣证据」;Bilinear
    // 凸组合作对照恒不过冲。8U 用中间值防 clamp 吃掉过冲证据。
    QImage step(16, 4, QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < 4; ++y) {
        auto* line = reinterpret_cast<QRgb*>(step.scanLine(y));
        for (int x = 0; x < 16; ++x) {
            const int v = x < 8 ? 64 : 192;
            line[x] = qRgba(v, v, v, 255);
        }
    }
    for (Kernel k : {Kernel::Bicubic, Kernel::Lanczos4}) {
        const QImage out = resample(step, QSize(32, 4), k);
        int mn = 255, mx = 0;
        for (int x = 0; x < 32; ++x) {
            const int v = out.pixelColor(x, 1).red();
            mn = qMin(mn, v);
            mx = qMax(mx, v);
        }
        QVERIFY2(mn < 64, qPrintable(QStringLiteral("核 %1 无下过冲 min=%2")
                                         .arg(int(k)).arg(mn)));
        QVERIFY2(mx > 192, qPrintable(QStringLiteral("核 %1 无上过冲 max=%2")
                                          .arg(int(k)).arg(mx)));
    }
    const QImage lin = resample(step, QSize(32, 4), Kernel::Bilinear);
    for (int x = 0; x < 32; ++x) {
        const int v = lin.pixelColor(x, 1).red();
        QVERIFY(v >= 64 && v <= 192);
    }
}

void ImgKernelTest::resampleUpscaleCheckerHasMidtones() {
    QImage checker(2, 2, QImage::Format_ARGB32_Premultiplied);
    checker.setPixelColor(0, 0, QColor(255, 255, 255));
    checker.setPixelColor(1, 0, QColor(0, 0, 0));
    checker.setPixelColor(0, 1, QColor(0, 0, 0));
    checker.setPixelColor(1, 1, QColor(255, 255, 255));
    for (Kernel k : {Kernel::Bicubic, Kernel::Lanczos4}) {
        const QImage out = resample(checker, QSize(8, 8), k);
        bool hasMid = false;
        for (int y = 0; y < 8 && !hasMid; ++y)
            for (int x = 0; x < 8; ++x) {
                const int v = qGray(out.pixel(x, y));
                if (v > 32 && v < 224) { hasMid = true; break; }
            }
        QVERIFY2(hasMid, "平滑核放大棋盘应出现中间调");
    }
}

void ImgKernelTest::resampleCubicLanczos16UDeepInterpolation() {
    QImage img(32, 4, QImage::Format_RGBA64_Premultiplied);
    for (int y = 0; y < 4; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 32; ++x) {
            const quint16 v = quint16(20000 + x * 300);
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    for (Kernel k : {Kernel::Bicubic, Kernel::Lanczos4}) {
        const QImage out = resample(img, QSize(20, 4), k);
        QCOMPARE(out.format(), QImage::Format_RGBA64_Premultiplied);
        bool sawDeep = false, sawInterpolated = false;
        const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(2));
        for (int x = 0; x < 20; ++x) {
            if (row[x].red() % 257 != 0) sawDeep = true;
            if (row[x].red() > 20000 && (row[x].red() - 20000) % 300 != 0)
                sawInterpolated = true;
        }
        QVERIFY(sawDeep);
        QVERIFY(sawInterpolated);   // 振铃可破单调,故只验混合证据不验单调
    }
}

// ---- 片2 顺手:片1 实现门盲区补齐 ----

void ImgKernelTest::resampleOnePixelSourceReplicates() {
    // 1×1 源:任何核窗口全 clamp 到唯一像素 → 输出全图=源(权重和=1)。
    QImage src(1, 1, QImage::Format_ARGB32_Premultiplied);
    src.fill(QColor(44, 88, 132, 176));
    const QRgb ref = src.pixel(0, 0);
    QImage src16(1, 1, QImage::Format_RGBA64_Premultiplied);   // 片2 审核盲区:16U 同覆盖
    src16.fill(QColor::fromRgba64(12345, 54321, 999, 65535));
    const auto ref16 = reinterpret_cast<const QRgba64*>(src16.constScanLine(0))[0];
    for (Kernel k : {Kernel::Nearest, Kernel::Bilinear, Kernel::Bicubic,
                     Kernel::Lanczos4}) {
        const QImage out = resample(src, QSize(5, 3), k);
        QCOMPARE(out.size(), QSize(5, 3));
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 5; ++x)
                QCOMPARE(out.pixel(x, y), ref);
        const QImage out16 = resample(src16, QSize(3, 4), k);
        QCOMPARE(out16.size(), QSize(3, 4));
        QCOMPARE(out16.format(), QImage::Format_RGBA64_Premultiplied);
        for (int y = 0; y < 4; ++y) {
            const auto* row = reinterpret_cast<const QRgba64*>(out16.constScanLine(y));
            for (int x = 0; x < 3; ++x)
                QCOMPARE(quint64(row[x]), quint64(ref16));
        }
    }
    // 非法枚举防御:default 不得进平滑路径(归一除零),返回空(片2 审核盲区)。
    QVERIFY(resample(src, QSize(2, 2), static_cast<Kernel>(255)).isNull());
}

void ImgKernelTest::resampleTallUpscalePlateauRingReuse() {
    // 4×2 → 4×31 高倍放大:连续多个 dy 的垂直窗口落在同一对源行上,
    // 环缓冲槽长期命中复用(ringRow==row 早退路径);首末行等于源行、
    // 中间列向单调,锁「复用行内容未被误覆盖」。
    QImage src(4, 2, QImage::Format_ARGB32_Premultiplied);
    for (int x = 0; x < 4; ++x) {
        reinterpret_cast<QRgb*>(src.scanLine(0))[x] = qRgba(40, 10 + x, 0, 255);
        reinterpret_cast<QRgb*>(src.scanLine(1))[x] = qRgba(200, 10 + x, 0, 255);
    }
    const QImage out = resample(src, QSize(4, 31), Kernel::Bilinear);
    for (int x = 0; x < 4; ++x) {
        QCOMPARE(out.pixel(x, 0), src.pixel(x, 0));    // 窗口 clamp 到首行
        QCOMPARE(out.pixel(x, 30), src.pixel(x, 1));   // 窗口 clamp 到末行
        for (int y = 1; y < 31; ++y)
            QVERIFY(out.pixelColor(x, y).red() >= out.pixelColor(x, y - 1).red());
    }
}

void ImgKernelTest::resampleBilinear16UNoOvershoot() {
    QImage src(2, 2, QImage::Format_RGBA64_Premultiplied);
    reinterpret_cast<QRgba64*>(src.scanLine(0))[0] = qRgba64(1000, 1000, 1000, 65535);
    reinterpret_cast<QRgba64*>(src.scanLine(0))[1] = qRgba64(2000, 2000, 2000, 65535);
    reinterpret_cast<QRgba64*>(src.scanLine(1))[0] = qRgba64(3000, 3000, 3000, 65535);
    reinterpret_cast<QRgba64*>(src.scanLine(1))[1] = qRgba64(4000, 4000, 4000, 65535);
    const QImage out = resample(src, QSize(8, 8), Kernel::Bilinear);
    for (int y = 0; y < 8; ++y) {
        const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(y));
        for (int x = 0; x < 8; ++x) {
            QVERIFY(row[x].red() >= 1000 && row[x].red() <= 4000);
            QCOMPARE(row[x].alpha(), quint16(65535));
        }
    }
    const auto* top = reinterpret_cast<const QRgba64*>(out.constScanLine(0));
    const auto* bot = reinterpret_cast<const QRgba64*>(out.constScanLine(7));
    QCOMPARE(top[0].red(), quint16(1000));
    QCOMPARE(bot[7].red(), quint16(4000));
}

// ---- 片5:kmeans++ ----

void ImgKernelTest::kmeansSeparableClustersExactAndNoisy() {
    using janus::imgkernel::kmeansPP;
    // 可分双簇无噪声:中心精确恢复,counts 与投放数一致(设计 §2.3)。
    std::vector<QVector3D> pts;
    for (int i = 0; i < 100; ++i) pts.emplace_back(10.0f, 10.0f, 10.0f);
    for (int i = 0; i < 50; ++i) pts.emplace_back(200.0f, 200.0f, 200.0f);
    const auto res = kmeansPP({pts.data(), pts.size()}, 2, 10, 1.0, 3, 42u);
    QCOMPARE(res.centers.size(), 2);
    const int big = res.counts[0] > res.counts[1] ? 0 : 1;
    QCOMPARE(res.counts[big], 100);
    QCOMPARE(res.counts[1 - big], 50);
    QCOMPARE(res.centers[big], QVector3D(10, 10, 10));
    QCOMPARE(res.centers[1 - big], QVector3D(200, 200, 200));
    // 带噪双簇:中心落在团心 ±3 内(确定性 LCG 噪声 ±4)。
    std::vector<QVector3D> noisy;
    quint32 s = 7u;
    const auto jitter = [&s]() {
        s = s * 1664525u + 1013904223u;
        return float(int((s >> 16) & 7)) - 3.5f;
    };
    for (int i = 0; i < 200; ++i)
        noisy.emplace_back(60.0f + jitter(), 80.0f + jitter(), 40.0f + jitter());
    for (int i = 0; i < 100; ++i)
        noisy.emplace_back(190.0f + jitter(), 30.0f + jitter(), 220.0f + jitter());
    const auto nres = kmeansPP({noisy.data(), noisy.size()}, 2, 10, 1.0, 3, 42u);
    QCOMPARE(nres.centers.size(), 2);
    const int nbig = nres.counts[0] > nres.counts[1] ? 0 : 1;
    QVERIFY((nres.centers[nbig] - QVector3D(60, 80, 40)).length() < 3.0f);
    QVERIFY((nres.centers[1 - nbig] - QVector3D(190, 30, 220)).length() < 3.0f);
}

void ImgKernelTest::kmeansDeterministicAndClamped() {
    using janus::imgkernel::kmeansPP;
    std::vector<QVector3D> pts;
    quint32 s = 99u;
    for (int i = 0; i < 300; ++i) {
        s = s * 1664525u + 1013904223u;
        pts.emplace_back(float(s & 0xFF), float((s >> 8) & 0xFF),
                         float((s >> 16) & 0xFF));
    }
    // 固定种子:同参两次逐位一致(设计 §2.3——cv theRNG 做不到的强化)。
    const auto a = kmeansPP({pts.data(), pts.size()}, 5, 10, 1.0, 3, 1234u);
    const auto b = kmeansPP({pts.data(), pts.size()}, 5, 10, 1.0, 3, 1234u);
    QCOMPARE(a.centers, b.centers);
    QCOMPARE(a.counts, b.counts);
    // k 超点数收缩;空入参/非法 k 返回空。
    std::vector<QVector3D> three{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    QCOMPARE(kmeansPP({three.data(), three.size()}, 9, 10, 1.0, 1, 1u).centers.size(), 3);
    QVERIFY(kmeansPP({}, 3, 10, 1.0, 1, 1u).centers.isEmpty());
    QVERIFY(kmeansPP({pts.data(), pts.size()}, 0, 10, 1.0, 1, 1u).centers.isEmpty());
    // 空簇平衡分支强制触发(片5 复核中2):100 重合点 + 1 离群点,k=3
    // → 必有两中心重合 → assign 后其一空簇 → 从最大簇迁离均值最远点。
    // 断言守恒(counts 和=101)且中心无 NaN(平衡后均值仍有限)。
    std::vector<QVector3D> degenerate(100, QVector3D(10, 10, 10));
    degenerate.emplace_back(255.0f, 255.0f, 255.0f);
    const auto d = kmeansPP({degenerate.data(), degenerate.size()}, 3, 10, 1.0,
                            1, 7u);
    QCOMPARE(d.centers.size(), 3);
    qint64 totalCount = 0;
    for (int i = 0; i < d.counts.size(); ++i) {
        totalCount += d.counts[i];
        QVERIFY(qIsFinite(d.centers[i].x()) && qIsFinite(d.centers[i].y()) &&
                qIsFinite(d.centers[i].z()));
    }
    QCOMPARE(totalCount, qint64(101));
}

// ---- 片4 复核低1 ----

void ImgKernelTest::warpRejectsNonFiniteInputs() {
    using janus::imgkernel::rotateLanczos;
    QImage src(8, 6, QImage::Format_ARGB32);
    src.fill(QColor(10, 20, 30, 255));
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    QVERIFY(rotateLanczos(src, nan, {8, 6}, {4, 3}, {0, 0}).isNull());
    QVERIFY(rotateLanczos(src, 30.0, {8, 6}, {inf, 3}, {0, 0}).isNull());
    QVERIFY(rotateLanczos(src, 30.0, {8, 6}, {4, 3}, {0, -inf}).isNull());
    QVERIFY(!rotateLanczos(src, 30.0, {8, 6}, {4, 3}, {0, 0}).isNull());
}

// ---- 片6+7:CLAHE / Retinex 性质断言(设计 §2.3 契约层)----

void ImgKernelTest::claheFlatStaysNearFlatAndExpandsLowContrast() {
    using janus::imgkernel::claheLab;
    // 纯色近似不变的前提是 tileArea≥256(clip=max(1,2·A/256)≥2,回填后
    // LUT 近恒等)——小 tile 下 clip=1 时直方图均衡把单值图拉满量程是
    // cv 同款算法本性(首版 64×48 fixture 即踩此坑,tile 仅 48px)。
    // 128×128 @ 8×8 tiles → tileArea=256:断言 ±5 且全图同值(CDF 在
    // 值位含 clip 高度贡献,LUT 固有 +2~3 系统偏移 → RGB ≈+4,cv 同算法
    // 同偏;±5 锁「近似不变、远离满量程灾难」)。
    QImage flat(128, 128, QImage::Format_ARGB32);
    flat.fill(QColor(120, 90, 60, 255));
    const QImage outFlat = claheLab(flat, 2.0, QSize(8, 8));
    QVERIFY(!outFlat.isNull());
    const QColor c0 = outFlat.pixelColor(0, 0);
    QVERIFY2(qAbs(c0.red() - 120) <= 5 && qAbs(c0.green() - 90) <= 5 &&
                 qAbs(c0.blue() - 60) <= 5,
             qPrintable(c0.name()));
    for (int y = 0; y < outFlat.height(); ++y)
        for (int x = 0; x < outFlat.width(); ++x)
            QCOMPARE(outFlat.pixel(x, y), outFlat.pixel(0, 0));   // 均匀性
    // 低对比灰渐变:均衡方向性——输出亮度极差 ≥ 输入(对比被拉开)。
    QImage low(128, 128, QImage::Format_ARGB32);
    for (int x = 0; x < 128; ++x) {
        const int v = 110 + 30 * x / 127;
        for (int y = 0; y < 128; ++y) low.setPixelColor(x, y, QColor(v, v, v));
    }
    const QImage outLow = claheLab(low, 2.0, QSize(8, 8));
    int inMin = 255, inMax = 0, outMin = 255, outMax = 0;
    for (int y = 0; y < 128; ++y)
        for (int x = 0; x < 128; ++x) {
            inMin = qMin(inMin, qGray(low.pixel(x, y)));
            inMax = qMax(inMax, qGray(low.pixel(x, y)));
            outMin = qMin(outMin, qGray(outLow.pixel(x, y)));
            outMax = qMax(outMax, qGray(outLow.pixel(x, y)));
        }
    QVERIFY2(outMax - outMin > inMax - inMin,
             qPrintable(QStringLiteral("对比未拉开: in[%1,%2] out[%3,%4]")
                            .arg(inMin).arg(inMax).arg(outMin).arg(outMax)));
}

void ImgKernelTest::claheRejectsInvalidInputs() {
    using janus::imgkernel::claheLab;
    QImage ok(16, 16, QImage::Format_ARGB32);
    ok.fill(Qt::gray);
    QVERIFY(claheLab(QImage(), 2.0, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok.convertToFormat(QImage::Format_RGB32), 2.0, QSize(8, 8))
                .isNull());
    QVERIFY(claheLab(ok, 0.0, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok, 2.0, QSize(0, 8)).isNull());
    QVERIFY(!claheLab(ok, 2.0, QSize(8, 8)).isNull());
}

void ImgKernelTest::ssrMultiplicativeIlluminationInvariance() {
    using janus::imgkernel::ssr;
    // 无饱和合成梯度(值域 ≤127,×2 不溢),×k 后 SSR 输出与原输出的
    // Pearson 相关 ≥0.99(设计门一审中⑧:log(I+1) 偏置破坏严格等价,
    // 不做逐像素强断言)。
    QImage base(96, 64, QImage::Format_ARGB32);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 96; ++x) {
            const int v = 20 + (x + y) * 100 / 158;   // 20..120
            base.setPixelColor(x, y, QColor(v, qMin(127, v + 10), v / 2));
        }
    const QImage refOut = ssr(base, 13.0);
    QVERIFY(!refOut.isNull());
    for (const double k : {1.5, 2.0}) {
        QImage scaled(96, 64, QImage::Format_ARGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 96; ++x) {
                const QColor c = base.pixelColor(x, y);
                scaled.setPixelColor(
                    x, y,
                    QColor(int(c.red() * k), int(c.green() * k),
                           int(c.blue() * k)));
            }
        const QImage out = ssr(scaled, 13.0);
        // Pearson 相关(灰度平面)。
        double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
        const qint64 n = qint64(96) * 64;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 96; ++x) {
                const double a = qGray(refOut.pixel(x, y));
                const double b = qGray(out.pixel(x, y));
                sa += a; sb += b; saa += a * a; sbb += b * b; sab += a * b;
            }
        const double cov = sab / n - (sa / n) * (sb / n);
        const double va = saa / n - (sa / n) * (sa / n);
        const double vb = sbb / n - (sb / n) * (sb / n);
        const double corr = cov / std::sqrt(va * vb);
        QVERIFY2(corr >= 0.99,
                 qPrintable(QStringLiteral("k=%1 相关系数 %2").arg(k).arg(corr)));
    }
}

void ImgKernelTest::ssrFlatInputSafeAndRejectsInvalid() {
    using janus::imgkernel::ssr;
    // 纯色:log 域全 0,minmax 退化 scale=0 → 全 0 输出,无 NaN 崩溃,
    // alpha 保留。
    QImage flat(32, 24, QImage::Format_ARGB32);
    flat.fill(QColor(77, 88, 99, 200));
    const QImage out = ssr(flat, 5.0);
    QVERIFY(!out.isNull());
    QCOMPARE(out.pixelColor(5, 5).alpha(), 200);
    QCOMPARE(out.pixel(3, 3), out.pixel(20, 20));   // 恒值(无 NaN 花屏)
    QVERIFY(ssr(QImage(), 5.0).isNull());
    QVERIFY(ssr(flat, 0.0).isNull());
    QVERIFY(ssr(flat, std::numeric_limits<double>::quiet_NaN()).isNull());
}

// ---- T12 片1:行块并行 ----

namespace {

// 固定种子 LCG 噪声:并行/串行逐位对比的内容随机性来源,种子锁死可复现。
// 位深按 depth() 判(片2 复核中1:枚举白名单漏 RGBA64_Premultiplied,
// 64 位行落 32 位分支只写半行,fixture 带未初始化字节)。
QImage makeNoiseImage(int w, int h, QImage::Format fmt, quint32 seed) {
    QImage img(w, h, fmt);
    quint32 s = seed;
    const auto next = [&s] { s = s * 1664525u + 1013904223u; return s; };
    if (img.depth() == 64) {
        for (int y = 0; y < h; ++y) {
            auto* line = reinterpret_cast<quint16*>(img.scanLine(y));
            for (int i = 0; i < w * 4; ++i) line[i] = quint16(next() >> 16);
        }
    } else {
        for (int y = 0; y < h; ++y) {
            auto* line = reinterpret_cast<quint32*>(img.scanLine(y));
            for (int x = 0; x < w; ++x) line[x] = next();
        }
    }
    return img;
}

}  // namespace

void ImgKernelTest::parallelPlannedChunksAllBranches() {
    using janus::imgkernel::internal::CostClass;
    using janus::imgkernel::internal::plannedChunks;
    constexpr auto S = CostClass::Smooth;
    constexpr auto N = CostClass::Nearest;
    // 退化尺寸/显式串行/负值防御恒 1。
    QCOMPARE(plannedChunks(0, 100, 0, 8, S), 1);
    QCOMPARE(plannedChunks(100, 0, 4, 8, S), 1);
    QCOMPARE(plannedChunks(1000, 1000, 1, 8, S), 1);
    QCOMPARE(plannedChunks(1000, 1000, -3, 8, S), 1);
    // 显式 workers≥2:绕过像素阈值与条带下限(小图也真切),但受
    // rows 与 kMaxExplicitChunks=64 硬顶(设计门一审高①/二审中①)。
    QCOMPARE(plannedChunks(100, 10, 2, 1, S), 1);      // 显式值也不突破预算
    QCOMPARE(plannedChunks(3, 10, 8, 8, S), 3);        // rows<workers → rows
    QCOMPARE(plannedChunks(100000, 100, 100000, 8, S), 8);    // hw 预算先于硬顶
    // auto:hw 保护。
    QCOMPARE(plannedChunks(4000, 4000, 0, 0, S), 1);   // hw 探测失败
    QCOMPARE(plannedChunks(4000, 4000, 0, 1, S), 1);   // 单核
    // auto:两档像素阈值(smooth 1<<18,nearest 1<<21,设计门一审低③)。
    QCOMPARE(plannedChunks(511, 512, 0, 8, S), 1);       // 261632 < 2^18
    QCOMPARE(plannedChunks(513, 512, 0, 8, S), 8);       // 262656 ≥ 2^18
    QCOMPARE(plannedChunks(1024, 2047, 0, 8, N), 1);     // nearest 阈值下
    QCOMPARE(plannedChunks(1024, 2048, 0, 8, N), 8);     // 2^21 边界
    // auto:条带下限 16 行(hw 富余时受 rows/16 约束)。
    QCOMPARE(plannedChunks(64, 8192, 0, 16, S), 4);      // 64/16=4 < hw
    QCOMPARE(plannedChunks(2, 1 << 20, 0, 8, S), 1);     // 2/16=0 → clamp 1
    // 巨值 cols:阈值比较除法化后无乘法溢出 UB(片1 复核低1),正常决策。
    QCOMPARE(plannedChunks(2, std::numeric_limits<qint64>::max(), 0, 8, S), 1);
    QCOMPARE(plannedChunks(64, std::numeric_limits<qint64>::max(), 0, 4, S), 4);
}

void ImgKernelTest::parallelForRowsCoversAllRowsExactlyOnce() {
    using janus::imgkernel::internal::parallelForRows;
    // 不整除条带(101/7):行域并集=全域且两两不交 → 每行恰好递增一次。
    // 计数用原子数组:条带间无重叠时也顺带证明无越界写。
    for (const auto& [rows, chunks] : std::initializer_list<std::pair<int, int>>{
             {101, 7}, {8, 8}, {3, 8}, {1, 4}, {16, 1}}) {
        std::vector<std::atomic<int>> hits(static_cast<size_t>(rows));
        for (auto& h : hits) h.store(0);
        parallelForRows(rows, chunks, [&](int, int y0, int y1) noexcept {
            for (int y = y0; y < y1; ++y) hits[size_t(y)].fetch_add(1);
        });
        for (int y = 0; y < rows; ++y)
            QVERIFY2(hits[size_t(y)].load() == 1,
                     qPrintable(QStringLiteral("rows=%1 chunks=%2 行 %3 计数 %4")
                                    .arg(rows).arg(chunks).arg(y)
                                    .arg(hits[size_t(y)].load())));
    }
}

void ImgKernelTest::rotateParallelBitExactAcrossWorkers() {
    using janus::imgkernel::rotateLanczos;
    // 小图显式档(设计 §5.1):257×131 质数尺寸 × workers{2,3,8} 与串行
    // (workers=1)逐位一致。显式 workers 绕过像素阈值,小图即真跑多条带
    // ——条带不整除、边界行全部逼出;角度集含 90°(逐位契约)与 237°
    //(全象限)。expand 尺寸按引擎同款 ceil 公式内联算。
    for (const auto fmt : {QImage::Format_ARGB32, QImage::Format_RGBA64}) {
        const QImage src = makeNoiseImage(257, 131, fmt, 0xC0FFEEu);
        const QPointF center(src.width() / 2.0, src.height() / 2.0);
        for (const double deg : {15.0, 45.0, 90.0, 237.0}) {
            const double rad = deg * M_PI / 180.0;
            const double ac = std::abs(std::cos(rad)), as = std::abs(std::sin(rad));
            const QSize expanded(
                int(std::ceil(src.width() * ac + src.height() * as - 1e-9)),
                int(std::ceil(src.width() * as + src.height() * ac - 1e-9)));
            for (const bool expand : {false, true}) {
                const QSize dsize = expand ? expanded : src.size();
                const QPointF shift = expand
                    ? QPointF(dsize.width() / 2.0 - center.x(),
                              dsize.height() / 2.0 - center.y())
                    : QPointF(0, 0);
                const QImage base =
                    rotateLanczos(src, deg, dsize, center, shift, 1);
                QVERIFY(!base.isNull());
                for (const int w : {2, 3, 8}) {
                    const QImage par =
                        rotateLanczos(src, deg, dsize, center, shift, w);
                    QVERIFY2(par == base,
                             qPrintable(QStringLiteral(
                                 "fmt=%1 deg=%2 expand=%3 workers=%4 位级不一致")
                                 .arg(int(fmt)).arg(deg).arg(int(expand)).arg(w)));
                }
            }
        }
    }
}

void ImgKernelTest::rotateParallelAutoLargeAndDegenerate() {
    using janus::imgkernel::rotateLanczos;
    // 大图 auto 档(设计 §5.1/二审低②):769×401 > smooth 阈值,workers=0
    // 与串行逐位一致——多核机上是真并行对照,单核机退化为串行自比,均为
    // 有效行为断言;「hw≥2 时该尺寸决策必 >1」由决策单测独立锁定。
    {
        const QImage src =
            makeNoiseImage(769, 401, QImage::Format_ARGB32, 0xBADC0DEu);
        const QPointF c(src.width() / 2.0, src.height() / 2.0);
        const QImage base = rotateLanczos(src, 33.0, src.size(), c, {0, 0}, 1);
        QVERIFY(!base.isNull());
        QCOMPARE(rotateLanczos(src, 33.0, src.size(), c, {0, 0}, 0), base);
    }
    // 退化尺寸:h=1 宽条、1×1、h=3 × workers=8(条带数 clamp 到行数,
    // 每条带 1 行)——不崩、与串行一致。
    for (const QSize sz : {QSize(300, 1), QSize(1, 1), QSize(64, 3)}) {
        const QImage src = makeNoiseImage(sz.width(), sz.height(),
                                          QImage::Format_RGBA64, 0x5EEDu);
        const QPointF c(sz.width() / 2.0, sz.height() / 2.0);
        const QImage base = rotateLanczos(src, 15.0, sz, c, {0, 0}, 1);
        QVERIFY(!base.isNull());
        for (const int w : {0, 8})
            QCOMPARE(rotateLanczos(src, 15.0, sz, c, {0, 0}, w), base);
    }
}

// ---- T12 片2:resample 三核行块并行 ----

void ImgKernelTest::resampleParallelBitExactAcrossWorkers() {
    // 小图显式档(设计 §5.1):197×83 质数源 × 缩(59×31)/放(311×157)
    // × 4 核 × 双位深 × workers{2,3,8} 与串行逐位一致。显式 workers 绕过
    // 输出像素阈值,小图即真跑多条带——smooth 条带私有 ring 的边界重复
    // 行、nearest 共享 xmap 全部逼出。
    const std::initializer_list<Kernel> kernels{
        Kernel::Nearest, Kernel::Bilinear, Kernel::Bicubic, Kernel::Lanczos4};
    for (const auto fmt : {QImage::Format_ARGB32_Premultiplied,
                           QImage::Format_RGBA64_Premultiplied}) {
        const QImage src = makeNoiseImage(197, 83, fmt, 0xFEEDBEEFu);
        for (const Kernel k : kernels) {
            for (const QSize target : {QSize(59, 31), QSize(311, 157)}) {
                const QImage base = resample(src, target, k, 1);
                QVERIFY(!base.isNull());
                for (const int w : {2, 3, 8}) {
                    const QImage par = resample(src, target, k, w);
                    QVERIFY2(par == base,
                             qPrintable(QStringLiteral(
                                 "fmt=%1 k=%2 %3x%4 workers=%5 位级不一致")
                                 .arg(int(fmt)).arg(int(k))
                                 .arg(target.width()).arg(target.height())
                                 .arg(w)));
                }
            }
        }
    }
}

void ImgKernelTest::resampleParallelAutoLargeAndDegenerate() {
    using janus::imgkernel::internal::CostClass;
    using janus::imgkernel::internal::plannedChunks;
    // 大图 auto 档:输出 769×401(308K > smooth 阈值 2^18)缩/放两向,
    // workers=0 与串行逐位一致——多核机真并行对照,单核机串行自比,均
    // 有效;「hw≥2 时该输出尺寸决策必 >1」由决策断言独立锁定(注入 hw,
    // 不依赖本机核数)。nearest 的 auto 阈值分支同样由决策单测锁
    // (2^21 输出的执行档太重,并行正确性已由显式档覆盖)。
    QVERIFY(plannedChunks(401, 769, 0, 2, CostClass::Smooth) > 1);
    const QSize big(769, 401);
    for (const QSize srcSize : {QSize(1031, 521), QSize(331, 157)}) {
        const QImage src = makeNoiseImage(srcSize.width(), srcSize.height(),
                                          QImage::Format_ARGB32_Premultiplied,
                                          0xDEADBEA7u);
        const QImage base = resample(src, big, Kernel::Lanczos4, 1);
        QVERIFY(!base.isNull());
        QCOMPARE(resample(src, big, Kernel::Lanczos4, 0), base);
    }
    // 退化输出:1 行宽条/1×1/3 行×workers8(条带 clamp 到行数),双位深
    // 交替——不崩、与串行一致。
    const QImage src = makeNoiseImage(97, 61, QImage::Format_RGBA64_Premultiplied,
                                      0xACE0FBAu);
    for (const QSize target : {QSize(300, 1), QSize(1, 1), QSize(64, 3)}) {
        const QImage base = resample(src, target, Kernel::Bicubic, 1);
        QVERIFY(!base.isNull());
        for (const int w : {0, 8})
            QCOMPARE(resample(src, target, Kernel::Bicubic, w), base);
    }
}

void ImgKernelTest::resampleBoundaryAndNegativeMatrix() {
    const std::initializer_list<Kernel> kernels{
        Kernel::Nearest, Kernel::Bilinear, Kernel::Bicubic, Kernel::Lanczos4};

    QImage valid8(8, 8, QImage::Format_ARGB32_Premultiplied);
    valid8.fill(QColor(80, 140, 200, 220));
    for (const Kernel k : kernels) {
        QVERIFY(resample(QImage(), QSize(4, 4), k).isNull());
        for (const QSize badSize : {QSize(0, 0), QSize(-4, 4), QSize(4, -4), QSize(0, 4), QSize(4, 0)})
            QVERIFY(resample(valid8, badSize, k).isNull());
        for (const auto badFmt : {QImage::Format_ARGB32, QImage::Format_RGBA64,
                                  QImage::Format_RGB32, QImage::Format_Grayscale8}) {
            QImage badImg(8, 8, badFmt);
            badImg.fill(Qt::white);
            QVERIFY(resample(badImg, QSize(4, 4), k).isNull());
        }
    }

    for (const auto fmt : {QImage::Format_ARGB32_Premultiplied, QImage::Format_RGBA64_Premultiplied}) {
        const QImage wide = makeNoiseImage(512, 1, fmt, 0x1111u);
        const QImage tall = makeNoiseImage(1, 512, fmt, 0x2222u);
        const QImage ultraWide = makeNoiseImage(1024, 1, fmt, 0x3333u);
        const QImage sq = makeNoiseImage(32, 32, fmt, 0x4444u);

        for (const Kernel k : kernels) {
            const QImage wToT = resample(wide, QSize(1, 512), k);
            QCOMPARE(wToT.size(), QSize(1, 512));
            QCOMPARE(wToT.format(), fmt);

            const QImage tToW = resample(tall, QSize(64, 1), k);
            QCOMPARE(tToW.size(), QSize(64, 1));
            QCOMPARE(tToW.format(), fmt);

            const QImage uToS = resample(ultraWide, QSize(17, 1), k);
            QCOMPARE(uToS.size(), QSize(17, 1));
            QCOMPARE(uToS.format(), fmt);

            const QImage one = resample(sq, QSize(1, 1), k);
            QCOMPARE(one.size(), QSize(1, 1));
            QCOMPARE(one.format(), fmt);
        }
    }

    const QImage workerSrc = makeNoiseImage(97, 53, QImage::Format_ARGB32_Premultiplied, 0x5555u);
    for (const Kernel k : kernels) {
        const QImage base = resample(workerSrc, QSize(41, 29), k, 1);
        QVERIFY(!base.isNull());
        QCOMPARE(resample(workerSrc, QSize(41, 29), k, -2), base);
        QCOMPARE(resample(workerSrc, QSize(41, 29), k, 10000), base);
    }
}

void ImgKernelTest::warpBoundaryAndNegativeMatrix() {
    using janus::imgkernel::rotateLanczos;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    QVERIFY(rotateLanczos(QImage(), 0.0, QSize(4, 4), {2, 2}, {0, 0}).isNull());

    QImage valid(8, 8, QImage::Format_ARGB32);
    valid.fill(QColor(40, 80, 120, 200));
    for (const QSize badSize : {QSize(0, 6), QSize(8, 0), QSize(-2, -2), QSize(-1, 4)})
        QVERIFY(rotateLanczos(valid, 15.0, badSize, {4, 4}, {0, 0}).isNull());

    for (const auto badFmt : {QImage::Format_ARGB32_Premultiplied, QImage::Format_RGBA64_Premultiplied,
                              QImage::Format_RGB32, QImage::Format_Grayscale8}) {
        QImage badImg(8, 8, badFmt);
        badImg.fill(Qt::white);
        QVERIFY(rotateLanczos(badImg, 15.0, QSize(8, 8), {4, 4}, {0, 0}).isNull());
    }

    QVERIFY(rotateLanczos(valid, inf, {8, 8}, {4, 4}, {0, 0}).isNull());
    QVERIFY(rotateLanczos(valid, -inf, {8, 8}, {4, 4}, {0, 0}).isNull());
    QVERIFY(rotateLanczos(valid, 10.0, {8, 8}, {4, nan}, {0, 0}).isNull());
    QVERIFY(rotateLanczos(valid, 10.0, {8, 8}, {4, 4}, {inf, 0}).isNull());
    QVERIFY(rotateLanczos(valid, 10.0, {8, 8}, {4, 4}, {nan, 0}).isNull());

    // Out-of-bounds and huge finite shifts must produce all-zero transparent pixels without signed int overflow UB.
    for (const auto fmt : {QImage::Format_ARGB32, QImage::Format_RGBA64}) {
        const QImage src = makeNoiseImage(12, 10, fmt, 0x6666u);
        for (const QPointF shift : {QPointF(10000.0, 10000.0), QPointF(1e15, 1e15), QPointF(-1e15, -1e15)}) {
            const QImage out = rotateLanczos(src, 25.0, QSize(8, 8), {6, 5}, shift);
            QCOMPARE(out.size(), QSize(8, 8));
            QCOMPARE(out.format(), fmt);
            for (int y = 0; y < out.height(); ++y) {
                if (fmt == QImage::Format_ARGB32) {
                    const auto* row = reinterpret_cast<const quint32*>(out.constScanLine(y));
                    for (int x = 0; x < out.width(); ++x) QCOMPARE(row[x], quint32(0));
                } else {
                    const auto* row = reinterpret_cast<const quint64*>(out.constScanLine(y));
                    for (int x = 0; x < out.width(); ++x) QCOMPARE(row[x], quint64(0));
                }
            }
        }
    }

    for (const auto fmt : {QImage::Format_ARGB32, QImage::Format_RGBA64}) {
        for (const QSize sz : {QSize(1, 1), QSize(1, 200), QSize(200, 1)}) {
            const QImage src = makeNoiseImage(sz.width(), sz.height(), fmt, 0x7777u);
            const QPointF center(sz.width() / 2.0, sz.height() / 2.0);
            for (const double deg : {0.0, 45.0, 360.0}) {
                const QImage out = rotateLanczos(src, deg, sz, center, {0, 0});
                QCOMPARE(out.size(), sz);
                QCOMPARE(out.format(), fmt);
            }
        }
    }
}

void ImgKernelTest::claheBoundaryAndNegativeMatrix() {
    using janus::imgkernel::claheLab;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    QImage ok(16, 16, QImage::Format_ARGB32);
    ok.fill(QColor(80, 120, 160, 180));

    QVERIFY(claheLab(ok, nan, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok, inf, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok, -inf, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok, -2.0, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok, 0.0, QSize(8, 8)).isNull());
    QVERIFY(claheLab(ok, 2.0, QSize(8, 0)).isNull());
    QVERIFY(claheLab(ok, 2.0, QSize(0, 8)).isNull());
    QVERIFY(claheLab(ok, 2.0, QSize(-1, -1)).isNull());

    for (const auto badFmt : {QImage::Format_ARGB32_Premultiplied, QImage::Format_RGBA64,
                              QImage::Format_Grayscale8}) {
        QImage badImg(16, 16, badFmt);
        badImg.fill(Qt::gray);
        QVERIFY(claheLab(badImg, 2.0, QSize(8, 8)).isNull());
    }

    for (const auto& [sz, tiles] : std::initializer_list<std::pair<QSize, QSize>>{
             {QSize(1, 1), QSize(8, 8)},
             {QSize(1, 256), QSize(4, 4)},
             {QSize(256, 1), QSize(4, 4)},
             {QSize(16, 16), QSize(1, 1)}}) {
        QImage src(sz, QImage::Format_ARGB32);
        for (int y = 0; y < sz.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(src.scanLine(y));
            for (int x = 0; x < sz.width(); ++x)
                row[x] = qRgba((x * 13 + y * 7) % 256, 90, 140, (x + y) % 200 + 20);
        }
        const QImage out = claheLab(src, 2.0, tiles);
        QCOMPARE(out.size(), sz);
        QCOMPARE(out.format(), QImage::Format_ARGB32);
        for (int y = 0; y < sz.height(); ++y)
            for (int x = 0; x < sz.width(); ++x)
                QCOMPARE(qAlpha(out.pixel(x, y)), qAlpha(src.pixel(x, y)));
    }
}

void ImgKernelTest::ssrBoundaryAndNegativeMatrix() {
    using janus::imgkernel::ssr;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    QImage ok(16, 16, QImage::Format_ARGB32);
    ok.fill(QColor(50, 100, 150, 175));

    QVERIFY(ssr(ok, -5.0).isNull());
    QVERIFY(ssr(ok, 0.0).isNull());
    QVERIFY(ssr(ok, inf).isNull());
    QVERIFY(ssr(ok, -inf).isNull());
    QVERIFY(ssr(ok, nan).isNull());

    for (const auto badFmt : {QImage::Format_ARGB32_Premultiplied, QImage::Format_RGB32,
                              QImage::Format_RGBA64, QImage::Format_Grayscale8}) {
        QImage badImg(16, 16, badFmt);
        badImg.fill(Qt::gray);
        QVERIFY(ssr(badImg, 5.0).isNull());
    }

    for (const QSize sz : {QSize(1, 1), QSize(1, 256), QSize(256, 1)}) {
        QImage src(sz, QImage::Format_ARGB32);
        for (int y = 0; y < sz.height(); ++y) {
            auto* row = reinterpret_cast<QRgb*>(src.scanLine(y));
            for (int x = 0; x < sz.width(); ++x)
                row[x] = qRgba((x * 5 + y * 3) % 200 + 20, 80, 130, 145);
        }
        for (const double sigma : {10.0, 1e12}) {
            const QImage out = ssr(src, sigma);
            QCOMPARE(out.size(), sz);
            QCOMPARE(out.format(), QImage::Format_ARGB32);
            for (int y = 0; y < sz.height(); ++y)
                for (int x = 0; x < sz.width(); ++x)
                    QCOMPARE(qAlpha(out.pixel(x, y)), 145);
        }
    }
}

void ImgKernelTest::claheAndRetinexMultiIsaParityAndUnalignedStride() {
    using janus::base::SimdIsa;
    using janus::base::ScopedSimdIsaOverride;
    using janus::base::isSimdIsaSupported;
    using janus::imgkernel::claheLab;
    using janus::imgkernel::ssr;

    // FM-10: Odd dimensions (131x97) + custom padded bytesPerLine (+28 bytes)
    // verified across every supported SIMD ISA tier on the host CPU.
    constexpr int w = 131;
    constexpr int h = 97;
    constexpr int customBpl = w * 4 + 28;
    std::vector<uchar> rawBuf(size_t(customBpl) * h, 0xCCu);
    QImage paddedSrc(rawBuf.data(), w, h, customBpl, QImage::Format_ARGB32);
    quint32 rng = 0x13572468u;
    for (int y = 0; y < h; ++y) {
        auto* row = reinterpret_cast<QRgb*>(paddedSrc.scanLine(y));
        for (int x = 0; x < w; ++x) {
            rng = rng * 1664525u + 1013904223u;
            const int r = int((rng >> 16) & 0xFFu);
            const int g = int((rng >> 8) & 0xFFu);
            const int b = int(rng & 0xFFu);
            const int a = int(((x * 17 + y * 31) % 240) + 15);
            row[x] = qRgba(r, g, b, a);
        }
    }

    QImage claheScalar;
    QImage ssrScalar;
    {
        ScopedSimdIsaOverride forceScalar(SimdIsa::Scalar);
        claheScalar = claheLab(paddedSrc, 2.5, QSize(7, 5));
        ssrScalar   = ssr(paddedSrc, 11.0);
    }
    QCOMPARE(claheScalar.size(), QSize(w, h));
    QCOMPARE(ssrScalar.size(), QSize(w, h));

    auto verifyCloseToScalar = [&](const QImage& cand, const QImage& ref, const char* tag) {
        QCOMPARE(cand.size(), ref.size());
        QCOMPARE(cand.format(), ref.format());
        int maxDiff = 0;
        for (int y = 0; y < h; ++y) {
            const auto* cr = reinterpret_cast<const QRgb*>(cand.constScanLine(y));
            const auto* rr = reinterpret_cast<const QRgb*>(ref.constScanLine(y));
            const auto* sr = reinterpret_cast<const QRgb*>(paddedSrc.constScanLine(y));
            for (int x = 0; x < w; ++x) {
                QCOMPARE(qAlpha(cr[x]), qAlpha(sr[x]));
                maxDiff = std::max(maxDiff, std::abs(qRed(cr[x]) - qRed(rr[x])));
                maxDiff = std::max(maxDiff, std::abs(qGreen(cr[x]) - qGreen(rr[x])));
                maxDiff = std::max(maxDiff, std::abs(qBlue(cr[x]) - qBlue(rr[x])));
            }
        }
        QVERIFY2(maxDiff <= 1, qPrintable(QStringLiteral("%1 maxDiff=%2").arg(QLatin1String(tag)).arg(maxDiff)));
    };

    for (const SimdIsa tier : {SimdIsa::Sse42, SimdIsa::Avx2Fma, SimdIsa::Neon}) {
        if (!isSimdIsaSupported(tier)) continue;
        ScopedSimdIsaOverride guard(tier);
        const QImage claheSimd = claheLab(paddedSrc, 2.5, QSize(7, 5));
        const QImage ssrSimd   = ssr(paddedSrc, 11.0);
        verifyCloseToScalar(claheSimd, claheScalar, janus::base::simdIsaName(tier));
        verifyCloseToScalar(ssrSimd, ssrScalar, janus::base::simdIsaName(tier));
    }
}

void ImgKernelTest::kmeansBoundaryAndNegativeMatrix() {
    using janus::imgkernel::kmeansPP;
    const float nanF = std::numeric_limits<float>::quiet_NaN();
    const float infF = std::numeric_limits<float>::infinity();
    const double nanD = std::numeric_limits<double>::quiet_NaN();

    std::vector<QVector3D> basePts{{1.0f, 2.0f, 3.0f}, {10.0f, 20.0f, 30.0f}, {40.0f, 50.0f, 60.0f}};
    QVERIFY(kmeansPP({}, 2, 10, 1.0, 1, 1u).centers.isEmpty());
    QVERIFY(kmeansPP({basePts.data(), basePts.size()}, -1, 10, 1.0, 1, 1u).centers.isEmpty());
    QVERIFY(kmeansPP({basePts.data(), basePts.size()}, -10, 10, 1.0, 1, 1u).centers.isEmpty());

    // iters <= 0, restarts <= 0 clamp to 1; eps <= 0 / NaN terminate cleanly.
    for (const int iters : {0, -3}) {
        for (const int restarts : {0, -2}) {
            for (const double eps : {0.0, -1.0, nanD}) {
                const auto res = kmeansPP({basePts.data(), basePts.size()}, 2, iters, eps, restarts, 7u);
                QCOMPARE(res.centers.size(), 2);
                QCOMPARE(res.counts.size(), 2);
                QCOMPARE(res.counts[0] + res.counts[1], 3);
            }
        }
    }

    // seed == 0 is deterministic via fallback seed.
    const auto s0a = kmeansPP({basePts.data(), basePts.size()}, 2, 10, 1.0, 3, 0u);
    const auto s0b = kmeansPP({basePts.data(), basePts.size()}, 2, 10, 1.0, 3, 0u);
    QCOMPARE(s0a.centers, s0b.centers);
    QCOMPARE(s0a.counts, s0b.counts);

    // N = 1 point (k = 1 and k = 5 clamped to 1).
    std::vector<QVector3D> single{{12.0f, 34.0f, 56.0f}};
    for (const int k : {1, 5}) {
        const auto res = kmeansPP({single.data(), single.size()}, k, 10, 1.0, 2, 42u);
        QCOMPARE(res.centers.size(), 1);
        QCOMPARE(res.counts.size(), 1);
        QCOMPARE(res.counts[0], 1);
        QCOMPARE(res.centers[0], single[0]);
    }

    // N = 10 identical points with k = 3 (unbalanceable empty cluster remains finite and conservative).
    std::vector<QVector3D> identical(10, QVector3D(42.0f, 42.0f, 42.0f));
    const auto idRes = kmeansPP({identical.data(), identical.size()}, 3, 10, 1.0, 2, 9u);
    QCOMPARE(idRes.centers.size(), 3);
    int total = 0;
    for (int i = 0; i < 3; ++i) {
        total += idRes.counts[i];
        QVERIFY(qIsFinite(idRes.centers[i].x()) && qIsFinite(idRes.centers[i].y()) &&
                qIsFinite(idRes.centers[i].z()));
    }
    QCOMPARE(total, 10);

    // Non-finite point coordinates must not hang or crash.
    std::vector<QVector3D> nonFinite{
        {nanF, 0.0f, 0.0f},
        {0.0f, infF, 0.0f},
        {1.0f, 2.0f, 3.0f},
        {4.0f, 5.0f, 6.0f}};
    const auto nfRes = kmeansPP({nonFinite.data(), nonFinite.size()}, 2, 5, 1.0, 1, 11u);
    QCOMPARE(nfRes.centers.size(), 2);
    QCOMPARE(nfRes.counts.size(), 2);
    QCOMPARE(nfRes.counts[0] + nfRes.counts[1], 4);
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(ImgKernel, ImgKernelTest)
#include "ImgKernelTest.moc"
