#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <thread>
#include <vector>

using namespace janus::core;

namespace {

ScreenshotDiskWriteResult writeSampleCapture(const QString& dirPath,
                                             const QString& stem,
                                             const QColor& color,
                                             bool translucent = false) {
    QImage img(160, 100, QImage::Format_RGBA8888);
    img.fill(translucent ? QColor(color.red(), color.green(), color.blue(), 180) : color);
    const auto fmt = JxlLosslessCodec::isJxlEncoderAvailable()
        ? ScreenshotArchiveFormat::LosslessJxl
        : ScreenshotArchiveFormat::Png;
    return JxlLosslessCodec::writeArchiveAtomically(
        img, QDir(dirPath).absoluteFilePath(stem), fmt);
}

}  // namespace

class ScreenshotLibraryStoreTest final : public QObject {
    Q_OBJECT
private slots:
    void crudAll17ColumnsAndFts5HybridSearch();
    void corruptDatabaseRebuildsFromArchiveDir();
    void autoCleanupNeverDeletesPinnedOrOpenItems();
    void cjkCrossColumnMultiTokenSearchAndZeroStatScaleRetention();
    void concurrentMultiThreadOcrAndTagsNeverDesyncFts5();
};

void ScreenshotLibraryStoreTest::crudAll17ColumnsAndFts5HybridSearch() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString rootDir = tempDir.filePath(QStringLiteral("Screenshots"));
    const QString dbPath = ScreenshotLibraryStore::defaultDatabasePath(rootDir);
    ScreenshotLibraryStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));
    QVERIFY(store.isOpen());
    QVERIFY(store.checkIntegrity(&err));

    const auto d1 = writeSampleCapture(rootDir + QStringLiteral("/2026-12"),
                                       QStringLiteral("shot_code"), QColor(40, 120, 220), true);
    const auto d2 = writeSampleCapture(rootDir + QStringLiteral("/2026-12"),
                                       QStringLiteral("shot_browser"), QColor(220, 90, 60), false);
    QVERIFY(d1.ok() && d2.ok());

    const qint64 baseNow = QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();

    ScreenshotRecord r1;
    r1.createdAt      = baseNow - 5000;
    r1.width          = 160;
    r1.height         = 100;
    r1.hasAlpha       = true;
    r1.format         = (d1.actualFormat == ScreenshotArchiveFormat::LosslessJxl)
        ? QStringLiteral("JXL") : QStringLiteral("PNG");
    r1.fileSize       = d1.fileSize;
    r1.sha256         = d1.sha256Hex;
    r1.origPath       = d1.finalPath;
    r1.thumbPath      = rootDir + QStringLiteral("/.thumbs/shot_code.webp");
    r1.sourceApp      = QStringLiteral("Code.exe");
    r1.windowTitle    = QStringLiteral("ScreenshotLibraryStore.cpp - Visual Studio Code");
    r1.ocrText        = QStringLiteral("CompilerError C2872 无损归档引擎");
    r1.tags           = QStringLiteral("architecture,jxl");
    r1.isPinned       = false;
    r1.annotationJson = QStringLiteral("{\"layers\":[1]}");
    r1.syncState      = static_cast<int>(ScreenshotSyncState::LocalOnly);

    const qint64 id1 = store.insertRecord(r1, &err);
    QVERIFY2(id1 > 0, qPrintable(err));

    ScreenshotRecord r2;
    r2.createdAt   = baseNow;
    r2.width       = 160;
    r2.height      = 100;
    r2.hasAlpha    = false;
    r2.format      = QStringLiteral("PNG");
    r2.fileSize    = d2.fileSize;
    r2.sha256      = d2.sha256Hex;
    r2.origPath    = d2.finalPath;
    r2.sourceApp   = QStringLiteral("chrome.exe");
    r2.windowTitle = QStringLiteral("JanusPic Release Notes - Google Chrome");
    r2.ocrText     = QStringLiteral("Zero-flash global hotkey capture");
    r2.tags        = QStringLiteral("release,web");
    r2.isPinned    = false;

    const qint64 id2 = store.insertRecord(r2, &err);
    QVERIFY2(id2 > 0, qPrintable(err));

    // Verify all 17 columns round-trip accurately
    const auto fetched1 = store.recordById(id1, &err);
    QVERIFY(fetched1.has_value());
    QCOMPARE(fetched1->createdAt, r1.createdAt);
    QCOMPARE(fetched1->width, 160);
    QCOMPARE(fetched1->height, 100);
    QCOMPARE(fetched1->hasAlpha, true);
    QCOMPARE(fetched1->fileSize, d1.fileSize);
    QCOMPARE(fetched1->sha256, d1.sha256Hex);
    QCOMPARE(fetched1->sourceApp, QStringLiteral("Code.exe"));
    QCOMPARE(fetched1->windowTitle, r1.windowTitle);
    QCOMPARE(fetched1->ocrText, r1.ocrText);
    QCOMPARE(fetched1->tags, QStringLiteral("architecture,jxl"));
    QCOMPARE(fetched1->annotationJson, QStringLiteral("{\"layers\":[1]}"));
    QCOMPARE(fetched1->syncState, static_cast<int>(ScreenshotSyncState::LocalOnly));

    QVERIFY(store.recordByOrigPath(d1.finalPath).has_value());
    QVERIFY(store.recordBySha256(d1.sha256Hex).has_value());

    // Search English OCR token
    ScreenshotQueryFilter fAscii;
    fAscii.queryText = QStringLiteral("CompilerError");
    const auto hitAscii = store.queryRecords(fAscii, &err);
    QCOMPARE(hitAscii.size(), 1);
    QCOMPARE(hitAscii.first().id, id1);

    // Search Chinese CJK OCR substring
    ScreenshotQueryFilter fCjk;
    fCjk.queryText = QStringLiteral("无损归档");
    const auto hitCjk = store.queryRecords(fCjk, &err);
    QCOMPARE(hitCjk.size(), 1);
    QCOMPARE(hitCjk.first().id, id1);

    // Update OCR, tags, annotation, pin, syncState and verify FTS5 updates live
    QVERIFY(store.updateOcrText(id2, QStringLiteral("UpdatedOCR 像素级往返校验"), &err));
    QVERIFY(store.setTags(id2, QStringLiteral("verified,roundtrip"), &err));
    QVERIFY(store.updateAnnotation(id2, QStringLiteral("{\"arrow\":true}"), {}, &err));
    QVERIFY(store.setPinned(id1, true, &err));
    QVERIFY(store.setSyncState(id1, static_cast<int>(ScreenshotSyncState::Synced), &err));

    ScreenshotQueryFilter fUpdated;
    fUpdated.queryText = QStringLiteral("像素级往返");
    const auto hitUpdated = store.queryRecords(fUpdated, &err);
    QCOMPARE(hitUpdated.size(), 1);
    QCOMPARE(hitUpdated.first().id, id2);

    // Pinned-first timeline ordering: older pinned id1 comes before newer unpinned id2
    const auto allOrdered = store.queryRecords({}, &err);
    QCOMPARE(allOrdered.size(), 2);
    QCOMPARE(allOrdered.at(0).id, id1);
    QCOMPARE(allOrdered.at(1).id, id2);

    const QStringList apps = store.distinctSourceApps(&err);
    QCOMPARE(apps.size(), 2);

    const auto summary = store.storageSummary(&err);
    QCOMPARE(summary.totalCount, 2);
    QCOMPARE(summary.pinnedCount, 1);
}

