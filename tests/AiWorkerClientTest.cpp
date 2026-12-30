#include "AiFixtureSupport.h"
#include "WorkerClient.h"
#include "WorkerProcess.h"
#include "WorkerProtocol.h"
#include "PerfTraceBatch.h"
#include "janus/ai/OcrModel.h"
#include <janus/base/PerfTrace.h>

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest>
#include <chrono>
#include <cmath>
#include <future>

using namespace janus::ai;
using namespace janus::ai::detail;

namespace {
QByteArray progressLine(int completed, int total) {
    return QJsonDocument(QJsonObject{{"protocol", 2}, {"type", "progress"},
        {"completedTiles", completed}, {"totalTiles", total}}).toJson(QJsonDocument::Compact) + '\n';
}
const QByteArray upscaleSuccess = "{\"protocol\":2,\"type\":\"result\",\"ok\":true}\n";

class ScopedEnvVar final {
public:
    ScopedEnvVar(const char* key, const QByteArray& value)
        : m_key(key), m_wasSet(qEnvironmentVariableIsSet(key)), m_previous(qgetenv(key)) {
        qputenv(key, value);
    }
    ~ScopedEnvVar() {
        if (m_wasSet) qputenv(m_key.constData(), m_previous);
        else qunsetenv(m_key.constData());
    }
private:
    QByteArray m_key;
    bool m_wasSet = false;
    QByteArray m_previous;
};
} // namespace

class AiWorkerClientTest : public QObject {
    Q_OBJECT
private slots:
    // B7-T3:偏好与执行计划只看显卡包是否就绪和偏好;不需要真显卡。
    void devicePreferenceAndPlan() {
        const QByteArray saved = qgetenv("JANUS_AI_DEVICE");
        QCOMPARE(devicePreferenceFromText(QStringLiteral("gpu:2")), (DevicePreference{DeviceKind::Gpu, 2}));
        QCOMPARE(devicePreferenceFromText(QStringLiteral("cpu")).kind, DeviceKind::Cpu);
        QCOMPARE(devicePreferenceFromText(QStringLiteral("junk")).kind, DeviceKind::Auto);
        setDevicePreference({DeviceKind::Gpu, 0});
        QCOMPARE(devicePreference(), (DevicePreference{DeviceKind::Gpu, 0}));
        QTemporaryDir root; QVERIFY(root.isValid());
        QVERIFY(!executionPlan(root.path()).gpu);   // 没装显卡包:CPU
        const auto request = workerRequest(ModelId::PortraitMatting, root.path(), 1,
                                           root.filePath("in.png"), root.filePath("out.png"));
        QVERIFY(!request.contains(QStringLiteral("provider")));
        DeviceStatus failed;
        failed.valid = true;
        failed.adapter = 3;
        failed.adapterName = QStringLiteral("Test GPU");
        failed.error = QStringLiteral("DXGI_ERROR_DEVICE_REMOVED (0x887A0005)");
        failed.when = QDateTime::currentDateTime();
        recordDeviceStatus(failed, root.path());
        const DeviceStatus read = deviceStatus(root.path());
        QVERIFY(read.valid && !read.ok);
        QCOMPARE(read.adapter, 3);
        QCOMPARE(read.error, failed.error);
        clearDeviceStatus(root.path());
        QVERIFY(!deviceStatus(root.path()).valid);
        qputenv("JANUS_AI_DEVICE", saved);
    }

    // 本机有审过的模型 + Windows ML 包时:真在显卡上跑一遍;再故意指定一块不存在的显卡,
    // 应该记下失败并自动用 CPU 做完。
    void gpuInferenceAndFallback() {
        const QString assets = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
        const QString package = QDir(assets).filePath(gpuRuntimeSpec().archive.fileName);
        if (assets.isEmpty() || !QFile::exists(package))
            QSKIP("Set JANUS_AI_SMOKE_ASSETS (with the Windows ML package) for real GPU inference.");
        QVector<GpuAdapter> discrete;
        for (const auto& a : gpuAdapters()) if (!a.integrated) discrete << a;
        if (discrete.isEmpty()) QSKIP("No discrete GPU.");
        const QByteArray saved = qgetenv("JANUS_AI_DEVICE");
        QTemporaryDir root; QVERIFY(root.isValid());
        const auto id = ModelId::PortraitMatting;
        QVERIFY(QDir().mkpath(QFileInfo(modelPath(id, root.path())).absolutePath()));
        QVERIFY(QFile::copy(QDir(assets).filePath(modelSpec(id).asset.fileName), modelPath(id, root.path())));
        QVERIFY(QFile::copy(QDir(assets).filePath(runtimeSpec().archive.fileName),
                            root.filePath(QStringLiteral("runtime-download.zip"))));
        QVERIFY(QFile::copy(package, root.filePath(QStringLiteral("gpu-runtime-download.nupkg"))));
        QVERIFY2(install(id, nullptr, root.path()).succeeded(), "cpu install");
        const auto gpu = installGpuRuntime(nullptr, root.path());
        QVERIFY2(gpu.succeeded(), qPrintable(gpu.error));
        QCOMPARE(gpuRuntimeFootprint(root.path()).state, AssetState::Ready);
        const QImage source(QDir(assets).filePath(QStringLiteral("samples/portrait-pexels-5965592.jpg")));
        QVERIFY(!source.isNull());

        setDevicePreference({DeviceKind::Gpu, discrete.front().index});
        QVERIFY(executionPlan(root.path()).gpu);
        auto onGpu = std::async(std::launch::async, [&] { return inferMatte(source, id, nullptr, root.path()); }).get();
        QVERIFY2(onGpu.succeeded(), qPrintable(onGpu.error));
        DeviceStatus status = deviceStatus(root.path());
        QVERIFY2(status.valid && status.ok, qPrintable(status.error));
        QCOMPARE(status.adapter, discrete.front().index);
        // 显卡和 CPU 算出来的蒙版应当几乎一样(都是 FP32)。
        setDevicePreference({DeviceKind::Cpu, -1});
        auto onCpu = std::async(std::launch::async, [&] { return inferMatte(source, id, nullptr, root.path()); }).get();
        QVERIFY2(onCpu.succeeded(), qPrintable(onCpu.error));
        QCOMPARE(onCpu.matte.size(), onGpu.matte.size());
        double diff = 0;
        for (int y = 0; y < onCpu.matte.height(); ++y) {
            const auto* a = reinterpret_cast<const quint16*>(onCpu.matte.constScanLine(y));
            const auto* b = reinterpret_cast<const quint16*>(onGpu.matte.constScanLine(y));
            for (int x = 0; x < onCpu.matte.width(); ++x) diff += qAbs(int(a[x]) - int(b[x]));
        }
        diff /= double(onCpu.matte.width()) * onCpu.matte.height() * 65535.0;
        QVERIFY2(diff < 0.01, qPrintable(QString::number(diff)));
        setDevicePreference({DeviceKind::Gpu, discrete.front().index});

        // 不存在的显卡号:DirectML 建不起来 → 记失败 → CPU 重做成功。
        QTemporaryDir job; QVERIFY(job.isValid());
        source.scaled(256, 256).convertToFormat(QImage::Format_RGB888).save(job.filePath("input.png"));
        QJsonObject request = workerRequest(id, root.path(), 1, job.filePath("input.png"), job.filePath("matte.png"));
        QCOMPARE(request.value("provider").toString(), QStringLiteral("dml"));
        request.insert(QStringLiteral("deviceId"), 63);
        const WorkerRunOptions options{id, WorkerProtocol::Matting, 240000, QStringLiteral("timeout")};
        const auto fallback = std::async(std::launch::async, [&] { return runWorker(request, job.path(), options, nullptr); }).get();
        QVERIFY2(fallback.succeeded(), qPrintable(fallback.error));
        QVERIFY(QFile::exists(job.filePath("matte.png")));
        status = deviceStatus(root.path());
        QVERIFY(status.valid && !status.ok);
        QVERIFY(!status.error.isEmpty());
        qInfo("fallback reason: %s", qPrintable(status.error));
        qputenv("JANUS_AI_DEVICE", saved);
    }

