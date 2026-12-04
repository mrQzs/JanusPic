#include "janus/ai/ModelStore.h"
#include <QtTest>
#include <QtConcurrent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <future>

using namespace janus::ai;

class AiModelStoreTest : public QObject {
    Q_OBJECT
private slots:
    void catalogPinsCompleteAssets() {
        QSet<QString> ids, paths;
        for (auto id : {ModelId::GeneralMatting, ModelId::PortraitMatting, ModelId::SuperResolution, ModelId::Inpainting}) {
            const auto& spec = modelSpec(id);
            QCOMPARE(spec.model, id);
            QVERIFY(!ids.contains(spec.id));
            QVERIFY(!paths.contains(modelPath(id)));
            ids.insert(spec.id);
            paths.insert(modelPath(id));
            QVERIFY(!spec.id.isEmpty());
            QVERIFY(spec.asset.size > 1000000);
            QCOMPARE(spec.asset.sha256.size(), 64);
            QVERIFY(spec.asset.url.startsWith(QStringLiteral("https://")));
            QVERIFY(!downloadDescription(id).isEmpty());
        }
        QVERIFY(!runtimeSpec().files.isEmpty());
        QCOMPARE(runtimeSpec().archive.sha256.size(), 64);
    }
    // B7-T1:占用读数只看文件大小;残留只认已知形态,用户放进模型目录的别的文件不动。
    void footprintLeftoversRemoveAndRelocate() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString root = tmp.filePath(QStringLiteral("a"));
        const auto sized = [](const QString& path, qint64 size) {
            QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QVERIFY(f.resize(size));
        };
        for (const auto& asset : runtimeSpec().files)
            sized(QFileInfo(runtimePath(root)).absolutePath() + QLatin1Char('/') + asset.fileName, asset.size);
        sized(modelPath(ModelId::SuperResolution, root), modelSpec(ModelId::SuperResolution).asset.size);
        sized(modelPath(ModelId::PortraitMatting, root), 1000);   // 下载到一半
        QCOMPARE(runtimeFootprint(root).state, AssetState::Ready);
        QCOMPARE(modelFootprint(ModelId::SuperResolution, root).state, AssetState::Ready);
        QCOMPARE(modelFootprint(ModelId::PortraitMatting, root).state, AssetState::Broken);
        QCOMPARE(modelFootprint(ModelId::PortraitMatting, root).bytes, qint64(1000));
        QCOMPARE(modelFootprint(ModelId::Inpainting, root).state, AssetState::Missing);

        sized(root + QStringLiteral("/runtime-download.zip"), 10);
        sized(root + QStringLiteral("/onnxruntime-1.0.0/onnxruntime.dll"), 5);
        sized(QFileInfo(modelPath(ModelId::PortraitMatting, root)).absolutePath() + QStringLiteral("/tmp.part"), 7);
        sized(root + QStringLiteral("/notes.txt"), 3);   // 不是我们的
        QCOMPARE(leftoverPaths(root).size(), 3);
        QCOMPARE(leftoverBytes(root), qint64(22));
        QVERIFY(removeLeftovers(root));
        QVERIFY(leftoverPaths(root).isEmpty());
        QVERIFY(QFileInfo::exists(root + QStringLiteral("/notes.txt")));

        QVERIFY(removeModel(ModelId::PortraitMatting, root));
        QCOMPARE(modelFootprint(ModelId::PortraitMatting, root).state, AssetState::Missing);

