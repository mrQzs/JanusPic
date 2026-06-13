// P14 AutoEnhanceEngine：灰世界白平衡中和色偏、灰图不变、策略可用性门禁、
// Retinex/CLAHE（OpenCV）输出有效且改变非均匀图、alpha 保持、失败安全。

#include "AutoEnhanceEngine.h"

#include <QtTest>

using auto_enhance::enhance;
using auto_enhance::Strategy;
using auto_enhance::strategyAvailable;

namespace {

QImage solid(int r, int g, int b, int w = 16, int h = 16) {
    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(QColor(r, g, b));
    return img;
}

QImage grayGradient(int w = 64, int h = 16, int lo = 110, int hi = 140) {
    QImage img(w, h, QImage::Format_ARGB32);
    for (int x = 0; x < w; ++x) {
        const int v = lo + (hi - lo) * x / (w - 1);
        for (int y = 0; y < h; ++y) img.setPixelColor(x, y, QColor(v, v, v));
    }
    return img;
}

}  // namespace

class AutoEnhanceEngineTest : public QObject {
    Q_OBJECT
private slots:
    void grayWorldAlwaysAvailable();
    void grayWorldNeutralizesWarmCast();
    void grayWorldLeavesNeutralImageStable();
    void grayWorldPreservesAlpha();
    void retinexClaheGatedOnOpenCv();
    void claheTransformsLowContrast();
    void retinexProducesValidOutput();
    void nullInputFailsSafely();
};

void AutoEnhanceEngineTest::grayWorldAlwaysAvailable() {
    QVERIFY(strategyAvailable(Strategy::GrayWorld));
}

void AutoEnhanceEngineTest::grayWorldNeutralizesWarmCast() {
    // 纯色暖偏 (180,120,60)：灰世界把三通道拉到共同灰 (180+120+60)/3=120。
    const QImage out = enhance(solid(180, 120, 60), Strategy::GrayWorld);
    QVERIFY(!out.isNull());
    const QColor c = out.pixelColor(8, 8);
    QVERIFY2(qAbs(c.red() - 120)   <= 2, "R 通道未中和到灰");
    QVERIFY2(qAbs(c.green() - 120) <= 2, "G 通道未中和到灰");
    QVERIFY2(qAbs(c.blue() - 120)  <= 2, "B 通道未中和到灰");
}

void AutoEnhanceEngineTest::grayWorldLeavesNeutralImageStable() {
    // 已中性的灰图三通道均值相等，灰世界缩放因子≈1，基本不变。
    const QImage out = enhance(solid(100, 100, 100), Strategy::GrayWorld);
    const QColor c = out.pixelColor(8, 8);
    QVERIFY(qAbs(c.red() - 100) <= 1);
    QVERIFY(qAbs(c.green() - 100) <= 1);
    QVERIFY(qAbs(c.blue() - 100) <= 1);
}

void AutoEnhanceEngineTest::grayWorldPreservesAlpha() {
    QImage img = solid(180, 120, 60);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            QColor c = img.pixelColor(x, y);
            c.setAlpha(123);
            img.setPixelColor(x, y, c);
        }
    QCOMPARE(enhance(img, Strategy::GrayWorld).pixelColor(0, 0).alpha(), 123);
}

void AutoEnhanceEngineTest::retinexClaheGatedOnOpenCv() {
    // 可用性必须与实际输出能力一致：可用则输出非空，不可用则空图。
    for (Strategy s : {Strategy::Retinex, Strategy::Clahe}) {
        const QImage out = enhance(grayGradient(), s);
        QCOMPARE(strategyAvailable(s), !out.isNull());
    }
}

void AutoEnhanceEngineTest::claheTransformsLowContrast() {
    if (!strategyAvailable(Strategy::Clahe))
        QSKIP("本构建无 OpenCV，跳过 CLAHE");
    const QImage src = grayGradient(64, 16, 110, 140);   // 低对比窄带
    const QImage out = enhance(src, Strategy::Clahe);
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), src.size());
    QVERIFY2(out != src, "CLAHE 应改变低对比图");
}

void AutoEnhanceEngineTest::retinexProducesValidOutput() {
    if (!strategyAvailable(Strategy::Retinex))
        QSKIP("本构建无 OpenCV，跳过 Retinex");
    const QImage src = grayGradient();
    const QImage out = enhance(src, Strategy::Retinex);
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), src.size());
    QVERIFY2(out != src, "Retinex 应改变输入");
}

void AutoEnhanceEngineTest::nullInputFailsSafely() {
    QVERIFY(enhance(QImage(), Strategy::GrayWorld).isNull());
    QVERIFY(enhance(QImage(), Strategy::Clahe).isNull());
}

QTEST_MAIN(AutoEnhanceEngineTest)
#include "AutoEnhanceEngineTest.moc"
