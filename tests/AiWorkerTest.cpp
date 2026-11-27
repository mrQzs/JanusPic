#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QImage>
#include <QProcess>
#include <QTemporaryDir>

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

QTEST_GUILESS_MAIN(AiWorkerTest)
#include "AiWorkerTest.moc"
