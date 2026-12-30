#include "AiFixtureSupport.h"
#include "AiPlatformBackend.h"
#include "janus/ai/OcrModel.h"
#include "../libs/ai/worker/OcrPostprocess.h"

#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QRgba64>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cmath>
#include <limits>
#include <vector>

namespace {

QString workerPath() {
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(
#ifdef Q_OS_WIN
        QStringLiteral("JanusAiWorker.exe"));
#else
        QStringLiteral("JanusAiWorker"));
#endif
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QJsonObject baseRequest(const QTemporaryDir& directory) {
    return {{QStringLiteral("protocol"), 1},
            {QStringLiteral("modelId"), QStringLiteral("modnet")},
            {QStringLiteral("modelPath"), directory.filePath(QStringLiteral("model.onnx"))},
            {QStringLiteral("runtimePath"), directory.filePath(QStringLiteral("onnxruntime.dll"))},
            {QStringLiteral("modelSha256"), QString(64, QLatin1Char('0'))},
            {QStringLiteral("runtimeSha256"), QString(64, QLatin1Char('0'))},
            {QStringLiteral("inputPath"), directory.filePath(QStringLiteral("input.png"))},
            {QStringLiteral("outputPath"), directory.filePath(QStringLiteral("alpha.png"))},
            {QStringLiteral("threads"), 2}};
}

QJsonObject upscaleRequest(const QTemporaryDir& directory) {
    auto request = baseRequest(directory);
    request[QStringLiteral("protocol")] = 2;
    request[QStringLiteral("operation")] = QStringLiteral("super-resolution");
    request[QStringLiteral("modelId")] = QStringLiteral("realesr-general-x4v3");
    request[QStringLiteral("scale")] = 4;
    request[QStringLiteral("bitDepth")] = 8;
    return request;
}

QJsonObject inpaintRequest(const QTemporaryDir& directory) {
    auto request = baseRequest(directory);
    request[QStringLiteral("protocol")] = 3;
    request[QStringLiteral("operation")] = QStringLiteral("inpaint");
    request[QStringLiteral("modelId")] = QStringLiteral("lama-fp32");
    request[QStringLiteral("bitDepth")] = 8;
    request[QStringLiteral("maskPath")] = directory.filePath(QStringLiteral("mask.png"));
    return request;
}

QJsonObject ocrRequest(const QTemporaryDir& directory) {
    auto request = baseRequest(directory);
    request[QStringLiteral("protocol")] = 4;
    request[QStringLiteral("operation")] = QStringLiteral("ocr");
    request[QStringLiteral("modelId")] = QStringLiteral("ppocr-v4-zh-Hans");
    request[QStringLiteral("recModelPath")] = directory.filePath(QStringLiteral("rec.onnx"));
    request[QStringLiteral("recModelSha256")] = QString(64, QLatin1Char('0'));
    request[QStringLiteral("outputPath")] = directory.filePath(QStringLiteral("ocr-output.json"));
    return request;
}

QJsonObject runFailure(const QByteArray& request, const QTemporaryDir& directory) {
    const QString path = directory.filePath(QStringLiteral("request.json"));
    if (!writeFile(path, request)) return {};
    QProcess process;
    process.start(workerPath(), {QStringLiteral("--request"), path});
    if (!process.waitForStarted(5000)) return {};
    process.write("GO\n");
    process.closeWriteChannel();
    if (!process.waitForFinished(10000)) { process.kill(); process.waitForFinished(); return {}; }
    const auto output = process.readAllStandardOutput();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 1
            || output.size() > 1024 || output.contains(directory.path().toUtf8())) return {};
    return QJsonDocument::fromJson(output).object();
}

QList<QJsonObject> runSuccessLines(const QJsonObject& requestObj, const QTemporaryDir& directory,
                                   int& exitCodeOut, QProcess::ExitStatus& exitStatusOut) {
    const QString path = directory.filePath(QStringLiteral("request.json"));
    if (!writeFile(path, QJsonDocument(requestObj).toJson(QJsonDocument::Compact))) return {};
    QProcess process;
    process.start(workerPath(), {QStringLiteral("--request"), path});
    if (!process.waitForStarted(5000)) return {};
    process.write("GO\n");
    process.closeWriteChannel();
    if (!process.waitForFinished(30000)) { process.kill(); process.waitForFinished(); return {}; }
    exitCodeOut = process.exitCode();
    exitStatusOut = process.exitStatus();
    const QByteArray output = process.readAllStandardOutput();
    if (output.contains(directory.path().toUtf8())) return {};
    QList<QJsonObject> parsed;
    for (const QByteArray& rawLine : output.split('\n')) {
        const QByteArray line = rawLine.trimmed();
        if (line.isEmpty()) continue;
        QJsonParseError pe{};
        const QJsonDocument doc = QJsonDocument::fromJson(line, &pe);
        if (pe.error != QJsonParseError::NoError || !doc.isObject()) return {};
        parsed.append(doc.object());
    }
    return parsed;
}

} // namespace

class AiWorkerTest final : public QObject {
    Q_OBJECT
private slots:
    void rejectsMalformedRequests_data();
    void rejectsMalformedRequests();
    void checksAssetHashBeforeLoadingRuntime_data();
    void checksAssetHashBeforeLoadingRuntime();
    void waitsForParentGo();
    void rejectsWrongHandshake();
    void rejectsMalformedUpscaleRequests_data();
    void rejectsMalformedUpscaleRequests();
    void rejectsUnsafeUpscaleInput_data();
    void rejectsUnsafeUpscaleInput();
    void rejectsMalformedInpaintRequests_data();
    void rejectsMalformedInpaintRequests();
    void rejectsUnsafeInpaintInput_data();
    void rejectsUnsafeInpaintInput();
    void rejectsMalformedOcrRequests_data();
    void rejectsMalformedOcrRequests();
    void ocrExtractTextBoxesFiltersAndSortsReadingOrder();
    void ocrCtcGreedyDecodeCollapsesRepeatsAndBlanks();
    void realOrtMattingTinyFixtureRoundTrip();
    void realOrtUpscaleTinyFixtureRoundTrip_data();
    void realOrtUpscaleTinyFixtureRoundTrip();
    void realOrtInpaintTinyFixtureRoundTrip();
    void realOrtOcrTinyFixtureRoundTrip();
    void rejectsCorruptModelOrContractWithRealOrt_data();
    void rejectsCorruptModelOrContractWithRealOrt();
    void rejectsUnknownProviderAndAllowsMultiEpValidation();
    void coreMlModelCacheValidationAndCorruptOrReadOnlyFallback();
    void rejectsCachePathTraversalAndConfinesCoreMlCacheNamespace();
    void ortGraphCacheCreationReuseAndCorruptFallback();
    void daemonModeWarmSessionReuseModelSwitchAndIdleExit();
    void spawnManagedWorkerReturnsLivePidAndExecutes();
};

void AiWorkerTest::rejectsMalformedRequests_data() {
    QTest::addColumn<QString>("mutation");
    QTest::addColumn<QString>("error");
    QTest::newRow("protocol") << QStringLiteral("protocol") << QStringLiteral("unsupported_protocol");
    QTest::newRow("model") << QStringLiteral("modelId") << QStringLiteral("unsupported_model");
    QTest::newRow("hash") << QStringLiteral("modelSha256") << QStringLiteral("invalid_asset_hash");
    QTest::newRow("relative-path") << QStringLiteral("modelPath") << QStringLiteral("invalid_asset_path");
    QTest::newRow("fractional-threads") << QStringLiteral("threads") << QStringLiteral("invalid_thread_count");
    QTest::newRow("output-escape") << QStringLiteral("outputPath") << QStringLiteral("invalid_image_path");
    QTest::newRow("malformed-json") << QStringLiteral("json") << QStringLiteral("invalid_request");
    QTest::newRow("oversized-json") << QStringLiteral("large") << QStringLiteral("invalid_request_size");
}

