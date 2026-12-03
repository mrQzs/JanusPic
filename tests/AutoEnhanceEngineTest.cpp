// P14 AutoEnhanceEngine：灰世界白平衡中和色偏、灰图不变、策略恒可用、
// Retinex/CLAHE(T11:imgkernel 自研,2 处 OpenCV QSKIP 已摘除转硬断言)
// 输出有效且改变非均匀图、alpha 保持(含 CLAHE/Retinex——设计门二审中2
// 补的保留契约)、失败安全。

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

// 左带全透明(隐藏红)+ 中带半透明 + 右带不透明的渐变:alpha 保留契约
// fixture(设计门二审中2:CLAHE/Retinex 的回贴此前无契约,最易破)。
QImage alphaBands(int w = 48, int h = 16) {
    QImage img(w, h, QImage::Format_ARGB32);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int v = 60 + x * 3;
            if (x < w / 3)
                img.setPixelColor(x, y, QColor(255, 0, 0, 0));       // 隐藏红
            else if (x < 2 * w / 3)
                img.setPixelColor(x, y, QColor(v, v, v, 128));
            else
                img.setPixelColor(x, y, QColor(v, v, v, 255));
        }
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
    void allStrategiesAvailableAndProduceOutput();
    void claheTransformsLowContrast();
    void retinexProducesValidOutput();
    void claheRetinexPreserveAlphaPlane();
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

void AutoEnhanceEngineTest::allStrategiesAvailableAndProduceOutput() {
    // T11:三策略全配置恒可用(原「可用性与输出一致」门禁收紧为硬断言)。
    for (Strategy s : {Strategy::GrayWorld, Strategy::Retinex, Strategy::Clahe}) {
        QVERIFY(strategyAvailable(s));
        QVERIFY(!enhance(grayGradient(), s).isNull());
    }
}

void AutoEnhanceEngineTest::claheTransformsLowContrast() {
    // T11:imgkernel 自研核全配置可用,QSKIP 摘除转硬断言(设计 G3)。
    const QImage src = grayGradient(64, 16, 110, 140);   // 低对比窄带
    const QImage out = enhance(src, Strategy::Clahe);
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), src.size());
    QVERIFY2(out != src, "CLAHE 应改变低对比图");
}

void AutoEnhanceEngineTest::retinexProducesValidOutput() {
    const QImage src = grayGradient();
    const QImage out = enhance(src, Strategy::Retinex);
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), src.size());
    QVERIFY2(out != src, "Retinex 应改变输入");
}

void AutoEnhanceEngineTest::claheRetinexPreserveAlphaPlane() {
    // alpha 平面逐位保留:半透明带 128 不变、全透明带仍 0(隐藏红不可见)、
    // 不透明带 255 不变。隐藏 RGB 参与统计是新旧一致的既有语义,不断言。
    const QImage src = alphaBands();
    for (Strategy s : {Strategy::Clahe, Strategy::Retinex}) {
        const QImage out = enhance(src, s);
        QVERIFY(!out.isNull());
        QCOMPARE(out.size(), src.size());
        for (int y = 0; y < out.height(); ++y)
            for (int x = 0; x < out.width(); ++x)
                QCOMPARE(out.pixelColor(x, y).alpha(),
                         src.pixelColor(x, y).alpha());
    }
}

void AutoEnhanceEngineTest::nullInputFailsSafely() {
    QVERIFY(enhance(QImage(), Strategy::GrayWorld).isNull());
    QVERIFY(enhance(QImage(), Strategy::Clahe).isNull());
    QVERIFY(enhance(QImage(), Strategy::Retinex).isNull());   // 片6+7 复核低4
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(AutoEnhanceEngine, AutoEnhanceEngineTest)
#include "AutoEnhanceEngineTest.moc"
