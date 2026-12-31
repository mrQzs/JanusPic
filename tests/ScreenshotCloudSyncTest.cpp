#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IScreenshotCloudSyncProvider.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/ScreenshotPostPipeline.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

using namespace janus;

namespace {

class FakeContentAddressedCloudProvider final : public core::IScreenshotCloudSyncProvider {
public:
    bool                     remoteEnabled       = true;
    bool                     failDedupeCheck     = false;
    bool                     failBundleUpload    = false;
    std::atomic_bool*        triggerCancelInStep = nullptr;
    std::function<void()>    onDuringBundleUpload;

    mutable std::mutex       mutex;
    QSet<QString>            remoteBlobSha256s;
    QHash<qint64, QByteArray> remoteMetadataByRecordId;
    int                      dedupeCheckCalls    = 0;
    int                      uploadBundleCalls   = 0;
    int                      uploadedBlobCount   = 0;
    int                      skippedBlobCount    = 0;

    QString providerId() const override { return QStringLiteral("fake-cas-cloud"); }
    bool isRemoteSyncEnabled() const noexcept override { return remoteEnabled; }

    core::CloudDedupeCheckResult checkExistsBySha256(
        const QString& sha256Hex,
        const std::atomic_bool* cancel) override {
        if (triggerCancelInStep)
            triggerCancelInStep->store(true, std::memory_order_release);
        if (cancel && cancel->load(std::memory_order_acquire))
            return {};

        std::lock_guard<std::mutex> lock(mutex);
        ++dedupeCheckCalls;
        core::CloudDedupeCheckResult res;
        if (failDedupeCheck) {
            res.ok = false;
            res.error = QStringLiteral("Simulated remote SHA-256 index timeout.");
            return res;
        }
        res.ok = true;
        const QString norm = sha256Hex.trimmed().toLower();
        res.alreadyExistsRemotely = remoteBlobSha256s.contains(norm);
        if (res.alreadyExistsRemotely)
            res.remoteObjectId = QStringLiteral("cas://blobs/") + norm;
        return res;
    }

    core::CloudUploadResult uploadBundle(
        const core::ScreenshotCloudSyncBundle& bundle,
        bool skipOriginalBlobUpload,
        const std::atomic_bool* cancel) override {
        if (cancel && cancel->load(std::memory_order_acquire))
            return {};

        if (onDuringBundleUpload) {
            auto hookCopy = onDuringBundleUpload;
            hookCopy();
        }

        std::lock_guard<std::mutex> lock(mutex);
        ++uploadBundleCalls;
        core::CloudUploadResult res;
        if (failBundleUpload) {
            res.ok = false;
            res.error = QStringLiteral("Simulated remote storage HTTP 503.");
            return res;
        }

        const QString norm = bundle.sha256Hex.trimmed().toLower();
        if (skipOriginalBlobUpload) {
            ++skippedBlobCount;
            res.deduplicatedBlob = true;
        } else {
            if (!QFileInfo::exists(bundle.origPath)) {
                res.ok = false;
                res.error = QStringLiteral("Local original file missing during upload.");
                return res;
            }
            ++uploadedBlobCount;
            remoteBlobSha256s.insert(norm);
        }
        remoteMetadataByRecordId.insert(bundle.recordId, bundle.metadataJson);
        res.ok = true;
        res.remoteObjectId = QStringLiteral("cas://blobs/") + norm;
        return res;
    }
};

core::ScreenshotRecord archiveSampleToStore(core::ScreenshotLibraryStore& store,
                                            const QString& rootDir,
                                            const QString& stem,
                                            const QImage& img,
                                            const QString& windowTitle,
                                            const QString& tags = {}) {
    const QString baseNoExt = QDir(rootDir).absoluteFilePath(stem);
    const auto disk = core::JxlLosslessCodec::writeArchiveAtomically(
        img, baseNoExt, core::ScreenshotArchiveFormat::LosslessJxl);
    core::ScreenshotRecord rec;
    if (!disk.ok())
        return rec;

    rec.createdAt   = QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
    rec.width       = img.width();
    rec.height      = img.height();
    rec.hasAlpha    = disk.hasAlpha;
    rec.format      = (disk.actualFormat == core::ScreenshotArchiveFormat::LosslessJxl)
        ? QStringLiteral("JXL")
        : QStringLiteral("PNG");
    rec.fileSize    = disk.fileSize;
    rec.sha256      = disk.sha256Hex;
    rec.origPath    = disk.finalPath;
    rec.sourceApp   = QStringLiteral("JanusTest");
    rec.windowTitle = windowTitle;
    rec.tags        = tags;
    rec.syncState   = static_cast<int>(core::ScreenshotSyncState::LocalOnly);
    store.insertRecord(rec);
    return rec;
}

}  // namespace

