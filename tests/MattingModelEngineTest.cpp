#include "MattingModelEngine.h"

#include <QtTest>
#include <QTemporaryDir>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>

namespace {

matting::Options crispOptions() {
    matting::Options options;
    options.featherRadius = 0;
    options.decontaminateEdges = false;
    return options;
}

QImage constantMatte(const QSize& size, quint16 alpha) {
    QImage image(size, QImage::Format_Grayscale16);
    for (int y = 0; y < image.height(); ++y) {
        auto* row = reinterpret_cast<quint16*>(image.scanLine(y));
        std::fill_n(row, image.width(), alpha);
    }
    return image;
}

QImage fineHairMatte() {
    QImage matte = constantMatte(QSize(25, 19), 0);
    for (int y = 2; y < matte.height() - 2; ++y) {
        auto* row = reinterpret_cast<quint16*>(matte.scanLine(y));
        row[7] = 65535; // One-pixel opaque strand.
        row[17] = 26214; // One-pixel strand with 40% coverage.
    }
    return matte;
}

class ModelRootScope {
public:
    explicit ModelRootScope(const QString& path)
        : m_wasSet(qEnvironmentVariableIsSet("JANUS_AI_MODEL_ROOT")),
          m_previous(qgetenv("JANUS_AI_MODEL_ROOT")) {
        qputenv("JANUS_AI_MODEL_ROOT", path.toUtf8());
    }
    ~ModelRootScope() {
        if (m_wasSet) qputenv("JANUS_AI_MODEL_ROOT", m_previous);
        else qunsetenv("JANUS_AI_MODEL_ROOT");
    }

private:
    bool m_wasSet;
    QByteArray m_previous;
};

} // namespace

class MattingModelEngineTest : public QObject {
    Q_OBJECT

private slots:
    void emptyInputsAndCancellationReturnNoPartialImage();
    void multipliesEightBitSourceAlpha();
    void preservesSixteenBitColorAndMultipliesAlpha();
    void allZeroAndAllOneMattes();
    void restoresOriginalDimensionsAndDoesNotModifyInputs();
    void invertsMatteBeforeMultiplyingSourceAlpha();
    void compositesSolidBackground();
    void zeroFeatherPreservesFineAlphaStrands();
    void defaultFeatherPreservesStrandsWithoutLuminanceGuidance();
    void missingModelsReturnExplicitFailureWithoutFallback();
};

void MattingModelEngineTest::emptyInputsAndCancellationReturnNoPartialImage() {
    QImage source(7, 5, QImage::Format_ARGB32);
    source.fill(Qt::red);
    const QImage matte = constantMatte(source.size(), 32768);
    const auto options = crispOptions();
    QVERIFY(matting::model::compositeMatte({}, matte, options).isNull());
    QVERIFY(matting::model::compositeMatte(source, {}, options).isNull());
    QVERIFY(matting::model::compositeMatte({}, {}, options).isNull());
    std::atomic_bool cancel{true};
    QVERIFY(matting::model::compositeMatte(source, matte, options, &cancel).isNull());
    QCOMPARE(source.pixelColor(3, 2), QColor(Qt::red));
}

void MattingModelEngineTest::multipliesEightBitSourceAlpha() {
    QImage source(4, 3, QImage::Format_ARGB32);
    const int alphas[] = {255, 128, 17, 0};
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixelColor(x, y, QColor(210, 70, 40, alphas[x]));
    const QImage result = matting::model::compositeMatte(
        source, constantMatte(source.size(), 32768), crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), source.size());
    QVERIFY(result.depth() <= 32);
    for (int x = 0; x < source.width(); ++x) {
        const QColor pixel = result.pixelColor(x, 1);
        const int expected = qRound(alphas[x] * (32768.0 / 65535.0));
        QVERIFY(std::abs(pixel.alpha() - expected) <= 1);
        if (pixel.alpha() > 0) {
            QCOMPARE(pixel.red(), 210);
            QCOMPARE(pixel.green(), 70);
            QCOMPARE(pixel.blue(), 40);
        }
    }
}