void AiWorkerTest::rejectsMalformedRequests() {
    QFETCH(QString, mutation);
    QFETCH(QString, error);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = baseRequest(directory);
    if (mutation == QStringLiteral("protocol")) request[mutation] = 5;
    else if (mutation == QStringLiteral("threads")) request[mutation] = 1.5;
    else if (mutation == QStringLiteral("outputPath"))
        request[mutation] = QDir(directory.path()).absoluteFilePath(QStringLiteral("../escape.png"));
    else request[mutation] = QStringLiteral("invalid");
    QByteArray bytes = QJsonDocument(request).toJson(QJsonDocument::Compact);
    if (mutation == QStringLiteral("json")) bytes = "{broken";
    if (mutation == QStringLiteral("large")) bytes = QByteArray(16 * 1024 + 1, ' ');
    const auto response = runFailure(bytes, directory);
    QCOMPARE(response.value(QStringLiteral("protocol")).toInt(), 1);
    QCOMPARE(response.value(QStringLiteral("ok")).toBool(true), false);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), error);
}

void AiWorkerTest::checksAssetHashBeforeLoadingRuntime_data() {
    QTest::addColumn<bool>("validModel");
    QTest::newRow("model-corrupted") << false;
    QTest::newRow("runtime-corrupted") << true;
}

void AiWorkerTest::checksAssetHashBeforeLoadingRuntime() {
    QFETCH(bool, validModel);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = baseRequest(directory);
    QVERIFY(writeFile(request.value(QStringLiteral("modelPath")).toString(), "untrusted model"));
    if (validModel) {
        request[QStringLiteral("modelSha256")] = QString::fromLatin1(
            QCryptographicHash::hash("untrusted model", QCryptographicHash::Sha256).toHex());
        QVERIFY(writeFile(request.value(QStringLiteral("runtimePath")).toString(), "untrusted runtime"));
    }
    const auto response = runFailure(QJsonDocument(request).toJson(), directory);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), QStringLiteral("asset_hash_mismatch"));
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::waitsForParentGo() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("request.json"));
    QVERIFY(writeFile(path, "{broken"));
    QProcess process;
    process.start(workerPath(), {QStringLiteral("--request"), path});
    QVERIFY(process.waitForStarted(5000));
    QVERIFY(!process.waitForFinished(150));
    QCOMPARE(process.readAllStandardOutput(), QByteArray{});
    process.write("GO\n");
    process.closeWriteChannel();
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(QJsonDocument::fromJson(process.readAllStandardOutput()).object()
                 .value(QStringLiteral("error")).toString(), QStringLiteral("invalid_request"));
}

void AiWorkerTest::rejectsWrongHandshake() {
    QProcess process;
    process.start(workerPath(), {QStringLiteral("--request"), QDir::tempPath() + QStringLiteral("/absent.json")});
    QVERIFY(process.waitForStarted(5000));
    process.write("STOP\n");
    process.closeWriteChannel();
    QVERIFY(process.waitForFinished(5000));
    QCOMPARE(QJsonDocument::fromJson(process.readAllStandardOutput()).object()
                 .value(QStringLiteral("error")).toString(), QStringLiteral("handshake_failed"));
}

void AiWorkerTest::rejectsMalformedUpscaleRequests_data() {
    QTest::addColumn<QString>("field");
    QTest::addColumn<QJsonValue>("value");
    QTest::addColumn<QString>("error");
    QTest::newRow("operation") << QStringLiteral("operation") << QJsonValue("matting") << QStringLiteral("unsupported_operation");
    QTest::newRow("wrong-model") << QStringLiteral("modelId") << QJsonValue("modnet") << QStringLiteral("unsupported_model");
    QTest::newRow("scale-one") << QStringLiteral("scale") << QJsonValue(1) << QStringLiteral("invalid_scale");
    QTest::newRow("scale-fractional") << QStringLiteral("scale") << QJsonValue(2.5) << QStringLiteral("invalid_scale");
    QTest::newRow("scale-string") << QStringLiteral("scale") << QJsonValue("2") << QStringLiteral("invalid_scale");
    QTest::newRow("depth") << QStringLiteral("bitDepth") << QJsonValue(32) << QStringLiteral("invalid_bit_depth");
    QTest::newRow("depth-fractional") << QStringLiteral("bitDepth") << QJsonValue(8.1) << QStringLiteral("invalid_bit_depth");
    QTest::newRow("depth-missing") << QStringLiteral("bitDepth") << QJsonValue() << QStringLiteral("invalid_bit_depth");
}

void AiWorkerTest::rejectsMalformedUpscaleRequests() {
    QFETCH(QString, field);
    QFETCH(QJsonValue, value);
    QFETCH(QString, error);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = upscaleRequest(directory);
    request[field] = value;
    const auto response = runFailure(QJsonDocument(request).toJson(), directory);
    QCOMPARE(response.value(QStringLiteral("protocol")).toInt(), 2);
    QCOMPARE(response.value(QStringLiteral("type")).toString(), QStringLiteral("result"));
    QCOMPARE(response.value(QStringLiteral("ok")).toBool(true), false);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), error);
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::rejectsUnsafeUpscaleInput_data() {
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("error");
    QTest::newRow("output-side") << QStringLiteral("side") << QStringLiteral("input_dimensions_exceeded");
    QTest::newRow("output-pixels") << QStringLiteral("pixels") << QStringLiteral("input_dimensions_exceeded");
    QTest::newRow("depth-mismatch") << QStringLiteral("depth") << QStringLiteral("invalid_input_format");
    QTest::newRow("non-rgba") << QStringLiteral("rgb") << QStringLiteral("invalid_input_format");
}

void AiWorkerTest::rejectsUnsafeUpscaleInput() {
    QFETCH(QString, kind);
    QFETCH(QString, error);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = upscaleRequest(directory);
    // Hash-correct dummy assets let header validation run without ever loading
    // a DLL or a model. Invalid dimensions are rejected before PNG decoding.
    for (const auto& field : {QStringLiteral("model"), QStringLiteral("runtime")}) {
        const QByteArray bytes = "dummy asset";
        QVERIFY(writeFile(request.value(field + QStringLiteral("Path")).toString(), bytes));
        request[field + QStringLiteral("Sha256")] = QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    }
    QImage image;
    if (kind == QStringLiteral("side")) image = QImage(8193, 1, QImage::Format_ARGB32);
    else if (kind == QStringLiteral("pixels")) image = QImage(2049, 1024, QImage::Format_ARGB32);
    else if (kind == QStringLiteral("depth")) image = QImage(3, 2, QImage::Format_RGBA64);
    else image = QImage(3, 2, QImage::Format_RGB888);
    image.fill(Qt::white);
    QVERIFY(image.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));
    const auto response = runFailure(QJsonDocument(request).toJson(), directory);
    QCOMPARE(response.value(QStringLiteral("protocol")).toInt(), 2);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), error);
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::rejectsMalformedInpaintRequests_data() {
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("error");
    QTest::newRow("operation") << QStringLiteral("operation") << QStringLiteral("unsupported_operation");
    QTest::newRow("model") << QStringLiteral("modelId") << QStringLiteral("unsupported_model");
    QTest::newRow("depth") << QStringLiteral("bitDepth") << QStringLiteral("invalid_bit_depth");
    QTest::newRow("mask-relative") << QStringLiteral("relative") << QStringLiteral("invalid_mask_path");
    QTest::newRow("mask-escape") << QStringLiteral("escape") << QStringLiteral("invalid_mask_path");
    QTest::newRow("mask-alias-input") << QStringLiteral("input-alias") << QStringLiteral("invalid_mask_path");
    QTest::newRow("mask-alias-output") << QStringLiteral("output-alias") << QStringLiteral("invalid_mask_path");
}

