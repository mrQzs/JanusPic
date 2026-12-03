#include "MattingEngine.h"

#include <QtTest>

#include <atomic>

namespace {

matting::Options crispOptions() {
    matting::Options options;
    options.colorTolerance = 8;
    options.featherRadius = 0;
    options.decontaminateEdges = false;
    return options;
}

QImage makeSubjectFixture(int size = 9) {
    QImage image(size, size, QImage::Format_ARGB32);
    image.fill(Qt::white);
    for (int y = 3; y + 3 < size; ++y)
        for (int x = 3; x + 3 < size; ++x)
            image.setPixelColor(x, y, Qt::red);
    return image;
}

}  // namespace

class MattingEngineTest : public QObject {
    Q_OBJECT

private slots:
    void emptyImageReturnsEmpty();
    void singlePixelAutomaticBackgroundBecomesTransparent();
    void allBackgroundBecomesTransparent();
    void rejectsImageBeyondPixelGuard();
    void sourceStorageCountsTowardMemoryGuard();
    void removesWhiteBoundaryAroundRedSubject();
    void keepsNonMatchingSubjectTouchingBoundary();
    void keepsEnclosedBackgroundColouredHole();
    void followsDiagonalBackgroundConnectivity();
    void usesManualBackgroundSample();
    void manualSampleMismatchKeepsAllForeground();
    void rejectsInvalidManualSample();
    void multipliesExistingAlpha();
    void preservesSixteenBitAlpha();
    void featherProducesSoftAlpha();
    void invertSwapsForegroundAndBackground();
    void cancellationReturnsNoPartialImage();
    void compositesOntoSolidColour();
};

void MattingEngineTest::emptyImageReturnsEmpty() {
    QVERIFY(matting::apply({}, crispOptions()).isNull());
    QVERIFY(!matting::canProcess({}));
    QCOMPARE(matting::estimatedWorkingBytes({}), qint64(-1));
}

void MattingEngineTest::singlePixelAutomaticBackgroundBecomesTransparent() {
    QImage source(1, 1, QImage::Format_ARGB32);
    source.fill(Qt::red);

    const QImage result = matting::apply(source, crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), QSize(1, 1));
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
}

void MattingEngineTest::allBackgroundBecomesTransparent() {
    QImage source(5, 4, QImage::Format_ARGB32);
    source.fill(Qt::white);

    const QImage result = matting::apply(source, crispOptions());
    QVERIFY(!result.isNull());
    for (int y = 0; y < result.height(); ++y)
        for (int x = 0; x < result.width(); ++x)
            QCOMPARE(result.pixelColor(x, y).alpha(), 0);
}

void MattingEngineTest::rejectsImageBeyondPixelGuard() {
    // External storage lets the guard be tested without allocating a 256 MiB
    // image.  apply must reject from dimensions before touching that storage.
    uchar sentinel[4] = {};
    constexpr int side = 8193;  // 8193² is just over the 64 Mi-pixel ceiling.
    const QImage oversized(sentinel, side, side, side * 4,
                           QImage::Format_ARGB32, nullptr, nullptr);
    QVERIFY(!oversized.isNull());
    QVERIFY(!matting::canProcess(oversized));
    QVERIFY(matting::apply(oversized, crispOptions()).isNull());
}

void MattingEngineTest::sourceStorageCountsTowardMemoryGuard() {
    // 7000² ARGB32 is below both the pixel ceiling and the old additional-only
    // estimate. Charging the still-live 196 MB source pushes the real process
    // peak over 768 MiB, so it must now be rejected before touching storage.
    uchar sentinel[4] = {};
    constexpr int side = 7000;
    const QImage sourceHeavy(sentinel, side, side, side * 4,
                             QImage::Format_ARGB32, nullptr, nullptr);
    QVERIFY(!sourceHeavy.isNull());
    const qint64 pixels = qint64(side) * side;
    const qint64 additionalOnly =
        pixels * 15 + 1024 * 1024;  // ARGB working/output + masks + queue
    QVERIFY(additionalOnly < matting::kMaxWorkingBytes);
    QCOMPARE(qint64(sourceHeavy.sizeInBytes()), pixels * 4);
    QVERIFY(matting::estimatedWorkingBytes(sourceHeavy)
            > matting::kMaxWorkingBytes);
    QVERIFY(!matting::canProcess(sourceHeavy));
    QVERIFY(matting::apply(sourceHeavy, crispOptions()).isNull());
}

void MattingEngineTest::removesWhiteBoundaryAroundRedSubject() {
    const QImage source = makeSubjectFixture();
    const QImage result = matting::apply(source, crispOptions());

    QVERIFY(!result.isNull());
    QCOMPARE(result.size(), source.size());
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(result.pixelColor(4, 4), QColor(Qt::red));
}

void MattingEngineTest::keepsNonMatchingSubjectTouchingBoundary() {
    QImage source(7, 7, QImage::Format_ARGB32);
    source.fill(Qt::white);
    for (int y = 2; y <= 4; ++y) {
        source.setPixelColor(0, y, Qt::red);
        source.setPixelColor(1, y, Qt::red);
    }

    const QImage result = matting::apply(source, crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(0, 3), QColor(Qt::red));
    QCOMPARE(result.pixelColor(1, 3), QColor(Qt::red));
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(result.pixelColor(2, 3).alpha(), 0);
}