void MattingModelEngineTest::preservesSixteenBitColorAndMultipliesAlpha() {
    QImage source(7, 5, QImage::Format_RGBA64);
    const QRgba64 original = QRgba64::fromRgba64(10001, 20003, 50005, 40007);
    source.fill(QColor::fromRgba64(original));
    const QImage result = matting::model::compositeMatte(
        source, constantMatte(source.size(), 32768), crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.format(), QImage::Format_RGBA64);
    const QRgba64 actual = result.pixelColor(3, 2).rgba64();
    QCOMPARE(actual.red(), original.red());
    QCOMPARE(actual.green(), original.green());
    QCOMPARE(actual.blue(), original.blue());
    const int expectedAlpha = qRound(original.alpha() * (32768.0 / 65535.0));
    QVERIFY(std::abs(int(actual.alpha()) - expectedAlpha) <= 1);
    // These source samples cannot survive an intermediate 8-bit conversion.
    QVERIFY(actual.red() % 257 != 0);
    QVERIFY(actual.alpha() % 257 != 0);
}

void MattingModelEngineTest::allZeroAndAllOneMattes() {
    QImage source(9, 7, QImage::Format_ARGB32);
    source.fill(QColor(91, 137, 201, 173));
    for (const quint16 alpha : {quint16(0), quint16(65535)}) {
        const QImage result = matting::model::compositeMatte(
            source, constantMatte(source.size(), alpha), crispOptions());
        QVERIFY(!result.isNull());
        QCOMPARE(result.size(), source.size());
        for (int y = 0; y < result.height(); ++y)
            for (int x = 0; x < result.width(); ++x) {
                const QColor pixel = result.pixelColor(x, y);
                QCOMPARE(pixel.alpha(), alpha == 0 ? 0 : 173);
                if (alpha == 65535) QCOMPARE(pixel, source.pixelColor(x, y));
            }
    }
}

void MattingModelEngineTest::restoresOriginalDimensionsAndDoesNotModifyInputs() {
    QImage source(31, 19, QImage::Format_ARGB32);
    source.fill(QColor(30, 160, 210, 193));
    const QImage matte = constantMatte(QSize(5, 3), 65535);
    const QImage sourceBefore = source.copy();
    const QImage matteBefore = matte.copy();
    const QImage result = matting::model::compositeMatte(source, matte, crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), source.size());
    QCOMPARE(result.pixelColor(0, 0), source.pixelColor(0, 0));
    QCOMPARE(result.pixelColor(30, 18), source.pixelColor(30, 18));
    QCOMPARE(source, sourceBefore);
    QCOMPARE(matte, matteBefore);
}

void MattingModelEngineTest::invertsMatteBeforeMultiplyingSourceAlpha() {
    QImage source(9, 7, QImage::Format_ARGB32);
    source.fill(QColor(70, 110, 190, 128));
    auto options = crispOptions();
    options.invert = true;
    const QImage result = matting::model::compositeMatte(
        source, constantMatte(source.size(), 16384), options);
    QVERIFY(!result.isNull());
    // (1 - 0.25) * existing 0.5 alpha, not 1 - (0.25 * 0.5).
    const int expected = qRound(128 * (1.0 - 16384.0 / 65535.0));
    QVERIFY(std::abs(result.pixelColor(4, 3).alpha() - expected) <= 1);
    const QImage empty = matting::model::compositeMatte(
        source, constantMatte(source.size(), 65535), options);
    QVERIFY(!empty.isNull());
    QCOMPARE(empty.pixelColor(4, 3).alpha(), 0);
}

void MattingModelEngineTest::compositesSolidBackground() {
    QImage source(9, 7, QImage::Format_ARGB32);
    source.fill(QColor(255, 0, 0, 128));
    auto options = crispOptions();
    options.outputMode = matting::OutputMode::SolidColor;
    options.backgroundColor = QColor(0, 0, 255);
    const QImage result = matting::model::compositeMatte(
        source, constantMatte(source.size(), 32768), options);
    QVERIFY(!result.isNull());
    const QColor pixel = result.pixelColor(4, 3);
    QCOMPARE(pixel.alpha(), 255);
    QVERIFY(std::abs(pixel.red() - 64) <= 1);
    QCOMPARE(pixel.green(), 0);
    QVERIFY(std::abs(pixel.blue() - 191) <= 1);
    const QImage backgroundOnly = matting::model::compositeMatte(
        source, constantMatte(source.size(), 0), options);
    QVERIFY(!backgroundOnly.isNull());
    QCOMPARE(backgroundOnly.pixelColor(4, 3), options.backgroundColor);
}