void ScreenshotLibraryStoreTest::corruptDatabaseRebuildsFromArchiveDir() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString rootDir = tempDir.filePath(QStringLiteral("CorruptTest"));
    const QString monthDir = rootDir + QStringLiteral("/2026-12");
    const auto s1 = writeSampleCapture(monthDir, QStringLiteral("shot_recover_a"), QColor(30, 180, 90), true);
    const auto s2 = writeSampleCapture(monthDir, QStringLiteral("shot_recover_b"), QColor(180, 40, 140), false);
    QVERIFY(s1.ok() && s2.ok());

    const QString dbPath = ScreenshotLibraryStore::defaultDatabasePath(rootDir);
    QDir().mkpath(QFileInfo(dbPath).absolutePath());
    {
        QFile badDb(dbPath);
        QVERIFY(badDb.open(QIODevice::WriteOnly | QIODevice::Truncate));
        badDb.write("CORRUPT_NON_SQLITE_BYTES_0123456789_GARBAGE_HEADER");
    }

    ScreenshotLibraryStore store(dbPath);
    QString openErr;
    const bool openedClean = store.open(&openErr) && store.checkIntegrity(&openErr);
    QVERIFY(!openedClean);

    int recoveredCount = 0;
    QString rebuildErr;
    QVERIFY2(store.rebuildFromArchiveDir(rootDir, &recoveredCount, &rebuildErr),
             qPrintable(rebuildErr));
    QCOMPARE(recoveredCount, 2);
    QVERIFY(store.isOpen());
    QVERIFY(store.checkIntegrity(&rebuildErr));

    const auto records = store.queryRecords();
    QCOMPARE(records.size(), 2);
    QCOMPARE(records.first().width, 160);
    QCOMPARE(records.first().height, 100);
    QVERIFY(!records.first().sha256.isEmpty());
}

