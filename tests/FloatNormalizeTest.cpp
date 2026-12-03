// R1/T6.2:FloatNormalize 纯函数件——float 科研值域归一(G 批次 foldTo8U
// 语义迁移 + 二审通道语义修正:统计仅颜色样本,alpha 不参与)。
// 两遍式:Accumulator 累计(TIFF strip/tile 逐块 / WIC RGBA 整幅)→
// paramsFor 定映射 → mapColor/mapAlpha 逐样本。
#include "FloatNormalize.h"

#include <QtTest>

#include <cmath>
#include <limits>

using namespace janus::core::floatnorm;

namespace {
constexpr float kNan  = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf  = std::numeric_limits<float>::infinity();
}  // namespace

class FloatNormalizeTest : public QObject {
    Q_OBJECT

private slots:
    void anyRangeStretch();
    void unitRangeAbsolute();
    void nonFiniteClampToEndpoints();
    void allNonFiniteIsBlack();
    void constantImage();
    void alphaDoesNotPolluteStats();
    void alphaMapsIndependently();
};

void FloatNormalizeTest::anyRangeStretch() {
    // 任意值域(科研数据):有限 min/max 拉伸。
    const float samples[] = {-50.0f, 575.0f, 1200.0f};
    Accumulator acc;
    acc.addSamples(samples, 3);
    const NormParams p = paramsFor(acc);
    QCOMPARE(mapColor(-50.0f, p), quint8(0));
    QCOMPARE(mapColor(1200.0f, p), quint8(255));
    QVERIFY(qAbs(int(mapColor(575.0f, p)) - 127) <= 1);   // 线性中点 ±1
}

void FloatNormalizeTest::unitRangeAbsolute() {
    // [0,1] 值域:绝对亮度映射(×255),不做 min/max 拉伸——
    // {0.2, 0.8} 若被拉伸会成 {0, 255},绝对映射应是 {51, 204}。
    const float samples[] = {0.2f, 0.8f};
    Accumulator acc;
    acc.addSamples(samples, 2);
    const NormParams p = paramsFor(acc);
    QVERIFY(qAbs(int(mapColor(0.2f, p)) - 51) <= 1);
    QVERIFY(qAbs(int(mapColor(0.8f, p)) - 204) <= 1);
}

void FloatNormalizeTest::nonFiniteClampToEndpoints() {
    // NaN/−Inf → 有限 min 的映射值;+Inf → 有限 max 的映射值(G 批次:
    // 不可依赖转换器对非有限值的饱和方向,显式夹端点)。
    const float samples[] = {kNan, kInf, -kInf, 10.0f, 20.0f};
    Accumulator acc;
    acc.addSamples(samples, 5);
    const NormParams p = paramsFor(acc);
    QCOMPARE(mapColor(10.0f, p), quint8(0));
    QCOMPARE(mapColor(20.0f, p), quint8(255));
    QCOMPARE(mapColor(kNan, p), quint8(0));
    QCOMPARE(mapColor(-kInf, p), quint8(0));
    QCOMPARE(mapColor(kInf, p), quint8(255));
}

void FloatNormalizeTest::allNonFiniteIsBlack() {
    const float samples[] = {kNan, kInf, -kInf};
    Accumulator acc;
    acc.addSamples(samples, 3);
    const NormParams p = paramsFor(acc);
    QCOMPARE(mapColor(kNan, p), quint8(0));
    QCOMPARE(mapColor(kInf, p), quint8(0));
    QCOMPARE(mapColor(1.0f, p), quint8(0));
}

void FloatNormalizeTest::constantImage() {
    // 常数图:正值置白、非正置黑。
    {
        const float samples[] = {5.0f, 5.0f};
        Accumulator acc;
        acc.addSamples(samples, 2);
        QCOMPARE(mapColor(5.0f, paramsFor(acc)), quint8(255));
    }
    {
        const float samples[] = {0.0f, 0.0f};
        Accumulator acc;
        acc.addSamples(samples, 2);
        QCOMPARE(mapColor(0.0f, paramsFor(acc)), quint8(0));
    }
    {
        const float samples[] = {-3.0f, -3.0f};
        Accumulator acc;
        acc.addSamples(samples, 2);
        QCOMPARE(mapColor(-3.0f, paramsFor(acc)), quint8(0));
    }
}

void FloatNormalizeTest::alphaDoesNotPolluteStats() {
    // 二审专项:RGB 值域 1000..2000 + alpha 全 1。若 alpha 进统计,
    // min=1,RGB=1000 会映到 ~127;正确语义:RGB=1000 → 0。
    // RGBA 交错(WIC 128bppRGBAFloat 布局):
    const float rgba[] = {1000.0f, 1500.0f, 2000.0f, 1.0f,
                          2000.0f, 1000.0f, 1500.0f, 1.0f};
    Accumulator acc;
    acc.addRgbaPixels(rgba, 2);
    const NormParams p = paramsFor(acc);
    QCOMPARE(mapColor(1000.0f, p), quint8(0));
    QCOMPARE(mapColor(2000.0f, p), quint8(255));

    // TIFF spp=4 交错布局(前 3 样本为颜色):同语义。
    Accumulator acc2;
    acc2.addStridedPixels(rgba, 2, 4, 3);
    const NormParams p2 = paramsFor(acc2);
    QCOMPARE(mapColor(1000.0f, p2), quint8(0));
    QCOMPARE(mapColor(2000.0f, p2), quint8(255));
}

void FloatNormalizeTest::alphaMapsIndependently() {
    // alpha 单独 [0,1] clamp ×255;非有限 → 255(保守不透明)。
    QCOMPARE(mapAlpha(0.0f), quint8(0));
    QCOMPARE(mapAlpha(1.0f), quint8(255));
    QVERIFY(qAbs(int(mapAlpha(0.5f)) - 128) <= 1);
    QCOMPARE(mapAlpha(2.0f), quint8(255));
    QCOMPARE(mapAlpha(-1.0f), quint8(0));
    QCOMPARE(mapAlpha(kNan), quint8(255));
    QCOMPARE(mapAlpha(kInf), quint8(255));
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(FloatNormalize, FloatNormalizeTest)
#include "FloatNormalizeTest.moc"