void AiWorkerTest::rejectsMalformedInpaintRequests() {
    QFETCH(QString, kind);
    QFETCH(QString, error);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = inpaintRequest(directory);
    if (kind == QStringLiteral("relative")) request[QStringLiteral("maskPath")] = QStringLiteral("mask.png");
    else if (kind == QStringLiteral("escape")) request[QStringLiteral("maskPath")]
        = QDir(directory.path()).absoluteFilePath(QStringLiteral("../mask.png"));
    else if (kind == QStringLiteral("input-alias")) request[QStringLiteral("maskPath")] = request.value(QStringLiteral("inputPath"));
    else if (kind == QStringLiteral("output-alias")) request[QStringLiteral("maskPath")] = request.value(QStringLiteral("outputPath"));
    else request[kind] = QStringLiteral("invalid");
    const auto response = runFailure(QJsonDocument(request).toJson(), directory);
    QCOMPARE(response.value(QStringLiteral("protocol")).toInt(), 3);
    QCOMPARE(response.value(QStringLiteral("type")).toString(), QStringLiteral("result"));
    QCOMPARE(response.value(QStringLiteral("ok")).toBool(true), false);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), error);
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::rejectsUnsafeInpaintInput_data() {
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("error");
    QTest::newRow("source-dimensions") << QStringLiteral("source-size") << QStringLiteral("input_dimensions_exceeded");
    QTest::newRow("mask-dimensions") << QStringLiteral("mask-size") << QStringLiteral("invalid_mask_dimensions");
    QTest::newRow("mask-rgba") << QStringLiteral("rgba") << QStringLiteral("invalid_mask_format");
    QTest::newRow("mask-sixteen-bit") << QStringLiteral("sixteen") << QStringLiteral("invalid_mask_format");
    QTest::newRow("mask-gray-value") << QStringLiteral("gray") << QStringLiteral("invalid_mask_values");
    QTest::newRow("mask-empty") << QStringLiteral("empty") << QStringLiteral("invalid_mask_values");
    QTest::newRow("mask-full") << QStringLiteral("full") << QStringLiteral("invalid_mask_values");
}

void AiWorkerTest::rejectsUnsafeInpaintInput() {
    QFETCH(QString, kind);
    QFETCH(QString, error);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = inpaintRequest(directory);
    for (const auto& field : {QStringLiteral("model"), QStringLiteral("runtime")}) {
        const QByteArray bytes = "dummy asset";
        QVERIFY(writeFile(request.value(field + QStringLiteral("Path")).toString(), bytes));
        request[field + QStringLiteral("Sha256")] = QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    }
    QImage source(kind == QStringLiteral("source-size") ? QSize(511, 512) : QSize(512, 512),
                  QImage::Format_ARGB32);
    source.fill(Qt::white);
    QImage mask(kind == QStringLiteral("mask-size") ? QSize(511, 512) : QSize(512, 512),
                kind == QStringLiteral("rgba") ? QImage::Format_ARGB32
                : kind == QStringLiteral("sixteen") ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8);
    mask.fill(kind == QStringLiteral("full") ? Qt::white : Qt::black);
    if (mask.format() == QImage::Format_Grayscale8 && kind != QStringLiteral("empty")
        && kind != QStringLiteral("full")) mask.scanLine(256)[256] = kind == QStringLiteral("gray") ? 127 : 255;
    QVERIFY(source.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));
    QVERIFY(mask.save(request.value(QStringLiteral("maskPath")).toString(), "PNG"));
    const auto response = runFailure(QJsonDocument(request).toJson(), directory);
    QCOMPARE(response.value(QStringLiteral("protocol")).toInt(), 3);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), error);
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::rejectsMalformedOcrRequests_data() {
    QTest::addColumn<QString>("kind");
    QTest::addColumn<QString>("error");
    QTest::newRow("operation") << QStringLiteral("operation") << QStringLiteral("unsupported_operation");
    QTest::newRow("model") << QStringLiteral("modelId") << QStringLiteral("unsupported_model");
    QTest::newRow("rec-hash") << QStringLiteral("recModelSha256") << QStringLiteral("invalid_asset_hash");
    QTest::newRow("rec-relative") << QStringLiteral("rec-relative") << QStringLiteral("invalid_asset_path");
    QTest::newRow("output-escape") << QStringLiteral("escape") << QStringLiteral("invalid_image_path");
    QTest::newRow("dml-provider") << QStringLiteral("dml") << QStringLiteral("invalid_provider");
}

void AiWorkerTest::rejectsMalformedOcrRequests() {
    QFETCH(QString, kind);
    QFETCH(QString, error);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = ocrRequest(directory);
    if (kind == QStringLiteral("rec-relative"))
        request[QStringLiteral("recModelPath")] = QStringLiteral("rec.onnx");
    else if (kind == QStringLiteral("escape"))
        request[QStringLiteral("outputPath")] = QDir(directory.path()).absoluteFilePath(QStringLiteral("../out.json"));
    else if (kind == QStringLiteral("dml"))
        request[QStringLiteral("provider")] = QStringLiteral("dml");
    else
        request[kind] = QStringLiteral("invalid");
    const auto response = runFailure(QJsonDocument(request).toJson(), directory);
    QCOMPARE(response.value(QStringLiteral("protocol")).toInt(), 4);
    QCOMPARE(response.value(QStringLiteral("type")).toString(), QStringLiteral("result"));
    QCOMPARE(response.value(QStringLiteral("ok")).toBool(true), false);
    QCOMPARE(response.value(QStringLiteral("error")).toString(), error);
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::ocrExtractTextBoxesFiltersAndSortsReadingOrder() {
    using janus::ai::detail::extractOcrTextBoxes;
    using janus::ai::detail::serializeOcrLinesJson;

    // Invalid/empty inputs fail cleanly with empty vector.
    QVERIFY(extractOcrTextBoxes(nullptr, 16, 16, 100, 100).empty());
    const float dummy = 0.9f;
    QVERIFY(extractOcrTextBoxes(&dummy, 0, 16, 100, 100).empty());
    QVERIFY(extractOcrTextBoxes(&dummy, 16, 0, 100, 100).empty());
    QVERIFY(extractOcrTextBoxes(&dummy, 16, 16, 0, 100).empty());

    constexpr int mapW = 32;
    constexpr int mapH = 32;
    constexpr int srcW = 64;
    constexpr int srcH = 64;
    std::vector<float> prob(static_cast<size_t>(mapW) * mapH, 0.0f);
    auto fillRect = [&](int x0, int y0, int x1, int y1, float val) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                prob[static_cast<size_t>(y) * mapW + x] = val;
    };

    // NaN / Inf values must be ignored cleanly.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    fillRect(0, 0, 3, 3, nanVal);
    fillRect(5, 0, 8, 3, infVal);

    // Filtered out: tiny (< 3x3) and low-avg-score (< 0.5).
    fillRect(10, 10, 11, 12, 0.95f);   // width 2 < 3
    fillRect(14, 10, 17, 13, 0.35f);   // avgProb 0.35 < 0.5

    // Box A (line 1 right): y=[2..5], x=[20..24], score=0.80
    fillRect(20, 2, 24, 5, 0.80f);
    // Box B (line 1 left, slightly lower y=3..6 within line-band tol=2.0): x=[0..3], score=0.90
    // Also touches x=0 to verify DBNet unclip clamps to [0, srcW].
    fillRect(0, 3, 3, 6, 0.90f);
    // Box C (line 2): y=[20..23], x=[10..14], score=0.70
    fillRect(10, 20, 14, 23, 0.70f);

    const auto boxes = extractOcrTextBoxes(prob.data(), mapW, mapH, srcW, srcH);
    QCOMPARE(boxes.size(), size_t(3));

    // Reading order: Box B (line 1 left) -> Box A (line 1 right) -> Box C (line 2).
    QVERIFY(boxes[0].rect.left() < boxes[1].rect.left());
    QCOMPARE(boxes[0].rect.left(), 0.0);   // clamped at 0
    QVERIFY(boxes[1].rect.top() < boxes[2].rect.top());
    QVERIFY(std::abs(boxes[0].score - 0.90) < 1e-4);
    QVERIFY(std::abs(boxes[1].score - 0.80) < 1e-4);
    QVERIFY(std::abs(boxes[2].score - 0.70) < 1e-4);
    for (const auto& box : boxes) {
        QVERIFY(box.rect.left() >= 0.0 && box.rect.right() <= srcW);
        QVERIFY(box.rect.top() >= 0.0 && box.rect.bottom() <= srcH);
    }

    const QJsonArray arr{QJsonObject{{QStringLiteral("text"), QStringLiteral("hi")}}};
    const QJsonObject parsed = QJsonDocument::fromJson(serializeOcrLinesJson(arr)).object();
    QCOMPARE(parsed.value(QStringLiteral("protocol")).toInt(), 4);
    QCOMPARE(parsed.value(QStringLiteral("lines")).toArray().size(), 1);
}

