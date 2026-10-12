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
QTEST_GUILESS_MAIN(UpscaleEngineTest)
#include "UpscaleEngineTest.moc"