class ScreenshotCloudSyncTest final : public QObject {
    Q_OBJECT

private slots:
    void localOnlyDefaultPerformsZeroRemoteCalls();
    void sha256DeduplicationSkipsRedundantOriginalBlobUpload();
    void uploadFailureMissingFileCancelAndCrashRecovery();
    void postPipelineAutoTriggersRegisteredCloudSyncProvider();
    void postSyncMetadataMutationsAutoDirtyAndConcurrentEditDuringUploadPreservesPending();
};

void ScreenshotCloudSyncTest::localOnlyDefaultPerformsZeroRemoteCalls() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(tempDir.path());

    core::ScreenshotLibraryStore store(dbPath);
    QVERIFY(store.open());

    QImage img(80, 60, QImage::Format_RGBA8888);
    img.fill(QColor(32, 140, 210, 255));
    const auto rec = archiveSampleToStore(store, tempDir.path(), QStringLiteral("local_1"), img,
                                          QStringLiteral("Local Window"));
    QVERIFY(rec.id > 0);

    core::ScreenshotCloudSyncCoordinator coord(dbPath);
    QVERIFY(coord.provider() != nullptr);
    QCOMPARE(coord.provider()->providerId(), QStringLiteral("local-only"));
    QVERIFY(!coord.isRemoteSyncEnabled());

    // Enqueue, single sync, and batch sync are all zero-network no-ops keeping LocalOnly (0).
    QVERIFY(!coord.enqueueRecord(rec.id));
    const auto single = coord.syncRecord(rec.id);
    QVERIFY(single.ok);
    QCOMPARE(single.finalState, core::ScreenshotSyncState::LocalOnly);

    const auto batch = coord.syncPendingBatch();
    QCOMPARE(batch.attemptedCount, 0);

    const auto reloaded = store.recordById(rec.id);
    QVERIFY(reloaded.has_value());
    QCOMPARE(reloaded->syncState, static_cast<int>(core::ScreenshotSyncState::LocalOnly));
}

void ScreenshotCloudSyncTest::sha256DeduplicationSkipsRedundantOriginalBlobUpload() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(tempDir.path());

    core::ScreenshotLibraryStore store(dbPath);
    QVERIFY(store.open());

    QImage img(96, 72, QImage::Format_RGBA8888);
    img.fill(QColor(18, 92, 168, 200));

    // Record #1 & Record #2 have identical clean image content (identical SHA-256)
    const auto rec1 = archiveSampleToStore(store, tempDir.path(), QStringLiteral("dedupe_1"), img,
                                           QStringLiteral("Window One"), QStringLiteral("alpha"));
    const auto rec2 = archiveSampleToStore(store, tempDir.path(), QStringLiteral("dedupe_2"), img,
                                           QStringLiteral("Window Two"), QStringLiteral("beta"));
    QVERIFY(rec1.id > 0 && rec2.id > 0);
    QCOMPARE(rec1.sha256, rec2.sha256);

    auto cloud = std::make_shared<FakeContentAddressedCloudProvider>();
    core::ScreenshotCloudSyncCoordinator coord(dbPath, cloud);
    QVERIFY(coord.isRemoteSyncEnabled());

    // 1) Enqueue and upload Record #1 -> uploads original blob once
    QVERIFY(coord.enqueueRecord(rec1.id));
    QCOMPARE(store.recordById(rec1.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::PendingUpload));

    const auto out1 = coord.syncRecord(rec1.id);
    QVERIFY(out1.ok);
    QVERIFY(!out1.deduplicatedBlob);
    QCOMPARE(out1.finalState, core::ScreenshotSyncState::Synced);
    QCOMPARE(cloud->uploadedBlobCount, 1);
    QCOMPARE(cloud->skippedBlobCount, 0);

    // Re-enqueuing an already-Synced record without forceEvenIfSynced keeps Synced state
    QVERIFY(coord.enqueueRecord(rec1.id, /*forceEvenIfSynced=*/false));
    QCOMPARE(store.recordById(rec1.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::Synced));

    // 2) Update Record #1's non-destructive annotation + OCR text and force re-sync,
    //    AND enqueue duplicate-SHA256 Record #2 -> batch sync skips BOTH original blob uploads!
    QVERIFY(store.updateAnnotation(rec1.id, QStringLiteral("{\"schemaVersion\":1,\"items\":[{\"type\":\"rect\"}]}")));
    QVERIFY(store.updateOcrText(rec1.id, QString::fromUtf8("增量元数据同步测试")));
    QVERIFY(coord.enqueueRecord(rec1.id, /*forceEvenIfSynced=*/true));
    QVERIFY(coord.enqueueRecord(rec2.id));

    const auto batch = coord.syncPendingBatch(16);
    QCOMPARE(batch.attemptedCount, 2);
    QCOMPARE(batch.syncedCount, 2);
    QCOMPARE(batch.deduplicatedCount, 2);
    QCOMPARE(batch.failedCount, 0);

    // Original lossless .jxl blob was uploaded ONLY ONCE across all 3 syncs!
    QCOMPARE(cloud->uploadedBlobCount, 1);
    QCOMPARE(cloud->skippedBlobCount, 2);

    QCOMPARE(store.recordById(rec1.id)->syncState, static_cast<int>(core::ScreenshotSyncState::Synced));
    QCOMPARE(store.recordById(rec2.id)->syncState, static_cast<int>(core::ScreenshotSyncState::Synced));

    // Verify remote metadata JSON for Record #1 reflects updated annotationJson & ocrText
    const QJsonObject metaObj = QJsonDocument::fromJson(cloud->remoteMetadataByRecordId.value(rec1.id)).object();
    QCOMPARE(metaObj.value(QStringLiteral("schemaVersion")).toInt(), 1);
    QCOMPARE(metaObj.value(QStringLiteral("sha256")).toString(), rec1.sha256);
    QCOMPARE(metaObj.value(QStringLiteral("ocrText")).toString(), QString::fromUtf8("增量元数据同步测试"));
    QVERIFY(metaObj.value(QStringLiteral("annotationJson")).toString().contains(QStringLiteral("rect")));
}