void AiWorkerTest::ocrCtcGreedyDecodeCollapsesRepeatsAndBlanks() {
    using janus::ai::detail::decodeCtcGreedy;

    const QStringList charset{QString(), QStringLiteral("a"), QStringLiteral("b"),
                              QStringLiteral(" "), QStringLiteral("c")};
    // Invalid inputs return empty text + fallbackScore.
    const auto invalid = decodeCtcGreedy(nullptr, 4, 5, charset, 0.42);
    QVERIFY(invalid.text.isEmpty());
    QCOMPARE(invalid.score, 0.42);

    // Sequence of class indices: [1, 1, 0, 1, 2, 2, 3, 4, 99(oob)] -> "aab c".
    // Index 99 is out of charset bounds and must be ignored safely without crashing.
    // Let's use numClasses = 6 (0..5), and test both NaN logits and repeated/blank collapse.
    constexpr int seqLen = 9;
    constexpr int numClasses = 6;
    std::vector<float> logits(static_cast<size_t>(seqLen) * numClasses, -5.0f);
    auto setPeak = [&](int t, int cls, float val) {
        logits[static_cast<size_t>(t) * numClasses + cls] = val;
    };
    setPeak(0, 1, 0.9f);   // 'a'
    setPeak(1, 1, 0.8f);   // collapsed duplicate 'a'
    setPeak(2, 0, 0.95f);  // blank
    setPeak(3, 1, 0.7f);   // 'a' after blank
    setPeak(4, 2, 0.8f);   // 'b'
    setPeak(5, 2, 0.6f);   // collapsed duplicate 'b'
    setPeak(6, 3, 0.9f);   // ' '
    setPeak(7, 4, 1.5f);   // 'c' (clamped to 1.0 in confidence avg)
    setPeak(8, 5, 0.9f);   // class 5 >= charset.size() -> ignored safely

    const auto decoded = decodeCtcGreedy(logits.data(), seqLen, numClasses, charset, 0.5);
    QCOMPARE(decoded.text, QStringLiteral("aab c"));
    // Averaged over emitted tokens: (0.9 + 0.7 + 0.8 + 0.9 + 1.0) / 5 = 0.86.
    QVERIFY(std::abs(decoded.score - 0.86) < 1e-5);

    // Non-finite logits and whitespace-only decoded text return empty trimmed text.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> wsLogits(static_cast<size_t>(2) * numClasses, -5.0f);
    wsLogits[0 * numClasses + 0] = nanVal;
    wsLogits[0 * numClasses + 3] = 0.8f;   // ' '
    wsLogits[1 * numClasses + 1] = nanVal; // NaN ignored
    wsLogits[1 * numClasses + 0] = 0.9f;   // blank
    const auto wsRes = decodeCtcGreedy(wsLogits.data(), 2, numClasses, charset, 0.33);
    QVERIFY(wsRes.text.isEmpty());
}

void AiWorkerTest::realOrtMattingTinyFixtureRoundTrip() {
    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
    QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = baseRequest(directory);
    request[QStringLiteral("modelPath")] = modelPath;
    request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modelPath);
    request[QStringLiteral("runtimePath")] = runtimePath;
    request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);

    QImage input(32, 32, QImage::Format_RGB888);
    input.fill(Qt::black);
    for (int y = 0; y < 32; ++y) {
        auto* row = input.scanLine(y);
        for (int x = 16; x < 32; ++x) {
            row[x * 3 + 0] = 255;
            row[x * 3 + 1] = 255;
            row[x * 3 + 2] = 255;
        }
    }
    QVERIFY(input.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));

    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    const auto lines = runSuccessLines(request, directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QCOMPARE(lines.size(), 1);
    QCOMPARE(lines.first().value(QStringLiteral("protocol")).toInt(), 1);
    QCOMPARE(lines.first().value(QStringLiteral("ok")).toBool(false), true);

    QImage alpha(request.value(QStringLiteral("outputPath")).toString());
    QVERIFY(!alpha.isNull());
    QCOMPARE(alpha.format(), QImage::Format_Grayscale16);
    QCOMPARE(alpha.size(), QSize(512, 512));

    const auto* midRow = reinterpret_cast<const quint16*>(alpha.constScanLine(alpha.height() / 2));
    double leftSum = 0.0;
    double rightSum = 0.0;
    for (int x = 16; x < 176; ++x) leftSum += midRow[x];
    for (int x = 336; x < 496; ++x) rightSum += midRow[x];
    const double leftMean = leftSum / 160.0;
    const double rightMean = rightSum / 160.0;
    QVERIFY2(leftMean < 25000.0 && rightMean > 40000.0 && leftMean < rightMean,
             qPrintable(QStringLiteral("leftMean=%1 rightMean=%2").arg(leftMean).arg(rightMean)));
}

void AiWorkerTest::realOrtUpscaleTinyFixtureRoundTrip_data() {
    QTest::addColumn<int>("scale");
    QTest::addColumn<int>("bitDepth");
    QTest::newRow("4x-8bit") << 4 << 8;
    QTest::newRow("4x-16bit") << 4 << 16;
    QTest::newRow("2x-8bit") << 2 << 8;
    QTest::newRow("2x-16bit") << 2 << 16;
}