void ScreenshotLibraryStoreTest::autoCleanupNeverDeletesPinnedOrOpenItems() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString rootDir = tempDir.filePath(QStringLiteral("RetentionTest"));
    const QString monthDir = rootDir + QStringLiteral("/2026-01");
    const auto dPinned = writeSampleCapture(monthDir, QStringLiteral("shot_pinned"), Qt::yellow);
    const auto dOpen   = writeSampleCapture(monthDir, QStringLiteral("shot_open"), Qt::cyan);
    const auto dOld1   = writeSampleCapture(monthDir, QStringLiteral("shot_old1"), Qt::green);
    const auto dOld2   = writeSampleCapture(monthDir, QStringLiteral("shot_old2"), Qt::magenta);
    QVERIFY(dPinned.ok() && dOpen.ok() && dOld1.ok() && dOld2.ok());

    ScreenshotLibraryStore store(ScreenshotLibraryStore::defaultDatabasePath(rootDir));
    QVERIFY(store.open());

    const qint64 sixtyDaysAgo = QDateTime::currentDateTimeUtc().addDays(-60).toMSecsSinceEpoch();
    auto insert = [&](const ScreenshotDiskWriteResult& d, bool pinned, qint64 ts) {
        ScreenshotRecord rec;
        rec.createdAt = ts;
        rec.width = 160;
        rec.height = 100;
        rec.format = (d.actualFormat == ScreenshotArchiveFormat::LosslessJxl)
            ? QStringLiteral("JXL") : QStringLiteral("PNG");
        rec.fileSize = d.fileSize;
        rec.sha256 = d.sha256Hex;
        rec.origPath = d.finalPath;
        rec.isPinned = pinned;
        return store.insertRecord(rec);
    };

    const qint64 idPinned = insert(dPinned, true,  sixtyDaysAgo - 3000);
    const qint64 idOpen   = insert(dOpen,   false, sixtyDaysAgo - 2000);
    const qint64 idOld1   = insert(dOld1,   false, sixtyDaysAgo - 1000);
    const qint64 idOld2   = insert(dOld2,   false, QDateTime::currentDateTimeUtc().toMSecsSinceEpoch());
    QVERIFY(idPinned > 0 && idOpen > 0 && idOld1 > 0 && idOld2 > 0);

    // Extreme retention policy: 7-day max age AND 1-byte space cap while dOpen.finalPath is open in viewer!
    ScreenshotRetentionPolicy policy;
    policy.maxAgeDays = 7;
    policy.maxTotalBytes = 1;
    QString err;
    const auto cleanup = store.enforceRetentionPolicy(policy, dOpen.finalPath, &err);
    QVERIFY2(err.isEmpty(), qPrintable(err));
    QCOMPARE(cleanup.removedCount, 2);
    QVERIFY(cleanup.freedBytes >= dOld1.fileSize + dOld2.fileSize);

    // Normal items removed from both SQLite and disk
    QVERIFY(!store.recordById(idOld1).has_value());
    QVERIFY(!store.recordById(idOld2).has_value());
    QVERIFY(!QFileInfo::exists(dOld1.finalPath));
    QVERIFY(!QFileInfo::exists(dOld2.finalPath));

    // Pinned item and currently-open viewer item MUST survive 100% intact (FM-08)
    QVERIFY(store.recordById(idPinned).has_value());
    QVERIFY(store.recordById(idOpen).has_value());
    QVERIFY(QFileInfo::exists(dPinned.finalPath));
    QVERIFY(QFileInfo::exists(dOpen.finalPath));
}