void ScreenshotCloudSyncTest::uploadFailureMissingFileCancelAndCrashRecovery() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(tempDir.path());

    core::ScreenshotLibraryStore store(dbPath);
    QVERIFY(store.open());

    QImage imgA(64, 64, QImage::Format_RGBA8888);
    imgA.fill(QColor(200, 60, 50, 255));
    QImage imgB(64, 64, QImage::Format_RGBA8888);
    imgB.fill(QColor(50, 180, 90, 255));
    QImage imgC(64, 64, QImage::Format_RGBA8888);
    imgC.fill(QColor(90, 70, 210, 255));

    const auto recA = archiveSampleToStore(store, tempDir.path(), QStringLiteral("neg_a"), imgA, QStringLiteral("A"));
    const auto recB = archiveSampleToStore(store, tempDir.path(), QStringLiteral("neg_b"), imgB, QStringLiteral("B"));
    const auto recC = archiveSampleToStore(store, tempDir.path(), QStringLiteral("neg_c"), imgC, QStringLiteral("C"));

    auto cloud = std::make_shared<FakeContentAddressedCloudProvider>();
    core::ScreenshotCloudSyncCoordinator coord(dbPath, cloud);

    // 1) Invalid record id rejected explicitly
    QVERIFY(!coord.syncRecord(999999).ok);

    // 2) Remote HTTP 503 failure transitions PendingUpload -> Uploading -> Error (4), then retry succeeds
    QVERIFY(coord.enqueueRecord(recA.id));
    cloud->failBundleUpload = true;
    const auto failOut = coord.syncRecord(recA.id);
    QVERIFY(!failOut.ok);
    QCOMPARE(failOut.finalState, core::ScreenshotSyncState::Error);
    QVERIFY(!failOut.error.isEmpty());
    QCOMPARE(store.recordById(recA.id)->syncState, static_cast<int>(core::ScreenshotSyncState::Error));

    // Batch without retryErrors skips Error (4)
    cloud->failBundleUpload = false;
    QCOMPARE(coord.syncPendingBatch(16, /*retryErrors=*/false).attemptedCount, 0);
    // Batch with retryErrors=true recovers Error (4) -> Synced (3)
    const auto retried = coord.syncPendingBatch(16, /*retryErrors=*/true);
    QCOMPARE(retried.attemptedCount, 1);
    QCOMPARE(retried.syncedCount, 1);
    QCOMPARE(store.recordById(recA.id)->syncState, static_cast<int>(core::ScreenshotSyncState::Synced));

    // 3) Cooperative mid-operation cancel rolls Uploading (2) back to PendingUpload (1) (never stuck!)
    QVERIFY(coord.enqueueRecord(recB.id));
    std::atomic_bool cancelToken{false};
    cloud->triggerCancelInStep = &cancelToken;
    const auto cancelledOut = coord.syncRecord(recB.id, &cancelToken);
    QVERIFY(cancelledOut.cancelled);
    QCOMPARE(cancelledOut.finalState, core::ScreenshotSyncState::PendingUpload);
    QCOMPARE(store.recordById(recB.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::PendingUpload));
    cloud->triggerCancelInStep = nullptr;

    // 4) Crash recovery: row left stuck in Uploading (2) is reset to PendingUpload (1) and synced
    QVERIFY(store.setSyncState(recB.id, static_cast<int>(core::ScreenshotSyncState::Uploading)));
    const auto crashBatch = coord.syncPendingBatch(16);
    QCOMPARE(crashBatch.recoveredStale, 1);
    QCOMPARE(crashBatch.syncedCount, 1);
    QCOMPARE(store.recordById(recB.id)->syncState, static_cast<int>(core::ScreenshotSyncState::Synced));

    // 5) Missing local original file on disk transitions cleanly to Error (4) without invoking uploadBundle
    QVERIFY(QFile::remove(recC.origPath));
    const int prevUploadCalls = cloud->uploadBundleCalls;
    const auto missingOut = coord.syncRecord(recC.id);
    QVERIFY(!missingOut.ok);
    QCOMPARE(missingOut.finalState, core::ScreenshotSyncState::Error);
    QCOMPARE(cloud->uploadBundleCalls, prevUploadCalls);
    QCOMPARE(store.recordById(recC.id)->syncState, static_cast<int>(core::ScreenshotSyncState::Error));
}

