// T11 片0:imgkernel 库骨架契约——Kernel 枚举面、支撑半径、Nearest 坐标口径。
// 半径是分离重采样窗口的唯一真值(片1/2 的 tap 数=2*radius),先契约锁定防
// 实现片各写各的常量漂移;Nearest 口径按设计门一审高①钉死为 cv INTER_NEAREST
// 的 floor 映射(非 half-pixel round),含非整数比例序列(二审低4 长期锁)。
// T11 片1:resample() 机制片——Nearest 图像级 floor 映射(8U/16U 位级)、
// Bilinear 分离两趟(8U 11-bit 定点末 tap 补差保 DC=1、16U float)、手算行
// 精确断言、边缘复制无过冲、16U 域插值证据、大比缩小(环缓冲滑动)。

#include "janus/imgkernel/Resample.h"

#include <QtTest>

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

QTEST_MAIN(ImgKernelTest)
#include "ImgKernelTest.moc"