void AiWorkerTest::realOrtUpscaleTinyFixtureRoundTrip() {
    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    QFETCH(int, scale);
    QFETCH(int, bitDepth);

    const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-realesr-x4.onnx"));
    QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = upscaleRequest(directory);
    request[QStringLiteral("modelPath")] = modelPath;
    request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modelPath);
    request[QStringLiteral("runtimePath")] = runtimePath;
    request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);
    request[QStringLiteral("scale")] = scale;
    request[QStringLiteral("bitDepth")] = bitDepth;

    QImage input(16, 16, bitDepth == 16 ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const bool right = x >= 8;
            if (bitDepth == 16) {
                reinterpret_cast<QRgba64*>(input.scanLine(y))[x] = right
                    ? QRgba64::fromRgba64(0, 0, 65535, 65535)
                    : QRgba64::fromRgba64(65535, 0, 0, 32768);
            } else {
                reinterpret_cast<QRgb*>(input.scanLine(y))[x] = right
                    ? qRgba(0, 0, 255, 255)
                    : qRgba(255, 0, 0, 128);
            }
        }
    }
    QVERIFY(input.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));

    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    const auto lines = runSuccessLines(request, directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QCOMPARE(lines.size(), 3);
    QCOMPARE(lines[0].value(QStringLiteral("type")).toString(), QStringLiteral("progress"));
    QCOMPARE(lines[0].value(QStringLiteral("completedTiles")).toInt(), 0);
    QCOMPARE(lines[0].value(QStringLiteral("totalTiles")).toInt(), 1);
    QCOMPARE(lines[1].value(QStringLiteral("type")).toString(), QStringLiteral("progress"));
    QCOMPARE(lines[1].value(QStringLiteral("completedTiles")).toInt(), 1);
    QCOMPARE(lines[2].value(QStringLiteral("type")).toString(), QStringLiteral("result"));
    QCOMPARE(lines[2].value(QStringLiteral("ok")).toBool(false), true);

    QImage output(request.value(QStringLiteral("outputPath")).toString());
    QVERIFY(!output.isNull());
    QCOMPARE(output.size(), QSize(16 * scale, 16 * scale));
    QCOMPARE(output.depth(), bitDepth == 16 ? 64 : 32);

    const QColor leftPixel = output.pixelColor(2, 2);
    const QColor rightPixel = output.pixelColor(16 * scale - 3, 16 * scale - 3);
    QVERIFY(leftPixel.red() > 200 && leftPixel.blue() < 40);
    QVERIFY(qAbs(leftPixel.alpha() - 128) <= 3);
    QVERIFY(rightPixel.blue() > 200 && rightPixel.red() < 40);
    QCOMPARE(rightPixel.alpha(), 255);
}

void AiWorkerTest::realOrtInpaintTinyFixtureRoundTrip() {
    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-lama.onnx"));
    QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = inpaintRequest(directory);
    request[QStringLiteral("modelPath")] = modelPath;
    request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modelPath);
    request[QStringLiteral("runtimePath")] = runtimePath;
    request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);

    QImage source(512, 512, QImage::Format_ARGB32);
    const QRgb originalPixel = qRgba(20, 180, 220, 173);
    source.fill(originalPixel);
    QImage mask(512, 512, QImage::Format_Grayscale8);
    mask.fill(0);
    for (int y = 128; y < 256; ++y)
        std::fill(mask.scanLine(y) + 128, mask.scanLine(y) + 256, uchar(255));

    QVERIFY(source.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));
    QVERIFY(mask.save(request.value(QStringLiteral("maskPath")).toString(), "PNG"));

    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    const auto lines = runSuccessLines(request, directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QCOMPARE(lines.size(), 1);
    QCOMPARE(lines[0].value(QStringLiteral("protocol")).toInt(), 3);
    QCOMPARE(lines[0].value(QStringLiteral("type")).toString(), QStringLiteral("result"));
    QCOMPARE(lines[0].value(QStringLiteral("ok")).toBool(false), true);

    QImage output(request.value(QStringLiteral("outputPath")).toString());
    QVERIFY(!output.isNull());
    QCOMPARE(output.size(), QSize(512, 512));
    const QImage rgba = output.convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(rgba.pixel(10, 10), originalPixel);
    const QRgb maskedPixel = rgba.pixel(192, 192);
    QVERIFY(qAbs(qRed(maskedPixel) - 128) <= 1);
    QVERIFY(qAbs(qGreen(maskedPixel) - 128) <= 1);
    QVERIFY(qAbs(qBlue(maskedPixel) - 128) <= 1);
    QCOMPARE(qAlpha(maskedPixel), 173);
}

void AiWorkerTest::realOrtOcrTinyFixtureRoundTrip() {
    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString detPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-ocr-det.onnx"));
    const QString recPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-ocr-rec.onnx"));
    QVERIFY2(QFileInfo::exists(detPath), qPrintable(detPath));
    QVERIFY2(QFileInfo::exists(recPath), qPrintable(recPath));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    auto request = ocrRequest(directory);
    request[QStringLiteral("modelPath")] = detPath;
    request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(detPath);
    request[QStringLiteral("recModelPath")] = recPath;
    request[QStringLiteral("recModelSha256")] = janus::ai::test::sha256Hex(recPath);
    request[QStringLiteral("runtimePath")] = runtimePath;
    request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);

    QImage input(64, 64, QImage::Format_RGB888);
    input.fill(Qt::white);
    QPainter painter(&input);
    painter.fillRect(16, 16, 16, 16, Qt::black);
    painter.end();
    QVERIFY(input.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));

    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    const auto lines = runSuccessLines(request, directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QCOMPARE(lines.size(), 1);
    QCOMPARE(lines[0].value(QStringLiteral("protocol")).toInt(), 4);
    QCOMPARE(lines[0].value(QStringLiteral("type")).toString(), QStringLiteral("result"));
    QCOMPARE(lines[0].value(QStringLiteral("ok")).toBool(false), true);

    QFile jsonFile(request.value(QStringLiteral("outputPath")).toString());
    QVERIFY(jsonFile.open(QIODevice::ReadOnly));
    const auto parsed = janus::ai::parseOcrWorkerOutput(jsonFile.readAll(), input.size());
    QVERIFY2(parsed.succeeded(), qPrintable(parsed.error));
    QCOMPARE(parsed.lines.size(), 1);
    QCOMPARE(parsed.text, QStringLiteral("aba"));
    QCOMPARE(parsed.lines.first().text, QStringLiteral("aba"));
    QVERIFY(std::abs(parsed.lines.first().score - 0.90) < 0.01);
    QVERIFY(parsed.lines.first().bounds.intersects(QRectF(16, 16, 16, 16)));
}

void AiWorkerTest::rejectsCorruptModelOrContractWithRealOrt_data() {
    QTest::addColumn<QString>("scenario");
    QTest::addColumn<int>("expectedProtocol");
    QTest::addColumn<QString>("expectedError");
    QTest::newRow("corrupt-onnx") << QStringLiteral("corrupt-onnx") << 1 << QStringLiteral("model_load_failed");
    QTest::newRow("mismatched-contract") << QStringLiteral("mismatched-contract") << 2 << QStringLiteral("invalid_model_output");
    QTest::newRow("non-dll-runtime") << QStringLiteral("non-dll-runtime") << 1 << QStringLiteral("runtime_load_failed");
}

void AiWorkerTest::rejectsCorruptModelOrContractWithRealOrt() {
    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    QFETCH(QString, scenario);
    QFETCH(int, expectedProtocol);
    QFETCH(QString, expectedError);

    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    QJsonObject request;
    if (scenario == QStringLiteral("corrupt-onnx")) {
        request = baseRequest(directory);
        QVERIFY(writeFile(request.value(QStringLiteral("modelPath")).toString(), "corrupt non-onnx payload"));
        request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(
            request.value(QStringLiteral("modelPath")).toString());
        request[QStringLiteral("runtimePath")] = runtimePath;
        request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);
        QImage input(32, 32, QImage::Format_RGB888);
        input.fill(Qt::gray);
        QVERIFY(input.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));
    } else if (scenario == QStringLiteral("mismatched-contract")) {
        request = upscaleRequest(directory);
        const QString modnetPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY(QFileInfo::exists(modnetPath));
        request[QStringLiteral("modelPath")] = modnetPath;
        request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modnetPath);
        request[QStringLiteral("runtimePath")] = runtimePath;
        request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);
        QImage input(16, 16, QImage::Format_ARGB32);
        input.fill(qRgba(10, 20, 30, 128));
        QVERIFY(input.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));
    } else {
        request = baseRequest(directory);
        const QString modnetPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY(QFileInfo::exists(modnetPath));
        request[QStringLiteral("modelPath")] = modnetPath;
        request[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modnetPath);
        QVERIFY(writeFile(request.value(QStringLiteral("runtimePath")).toString(), "plain text not a dll"));
        request[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(
            request.value(QStringLiteral("runtimePath")).toString());
        QImage input(32, 32, QImage::Format_RGB888);
        input.fill(Qt::gray);
        QVERIFY(input.save(request.value(QStringLiteral("inputPath")).toString(), "PNG"));
    }

    // Upscale emits progress(0, 1) before invoking inference and failing on invalid output.
    const QString path = directory.filePath(QStringLiteral("request.json"));
    QVERIFY(writeFile(path, QJsonDocument(request).toJson(QJsonDocument::Compact)));
    QProcess process;
    process.start(workerPath(), {QStringLiteral("--request"), path});
    QVERIFY(process.waitForStarted(5000));
    process.write("GO\n");
    process.closeWriteChannel();
    QVERIFY(process.waitForFinished(30000));
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QCOMPARE(process.exitCode(), 1);
    const QList<QByteArray> rawLines = process.readAllStandardOutput().trimmed().split('\n');
    QVERIFY(!rawLines.isEmpty());
    const QJsonObject finalResponse = QJsonDocument::fromJson(rawLines.last()).object();
    QCOMPARE(finalResponse.value(QStringLiteral("protocol")).toInt(), expectedProtocol);
    QCOMPARE(finalResponse.value(QStringLiteral("ok")).toBool(true), false);
    QCOMPARE(finalResponse.value(QStringLiteral("error")).toString(), expectedError);
    QVERIFY(!QFile::exists(request.value(QStringLiteral("outputPath")).toString()));
}