void ScreenshotCloudSyncTest::postPipelineAutoTriggersRegisteredCloudSyncProvider() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString libRoot = tempDir.filePath(QStringLiteral("PipelineSyncLib"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("PipelineCloudSync"));
    cfg.set(QStringLiteral("screenshot/library/dir"), libRoot);
    cfg.set(QStringLiteral("screenshot/library/autoOcrIndex"), false);
    cfg.set(QStringLiteral("screenshot/cloudSync/enabled"), true);
    cfg.sync();

    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    FakeContentAddressedCloudProvider cloud;
    ctx.services()->registerService<core::IScreenshotCloudSyncProvider>(&cloud);

    uikit::ScreenshotPostPipeline pipeline(&ctx);
    QSignalSpy syncSpy(&pipeline, &uikit::ScreenshotPostPipeline::cloudSyncCompleted);

    QImage shot(100, 80, QImage::Format_RGBA8888);
    shot.fill(QColor(45, 160, 120, 255));
    QVERIFY(pipeline.submit(shot, shot, {}, /*copyToClipboard=*/false, /*archiveToLibrary=*/true) > 0);
    pipeline.waitForIdle();
    QTRY_COMPARE_WITH_TIMEOUT(syncSpy.count(), 1, 5000);

    QCOMPARE(cloud.uploadedBlobCount, 1);
    core::ScreenshotLibraryStore store(core::ScreenshotLibraryStore::defaultDatabasePath(libRoot));
    QVERIFY(store.open());
    const auto all = store.queryRecords();
    QCOMPARE(all.size(), 1);
    QCOMPARE(all.first().syncState, static_cast<int>(core::ScreenshotSyncState::Synced));

    ctx.services()->unregisterService<core::IScreenshotCloudSyncProvider>();
}