void MattingEngineTest::keepsEnclosedBackgroundColouredHole() {
    QImage source(11, 11, QImage::Format_ARGB32);
    source.fill(Qt::white);
    for (int y = 2; y <= 8; ++y)
        for (int x = 2; x <= 8; ++x)
            source.setPixelColor(x, y, Qt::red);
    source.setPixelColor(5, 5, Qt::white);  // same colour, but not edge-connected

    const QImage result = matting::apply(source, crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(result.pixelColor(5, 5).alpha(), 255);
    QCOMPARE(result.pixelColor(5, 5).rgb(), QColor(Qt::white).rgb());
}

void MattingEngineTest::followsDiagonalBackgroundConnectivity() {
    QImage source(7, 7, QImage::Format_ARGB32);
    source.fill(Qt::red);
    for (int i = 0; i <= 3; ++i) source.setPixelColor(i, i, Qt::black);

    matting::Options options = crispOptions();
    options.sampleMode = matting::SampleMode::Manual;
    options.backgroundSample = Qt::black;
    options.colorTolerance = 0;

    const QImage result = matting::apply(source, options);
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(3, 3).alpha(), 0);
    QCOMPARE(result.pixelColor(3, 4).alpha(), 255);
}

void MattingEngineTest::usesManualBackgroundSample() {
    QImage source(9, 9, QImage::Format_ARGB32);
    source.fill(QColor(20, 190, 40));
    source.setPixelColor(4, 4, Qt::red);

    matting::Options options = crispOptions();
    options.sampleMode = matting::SampleMode::Manual;
    options.backgroundSample = QColor(20, 190, 40);
    const QImage matching = matting::apply(source, options);
    QVERIFY(!matching.isNull());
    QCOMPARE(matching.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(matching.pixelColor(4, 4).alpha(), 255);

    options.backgroundSample = Qt::blue;
    const QImage mismatching = matting::apply(source, options);
    QVERIFY(!mismatching.isNull());
    QCOMPARE(mismatching.pixelColor(0, 0).alpha(), 255);
}

void MattingEngineTest::manualSampleMismatchKeepsAllForeground() {
    QImage source(4, 3, QImage::Format_ARGB32);
    source.fill(QColor(20, 190, 40));

    matting::Options options = crispOptions();
    options.sampleMode = matting::SampleMode::Manual;
    options.backgroundSample = Qt::blue;
    options.colorTolerance = 0;

    const QImage result = matting::apply(source, options);
    QVERIFY(!result.isNull());
    for (int y = 0; y < result.height(); ++y)
        for (int x = 0; x < result.width(); ++x)
            QCOMPARE(result.pixelColor(x, y), source.pixelColor(x, y));
}

void MattingEngineTest::rejectsInvalidManualSample() {
    matting::Options options = crispOptions();
    options.sampleMode = matting::SampleMode::Manual;
    options.backgroundSample = QColor();
    QVERIFY(matting::apply(makeSubjectFixture(), options).isNull());
}

void MattingEngineTest::multipliesExistingAlpha() {
    QImage source = makeSubjectFixture();
    source.setPixelColor(4, 4, QColor(255, 0, 0, 127));
    source.setPixelColor(0, 0, QColor(255, 255, 255, 91));

    const QImage result = matting::apply(source, crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(4, 4).alpha(), 127);
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
}

void MattingEngineTest::preservesSixteenBitAlpha() {
    QImage source(5, 5, QImage::Format_RGBA64);
    source.fill(Qt::white);
    auto* middle = reinterpret_cast<QRgba64*>(source.scanLine(2));
    middle[2] = qRgba64(60000, 1000, 2000, 30000);

    const QImage result = matting::apply(source, crispOptions());
    QVERIFY(!result.isNull());
    QCOMPARE(result.format(), QImage::Format_RGBA64);
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
    const auto* resultMiddle = reinterpret_cast<const QRgba64*>(
        result.constScanLine(2));
    QCOMPARE(resultMiddle[2].alpha(), quint16(30000));
    QCOMPARE(resultMiddle[2].red(), quint16(60000));
}

void MattingEngineTest::featherProducesSoftAlpha() {
    QImage source(13, 13, QImage::Format_ARGB32);
    source.fill(Qt::white);
    for (int y = 4; y <= 8; ++y)
        for (int x = 4; x <= 8; ++x)
            source.setPixelColor(x, y, Qt::red);

    matting::Options options = crispOptions();
    options.featherRadius = 2;
    const QImage result = matting::apply(source, options);
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(0, 0).alpha(), 0);
    QCOMPARE(result.pixelColor(6, 6).alpha(), 255);
    const int edgeAlpha = result.pixelColor(3, 6).alpha();
    QVERIFY2(edgeAlpha > 0 && edgeAlpha < 255,
             qPrintable(QStringLiteral("expected soft alpha, got %1").arg(edgeAlpha)));
}

void MattingEngineTest::invertSwapsForegroundAndBackground() {
    matting::Options options = crispOptions();
    options.invert = true;
    const QImage result = matting::apply(makeSubjectFixture(), options);
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(0, 0).alpha(), 255);
    QCOMPARE(result.pixelColor(4, 4).alpha(), 0);
}

void MattingEngineTest::cancellationReturnsNoPartialImage() {
    std::atomic_bool cancel{true};
    const QImage result = matting::apply(makeSubjectFixture(), crispOptions(),
                                         &cancel);
    QVERIFY(result.isNull());
    QVERIFY(!matting::estimateBoundaryColor(makeSubjectFixture(), &cancel).isValid());
}

void MattingEngineTest::compositesOntoSolidColour() {
    matting::Options options = crispOptions();
    options.outputMode = matting::OutputMode::SolidColor;
    options.backgroundColor = QColor(12, 34, 56);

    const QImage result = matting::apply(makeSubjectFixture(), options);
    QVERIFY(!result.isNull());
    QCOMPARE(result.pixelColor(0, 0), QColor(12, 34, 56));
    QCOMPARE(result.pixelColor(4, 4), QColor(Qt::red));
    QCOMPARE(result.pixelColor(0, 0).alpha(), 255);
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(MattingEngine, MattingEngineTest)
#include "MattingEngineTest.moc"