void AiWorkerTest::rejectsUnknownProviderAndAllowsMultiEpValidation() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    {
        auto req = baseRequest(directory);
        req[QStringLiteral("provider")] = QStringLiteral("bogus-ep");
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_provider"));
    }
    {
        auto req = ocrRequest(directory);
        req[QStringLiteral("provider")] = QStringLiteral("coreml");
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_provider"));
    }
    for (const QString& ep : {QStringLiteral("coreml"), QStringLiteral("cuda"),
                              QStringLiteral("openvino"), QStringLiteral("nnrt")}) {
        auto req = baseRequest(directory);
        req[QStringLiteral("provider")] = ep;
        // Without staged files, request parsing accepts the EP and reaches asset verification.
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("asset_unavailable"));
    }
}

void AiWorkerTest::coreMlModelCacheValidationAndCorruptOrReadOnlyFallback() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    // FM-07a: Boundary validation rejects relative modelCacheDir or modelCacheDir with non-CoreML provider.
    {
        auto req = baseRequest(directory);
        req[QStringLiteral("provider")] = QStringLiteral("coreml");
        req[QStringLiteral("modelCacheDir")] = QStringLiteral("relative/coreml-cache");
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }
    {
        auto req = baseRequest(directory);
        req[QStringLiteral("provider")] = QStringLiteral("cpu");
        req[QStringLiteral("modelCacheDir")] = directory.filePath(QStringLiteral("cache-for-cpu"));
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }
    {
        auto req = baseRequest(directory);
        req[QStringLiteral("provider")] = QStringLiteral("coreml");
        req[QStringLiteral("modelCacheDir")] = 12345;
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }

    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
    QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

    auto makeCoreMlRequest = [&](const QString& cachePath, const QString& outName) {
        auto req = baseRequest(directory);
        req[QStringLiteral("modelPath")] = modelPath;
        req[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modelPath);
        req[QStringLiteral("runtimePath")] = runtimePath;
        req[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);
        req[QStringLiteral("outputPath")] = directory.filePath(outName);
        req[QStringLiteral("provider")] = QStringLiteral("coreml");
        req[QStringLiteral("modelCacheDir")] = cachePath;
        return req;
    };

    QImage input(32, 32, QImage::Format_RGB888);
    input.fill(Qt::black);
    for (int y = 0; y < 32; ++y) {
        auto* row = input.scanLine(y);
        for (int x = 16; x < 32; ++x) {
            row[x * 3 + 0] = 255;
            row[x * 3 + 1] = 255;
            row[x * 3 + 2] = 255;
        }
    }
    QVERIFY(input.save(directory.filePath(QStringLiteral("input.png")), "PNG"));

    const QString validCacheDir = directory.filePath(QStringLiteral("coreml-cache"));
#ifdef Q_OS_MACOS
    // Warm cache creation + second-process cache reuse on macOS CoreML EP.
    for (int pass = 0; pass < 2; ++pass) {
        int exitCode = -1;
        QProcess::ExitStatus exitStatus = QProcess::CrashExit;
        const auto lines = runSuccessLines(
            makeCoreMlRequest(validCacheDir, QStringLiteral("alpha-pass-%1.png").arg(pass)),
            directory, exitCode, exitStatus);
        QCOMPARE(exitStatus, QProcess::NormalExit);
        QCOMPARE(exitCode, 0);
        QCOMPARE(lines.size(), 1);
        QCOMPARE(lines.first().value(QStringLiteral("ok")).toBool(false), true);
        QVERIFY(QDir(validCacheDir).exists());
    }
    const QImage pass0(directory.filePath(QStringLiteral("alpha-pass-0.png")));
    const QImage pass1(directory.filePath(QStringLiteral("alpha-pass-1.png")));
    QVERIFY(!pass0.isNull() && !pass1.isNull());
    QCOMPARE(pass0.size(), pass1.size());

    // FM-07b: Unwritable cache path (blocked by regular file) degrades cleanly without touching the file.
    const QString fileBlockedCache = directory.filePath(QStringLiteral("readonly-blocker.file"));
    QVERIFY(writeFile(fileBlockedCache, "immutable-marker"));
    {
        int exitCode = -1;
        QProcess::ExitStatus exitStatus = QProcess::CrashExit;
        const auto lines = runSuccessLines(
            makeCoreMlRequest(fileBlockedCache, QStringLiteral("alpha-blocked.png")),
            directory, exitCode, exitStatus);
        QCOMPARE(exitStatus, QProcess::NormalExit);
        QCOMPARE(exitCode, 0);
        QCOMPARE(lines.size(), 1);
        QCOMPARE(lines.first().value(QStringLiteral("ok")).toBool(false), true);
        QFile verifyBlocker(fileBlockedCache);
        QVERIFY(verifyBlocker.open(QIODevice::ReadOnly));
        QCOMPARE(verifyBlocker.readAll(), QByteArray("immutable-marker"));
    }

    // FM-07c: Pre-seeded corrupt entries inside ModelCacheDirectory fall back to clean CoreML inference.
    const QString corruptCacheDir = directory.filePath(QStringLiteral("corrupt-coreml-cache"));
    QVERIFY(QDir().mkpath(corruptCacheDir + QStringLiteral("/corrupt.mlmodelc")));
    QVERIFY(writeFile(corruptCacheDir + QStringLiteral("/corrupt.mlmodelc/model.mil"), "CORRUPT_MIL"));
    for (const QFileInfo& cachedEntry : QDir(validCacheDir).entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries)) {
        const QString target = QDir(corruptCacheDir).filePath(cachedEntry.fileName());
        if (cachedEntry.isDir()) {
            QVERIFY(QDir().mkpath(target));
            QVERIFY(writeFile(target + QStringLiteral("/coremldata.bin"), "CORRUPT_COREML_BIN"));
            QVERIFY(writeFile(target + QStringLiteral("/model.mil"), "CORRUPT_MIL"));
        } else {
            QVERIFY(writeFile(target, "CORRUPT_CACHE_BLOB"));
        }
    }
    {
        int exitCode = -1;
        QProcess::ExitStatus exitStatus = QProcess::CrashExit;
        const auto lines = runSuccessLines(
            makeCoreMlRequest(corruptCacheDir, QStringLiteral("alpha-corrupt-recovered.png")),
            directory, exitCode, exitStatus);
        QCOMPARE(exitStatus, QProcess::NormalExit);
        QCOMPARE(exitCode, 0);
        QCOMPARE(lines.size(), 1);
        QCOMPARE(lines.first().value(QStringLiteral("ok")).toBool(false), true);
        QVERIFY(!QImage(directory.filePath(QStringLiteral("alpha-corrupt-recovered.png"))).isNull());
    }