    void diagnosticSidecarsAcceptEitherTimelineEncoding_data() {
        QTest::addColumn<QString>("timelineName");
        QTest::newRow("json") << QStringLiteral("trace.json");
        QTest::newRow("gzip") << QStringLiteral("trace.json.gz");
    }
    void diagnosticSidecarsAcceptEitherTimelineEncoding() {
        QFETCH(QString, timelineName);
        QTemporaryDir source, destination;
        QVERIFY(source.isValid() && destination.isValid());
        QVERIFY(QDir(source.path()).mkpath("session"));
        const QStringList names{"raw.ndjson", timelineName, "summary.csv", "completion.json"};
        qint64 bytes = 0;
        for (const auto& name : names) {
            QFile file(source.filePath("session/" + name)); QVERIFY(file.open(QIODevice::WriteOnly));
            const auto payload = name.toUtf8(); QCOMPARE(file.write(payload), payload.size()); bytes += payload.size();
        }
        QFile unrelated(source.filePath("session/private-model.onnx"));
        QVERIFY(unrelated.open(QIODevice::WriteOnly)); unrelated.write("do not copy"); unrelated.close();
        QCOMPARE(preserveWorkerDiagnostics(source.path(), destination.path()), bytes);
        const QDir copied(destination.filePath("session"));
        QCOMPARE(copied.entryList(QDir::Files).size(), 4);
        for (const auto& name : names) {
            QFile file(copied.filePath(name)); QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), name.toUtf8());
        }
        QVERIFY(!QFile::exists(copied.filePath("private-model.onnx")));
    }
    void diagnosticSidecarsRejectAmbiguousAndOversizedBundlesBeforeCopy() {
        QTemporaryDir source, destination;
        QVERIFY(source.isValid() && destination.isValid());
        QVERIFY(QDir(source.path()).mkpath("session"));
        for (const auto* name : {"trace.json", "trace.json.gz"}) {
            QFile file(source.filePath("session/" + QString::fromLatin1(name)));
            QVERIFY(file.open(QIODevice::WriteOnly)); file.write("trace");
        }
        QCOMPARE(preserveWorkerDiagnostics(source.path(), destination.path()), -1);
        QVERIFY(QDir(destination.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
        QVERIFY(QFile::remove(source.filePath("session/trace.json")));
        QFile oversized(source.filePath("session/raw.ndjson"));
        QVERIFY(oversized.open(QIODevice::WriteOnly)); QVERIFY(oversized.resize(64LL * 1024 * 1024)); oversized.close();
        QCOMPARE(preserveWorkerDiagnostics(source.path(), destination.path()), -1);
        QVERIFY(QDir(destination.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    }
    void diagnosticSidecarsRetainIncompleteWorkerCaptureButRejectMixedSessions() {
        QTemporaryDir source, destination;
        QVERIFY(source.isValid() && destination.isValid());
        QVERIFY(QDir(source.path()).mkpath("session"));
        QFile raw(source.filePath("session/raw.ndjson"));
        QVERIFY(raw.open(QIODevice::WriteOnly)); raw.write("partial"); raw.close();
        QCOMPARE(preserveWorkerDiagnostics(source.path(), destination.path()), 7);
        QVERIFY(QFile::exists(destination.filePath("session/raw.ndjson")));
        QVERIFY(QDir(source.path()).mkpath("another-session"));
        QFile other(source.filePath("another-session/summary.csv"));
        QVERIFY(other.open(QIODevice::WriteOnly)); other.write("header"); other.close();
        QTemporaryDir rejected;
        QCOMPARE(preserveWorkerDiagnostics(source.path(), rejected.path()), -1);
        QVERIFY(QDir(rejected.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    }
    void singleResponsesKeepVersionAndErrorContracts_data() {
        QTest::addColumn<int>("version");
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<int>("exitCode");
        QTest::addColumn<QString>("error");
        QTest::newRow("matte") << 1 << QByteArray("{\"protocol\":1,\"ok\":true}\n") << 0 << QString{};
        QTest::newRow("inpaint") << 3 << QByteArray("{\"protocol\":3,\"type\":\"result\",\"ok\":true}\n") << 0 << QString{};
        QTest::newRow("matte-wrong-version") << 1 << QByteArray("{\"protocol\":3,\"ok\":true}") << 0 << qtTrId("模型处理协议不匹配。");
        QTest::newRow("inpaint-missing-type") << 3 << QByteArray("{\"protocol\":3,\"ok\":true}") << 0 << qtTrId("模型处理协议不匹配。");
        QTest::newRow("inpaint-fractional-version") << 3 << QByteArray("{\"protocol\":3.1,\"type\":\"result\",\"ok\":true}") << 0 << qtTrId("模型处理协议不匹配。");
        QTest::newRow("inpaint-non-bool") << 3 << QByteArray("{\"protocol\":3,\"type\":\"result\",\"ok\":1}") << 0 << qtTrId("模型处理协议不匹配。");
        QTest::newRow("inpaint-broken-json") << 3 << QByteArray("not json") << 0 << qtTrId("模型处理返回了无效数据。");
        QTest::newRow("matte-memory") << 1 << QByteArray("{\"protocol\":1,\"ok\":false,\"error\":\"memory_limit_exceeded\"}") << 1 << qtTrId("模型处理时内存不足。");
        QTest::newRow("inpaint-memory") << 3 << QByteArray("{\"protocol\":3,\"type\":\"result\",\"ok\":false,\"error\":\"allocation_failed\"}") << 1 << qtTrId("模型处理时内存不足。");
        QTest::newRow("exit-code-wins") << 1 << QByteArray("{\"protocol\":1,\"ok\":true,\"error\":\"failed\"}") << 1 << qtTrId("模型处理失败：%1").arg(QStringLiteral("failed"));
    }
    void singleResponsesKeepVersionAndErrorContracts() {
        QFETCH(int, version); QFETCH(QByteArray, bytes); QFETCH(int, exitCode); QFETCH(QString, error);
        WorkerResponse response(static_cast<WorkerProtocol>(version));
        const int split = bytes.size() / 2;
        QVERIFY(response.append(bytes.left(split)).isEmpty());
        QVERIFY(response.append(bytes.mid(split)).isEmpty());
        QCOMPARE(response.finish(exitCode).error, error);
    }
    void progressHandlesEveryPossibleChunkBoundary() {
        const QByteArray bytes = progressLine(0, 2) + progressLine(1, 2) + progressLine(2, 2) + upscaleSuccess;
        for (int split = 0; split <= bytes.size(); ++split) {
            QList<int> observed;
            WorkerResponse response(WorkerProtocol::SuperResolution, 2, [&](int done, int total) {
                QCOMPARE(total, 2); observed.append(done);
            });
            QVERIFY(response.append(bytes.left(split)).isEmpty());
            QVERIFY(response.append(bytes.mid(split)).isEmpty());
            QVERIFY(response.finish(0).succeeded());
            QCOMPARE(observed, QList<int>({0, 1, 2}));
        }
    }
    void progressRejectsMalformedOrOutOfOrderMessages_data() {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("missing-zero") << progressLine(1, 2);
        QTest::newRow("wrong-total") << progressLine(0, 3);
        QTest::newRow("duplicate-progress") << progressLine(0, 2) + progressLine(0, 2);
        QTest::newRow("skipped-progress") << progressLine(0, 2) + progressLine(2, 2);
        QTest::newRow("early-success") << progressLine(0, 2) + upscaleSuccess;
        QTest::newRow("missing-result") << progressLine(0, 2) + progressLine(1, 2) + progressLine(2, 2);
        QTest::newRow("missing-error") << QByteArray("{\"protocol\":2,\"type\":\"result\",\"ok\":false}\n");
        QTest::newRow("partial-trailing-line") << progressLine(0, 2) + progressLine(1, 2) + progressLine(2, 2) + upscaleSuccess + "x";
        QTest::newRow("duplicate-result") << progressLine(0, 2) + progressLine(1, 2) + progressLine(2, 2) + upscaleSuccess + upscaleSuccess;
        QTest::newRow("no-newline") << QByteArray("{\"protocol\":2,\"type\":\"result\",\"ok\":false,\"error\":\"failed\"}");
        QTest::newRow("blank-line") << QByteArray("\n");
        QTest::newRow("foreign-version") << QByteArray("{\"protocol\":3,\"type\":\"result\",\"ok\":false,\"error\":\"failed\"}\n");
    }
    void progressRejectsMalformedOrOutOfOrderMessages() {
        QFETCH(QByteArray, bytes);
        WorkerResponse response(WorkerProtocol::SuperResolution, 2);
        response.append(bytes);
        QVERIFY(!response.finish(0).succeeded());
    }
    void failureMayPrecedeProgressButCannotBeFollowedByMessages() {
        WorkerResponse response(WorkerProtocol::SuperResolution, 2);
        QVERIFY(response.append("{\"protocol\":2,\"type\":\"result\",\"ok\":false,\"error\":\"allocation_failed\"}\n").isEmpty());
        QCOMPARE(response.finish(1).error, qtTrId("模型处理时内存不足。"));
        QVERIFY(!response.append(progressLine(0, 2)).isEmpty());
    }
    void responseCapsRemainProtocolSpecific() {
        WorkerResponse matte(WorkerProtocol::Matting);
        QVERIFY(matte.append(QByteArray(65536, ' ')).isEmpty());
        QVERIFY(!matte.append(" ").isEmpty());
        WorkerResponse inpaint(WorkerProtocol::Inpainting);
        QVERIFY(inpaint.append(QByteArray(1024, ' ')).isEmpty());
        QVERIFY(!inpaint.append(" ").isEmpty());
        WorkerResponse line(WorkerProtocol::SuperResolution, 1);
        QVERIFY(line.append(QByteArray(1024, ' ')).isEmpty());
        QVERIFY(!line.append(" ").isEmpty());
        WorkerResponse cumulative(WorkerProtocol::SuperResolution, 2000);
        int totalBytes = 0;
        for (int i = 0; i < 2000; ++i) {
            const auto bytes = progressLine(i, 2000);
            totalBytes += bytes.size();
            const auto error = cumulative.append(bytes);
            if (totalBytes > 65536) { QVERIFY(!error.isEmpty()); return; }
            QVERIFY(error.isEmpty());
        }
        QFAIL("Fixture did not reach cumulative stdout cap");
    }
    void requestBindsCatalogAndThreadBudget() {
        QTemporaryDir root; QVERIFY(root.isValid());
        for (const auto model : {ModelId::GeneralMatting, ModelId::PortraitMatting,
                                 ModelId::SuperResolution, ModelId::Inpainting}) {
            const auto request = workerRequest(model, root.path(), 3, "input", "output");
            QCOMPARE(request.value("modelId").toString(), modelSpec(model).id);
            QCOMPARE(request.value("modelPath").toString(), modelPath(model, root.path()));
            QCOMPARE(request.value("modelSha256").toString(), modelSpec(model).asset.sha256);
            QCOMPARE(request.value("runtimePath").toString(), runtimePath(root.path()));
            QCOMPARE(request.value("runtimeSha256").toString().size(), 64);
            QVERIFY(request.value("threads").toInt() >= 1 && request.value("threads").toInt() <= 4);
        }
    }
    void rgbaReaderPreservesDepthAndRejectsWrongShapeDepthOrBudget() {
        QTemporaryDir root; QVERIFY(root.isValid());
        const QString invalid = QStringLiteral("invalid output");
        for (const auto format : {QImage::Format_ARGB32, QImage::Format_RGBA64}) {
            QImage source(9, 7, format); source.fill(QColor(40, 70, 90, 127));
            const auto path = root.filePath(QString::number(int(format)) + ".png");
            QVERIFY(source.save(path, "PNG"));
            QImage output;
            QVERIFY(readRgbaOutput(path, source.size(), format, 4096, invalid, output).succeeded());
            QCOMPARE(output, source);
            const auto original = output;
            QCOMPARE(readRgbaOutput(path, QSize(8, 7), format, 4096, invalid, output).error, invalid);
            QCOMPARE(readRgbaOutput(path, source.size(), format, 1, invalid, output).error, invalid);
            const auto other = format == QImage::Format_ARGB32 ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
            QCOMPARE(readRgbaOutput(path, source.size(), other, 4096, invalid, output).error, invalid);
            QCOMPARE(output, original);
        }
        QImage rgb(9, 7, QImage::Format_RGB32); rgb.fill(Qt::red);
        const auto path = root.filePath("rgb.png"); QVERIFY(rgb.save(path));
        QImage output;
        QCOMPARE(readRgbaOutput(path, rgb.size(), QImage::Format_ARGB32, 4096, invalid, output).error, invalid);
        QVERIFY(output.isNull());
    }
    void storeLockIsHeldThroughCallerScopeAndReleasedOnFailure() {
        QTemporaryDir root; QVERIFY(root.isValid());
        QLockFile competing(root.filePath("inference.lock")); competing.setStaleLockTime(0);
        {
            InferenceAccess access(root.path());
            QElapsedTimer timer; timer.start();
            const auto result = access.acquire(ModelId::PortraitMatting, nullptr, timer, 1000, "timeout");
            QVERIFY(!result.succeeded()); // No assets, but the inference scope still owns its lock.
            QVERIFY(!competing.tryLock(0));
        }
        QVERIFY(competing.tryLock(0));
    }
    void lockWaitCanCancelAndTimeoutWithoutStealingOwner() {
        QTemporaryDir root; QVERIFY(root.isValid());
        QLockFile owner(root.filePath("inference.lock")); owner.setStaleLockTime(0);
        QVERIFY(owner.tryLock(0));
        std::atomic_bool cancel{false};
        auto waiting = std::async(std::launch::async, [&] {
            InferenceAccess access(root.path()); QElapsedTimer timer; timer.start();
            return access.acquire(ModelId::PortraitMatting, &cancel, timer, 2000, "timeout");
        });
        const bool didWait = waiting.wait_for(std::chrono::milliseconds(75)) == std::future_status::timeout;
        cancel.store(true);
        const bool completed = waiting.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
        if (!completed) owner.unlock(); // Clean up before asserting, even on regression.
        const auto result = waiting.get();
        QVERIFY(didWait); QVERIFY(completed); QVERIFY(result.cancelled);
        InferenceAccess access(root.path()); QElapsedTimer timer; timer.start();
        QCOMPARE(access.acquire(ModelId::PortraitMatting, nullptr, timer, -1, "timeout").error, QStringLiteral("timeout"));
        QVERIFY(owner.isLocked());
    }
    void prelaunchCancellationAndDeadlineDoNotNeedWorkerOrModels() {
        QTemporaryDir root; QVERIFY(root.isValid());
        QElapsedTimer deadline; deadline.start();
        const WorkerRunOptions options{ModelId::Inpainting, WorkerProtocol::Inpainting,
            -1, QStringLiteral("deadline"), &deadline};
        std::atomic_bool cancel{true};
        QVERIFY(runWorker({}, root.path(), options, &cancel).cancelled);
        QCOMPARE(runWorker({}, root.path(), options, nullptr).error, QStringLiteral("deadline"));
        QVERIFY(QFile::exists(root.filePath("request.json")));
    }
    void traceOutcomesDistinguishFailureCancellationAndTimeout() {
        QTemporaryDir root;
        QTemporaryDir traces;
        QVERIFY(root.isValid() && traces.isValid());
        janus::base::PerfOptions settings;
        settings.outputDirectory = traces.path();
        settings.sampleProcess = false;
        janus::base::PerfSession capture(settings);
        QVERIFY(capture.started());
        QElapsedTimer deadline; deadline.start();
        const WorkerRunOptions options{ModelId::Inpainting, WorkerProtocol::Inpainting,
            -1, QStringLiteral("deadline"), &deadline};
        std::atomic_bool cancel{true};
        QVERIFY(runWorker({}, root.path(), options, &cancel).cancelled);
        QCOMPARE(runWorker({}, root.path(), options, nullptr).error, QStringLiteral("deadline"));
        {
            QLockFile owner(root.filePath("inference.lock")); owner.setStaleLockTime(0);
            QVERIFY(owner.tryLock(0));
            InferenceAccess access(root.path());
            QVERIFY(access.acquire(ModelId::PortraitMatting, &cancel, deadline, 1000, "timeout").cancelled);
            QCOMPARE(access.acquire(ModelId::PortraitMatting, nullptr, deadline, -1, "timeout").error, QStringLiteral("timeout"));
        }
        {
            InferenceAccess access(root.path());
            QVERIFY(!access.acquire(ModelId::PortraitMatting, nullptr, deadline, 1000, "timeout").succeeded());
        }
        QImage output;
        QCOMPARE(readRgbaOutput(root.filePath("missing.png"), QSize(4, 4), QImage::Format_ARGB32,
            4096, "invalid", output).error, QStringLiteral("invalid"));
        {
            janus::base::PerfScope propagation("cancel_propagation");
            setTraceOutcome(propagation, Result{{}, true});
        }
        const auto report = capture.stop();
        QVERIFY2(report.complete, qPrintable(report.error));
        QFile raw(report.rawPath); QVERIFY(raw.open(QIODevice::ReadOnly));
        QMap<QString, QStringList> outcomes;
        auto collect = [&](const QJsonObject& record) {
            if (record.value("kind") == "scope")
                outcomes[record.value("name").toString()].append(record.value("outcome").toString());
        };
        for (const auto& line : raw.readAll().split('\n')) {
            const auto record = QJsonDocument::fromJson(line).object();
            if (record.value("kind") != "batch") { collect(record); continue; }
            QByteArray payload;
            QVERIFY(janus::base::perf_detail::decodeTraceBatch(record, payload));
            for (const auto& nested : payload.split('\n')) {
                if (nested.isEmpty()) continue;
                const auto event = QJsonDocument::fromJson(nested);
                QVERIFY(event.isObject());
                collect(event.object());
            }
        }
        QCOMPARE(outcomes.value("ai.worker_request"), QStringList({"cancelled", "timeout"}));
        QCOMPARE(outcomes.value("ai.lock_and_verify"), QStringList({"cancelled", "timeout", "failed"}));
        QCOMPARE(outcomes.value("ai.inference_lock_wait"), QStringList({"cancelled", "timeout", "ok"}));
        QCOMPARE(outcomes.value("ai.host_asset_verify"), QStringList({"failed"}));
        QCOMPARE(outcomes.value("ai.output_png_validate_decode"), QStringList({"failed"}));
        QCOMPARE(outcomes.value("cancel_propagation"), QStringList({"cancelled"}));
    }

    void runWorkerRealOrtRoundTripAllProtocols() {
        JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
        const QString runtimeSha = janus::ai::test::sha256Hex(runtimePath);

        // Protocol 1: Matting (modnet)
        {
            const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
            QVERIFY(QFileInfo::exists(modelPath));
            QTemporaryDir job;
            QVERIFY(job.isValid());
            const QString inPath = job.filePath(QStringLiteral("in.png"));
            const QString outPath = job.filePath(QStringLiteral("matte.png"));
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
            QVERIFY(input.save(inPath, "PNG"));

            const QJsonObject req{
                {QStringLiteral("protocol"), 1},
                {QStringLiteral("modelId"), QStringLiteral("modnet")},
                {QStringLiteral("modelPath"), modelPath},
                {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(modelPath)},
                {QStringLiteral("runtimePath"), runtimePath},
                {QStringLiteral("runtimeSha256"), runtimeSha},
                {QStringLiteral("inputPath"), inPath},
                {QStringLiteral("outputPath"), outPath},
                {QStringLiteral("threads"), 2},
            };
            const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Matting, 30000,
                                        QStringLiteral("timeout")};
            const auto res = runWorker(req, job.path(), opts, nullptr);
            QVERIFY2(res.succeeded(), qPrintable(res.error));
            QImage alpha(outPath);
            QCOMPARE(alpha.format(), QImage::Format_Grayscale16);
            QCOMPARE(alpha.size(), QSize(512, 512));
            const auto* row = reinterpret_cast<const quint16*>(alpha.constScanLine(256));
            QVERIFY(row[64] < row[448]);
        }

        // Protocol 2: Super-Resolution (realesr-general-x4v3) + live progress callbacks + readRgbaOutput
        {
            const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-realesr-x4.onnx"));
            QVERIFY(QFileInfo::exists(modelPath));
            QTemporaryDir job;
            QVERIFY(job.isValid());
            const QString inPath = job.filePath(QStringLiteral("in.png"));
            const QString outPath = job.filePath(QStringLiteral("sr.png"));
            QImage input(16, 16, QImage::Format_ARGB32);
            input.fill(qRgba(200, 40, 20, 128));
            QVERIFY(input.save(inPath, "PNG"));

            QList<QPair<int, int>> progressEvents;
            const QJsonObject req{
                {QStringLiteral("protocol"), 2},
                {QStringLiteral("operation"), QStringLiteral("super-resolution")},
                {QStringLiteral("modelId"), QStringLiteral("realesr-general-x4v3")},
                {QStringLiteral("scale"), 4},
                {QStringLiteral("bitDepth"), 8},
                {QStringLiteral("modelPath"), modelPath},
                {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(modelPath)},
                {QStringLiteral("runtimePath"), runtimePath},
                {QStringLiteral("runtimeSha256"), runtimeSha},
                {QStringLiteral("inputPath"), inPath},
                {QStringLiteral("outputPath"), outPath},
                {QStringLiteral("threads"), 2},
            };
            const WorkerRunOptions opts{ModelId::SuperResolution, WorkerProtocol::SuperResolution, 30000,
                                        QStringLiteral("timeout"), nullptr, 1,
                                        [&](int done, int total) { progressEvents.append({done, total}); }};
            const auto res = runWorker(req, job.path(), opts, nullptr);
            QVERIFY2(res.succeeded(), qPrintable(res.error));
            QCOMPARE(progressEvents, (QList<QPair<int, int>>{{0, 1}, {1, 1}}));
            QImage decoded;
            const auto readRes = readRgbaOutput(outPath, QSize(64, 64), QImage::Format_ARGB32,
                                                16LL * 1024 * 1024, QStringLiteral("invalid"), decoded);
            QVERIFY2(readRes.succeeded(), qPrintable(readRes.error));
            QCOMPARE(decoded.size(), QSize(64, 64));
        }

        // Protocol 3: Inpainting (lama-fp32) + readRgbaOutput
        {
            const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-lama.onnx"));
            QVERIFY(QFileInfo::exists(modelPath));
            QTemporaryDir job;
            QVERIFY(job.isValid());
            const QString inPath = job.filePath(QStringLiteral("in.png"));
            const QString maskPath = job.filePath(QStringLiteral("mask.png"));
            const QString outPath = job.filePath(QStringLiteral("inpaint.png"));
            QImage input(512, 512, QImage::Format_ARGB32);
            const QRgb original = qRgba(30, 140, 210, 200);
            input.fill(original);
            QImage mask(512, 512, QImage::Format_Grayscale8);
            mask.fill(0);
            for (int y = 200; y < 300; ++y)
                std::fill(mask.scanLine(y) + 200, mask.scanLine(y) + 300, uchar(255));
            QVERIFY(input.save(inPath, "PNG"));
            QVERIFY(mask.save(maskPath, "PNG"));

            const QJsonObject req{
                {QStringLiteral("protocol"), 3},
                {QStringLiteral("operation"), QStringLiteral("inpaint")},
                {QStringLiteral("modelId"), QStringLiteral("lama-fp32")},
                {QStringLiteral("bitDepth"), 8},
                {QStringLiteral("modelPath"), modelPath},
                {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(modelPath)},
                {QStringLiteral("runtimePath"), runtimePath},
                {QStringLiteral("runtimeSha256"), runtimeSha},
                {QStringLiteral("inputPath"), inPath},
                {QStringLiteral("maskPath"), maskPath},
                {QStringLiteral("outputPath"), outPath},
                {QStringLiteral("threads"), 2},
            };
            const WorkerRunOptions opts{ModelId::Inpainting, WorkerProtocol::Inpainting, 30000,
                                        QStringLiteral("timeout")};
            const auto res = runWorker(req, job.path(), opts, nullptr);
            QVERIFY2(res.succeeded(), qPrintable(res.error));
            QImage decoded;
            const auto readRes = readRgbaOutput(outPath, QSize(512, 512), QImage::Format_ARGB32,
                                                16LL * 1024 * 1024, QStringLiteral("invalid"), decoded);
            QVERIFY2(readRes.succeeded(), qPrintable(readRes.error));
            QCOMPARE(decoded.pixel(10, 10), original);
            const QRgb inpainted = decoded.pixel(250, 250);
            QVERIFY(qAbs(qRed(inpainted) - 128) <= 1);
            QCOMPARE(qAlpha(inpainted), 200);
        }

        // Protocol 4: OCR (ppocr-v4) + parseOcrWorkerOutput
        {
            const QString detPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-ocr-det.onnx"));
            const QString recPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-ocr-rec.onnx"));
            QVERIFY(QFileInfo::exists(detPath) && QFileInfo::exists(recPath));
            QTemporaryDir job;
            QVERIFY(job.isValid());
            const QString inPath = job.filePath(QStringLiteral("in.png"));
            const QString outPath = job.filePath(QStringLiteral("ocr.json"));
            QImage input(64, 64, QImage::Format_RGB888);
            input.fill(Qt::white);
            QPainter painter(&input);
            painter.fillRect(16, 16, 16, 16, Qt::black);
            painter.end();
            QVERIFY(input.save(inPath, "PNG"));

            const QJsonObject req{
                {QStringLiteral("protocol"), 4},
                {QStringLiteral("operation"), QStringLiteral("ocr")},
                {QStringLiteral("modelId"), QStringLiteral("ppocr-v4-zh-Hans")},
                {QStringLiteral("modelPath"), detPath},
                {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(detPath)},
                {QStringLiteral("recModelPath"), recPath},
                {QStringLiteral("recModelSha256"), janus::ai::test::sha256Hex(recPath)},
                {QStringLiteral("runtimePath"), runtimePath},
                {QStringLiteral("runtimeSha256"), runtimeSha},
                {QStringLiteral("inputPath"), inPath},
                {QStringLiteral("outputPath"), outPath},
                {QStringLiteral("threads"), 2},
            };
            const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Ocr, 30000,
                                        QStringLiteral("timeout")};
            const auto res = runWorker(req, job.path(), opts, nullptr);
            QVERIFY2(res.succeeded(), qPrintable(res.error));
            QFile outFile(outPath);
            QVERIFY(outFile.open(QIODevice::ReadOnly));
            const auto ocr = janus::ai::parseOcrWorkerOutput(outFile.readAll(), input.size());
            QVERIFY2(ocr.succeeded(), qPrintable(ocr.error));
            QCOMPARE(ocr.text, QStringLiteral("aba"));
            QCOMPARE(ocr.lines.size(), 1);
            QVERIFY(std::abs(ocr.lines.first().score - 0.90) < 0.01);
        }
    }

    void runWorkerRealOrtPerfSidecarCapture() {
        JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
        const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY(QFileInfo::exists(modelPath));

        ScopedEnvVar enableEnv("JANUS_PERF_DISABLE", "0");
        QTemporaryDir job;
        QTemporaryDir traces;
        QVERIFY(job.isValid() && traces.isValid());

        janus::base::PerfOptions settings;
        settings.outputDirectory = traces.path();
        settings.sampleProcess = false;
        janus::base::PerfSession capture(settings);
        QVERIFY(capture.started());

        const QString inPath = job.filePath(QStringLiteral("in.png"));
        const QString outPath = job.filePath(QStringLiteral("matte.png"));
        QImage input(32, 32, QImage::Format_RGB888);
        input.fill(Qt::white);
        QVERIFY(input.save(inPath, "PNG"));

        const QJsonObject req{
            {QStringLiteral("protocol"), 1},
            {QStringLiteral("modelId"), QStringLiteral("modnet")},
            {QStringLiteral("modelPath"), modelPath},
            {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(modelPath)},
            {QStringLiteral("runtimePath"), runtimePath},
            {QStringLiteral("runtimeSha256"), janus::ai::test::sha256Hex(runtimePath)},
            {QStringLiteral("inputPath"), inPath},
            {QStringLiteral("outputPath"), outPath},
            {QStringLiteral("threads"), 2},
        };
        const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Matting, 30000,
                                    QStringLiteral("timeout")};
        const auto res = runWorker(req, job.path(), opts, nullptr);
        QVERIFY2(res.succeeded(), qPrintable(res.error));

        const auto report = capture.stop();
        QVERIFY2(report.complete, qPrintable(report.error));

        QDirIterator traceFiles(traces.path(), {QStringLiteral("trace.json")}, QDir::Files,
                                QDirIterator::Subdirectories);
        bool foundWorkerTrace = false;
        while (traceFiles.hasNext()) {
            QFile file(traceFiles.next());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto doc = QJsonDocument::fromJson(file.readAll()).object();
            const auto events = doc.value(QStringLiteral("traceEvents")).toArray();
            bool isAiWorker = false;
            for (const auto& val : events) {
                const auto ev = val.toObject();
                if (ev.value(QStringLiteral("name")) == QLatin1String("process_name")
                    && ev.value(QStringLiteral("args")).toObject().value(QStringLiteral("name"))
                           == QLatin1String("ai-worker")) {
                    isAiWorker = true;
                    break;
                }
            }
            if (!isAiWorker) continue;
            foundWorkerTrace = true;
            const auto janusMeta = doc.value(QStringLiteral("janus")).toObject();
            QCOMPARE(janusMeta.value(QStringLiteral("complete")).toBool(false), true);
            QCOMPARE(janusMeta.value(QStringLiteral("droppedEvents")).toString(), QStringLiteral("0"));
        }
        QVERIFY2(foundWorkerTrace, "Expected preserved ai-worker trace.json sidecar");
    }

    void multiEpFailureFallsBackToCpuWithRealOrt() {
        JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
        const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY(QFileInfo::exists(modelPath));

        QTemporaryDir root;
        QTemporaryDir job;
        QVERIFY(root.isValid() && job.isValid());
        const QString modelDir = root.filePath(QStringLiteral("modnet"));
        QVERIFY(QDir().mkpath(modelDir));
        const QString stagedModel = modelDir + QStringLiteral("/modnet-portrait.onnx");
        QVERIFY(QFile::copy(modelPath, stagedModel));
        const QString inPath = job.filePath(QStringLiteral("in.png"));
        const QString outPath = job.filePath(QStringLiteral("matte.png"));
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
        QVERIFY(input.save(inPath, "PNG"));

        const QString runtimeSha = janus::ai::test::sha256Hex(runtimePath);
        const QJsonObject req{
            {QStringLiteral("protocol"), 1},
            {QStringLiteral("modelId"), QStringLiteral("modnet")},
            {QStringLiteral("modelPath"), stagedModel},
            {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(stagedModel)},
            {QStringLiteral("runtimePath"), runtimePath},
            {QStringLiteral("runtimeSha256"), runtimeSha},
            {QStringLiteral("cpuRuntimePath"), runtimePath},
            {QStringLiteral("cpuRuntimeSha256"), runtimeSha},
            {QStringLiteral("provider"), QStringLiteral("openvino")},
            {QStringLiteral("deviceId"), 0},
            {QStringLiteral("deviceName"), QStringLiteral("Synthetic Unavailable EP")},
            {QStringLiteral("inputPath"), inPath},
            {QStringLiteral("outputPath"), outPath},
            {QStringLiteral("threads"), 2},
        };
        const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Matting, 30000,
                                    QStringLiteral("timeout")};
        const auto res = runWorker(req, job.path(), opts, nullptr);
        QVERIFY2(res.succeeded(), qPrintable(res.error));
        QImage alpha(outPath);
        QVERIFY(!alpha.isNull());
        QCOMPARE(alpha.size(), QSize(512, 512));
        const DeviceStatus ds = deviceStatus(root.path());
        QVERIFY(ds.valid && !ds.ok);
        QVERIFY(!ds.error.isEmpty());
    }

#ifdef Q_OS_MACOS
    void coremlProviderRoundTripOnMacOS() {
        JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
        const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY(QFileInfo::exists(modelPath));

        QTemporaryDir root;
        QTemporaryDir job;
        QVERIFY(root.isValid() && job.isValid());
        const QString modelDir = root.filePath(QStringLiteral("modnet"));
        QVERIFY(QDir().mkpath(modelDir));
        const QString stagedModel = modelDir + QStringLiteral("/modnet-portrait.onnx");
        QVERIFY(QFile::copy(modelPath, stagedModel));
        const QString inPath = job.filePath(QStringLiteral("in.png"));
        const QString outPath = job.filePath(QStringLiteral("matte.png"));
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
        QVERIFY(input.save(inPath, "PNG"));

        const QString runtimeSha = janus::ai::test::sha256Hex(runtimePath);
        const QJsonObject req{
            {QStringLiteral("protocol"), 1},
            {QStringLiteral("modelId"), QStringLiteral("modnet")},
            {QStringLiteral("modelPath"), stagedModel},
            {QStringLiteral("modelSha256"), janus::ai::test::sha256Hex(stagedModel)},
            {QStringLiteral("runtimePath"), runtimePath},
            {QStringLiteral("runtimeSha256"), runtimeSha},
            {QStringLiteral("cpuRuntimePath"), runtimePath},
            {QStringLiteral("cpuRuntimeSha256"), runtimeSha},
            {QStringLiteral("provider"), QStringLiteral("coreml")},
            {QStringLiteral("deviceId"), 0},
            {QStringLiteral("deviceName"), QStringLiteral("Apple CoreML")},
            {QStringLiteral("inputPath"), inPath},
            {QStringLiteral("outputPath"), outPath},
            {QStringLiteral("threads"), 2},
        };
        const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Matting, 30000,
                                    QStringLiteral("timeout")};
        const auto res = runWorker(req, job.path(), opts, nullptr);
        QVERIFY2(res.succeeded(), qPrintable(res.error));
        QImage alpha(outPath);
        QVERIFY(!alpha.isNull());
        QCOMPARE(alpha.size(), QSize(512, 512));
        const auto* row = reinterpret_cast<const quint16*>(alpha.constScanLine(256));
        QVERIFY(row[64] < row[448]);
    }
#endif

    // FM-08: Host WorkerDaemonManager reaps cancelled daemon immediately and spawns
    // a clean sandboxed daemon on the very next request.
    void warmDaemonRecoversAfterCancellation() {
        JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
        const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

        ScopedEnvVar fastIdle("JANUS_AI_DAEMON_IDLE_MS", "300");
        QTemporaryDir job1, job2;
        QVERIFY(job1.isValid() && job2.isValid());

        QImage input(32, 32, QImage::Format_RGB888);
        input.fill(Qt::white);
        const QString in1 = job1.filePath(QStringLiteral("in.png"));
        const QString in2 = job2.filePath(QStringLiteral("in.png"));
        QVERIFY(input.save(in1, "PNG") && input.save(in2, "PNG"));

        const QString modelSha = janus::ai::test::sha256Hex(modelPath);
        const QString runtimeSha = janus::ai::test::sha256Hex(runtimePath);
        auto makeReq = [&](const QString& inP, const QString& outP) {
            return QJsonObject{
                {QStringLiteral("protocol"), 1},
                {QStringLiteral("modelId"), QStringLiteral("modnet")},
                {QStringLiteral("modelPath"), modelPath},
                {QStringLiteral("modelSha256"), modelSha},
                {QStringLiteral("runtimePath"), runtimePath},
                {QStringLiteral("runtimeSha256"), runtimeSha},
                {QStringLiteral("inputPath"), inP},
                {QStringLiteral("outputPath"), outP},
                {QStringLiteral("threads"), 2},
            };
        };

        const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Matting, 30000,
                                    QStringLiteral("timeout")};
        std::atomic_bool preCancel{true};
        const auto cancelledRes = runWorker(
            makeReq(in1, job1.filePath(QStringLiteral("out.png"))), job1.path(), opts, &preCancel);
        QVERIFY(cancelledRes.cancelled);

        // Next clean request must succeed via fresh warm daemon.
        const QString out2 = job2.filePath(QStringLiteral("out.png"));
        const auto okRes = runWorker(makeReq(in2, out2), job2.path(), opts, nullptr);
        QVERIFY2(okRes.succeeded(), qPrintable(okRes.error));
        QVERIFY(QFileInfo::exists(out2));
    }

    // F-B2: Sweeping inter-request sleep directly across the warm daemon Idle-TTL _Exit(0)
    // deadline must never surface an empty-stdout NormalExit(0) protocol mismatch.
    void warmDaemonSurvivesIdleTtlBoundaryRaceWithoutEmptyExit0() {
        JANUS_REQUIRE_ORT_RUNTIME(runtimePath);
        const QString modelPath = janus::ai::test::fixtureAiPath(QStringLiteral("tiny-modnet.onnx"));
        QVERIFY2(QFileInfo::exists(modelPath), qPrintable(modelPath));

        ScopedEnvVar tightIdle("JANUS_AI_DAEMON_IDLE_MS", "60");
        QTemporaryDir job;
        QVERIFY(job.isValid());
        const QString inPath = job.filePath(QStringLiteral("in.png"));
        QImage input(32, 32, QImage::Format_RGB888);
        input.fill(Qt::white);
        QVERIFY(input.save(inPath, "PNG"));

        const QString modelSha = janus::ai::test::sha256Hex(modelPath);
        const QString runtimeSha = janus::ai::test::sha256Hex(runtimePath);
        const WorkerRunOptions opts{ModelId::PortraitMatting, WorkerProtocol::Matting, 30000,
                                    QStringLiteral("timeout")};

        for (int i = 0; i < 24; ++i) {
            if (i > 0)
                QTest::qSleep(56 + (i % 10)); // 56..65 ms directly straddles the 60 ms Idle-TTL deadline
            const QString outPath = job.filePath(QStringLiteral("ttl_out_%1.png").arg(i));
            const QJsonObject req{
                {QStringLiteral("protocol"), 1},
                {QStringLiteral("modelId"), QStringLiteral("modnet")},
                {QStringLiteral("modelPath"), modelPath},
                {QStringLiteral("modelSha256"), modelSha},
                {QStringLiteral("runtimePath"), runtimePath},
                {QStringLiteral("runtimeSha256"), runtimeSha},
                {QStringLiteral("inputPath"), inPath},
                {QStringLiteral("outputPath"), outPath},
                {QStringLiteral("threads"), 2},
            };
            const auto res = runWorker(req, job.path(), opts, nullptr);
            QVERIFY2(res.succeeded(),
                     qPrintable(QStringLiteral("iter=%1 err=%2").arg(i).arg(res.error)));
            QVERIFY(QFileInfo::exists(outPath));
        }
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AiWorkerClient, AiWorkerClientTest)
#include "AiWorkerClientTest.moc"
