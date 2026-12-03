// P12 ResizeEngine：目标尺寸精确、最近邻 2x 放大块状像素级断言、
// 平滑核与最近邻产生不同边缘、降采样、百分比换算、非法输入失败安全。

#include "ResizeEngine.h"

#include <QtTest>

using resize_engine::Algorithm;

namespace {

// 2x2 棋盘：黑白分明，放大后按算法可区分。
QImage makeChecker() {
    QImage img(2, 2, QImage::Format_ARGB32);
    img.setPixelColor(0, 0, QColor(255, 255, 255));
    img.setPixelColor(1, 0, QColor(0, 0, 0));
    img.setPixelColor(0, 1, QColor(0, 0, 0));
    img.setPixelColor(1, 1, QColor(255, 255, 255));
    return img;
}

}  // namespace

class ResizeEngineTest : public QObject {
    Q_OBJECT
private slots:
    void nearestUpscaleKeepsHardBlocks();
    void smoothKernelsBlendEdges();
    void downscaleHitsExactTarget();
    void scaledSizePercentMath();
    void invalidInputsFailSafely();
    void transparentEdgesDontBleedHiddenColor();

// ---- 16i:高位深路径(OpenCV CV_16UC4 / Qt scaled 均保位深)----

void deepResizeStaysSixteenBitAndInterpolatesDeeply() {
    // 输入用 16-bit 渐变(值本身非 257 倍数):任何插值核的输出都在
    // 16-bit 域取中间值,断言不依赖采样点与色块边界的对齐关系
    //(双色块方案在整数比例下采样点恰落块内,过渡带为零——两版扑空的教训)。
    QImage img(32, 32, QImage::Format_RGBA64);
    for (int y = 0; y < 32; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
        for (int x = 0; x < 32; ++x) {
            const quint16 v = quint16(20000 + x * 300);   // 渐变,全部非 257 倍数
            row[x] = qRgba64(v, v, v, 65535);
        }
    }
    const QImage out = resize_engine::resize(img, QSize(20, 20),
                                             resize_engine::Algorithm::Bilinear);
    QVERIFY(!out.isNull());
    QCOMPARE(out.format(), QImage::Format_RGBA64);
    // 输出保持 16-bit 域取值(存在非 257 倍数)且随 x 单调递增;
    // 插值证据(16i Codex 复核):输入集合是 {20000+300k},输出出现
    // (v-20000)%300≠0 的新值 = 相邻输入被真实混合,而非样点直取。
    bool sawDeep = false, sawInterpolated = false;
    const auto* row = reinterpret_cast<const QRgba64*>(out.constScanLine(10));
    for (int x = 1; x < 20; ++x) {
        QVERIFY(row[x].red() >= row[x - 1].red());
        if (row[x].red() % 257 != 0) sawDeep = true;
        if (row[x].red() >= 20000 && (row[x].red() - 20000) % 300 != 0)
            sawInterpolated = true;
    }
    QVERIFY(sawDeep);
    QVERIFY(sawInterpolated);
}
};

void ResizeEngineTest::nearestUpscaleKeepsHardBlocks() {
    const QImage out = resize_engine::resize(makeChecker(), QSize(4, 4), Algorithm::Nearest);
    QCOMPARE(out.size(), QSize(4, 4));
    // 最近邻 2x：每个源像素变 2x2 纯色块，无中间灰。
    QCOMPARE(out.pixelColor(0, 0), QColor(255, 255, 255));
    QCOMPARE(out.pixelColor(1, 1), QColor(255, 255, 255));
    QCOMPARE(out.pixelColor(2, 0), QColor(0, 0, 0));
    QCOMPARE(out.pixelColor(3, 1), QColor(0, 0, 0));
    QCOMPARE(out.pixelColor(0, 2), QColor(0, 0, 0));
    QCOMPARE(out.pixelColor(2, 2), QColor(255, 255, 255));
}

