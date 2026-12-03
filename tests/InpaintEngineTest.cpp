#include "InpaintEngine.h"
#include <QtTest>
#include <QColorSpace>

class InpaintEngineTest : public QObject {
    Q_OBJECT
private slots:
    void rejectsInvalidAndContextlessMasks() {
        QImage image(20, 13, QImage::Format_ARGB32); image.fill(Qt::blue);
        QImage mask(image.size(), QImage::Format_Grayscale8); mask.fill(0);
        QVERIFY(!inpaint::plan(image, mask).allowed());
        mask.fill(255); QVERIFY(!inpaint::plan(image, mask).allowed());
        QVERIFY(!inpaint::plan(image, image).allowed());
        QVERIFY(!inpaint::plan({}, mask).allowed());
        mask.fill(0); mask.scanLine(0)[0] = 255;
        const auto plan = inpaint::plan(image, mask);
        QVERIFY(plan.allowed()); QCOMPARE(plan.workRect, image.rect());
        QCOMPARE(plan.scaledSize, image.size());
        QImage tooWide(32769, 1, QImage::Format_ARGB32);
        QVERIFY(!inpaint::plan(tooWide, {}).allowed());
    }
    void preservesThinMaskWhenShrinkingAndReflectsSmallRegions() {
        QImage image(1536, 256, QImage::Format_RGBA64); image.fill(QColor(40, 80, 160, 41));
        QImage mask(image.size(), QImage::Format_Grayscale8); mask.fill(0);
        for (int x = 10; x < 1510; ++x) mask.scanLine(127)[x] = 1;
        auto input = inpaint::detail::prepare(image, mask);
        QVERIFY(input.plan.allowed());
        QCOMPARE(input.image.size(), QSize(512, 512));
        QCOMPARE(input.image.format(), QImage::Format_RGBA64);
        QCOMPARE(input.plan.scaledSize.width(), 512);
        bool painted = false, known = false;
        for (int y = 0; y < 512; ++y) for (int x = 0; x < 512; ++x) {
            const int value = input.mask.constScanLine(y)[x];
            QVERIFY(value == 0 || value == 255);
            painted |= value == 255; known |= value == 0;
            QCOMPARE(reinterpret_cast<const QRgba64*>(input.image.constScanLine(y))[x].alpha(), quint16(65535));
        }
        QVERIFY(painted && known);
        QImage tiny(3, 1, QImage::Format_ARGB32); tiny.fill(Qt::black);
        tiny.setPixel(0, 0, qRgba(20, 40, 60, 0)); tiny.setPixel(2, 0, qRgb(80, 90, 100));
        QImage tinyMask(3, 1, QImage::Format_Grayscale8); tinyMask.fill(0); tinyMask.scanLine(0)[1] = 255;
        input = inpaint::detail::prepare(tiny, tinyMask);
        QVERIFY(input.plan.allowed());
        QCOMPARE(input.image.pixel(0, 0), qRgb(20, 40, 60));
        QCOMPARE(input.image.pixel(5, 511), input.image.pixel(0, 0));
        QCOMPARE(input.mask.constScanLine(511)[4], uchar(255));
    }
    void compositionPreservesUnpaintedValuesAlphaAndMetadata_data() {
        QTest::addColumn<bool>("deep"); QTest::newRow("8-bit") << false; QTest::newRow("16-bit") << true;
    }
    void compositionPreservesUnpaintedValuesAlphaAndMetadata() {
        QFETCH(bool, deep);
        QImage source(7, 5, deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
        for (int y = 0; y < 5; ++y) for (int x = 0; x < 7; ++x) {
            if (deep) reinterpret_cast<QRgba64*>(source.scanLine(y))[x] = QRgba64::fromRgba64(12345+x, 32123+y, 59876-x, x*9999);
            else source.setPixel(x, y, qRgba(53+x, 117+y, 198-x, x*40));
        }
        source.setColorSpace(QColorSpace::SRgb); source.setText("author", "test"); source.setDevicePixelRatio(2);
        source.setDotsPerMeterX(2400); source.setDotsPerMeterY(2500);
        const QImage before = source;
        QImage mask(source.size(), QImage::Format_Grayscale8); mask.fill(0);
        mask.scanLine(2)[3] = 255; mask.scanLine(2)[4] = 128;
        const auto plan = inpaint::plan(source, mask); QVERIFY(plan.allowed());
        QImage predicted(512, 512, source.format());
        if (deep) predicted.fill(QColor::fromRgba64(45678, 23456, 12345, 65535));
        else predicted.fill(qRgb(200, 100, 50));
        const auto result = inpaint::detail::composite(source, mask, plan, predicted);
        QVERIFY(result.succeeded()); QCOMPARE(result.image.format(), source.format());
        QCOMPARE(source, before); QCOMPARE(result.image.colorSpace(), source.colorSpace());
        QCOMPARE(result.image.text("author"), QString("test")); QCOMPARE(result.image.devicePixelRatio(), 2.0);
        QCOMPARE(result.image.dotsPerMeterX(), 2400); QCOMPARE(result.image.dotsPerMeterY(), 2500);
        for (int y = 0; y < 5; ++y) for (int x = 0; x < 7; ++x) {
            if (deep) {
                const auto original = reinterpret_cast<const QRgba64*>(source.constScanLine(y))[x];
                const auto actual = reinterpret_cast<const QRgba64*>(result.image.constScanLine(y))[x];
                QCOMPARE(actual.alpha(), original.alpha());
                if (!mask.constScanLine(y)[x]) QCOMPARE(actual, original);
                else if (x == 3) QCOMPARE(actual.red(), quint16(45678));
                else QCOMPARE(actual.red(), quint16((int(original.red())*127 + 45678*128 + 127)/255));
            } else {
                QCOMPARE(qAlpha(result.image.pixel(x,y)), qAlpha(source.pixel(x,y)));
                if (!mask.constScanLine(y)[x]) QCOMPARE(result.image.pixel(x,y), source.pixel(x,y));
                else if (x == 3) QCOMPARE(qRed(result.image.pixel(x,y)), 200);
            }
        }
    }
    void cancelAndMalformedPredictionNeverReturnPartialImage() {
        QImage source(7, 5, QImage::Format_ARGB32); source.fill(Qt::red);
        QImage mask(source.size(), QImage::Format_Grayscale8); mask.fill(0); mask.scanLine(2)[3] = 255;
        std::atomic_bool cancel{true};
        const auto cancelled = inpaint::apply(source, mask, &cancel);
        QVERIFY(cancelled.cancelled); QVERIFY(cancelled.image.isNull());
        const auto invalid = inpaint::detail::composite(source, mask, inpaint::plan(source, mask), source);
        QVERIFY(!invalid.error.isEmpty()); QVERIFY(invalid.image.isNull());
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(InpaintEngine, InpaintEngineTest)
#include "InpaintEngineTest.moc"