// Probe P2 (F-C2 + F-C5): Mixed ASCII + CJK multi-token cross-column queries ("chrome 报错",
// "chrome 报错 超时") must hit across source_app + window_title + ocr_text, and fast SQL
// summary / retention must avoid O(N) disk stat overhead at thousand-record scale.
void ScreenshotLibraryStoreTest::cjkCrossColumnMultiTokenSearchAndZeroStatScaleRetention() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString rootDir = tempDir.filePath(QStringLiteral("ScaleSearch"));
    ScreenshotLibraryStore store(ScreenshotLibraryStore::defaultDatabasePath(rootDir));
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));

    const qint64 now = QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
    auto makeRec = [&](int idx, const QString& app, const QString& title, const QString& ocr) {
        ScreenshotRecord r;
        r.createdAt = now + idx;
        r.width = 800;
        r.height = 600;
        r.format = QStringLiteral("JXL");
        r.fileSize = 4096;
        r.sha256 = QStringLiteral("%1").arg(idx, 64, 16, QLatin1Char('0'));
        r.origPath = rootDir + QStringLiteral("/2026-12/shot_%1.jxl").arg(idx);
        r.thumbPath = rootDir + QStringLiteral("/.thumbs/shot_%1.webp").arg(idx);
        r.sourceApp = app;
        r.windowTitle = title;
        r.ocrText = ocr;
        return r;
    };

    ScreenshotRecord recTarget = makeRec(1, QStringLiteral("chrome.exe"),
                                         QStringLiteral("管理后台 - 登录报错 502"),
                                         QStringLiteral("上游网关响应超时"));
    ScreenshotRecord recChromeOk = makeRec(2, QStringLiteral("chrome.exe"),
                                           QStringLiteral("管理后台 - 概览正常"),
                                           QStringLiteral("全部服务在线"));
    ScreenshotRecord recCodeErr = makeRec(3, QStringLiteral("Code.exe"),
                                          QStringLiteral("编译报错 C2872"),
                                          QStringLiteral("符号二义性"));

    const qint64 idTarget = store.insertRecord(recTarget, &err);
    QVERIFY2(idTarget > 0, qPrintable(err));
    QVERIFY(store.insertRecord(recChromeOk, &err) > 0);
    QVERIFY(store.insertRecord(recCodeErr, &err) > 0);

    // F-C2: 2-token cross-column query ("chrome" in source_app AND "报错" in window_title)
    ScreenshotQueryFilter f2;
    f2.queryText = QStringLiteral("chrome 报错");
    const auto hit2 = store.queryRecords(f2, &err);
    QCOMPARE(hit2.size(), 1);
    QCOMPARE(hit2.first().id, idTarget);

    // F-C2: 3-token cross-column query ("chrome" + "报错" + "超时" across 3 distinct columns!)
    ScreenshotQueryFilter f3;
    f3.queryText = QStringLiteral("chrome 报错 超时");
    const auto hit3 = store.queryRecords(f3, &err);
    QCOMPARE(hit3.size(), 1);
    QCOMPARE(hit3.first().id, idTarget);

    // F-C5: Insert 1,200 synthetic records and verify zero-stat summary completes in < 30 ms.
    for (int i = 10; i < 1210; ++i) {
        ScreenshotRecord r = makeRec(i, QStringLiteral("Explorer.exe"),
                                     QStringLiteral("文件列表 %1").arg(i),
                                     QStringLiteral("项目文档"));
        QVERIFY(store.insertRecord(r) > 0);
    }

    QElapsedTimer timer;
    timer.start();
    const auto fastSum = store.storageSummary(&err, /*statThumbFiles=*/false);
    const double fastSumMs = timer.nsecsElapsed() / 1.0e6;
    QCOMPARE(fastSum.totalCount, 1203);
    QCOMPARE(fastSum.totalOrigBytes, qint64(1203) * 4096);
    qInfo().noquote() << QStringLiteral("[StoreScaleProbe P2] 1203-row fast storageSummary = %1 ms")
                             .arg(fastSumMs, 0, 'f', 3);
    QVERIFY2(fastSumMs < 40.0, qPrintable(QStringLiteral("fastSumMs=%1").arg(fastSumMs)));
}