void MattingModelEngineTest::zeroFeatherPreservesFineAlphaStrands() {
    const QImage matte = fineHairMatte();
    QImage source(matte.size(), QImage::Format_RGBA64);
    source.fill(QColor(119, 119, 119));
    const auto options = crispOptions();
    QCOMPARE(options.featherRadius, 0);
    const QImage result = matting::model::compositeMatte(source, matte, options);
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), source.size());
    // With feathering disabled and equal source/matte dimensions, every model
    // sample is retained, including narrow soft strands and their empty gaps.
    for (int y = 0; y < matte.height(); ++y) {
        const auto* expected = reinterpret_cast<const quint16*>(matte.constScanLine(y));
        for (int x = 0; x < matte.width(); ++x)
            QVERIFY(std::abs(int(result.pixelColor(x, y).rgba64().alpha())
                             - int(expected[x])) <= 1);
    }
}

void MattingModelEngineTest::defaultFeatherPreservesStrandsWithoutLuminanceGuidance() {
    const QImage matte = fineHairMatte();
    QImage source(matte.size(), QImage::Format_RGBA64);
    source.fill(QColor(119, 119, 119));
    matting::Options options;
    QCOMPARE(options.featherRadius, 2);
    const QImage result = matting::model::compositeMatte(source, matte, options);
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), source.size());
    // This equal-luminance source offers no evidence for changing model alpha.
    // Default feathering must not erase a fine strand, reduce its soft 40%
    // coverage, or create a translucent halo in known transparent background.
    QCOMPARE(result.pixelColor(7, 9).rgba64().alpha(), quint16(65535));
    QCOMPARE(result.pixelColor(16, 9).rgba64().alpha(), quint16(0));
    for (int y = 0; y < matte.height(); ++y) {
        const auto* expected = reinterpret_cast<const quint16*>(matte.constScanLine(y));
        for (int x = 0; x < matte.width(); ++x)
            QVERIFY(std::abs(int(result.pixelColor(x, y).rgba64().alpha())
                             - int(expected[x])) <= 1);
    }
}

void MattingModelEngineTest::missingModelsReturnExplicitFailureWithoutFallback() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const ModelRootScope root(directory.path());
    QImage source(11, 9, QImage::Format_ARGB32);
    source.fill(Qt::white);
    for (int y = 3; y < 6; ++y)
        for (int x = 3; x < 8; ++x)
            source.setPixelColor(x, y, Qt::red);
    const auto options = crispOptions();
    // This fixture can be processed successfully by the classic backend.
    const auto classic = matting::model::apply(
        source, matting::model::Mode::Classic, options, nullptr);
    QVERIFY(!classic.image.isNull());
    QVERIFY(classic.error.isEmpty());
    QVERIFY(!classic.cancelled);
    for (const auto mode : {matting::model::Mode::General,
                            matting::model::Mode::Portrait}) {
        QVERIFY(!matting::model::status(mode).available);
        const auto result = std::async(std::launch::async, [source, mode, options] {
            return matting::model::apply(source, mode, options, nullptr);
        }).get();
        QVERIFY(result.image.isNull());
        QVERIFY(!result.error.isEmpty());
        QVERIFY(!result.cancelled);
    }
    std::atomic_bool cancel{true};
    const auto cancelled = matting::model::apply(
        source, matting::model::Mode::General, options, &cancel);
    QVERIFY(cancelled.image.isNull());
    QVERIFY(cancelled.cancelled);
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(MattingModelEngine, MattingModelEngineTest)
#include "MattingModelEngineTest.moc"