void ScreenshotCloudSyncTest::postSyncMetadataMutationsAutoDirtyAndConcurrentEditDuringUploadPreservesPending() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());
    const QString dbPath = core::ScreenshotLibraryStore::defaultDatabasePath(tempDir.path());

    core::ScreenshotLibraryStore store(dbPath);
    QVERIFY(store.open());

    QImage imgLocal(72, 54, QImage::Format_RGBA8888);
    imgLocal.fill(QColor(80, 90, 100, 255));
    const auto localRec = archiveSampleToStore(store, tempDir.path(), QStringLiteral("stay_local"), imgLocal,
                                               QStringLiteral("Local Window"));

    // 1) LocalOnly (0) records stay LocalOnly (0) across all metadata edits when cloud sync is unused.
    QVERIFY(store.updateAnnotation(localRec.id, QStringLiteral("{\"schemaVersion\":1,\"items\":[]}")));
    QVERIFY(store.setPinned(localRec.id, true));
    QVERIFY(store.setTags(localRec.id, QStringLiteral("local-tag")));
    QVERIFY(store.updateOcrText(localRec.id, QStringLiteral("local ocr")));
    QCOMPARE(store.recordById(localRec.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::LocalOnly));

    // 2) Once a record is Synced (3), direct store mutations (annotation / pin / tags / OCR)
    //    automatically mark it PendingUpload (1) so syncPendingBatch() syncs fresh metadata
    //    without requiring callers to manually invoke enqueueRecord(..., true).
    QImage imgCloud(88, 64, QImage::Format_RGBA8888);
    imgCloud.fill(QColor(24, 140, 210, 255));
    const auto cloudRec = archiveSampleToStore(store, tempDir.path(), QStringLiteral("auto_dirty"), imgCloud,
                                               QStringLiteral("Cloud Window"));

    auto cloud = std::make_shared<FakeContentAddressedCloudProvider>();
    core::ScreenshotCloudSyncCoordinator coord(dbPath, cloud);
    QVERIFY(coord.enqueueRecord(cloudRec.id));
    QVERIFY(coord.syncRecord(cloudRec.id).ok);
    QCOMPARE(store.recordById(cloudRec.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::Synced));
    QCOMPARE(cloud->uploadedBlobCount, 1);

    // Direct store.setPinned & store.setTags (as called by ScreenshotLibraryWindow) -> PendingUpload (1)
    QVERIFY(store.setPinned(cloudRec.id, true));
    QCOMPARE(store.recordById(cloudRec.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::PendingUpload));
    QVERIFY(store.setTags(cloudRec.id, QStringLiteral("release,m3")));

    const auto dirtyBatch = coord.syncPendingBatch(16);
    QCOMPARE(dirtyBatch.attemptedCount, 1);
    QCOMPARE(dirtyBatch.syncedCount, 1);
    QCOMPARE(dirtyBatch.deduplicatedCount, 1);
    QCOMPARE(cloud->uploadedBlobCount, 1); // Blob was NOT re-uploaded!
    const QJsonObject metaAfterPin =
        QJsonDocument::fromJson(cloud->remoteMetadataByRecordId.value(cloudRec.id)).object();
    QCOMPARE(metaAfterPin.value(QStringLiteral("isPinned")).toBool(), true);
    QCOMPARE(metaAfterPin.value(QStringLiteral("tags")).toString(), QStringLiteral("release,m3"));

    // 3) Concurrent annotation edit arriving mid-upload (while sync_state == Uploading (2)):
    //    compareAndSetSyncState must NOT clobber the concurrent PendingUpload back to Synced,
    //    and the next syncPendingBatch() must push the newly edited annotation JSON!
    QVERIFY(store.updateAnnotation(cloudRec.id, QStringLiteral("{\"v\":1,\"step\":\"initial\"}")));
    QCOMPARE(store.recordById(cloudRec.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::PendingUpload));

    const QString concurrentJson = QStringLiteral("{\"v\":1,\"step\":\"edited_during_upload\"}");
    bool duringUploadHookFired = false;
    cloud->onDuringBundleUpload = [&]() {
        if (duringUploadHookFired)
            return;
        duringUploadHookFired = true;
        core::ScreenshotLibraryStore concurrentWriter(dbPath);
        if (concurrentWriter.open()) {
            concurrentWriter.updateAnnotation(cloudRec.id, concurrentJson);
        }
    };

    const auto raceOut = coord.syncRecord(cloudRec.id);
    QVERIFY(raceOut.ok);
    // Because concurrentWriter mutated the row while Uploading (2), finalState stays PendingUpload (1)!
    QCOMPARE(raceOut.finalState, core::ScreenshotSyncState::PendingUpload);
    QCOMPARE(store.recordById(cloudRec.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::PendingUpload));

    // Next batch picks up the concurrent edit and settles cleanly to Synced (3)!
    const auto followUp = coord.syncPendingBatch(16);
    QCOMPARE(followUp.attemptedCount, 1);
    QCOMPARE(followUp.syncedCount, 1);
    QCOMPARE(followUp.deduplicatedCount, 1);
    QCOMPARE(cloud->uploadedBlobCount, 1);
    QCOMPARE(store.recordById(cloudRec.id)->syncState,
             static_cast<int>(core::ScreenshotSyncState::Synced));
    const QJsonObject finalMeta =
        QJsonDocument::fromJson(cloud->remoteMetadataByRecordId.value(cloudRec.id)).object();
    QCOMPARE(finalMeta.value(QStringLiteral("annotationJson")).toString(), concurrentJson);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotCloudSync, ScreenshotCloudSyncTest)
#include "ScreenshotCloudSyncTest.moc"