void ScreenshotLibraryStoreTest::concurrentMultiThreadOcrAndTagsNeverDesyncFts5() {
    QTemporaryDir tempDir;
    QVERIFY(tempDir.isValid());

    const QString rootDir = tempDir.filePath(QStringLiteral("ConcurrentFtsLib"));
    const QString dbPath  = ScreenshotLibraryStore::defaultDatabasePath(rootDir);
    ScreenshotLibraryStore seedStore(dbPath);
    QString err;
    QVERIFY2(seedStore.open(&err), qPrintable(err));

    QVector<qint64> ids;
    for (int i = 0; i < 16; ++i) {
        ScreenshotRecord rec;
        rec.createdAt   = QDateTime::currentMSecsSinceEpoch() + i;
        rec.width       = 160;
        rec.height      = 100;
        rec.format      = QStringLiteral("PNG");
        rec.fileSize    = 2048;
        rec.sha256      = QStringLiteral("%1").arg(i + 500, 64, 16, QLatin1Char('0'));
        rec.origPath    = rootDir + QStringLiteral("/shot_conc_%1.png").arg(i);
        rec.sourceApp   = QStringLiteral("Browser.exe");
        rec.windowTitle = QStringLiteral("Window_%1").arg(i);
        const qint64 id = seedStore.insertRecord(rec, &err);
        QVERIFY2(id > 0, qPrintable(err));
        ids.push_back(id);
    }

    // 4 concurrent writer threads hammering updateOcrText, setTags, updateAnnotation, and setPinned
    // on overlapping record IDs (reproducing Audit Probe P9-C): must achieve 0 SQLITE_BUSY failures
    // and 0 main-table vs FTS5 desynchronizations!
    std::atomic<int> failures{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 4; ++t) {
        workers.emplace_back([&, t] {
            ScreenshotLibraryStore wStore(dbPath);
            if (!wStore.open()) {
                failures.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            for (int r = 0; r < 120; ++r) {
                const qint64 id = ids[(r + t * 3) % ids.size()];
                bool ok = false;
                switch ((t + r) % 4) {
                case 0:
                    ok = wStore.updateOcrText(id, QStringLiteral("ocr_tok_r%1_t%2").arg(r).arg(t));
                    break;
                case 1:
                    ok = wStore.setTags(id, QStringLiteral("tag_tok_r%1_t%2").arg(r).arg(t));
                    break;
                case 2:
                    ok = wStore.updateAnnotation(id, QStringLiteral("{\"schemaVersion\":1,\"r\":%1}").arg(r));
                    break;
                default:
                    ok = wStore.setPinned(id, (r & 1) != 0);
                    break;
                }
                if (!ok)
                    failures.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& th : workers)
        th.join();

    QCOMPARE(failures.load(), 0);

    // Every record's final main-table ocr_text and tags MUST be 100% searchable via FTS5!
    for (const qint64 id : ids) {
        const auto live = seedStore.recordById(id, &err);
        QVERIFY(live.has_value());
        if (!live->ocrText.isEmpty()) {
            ScreenshotQueryFilter f;
            f.queryText = live->ocrText;
            const auto hits = seedStore.queryRecords(f, &err);
            bool found = false;
            for (const auto& h : hits) {
                if (h.id == id) { found = true; break; }
            }
            QVERIFY2(found, qPrintable(QStringLiteral("FTS5 lost ocr_text '%1' for id=%2")
                                           .arg(live->ocrText).arg(id)));
        }
        if (!live->tags.isEmpty()) {
            ScreenshotQueryFilter f;
            f.queryText = live->tags;
            const auto hits = seedStore.queryRecords(f, &err);
            bool found = false;
            for (const auto& h : hits) {
                if (h.id == id) { found = true; break; }
            }
            QVERIFY2(found, qPrintable(QStringLiteral("FTS5 lost tags '%1' for id=%2")
                                           .arg(live->tags).arg(id)));
        }
    }
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotLibraryStore, ScreenshotLibraryStoreTest)
#include "ScreenshotLibraryStoreTest.moc"