void ResizeEngineTest::smoothKernelsBlendEdges() {
    // 双线性/双三次/Lanczos 放大棋盘必然产生中间色（与最近邻可区分）。
    const QImage nearest = resize_engine::resize(makeChecker(), QSize(8, 8), Algorithm::Nearest);
    for (Algorithm algo : {Algorithm::Bilinear, Algorithm::Bicubic, Algorithm::Lanczos}) {
        const QImage out = resize_engine::resize(makeChecker(), QSize(8, 8), algo);
        QCOMPARE(out.size(), QSize(8, 8));
        QVERIFY2(out != nearest, "平滑核输出不应与最近邻完全一致");
        bool hasMidTone = false;
        for (int y = 0; y < out.height() && !hasMidTone; ++y) {
            for (int x = 0; x < out.width(); ++x) {
                const int v = qGray(out.pixel(x, y));
                if (v > 32 && v < 224) { hasMidTone = true; break; }
            }
        }
        QVERIFY2(hasMidTone, "平滑核应在黑白边界产生中间色");
    }
}

void ResizeEngineTest::downscaleHitsExactTarget() {
    QImage src(64, 48, QImage::Format_RGB32);
    src.fill(QColor(50, 100, 150));
    for (Algorithm algo : {Algorithm::Nearest, Algorithm::Bilinear,
                           Algorithm::Bicubic, Algorithm::Lanczos}) {
        const QImage out = resize_engine::resize(src, QSize(20, 15), algo);
        QCOMPARE(out.size(), QSize(20, 15));
        QCOMPARE(out.pixelColor(10, 7), QColor(50, 100, 150));   // 纯色不变
    }
}

void ResizeEngineTest::scaledSizePercentMath() {
    QCOMPARE(resize_engine::scaledSize(QSize(64, 48), 50.0),  QSize(32, 24));
    QCOMPARE(resize_engine::scaledSize(QSize(64, 48), 200.0), QSize(128, 96));
    QCOMPARE(resize_engine::scaledSize(QSize(3, 3), 33.0),    QSize(1, 1));
    QCOMPARE(resize_engine::scaledSize(QSize(2, 2), 1.0),     QSize(1, 1));   // 钳制 ≥1
    QVERIFY(!resize_engine::scaledSize(QSize(64, 48), 0.0).isValid());
    QVERIFY(!resize_engine::scaledSize(QSize(64, 48), -10.0).isValid());
}

void ResizeEngineTest::invalidInputsFailSafely() {
    QVERIFY(resize_engine::resize(QImage(), QSize(10, 10), Algorithm::Bilinear).isNull());
    QImage src(8, 8, QImage::Format_RGB32);
    src.fill(Qt::white);
    QVERIFY(resize_engine::resize(src, QSize(0, 10), Algorithm::Bilinear).isNull());
    QVERIFY(resize_engine::resize(src, QSize(10, -1), Algorithm::Bilinear).isNull());
}

// 回归（Codex review P2）：直通 alpha 插值会把全透明像素的隐藏 RGB 晕染进
// 可见边缘。左半全透明但隐藏色为纯红，右半不透明白——缩放后任何可见像素
// 都不得发红（须预乘 alpha 再插值）。
void ResizeEngineTest::transparentEdgesDontBleedHiddenColor() {
    QImage src(4, 4, QImage::Format_ARGB32);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x)
            src.setPixel(x, y, x < 2 ? qRgba(255, 0, 0, 0) : qRgba(255, 255, 255, 255));
    }
    for (Algorithm algo : {Algorithm::Bilinear, Algorithm::Bicubic, Algorithm::Lanczos}) {
        const QImage out = resize_engine::resize(src, QSize(8, 8), algo);
        QCOMPARE(out.size(), QSize(8, 8));
        for (int y = 0; y < out.height(); ++y) {
            for (int x = 0; x < out.width(); ++x) {
                const QColor c = out.pixelColor(x, y);
                if (c.alpha() == 0) continue;   // 不可见像素任意
                QVERIFY2(c.red() - qMax(c.green(), c.blue()) < 32,
                         qPrintable(QStringLiteral("算法 %1 在 (%2,%3) 晕染出隐藏红色: %4")
                                        .arg(int(algo)).arg(x).arg(y).arg(c.name())));
            }
        }
    }
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(ResizeEngine, ResizeEngineTest)
#include "ResizeEngineTest.moc"
