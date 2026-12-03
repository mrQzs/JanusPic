#include "UpscaleEngine.h"
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <future>

class UpscaleEngineTest : public QObject {
    Q_OBJECT
private slots:
    void plansOriginalDimensionsAndPrecision() {
        QImage source(320, 180, QImage::Format_ARGB32);
        source.fill(Qt::black);
        auto two = upscale::plan(source, {2});
        auto four = upscale::plan(source, {4});
        QVERIFY(two.allowed());
        QVERIFY(four.allowed());
        QCOMPARE(two.outputSize, QSize(640, 360));
        QCOMPARE(four.outputSize, QSize(1280, 720));
        QVERIFY(four.estimatedHostBytes > two.estimatedHostBytes);
        const auto deep = upscale::plan(source.convertToFormat(QImage::Format_RGBA64), {4});
        QVERIFY(deep.allowed());
        QVERIFY(deep.estimatedHostBytes > four.estimatedHostBytes);
        QVERIFY(!upscale::plan({}, {2}).allowed());
        QVERIFY(!upscale::plan(source, {3}).allowed());
    }
    void refusesOutputThatExceedsBudgetBeforeInference() {
        // A perfectly ordinary source can become too large at 4x. The caller
        // gets a useful refusal before model installation or output allocation.
        QImage source(1600, 1600, QImage::Format_ARGB32);
        const auto four = upscale::plan(source, {4});
        QVERIFY(!four.allowed());
        QVERIFY(!four.error.isEmpty());
        QVERIFY(upscale::plan(source, {2}).allowed());
        QImage narrow(8193, 1, QImage::Format_ARGB32);
        QVERIFY(!upscale::plan(narrow, {4}).allowed());
        QVERIFY(upscale::plan(narrow, {2}).allowed());
    }
    // B7-T2 处理前检查的两条出路用的是和 plan() 同一套上限:算出来的尺寸刚好能过。
    void fitsDownscaleAndRegionToTheSameBudget() {
        QImage source(1600, 1600, QImage::Format_ARGB32);
        QVERIFY(!upscale::plan(source, {4}).allowed());
        const QSize down = upscale::fitSourceSize(source, 4);
        QCOMPARE(down, QSize(1448, 1448));   // 5792² ≤ 32 Mi < 5796²
        QVERIFY(upscale::plan(source.scaled(down), {4}).allowed());
        QVERIFY(!upscale::plan(source.scaled(down + QSize(1, 1)), {4}).allowed());
        QCOMPARE(upscale::maxRegionSize(source, 4), QSize(1448, 1448));

        const QRect small(0, 0, 1600, 800);
        QCOMPARE(upscale::fitRegion(source, small, 4), small);   // 本来就放得下:不动
        const QRect fitted = upscale::fitRegion(source, source.rect(), 4);
        QCOMPARE(fitted.size(), QSize(1448, 1448));
        QVERIFY(source.rect().contains(fitted));
        QVERIFY(qAbs(fitted.center().x() - source.rect().center().x()) <= 1);
        QVERIFY(upscale::fitRegion(source, QRect(5000, 5000, 10, 10), 4).isEmpty());   // 框在图外

        QImage wide(6000, 600, QImage::Format_ARGB32);
        const QSize wideDown = upscale::fitSourceSize(wide, 4);
        QVERIFY(qAbs(wideDown.width() / double(wideDown.height()) - 10.0) < 0.05);   // 保持比例
    }
    void cancellationNeverProducesAnImage() {
        QImage source(13, 7, QImage::Format_RGBA64);
        source.fill(QColor(53, 117, 199, 80));
        const QImage before = source;
        std::atomic_bool cancel{true};
        const auto result = upscale::apply(source, {2}, &cancel);
        QVERIFY(result.cancelled);
        QVERIFY(result.image.isNull());
        QCOMPARE(source, before);
    }
    void missingModelFailsWithoutReplacingSource() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());
        const auto previous = qgetenv("JANUS_AI_MODEL_ROOT");
        const bool wasSet = qEnvironmentVariableIsSet("JANUS_AI_MODEL_ROOT");
        qputenv("JANUS_AI_MODEL_ROOT", temporary.path().toUtf8());
        auto restore = qScopeGuard([&] {
            if (wasSet) qputenv("JANUS_AI_MODEL_ROOT", previous);
            else qunsetenv("JANUS_AI_MODEL_ROOT");
        });
        QVERIFY(!upscale::status().available);
        QImage source(19, 11, QImage::Format_ARGB32);
        source.fill(QColor(60, 120, 190, 89));
        const QImage before = source;
        auto future = std::async(std::launch::async, [&] { return upscale::apply(source, {4}); });
        const auto result = future.get();
        QVERIFY(!result.error.isEmpty());
        QVERIFY(result.image.isNull());
        QVERIFY(!result.cancelled);
        QCOMPARE(source, before);
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(UpscaleEngine, UpscaleEngineTest)
#include "UpscaleEngineTest.moc"