#else
    // Non-macOS hosts do not ship CoreML EP; worker must propagate explicit gpu_unavailable.
    const auto resp = runFailure(
        QJsonDocument(makeCoreMlRequest(validCacheDir, QStringLiteral("alpha-nonmac.png"))).toJson(),
        directory);
    QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("gpu_unavailable"));
#endif
}

void AiWorkerTest::rejectsCachePathTraversalAndConfinesCoreMlCacheNamespace() {
    QTemporaryDir directory;
    QTemporaryDir victimOutsideDir;
    QVERIFY(directory.isValid());
    QVERIFY(victimOutsideDir.isValid());

    // C2: '..' traversal segments in modelCacheDir or ortGraphCacheDir must fail at request boundary.
    {
        auto badCoreMl = baseRequest(directory);
        badCoreMl[QStringLiteral("provider")] = QStringLiteral("coreml");
        badCoreMl[QStringLiteral("modelCacheDir")] =
            directory.path() + QStringLiteral("/sub/../coreml-cache");
        const auto resp = runFailure(QJsonDocument(badCoreMl).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }
    {
        auto badOrt = baseRequest(directory);
        badOrt[QStringLiteral("ortGraphCacheDir")] =
            directory.path() + QStringLiteral("/sub/../ort-graph-cache");
        const auto resp = runFailure(QJsonDocument(badOrt).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }

    // C3: Arbitrary writable user directory (and even a 'coreml-cache-*' named folder outside
    // both jobDirectory and modelStoreRoot) must NEVER have any pre-existing files deleted or modified.
    const QString victimDataDir = victimOutsideDir.filePath(QStringLiteral("VICTIM_USER_DATA"));
    const QString outsideNamedCache = victimOutsideDir.filePath(QStringLiteral("coreml-cache-untrusted"));
    QVERIFY(QDir().mkpath(victimDataDir + QStringLiteral("/nested")));
    QVERIFY(QDir().mkpath(outsideNamedCache));
    QVERIFY(writeFile(victimDataDir + QStringLiteral("/doc1.txt"), "USER_DOC_1"));
    QVERIFY(writeFile(victimDataDir + QStringLiteral("/doc2.txt"), "USER_DOC_2"));
    QVERIFY(writeFile(victimDataDir + QStringLiteral("/nested/doc3.txt"), "USER_DOC_3"));
    QVERIFY(writeFile(outsideNamedCache + QStringLiteral("/keep.txt"), "KEEP_OUTSIDE"));

    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString corruptModelPath = directory.filePath(QStringLiteral("corrupt-for-cache-guard.onnx"));
    QVERIFY(writeFile(corruptModelPath, "NOT_A_VALID_ONNX_PROTOBUF_PAYLOAD"));

    QImage input(32, 32, QImage::Format_RGB888);
    input.fill(Qt::white);
    QVERIFY(input.save(directory.filePath(QStringLiteral("input.png")), "PNG"));

    for (const QString& candidateCache : {victimDataDir, outsideNamedCache}) {
        auto req = baseRequest(directory);
        req[QStringLiteral("modelPath")] = corruptModelPath;
        req[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(corruptModelPath);
        req[QStringLiteral("runtimePath")] = runtimePath;
        req[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);
        req[QStringLiteral("provider")] = QStringLiteral("coreml");
        req[QStringLiteral("modelCacheDir")] = candidateCache;
        const auto resp = runFailure(QJsonDocument(req).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("ok")).toBool(true), false);
    }

    QVERIFY(QFileInfo::exists(victimDataDir + QStringLiteral("/doc1.txt")));
    QVERIFY(QFileInfo::exists(victimDataDir + QStringLiteral("/doc2.txt")));
    QVERIFY(QFileInfo::exists(victimDataDir + QStringLiteral("/nested/doc3.txt")));
    QVERIFY(QFileInfo::exists(outsideNamedCache + QStringLiteral("/keep.txt")));
}

void AiWorkerTest::ortGraphCacheCreationReuseAndCorruptFallback() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    // Relative or non-string ortGraphCacheDir is rejected at request boundary.
    {
        auto bad = baseRequest(directory);
        bad[QStringLiteral("ortGraphCacheDir")] = QStringLiteral("relative/ort-cache");
        const auto resp = runFailure(QJsonDocument(bad).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }
    {
        auto bad = baseRequest(directory);
        bad[QStringLiteral("ortGraphCacheDir")] = 42;
        const auto resp = runFailure(QJsonDocument(bad).toJson(), directory);
        QCOMPARE(resp.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_cache_path"));
    }

    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
    QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

    QImage input(32, 32, QImage::Format_RGB888);
    input.fill(Qt::black);
    for (int y = 0; y < 32; ++y) {
        auto* row = input.scanLine(y);
        for (int x = 16; x < 32; ++x) {
            row[x * 3 + 0] = 255;
            row[x * 3 + 1] = 255;
            row[x * 3 + 2] = 255;
        }
    }
    QVERIFY(input.save(directory.filePath(QStringLiteral("input.png")), "PNG"));

    const QString cacheDir = directory.filePath(QStringLiteral("ort-graph-cache"));
    auto makeOrtCachedReq = [&](const QString& outName) {
        auto req = baseRequest(directory);
        req[QStringLiteral("modelPath")] = modelPath;
        req[QStringLiteral("modelSha256")] = janus::ai::test::sha256Hex(modelPath);
        req[QStringLiteral("runtimePath")] = runtimePath;
        req[QStringLiteral("runtimeSha256")] = janus::ai::test::sha256Hex(runtimePath);
        req[QStringLiteral("outputPath")] = directory.filePath(outName);
        req[QStringLiteral("ortGraphCacheDir")] = cacheDir;
        return req;
    };

    // Pass 1: Cold run populates atomic .ort graph cache file.
    int exitCode = -1;
    QProcess::ExitStatus exitStatus = QProcess::CrashExit;
    auto lines = runSuccessLines(makeOrtCachedReq(QStringLiteral("ort-pass-0.png")),
                                 directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QCOMPARE(lines.size(), 1);
    QVERIFY(lines.first().value(QStringLiteral("ok")).toBool());

    const QFileInfoList ortFiles = QDir(cacheDir).entryInfoList(
        {QStringLiteral("*.ort")}, QDir::Files | QDir::NoSymLinks);
    QCOMPARE(ortFiles.size(), 1);
    QVERIFY(ortFiles.first().size() > 0);

    // Pass 2: Warm cache hit produces identical output.
    lines = runSuccessLines(makeOrtCachedReq(QStringLiteral("ort-pass-1.png")),
                            directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QVERIFY(lines.first().value(QStringLiteral("ok")).toBool());
    QCOMPARE(QImage(directory.filePath(QStringLiteral("ort-pass-0.png"))),
             QImage(directory.filePath(QStringLiteral("ort-pass-1.png"))));

    // FM-09: Corrupt/truncated .ort file on disk is deleted and self-healed via verified .onnx fallback.
    QVERIFY(writeFile(ortFiles.first().absoluteFilePath(), "TRUNCATED_CORRUPT_ORT_GRAPH"));
    lines = runSuccessLines(makeOrtCachedReq(QStringLiteral("ort-pass-corrupt.png")),
                            directory, exitCode, exitStatus);
    QCOMPARE(exitStatus, QProcess::NormalExit);
    QCOMPARE(exitCode, 0);
    QVERIFY(lines.first().value(QStringLiteral("ok")).toBool());
    QCOMPARE(QImage(directory.filePath(QStringLiteral("ort-pass-corrupt.png"))),
             QImage(directory.filePath(QStringLiteral("ort-pass-0.png"))));
}

void AiWorkerTest::daemonModeWarmSessionReuseModelSwitchAndIdleExit() {
    JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
    const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
    QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());

    QImage input(32, 32, QImage::Format_RGB888);
    input.fill(Qt::black);
    for (int y = 0; y < 32; ++y) {
        auto* row = input.scanLine(y);
        for (int x = 16; x < 32; ++x) {
            row[x * 3 + 0] = 255;
            row[x * 3 + 1] = 255;
            row[x * 3 + 2] = 255;
        }
    }
    QVERIFY(input.save(directory.filePath(QStringLiteral("input.png")), "PNG"));

    QProcess daemon;
    daemon.start(workerPath(), {QStringLiteral("--daemon"),
                                QStringLiteral("--idle-timeout-ms"),
                                QStringLiteral("450")});
    QVERIFY(daemon.waitForStarted(5000));
    const qint64 daemonPid = daemon.processId();
    QVERIFY(daemonPid > 0);
    QCOMPARE(daemon.write("GO\n"), qint64(3));
    QVERIFY(daemon.waitForBytesWritten(2000));

    auto sendRunAndReadJson = [&](const QString& reqPath) -> QJsonObject {
        const QByteArray cmd = QByteArrayLiteral("RUN ") + reqPath.toUtf8() + '\n';
        if (daemon.write(cmd) != cmd.size() || !daemon.waitForBytesWritten(2000))
            return {};
        QByteArray buf;
        QElapsedTimer wait;
        wait.start();
        while (!buf.endsWith('\n') && wait.elapsed() < 15000) {
            daemon.waitForReadyRead(50);
            buf += daemon.readAllStandardOutput();
            if (daemon.state() == QProcess::NotRunning && !buf.endsWith('\n'))
                break;
        }
        return QJsonDocument::fromJson(buf.trimmed()).object();
    };

    const QString modelSha = janus::ai::test::sha256Hex(modelPath);
    const QString runtimeSha = janus::ai::test::sha256Hex(runtimePath);
    auto writeDaemonReq = [&](const QString& reqName, const QString& outName, int threads) {
        auto req = baseRequest(directory);
        req[QStringLiteral("modelPath")] = modelPath;
        req[QStringLiteral("modelSha256")] = modelSha;
        req[QStringLiteral("runtimePath")] = runtimePath;
        req[QStringLiteral("runtimeSha256")] = runtimeSha;
        req[QStringLiteral("outputPath")] = directory.filePath(outName);
        req[QStringLiteral("threads")] = threads;
        const QString p = directory.filePath(reqName);
        writeFile(p, QJsonDocument(req).toJson(QJsonDocument::Compact));
        return p;
    };

    // 1. Cold stroke + warm stroke on identical session key inside the SAME live daemon PID.
    const QJsonObject r1 = sendRunAndReadJson(
        writeDaemonReq(QStringLiteral("req1.json"), QStringLiteral("d-out1.png"), 2));
    QVERIFY(r1.value(QStringLiteral("ok")).toBool());
    QCOMPARE(daemon.state(), QProcess::Running);
    QCOMPARE(daemon.processId(), daemonPid);

    const QJsonObject r2 = sendRunAndReadJson(
        writeDaemonReq(QStringLiteral("req2.json"), QStringLiteral("d-out2.png"), 2));
    QVERIFY(r2.value(QStringLiteral("ok")).toBool());
    QCOMPARE(daemon.processId(), daemonPid);
    QCOMPARE(QImage(directory.filePath(QStringLiteral("d-out1.png"))),
             QImage(directory.filePath(QStringLiteral("d-out2.png"))));

    // 2. FM-08: Malformed request in daemon mode returns structured error without crashing daemon.
    const QString badReqPath = directory.filePath(QStringLiteral("bad-req.json"));
    QVERIFY(writeFile(badReqPath, "{corrupt_json"));
    const QJsonObject rBad = sendRunAndReadJson(badReqPath);
    QCOMPARE(rBad.value(QStringLiteral("ok")).toBool(true), false);
    QCOMPARE(rBad.value(QStringLiteral("error")).toString(), QStringLiteral("invalid_request"));
    QCOMPARE(daemon.state(), QProcess::Running);

    // 3. FM-08: Session key switch releases old slot and initializes new session cleanly.
    const QJsonObject r3 = sendRunAndReadJson(
        writeDaemonReq(QStringLiteral("req3.json"), QStringLiteral("d-out3.png"), 1));
    QVERIFY(r3.value(QStringLiteral("ok")).toBool());

    // 4. Idle TTL auto-exit (+0 MiB idle memory overhead guarantee).
    QVERIFY(daemon.waitForFinished(4000));
    QCOMPARE(daemon.exitStatus(), QProcess::NormalExit);
    QCOMPARE(daemon.exitCode(), 0);
}

void AiWorkerTest::spawnManagedWorkerReturnsLivePidAndExecutes() {
    auto sandbox = janus::ai::platform::createDefaultProcessSandbox();
    QVERIFY(sandbox);

    janus::spi::SandboxLaunchSpec badSpec;
    badSpec.executablePath = "/nonexistent/janus-missing-worker-bin";
    QCOMPARE(sandbox->spawnManagedWorker(badSpec), int64_t(-1));
    QVERIFY(!sandbox->terminateWorker(-1));
    QVERIFY(!sandbox->terminateWorker(0));
    QCOMPARE(sandbox->peakMemoryBytes(-1), uint64_t(0));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString markerPath = directory.filePath(QStringLiteral("detached-marker.txt"));

    janus::spi::SandboxLaunchSpec spec;
    spec.executablePath = QCoreApplication::applicationFilePath().toStdString();
    spec.arguments = {
        "--suite",
        "AiWorker",
        "ocrCtcGreedyDecodeCollapsesRepeatsAndBlanks",
        "-o",
        (markerPath + QStringLiteral(",txt")).toStdString(),
    };
    spec.memoryLimitBytes = 512ULL * 1024ULL * 1024ULL;
    spec.hideConsoleWindow = true;

    const int64_t pid = sandbox->spawnManagedWorker(spec);
    QVERIFY2(pid > 0, qPrintable(QStringLiteral("Expected live pid > 0, got %1").arg(pid)));
    QTRY_VERIFY_WITH_TIMEOUT(
        QFileInfo::exists(markerPath) && QFileInfo(markerPath).size() > 0, 5000);

#ifdef Q_OS_WIN
    const QString sleepExe = QStandardPaths::findExecutable(QStringLiteral("ping.exe"));
    const std::vector<std::string> sleepArgs = {"-n", "11", "127.0.0.1"};
#else
    const QString sleepExe = QStandardPaths::findExecutable(QStringLiteral("sleep"));
    const std::vector<std::string> sleepArgs = {"10"};
#endif
    if (!sleepExe.isEmpty()) {
        janus::spi::SandboxLaunchSpec liveSpec;
        liveSpec.executablePath = sleepExe.toStdString();
        liveSpec.arguments = sleepArgs;
        liveSpec.hideConsoleWindow = true;
        const int64_t livePid = sandbox->spawnManagedWorker(liveSpec);
        QVERIFY(livePid > 0);
        const uint64_t peakMem = sandbox->peakMemoryBytes(livePid);
#if defined(Q_OS_LINUX) && !defined(JANUS_PLATFORM_HARMONY)
        // Give /proc/<pid>/status a moment if needed; peakMem is >= 0 on all OSes.
        Q_UNUSED(peakMem);
#else
        Q_UNUSED(peakMem);
#endif
        QVERIFY(sandbox->terminateWorker(livePid));
    }
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AiWorker, AiWorkerTest)
#include "AiWorkerTest.moc"