        const QString moved = tmp.filePath(QStringLiteral("b"));
        QVERIFY(relocate(root, moved).succeeded());
        QCOMPARE(runtimeFootprint(moved).state, AssetState::Ready);
        QCOMPARE(modelFootprint(ModelId::SuperResolution, moved).state, AssetState::Ready);
        QCOMPARE(runtimeFootprint(root).state, AssetState::Missing);
        QVERIFY(removeRuntime(moved));
        QCOMPARE(runtimeFootprint(moved).state, AssetState::Missing);
    }
    void missingAndCancelledAreExplicit() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(!status(ModelId::PortraitMatting, root.path()).available);
        QVERIFY(!verify(ModelId::PortraitMatting, nullptr, root.path()).succeeded());
        std::atomic_bool cancelled{true};
        const auto installed = install(ModelId::PortraitMatting, &cancelled, root.path());
        QVERIFY(installed.cancelled);
        const auto inferred = inferMatte(QImage(4, 4, QImage::Format_RGB32),
            ModelId::PortraitMatting, &cancelled, root.path());
        QVERIFY(inferred.cancelled);
        QVERIFY(inferred.matte.isNull());
    }
    void installationRejectsFileRootWithoutNetwork() {
        QTemporaryDir temporary;
        QFile file(temporary.filePath(QStringLiteral("not-a-directory")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("untouched");
        file.close();
        const auto result = install(ModelId::PortraitMatting, nullptr, file.fileName());
        QVERIFY(!result.succeeded());
        QVERIFY(!result.error.isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("untouched"));
    }
    void realModelsAndInstaller_data() {
        QTest::addColumn<int>("model");
        QTest::newRow("portrait-alpha") << int(ModelId::PortraitMatting);
        QTest::newRow("complex-background") << int(ModelId::GeneralMatting);
    }
    void realModelsAndInstaller() {
        const QString assets = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
        if (assets.isEmpty()) QSKIP("Set JANUS_AI_SMOKE_ASSETS to audited local assets for real CPU inference.");
        QFETCH(int, model);
        const auto id = ModelId(model);
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto& spec = modelSpec(id);
        QVERIFY(QDir().mkpath(QFileInfo(modelPath(id, root.path())).absolutePath()));
        QVERIFY(QFile::copy(QDir(assets).filePath(spec.asset.fileName), modelPath(id, root.path())));
        QVERIFY(QFile::copy(QDir(assets).filePath(runtimeSpec().archive.fileName),
                           root.filePath(QStringLiteral("runtime-download.zip"))));
        // With both authenticated downloads pre-seeded, exercise the real ZIP
        // whitelist installer and atomic extraction completely offline.
        const auto installed = install(id, nullptr, root.path());
        QVERIFY2(installed.succeeded(), qPrintable(installed.error));
        QVERIFY(status(id, root.path()).available);
        QVERIFY(verify(id, nullptr, root.path()).succeeded());
        const QImage source(QDir(assets).filePath(QStringLiteral("samples/portrait-pexels-5965592.jpg")));
        QVERIFY(!source.isNull());
        // QFuture::waitForFinished can steal a queued task onto this GUI/main
        // thread. A real background thread is part of the inference contract.
        auto future = std::async(std::launch::async, [=, &root] { return inferMatte(source, id, nullptr, root.path()); });
        const auto output = future.get();
        QVERIFY2(output.succeeded(), qPrintable(output.error));
        QVERIFY(!output.matte.isNull());
        QCOMPARE(output.matte.format(), QImage::Format_Grayscale16);
        qsizetype transparent = 0, opaque = 0, partial = 0;
        for (int y = 0; y < output.matte.height(); ++y) {
            const auto* row = reinterpret_cast<const quint16*>(output.matte.constScanLine(y));
            for (int x = 0; x < output.matte.width(); ++x) {
                if (row[x] < 655) ++transparent;
                else if (row[x] > 64880) ++opaque;
                else ++partial;
            }
        }
        const qsizetype pixels = qsizetype(output.matte.width()) * output.matte.height();
        QVERIFY(transparent > pixels / 10);
        QVERIFY(opaque > pixels / 10);
        QVERIFY(partial > 100);
        // A same-sized replacement still passes metadata status, but must fail
        // the actual integrity gate and never reach inference.
        QFile corrupt(modelPath(id, root.path()));
        QVERIFY(corrupt.open(QIODevice::ReadWrite));
        QVERIFY(corrupt.seek(0));
        QVERIFY(corrupt.write("BAD!") == 4);
        corrupt.close();
        QVERIFY(!verify(id, nullptr, root.path()).succeeded());
    }
    void v2CatalogAndWorkerOverrideContract() {
        QFile catalogFile(QStringLiteral(":/janus-ai/model-assets.json"));
        QVERIFY(catalogFile.open(QIODevice::ReadOnly));
        const QJsonObject rootObj = QJsonDocument::fromJson(catalogFile.readAll()).object();
        QCOMPARE(rootObj.value(QStringLiteral("schemaVersion")).toInt(), 2);
        const QJsonObject runtimes = rootObj.value(QStringLiteral("runtimes")).toObject();
        const QJsonObject gpuRuntimes = rootObj.value(QStringLiteral("gpuRuntimes")).toObject();
        for (const QString& triplet : {QStringLiteral("windows-x64"), QStringLiteral("darwin-arm64"),
                                       QStringLiteral("darwin-x64"), QStringLiteral("linux-x64"),
                                       QStringLiteral("linux-arm64"), QStringLiteral("harmony-arm64")}) {
            QVERIFY2(runtimes.contains(triplet), qPrintable(triplet));
            QVERIFY2(gpuRuntimes.contains(triplet), qPrintable(triplet));
        }

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto sized = [](const QString& path, qint64 size) {
            QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QVERIFY(f.resize(size));
        };
        sized(modelPath(ModelId::PortraitMatting, tmp.path()), modelSpec(ModelId::PortraitMatting).asset.size);
        for (const auto& asset : runtimeSpec().files)
            sized(QFileInfo(runtimePath(tmp.path())).absolutePath() + QLatin1Char('/') + asset.fileName, asset.size);

        const bool hadWorker = qEnvironmentVariableIsSet("JANUS_AI_WORKER_PATH");
        const QByteArray prevWorker = qgetenv("JANUS_AI_WORKER_PATH");
        const auto restoreWorker = qScopeGuard([&] {
            if (hadWorker) qputenv("JANUS_AI_WORKER_PATH", prevWorker);
            else qunsetenv("JANUS_AI_WORKER_PATH");
        });

        qputenv("JANUS_AI_WORKER_PATH", tmp.filePath(QStringLiteral("missing-worker")).toUtf8());
        QVERIFY(!status(ModelId::PortraitMatting, tmp.path()).available);

        const QString dummyWorker = tmp.filePath(QStringLiteral("fake-worker"));
        sized(dummyWorker, 16);
        qputenv("JANUS_AI_WORKER_PATH", dummyWorker.toUtf8());
        QVERIFY(status(ModelId::PortraitMatting, tmp.path()).available);

        const bool hadForceCpu = qEnvironmentVariableIsSet("JANUS_AI_FORCE_CPU");
        const QByteArray prevForceCpu = qgetenv("JANUS_AI_FORCE_CPU");
        const auto restoreCpu = qScopeGuard([&] {
            if (hadForceCpu) qputenv("JANUS_AI_FORCE_CPU", prevForceCpu);
            else qunsetenv("JANUS_AI_FORCE_CPU");
        });
        qputenv("JANUS_AI_FORCE_CPU", "1");
        QVERIFY(!executionPlan(tmp.path()).gpu);
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AiModelStore, AiModelStoreTest)
#include "AiModelStoreTest.moc"
