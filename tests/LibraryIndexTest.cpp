#include "janus/core/LibraryIndexStore.h"
#include "janus/core/CoreContext.h"
#include "janus/ui/FileBrowserWindow.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QBuffer>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtConcurrent>
#include <QtTest/QtTest>

using janus::core::KeywordNode;
using janus::core::LibraryFilter;
using janus::core::LibraryIndexStore;
using janus::core::LibraryRoot;
using janus::core::LibraryScanControl;
using janus::core::LibraryScanProgress;
using janus::core::LibraryScanResult;
using janus::core::SavedView;

namespace {

void writeTinyPng(const QString& path, const QColor& color = Qt::red, int w = 12, int h = 12) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(color);
    QVERIFY2(img.save(path, "PNG"), qPrintable(path));
}

void writeTextFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    QCOMPARE(f.write(bytes), qint64(bytes.size()));
    f.close();
}

}  // namespace

class LibraryIndexTest : public QObject {
    Q_OBJECT

private slots:
    // 1. Happy path + incremental scan (add -> unchanged skip -> modify update -> delete prune)
    void incrementalScanTracksAddSkipUpdateAndDelete() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("lib.sqlite"));
        const QString rootDir = tmp.filePath(QStringLiteral("photos"));
        writeTinyPng(rootDir + QStringLiteral("/a.png"), Qt::red, 10, 10);
        writeTinyPng(rootDir + QStringLiteral("/sub/b.png"), Qt::blue, 12, 12);
        writeTextFile(rootDir + QStringLiteral("/notes.txt"), "ignored");

        LibraryIndexStore store(dbPath);
        QString err;
        QVERIFY2(store.open(&err), qPrintable(err));
        QVERIFY(store.checkIntegrity(&err));

        const qint64 rootId = store.addRoot(rootDir, QString(), &err);
        QVERIFY2(rootId > 0, qPrintable(err));

        const QSet<QString> exts = {QStringLiteral("PNG"), QStringLiteral("JPG")};
        const LibraryScanResult r1 = store.scanRoot(rootId, exts);
        QCOMPARE(r1.status, LibraryScanResult::Status::Ok);
        QCOMPARE(r1.scanned, 2);
        QCOMPARE(r1.added, 2);
        QCOMPARE(r1.updated, 0);
        QCOMPARE(r1.skipped, 0);
        QCOMPARE(r1.removed, 0);
        QCOMPARE(store.totalIndexedFiles(), 2);

        const auto beforeMod = store.fileByPath(rootDir + QStringLiteral("/a.png"));
        QVERIFY(beforeMod.has_value());
        const qint64 stableId = beforeMod->id;

        // Second scan with no changes must skip both without rewriting.
        const LibraryScanResult r2 = store.scanRoot(rootId, exts);
        QCOMPARE(r2.status, LibraryScanResult::Status::Ok);
        QCOMPARE(r2.scanned, 2);
        QCOMPARE(r2.added, 0);
        QCOMPARE(r2.updated, 0);
        QCOMPARE(r2.skipped, 2);
        QCOMPARE(r2.removed, 0);

        // Modify a.png (different dimensions -> different file size), delete sub/b.png, add c.png.
        writeTinyPng(rootDir + QStringLiteral("/a.png"), Qt::green, 40, 40);
        QVERIFY(QFile::remove(rootDir + QStringLiteral("/sub/b.png")));
        writeTinyPng(rootDir + QStringLiteral("/c.png"), Qt::yellow, 14, 14);

        const LibraryScanResult r3 = store.scanRoot(rootId, exts);
        QCOMPARE(r3.status, LibraryScanResult::Status::Ok);
        QCOMPARE(r3.added, 1);
        QCOMPARE(r3.updated, 1);
        QCOMPARE(r3.removed, 1);
        QCOMPARE(store.totalIndexedFiles(), 2);

        // Updated file keeps its database ID (critical for preserving keywords/metadata).
        const auto afterMod = store.fileByPath(rootDir + QStringLiteral("/a.png"));
        QVERIFY(afterMod.has_value());
        QCOMPARE(afterMod->id, stableId);
    }

    // 2. Negative path: invalid, empty, file-not-dir, duplicate, and overlapping/nested roots rejected
    void rejectsInvalidDuplicateAndOverlappingRoots() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        LibraryIndexStore store(tmp.filePath(QStringLiteral("lib.sqlite")));
        QVERIFY(store.open());

        QString err;
        QCOMPARE(store.addRoot(QString(), {}, &err), qint64(0));
        QVERIFY(!err.isEmpty());

        QCOMPARE(store.addRoot(tmp.filePath(QStringLiteral("missing_dir")), {}, &err), qint64(0));
        QVERIFY(!err.isEmpty());

        const QString filePath = tmp.filePath(QStringLiteral("not_a_dir.png"));
        writeTinyPng(filePath);
        QCOMPARE(store.addRoot(filePath, {}, &err), qint64(0));
        QVERIFY(!err.isEmpty());

        const QString parentDir = tmp.filePath(QStringLiteral("album"));
        const QString childDir = parentDir + QStringLiteral("/2026");
        QVERIFY(QDir().mkpath(childDir));

        const qint64 id1 = store.addRoot(parentDir, {}, &err);
        QVERIFY(id1 > 0);
        // Exact duplicate
        QCOMPARE(store.addRoot(parentDir, {}, &err), qint64(0));
        QVERIFY(!err.isEmpty());
        // Nested child
        QCOMPARE(store.addRoot(childDir, {}, &err), qint64(0));
        QVERIFY(!err.isEmpty());
        // Remove and re-add child, then parent must be rejected as overlapping.
        QVERIFY(store.removeRoot(id1, &err));
        QVERIFY(!store.removeRoot(id1, &err));   // Already removed
        const qint64 idChild = store.addRoot(childDir, {}, &err);
        QVERIFY(idChild > 0);
        QCOMPARE(store.addRoot(parentDir, {}, &err), qint64(0));
        QVERIFY(!err.isEmpty());
    }

    // 3. Offline detection & relocation preserves indexed rows and IDs without data loss
    void offlineRootDoesNotPruneAndRelocateRewritesPaths() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("lib.sqlite"));
        const QString origDir = tmp.filePath(QStringLiteral("ext_drive_orig"));
        const QString movedDir = tmp.filePath(QStringLiteral("ext_drive_moved"));
        writeTinyPng(origDir + QStringLiteral("/shot1.png"));
        writeTinyPng(origDir + QStringLiteral("/nested/shot2.png"));

        LibraryIndexStore store(dbPath);
        QVERIFY(store.open());
        const qint64 rootId = store.addRoot(origDir);
        QVERIFY(rootId > 0);
        const LibraryScanResult r1 = store.scanRoot(rootId, {QStringLiteral("PNG")});
        QCOMPARE(r1.status, LibraryScanResult::Status::Ok);
        QCOMPARE(r1.added, 2);

        const auto origFile = store.fileByPath(origDir + QStringLiteral("/nested/shot2.png"));
        QVERIFY(origFile.has_value());
        const qint64 preservedId = origFile->id;

        // Simulate external drive disconnect / directory move.
        QVERIFY(QDir().rename(origDir, movedDir));

        const auto offlineOpt = store.rootById(rootId);
        QVERIFY(offlineOpt.has_value());
        QVERIFY(!offlineOpt->online);
        QCOMPARE(offlineOpt->fileCount, 2);

        // Scanning while offline must NOT wipe indexed records.
        const LibraryScanResult offScan = store.scanRoot(rootId, {QStringLiteral("PNG")});
        QCOMPARE(offScan.status, LibraryScanResult::Status::Offline);
        QVERIFY(!offScan.error.isEmpty());
        QCOMPARE(store.totalIndexedFiles(), 2);

        // Relocating to non-existent folder fails cleanly.
        QString err;
        QVERIFY(!store.relocateRoot(rootId, tmp.filePath(QStringLiteral("nowhere")), &err));
        QVERIFY(!err.isEmpty());

        // Relocating to movedDir succeeds, marks root online, and rewrites abs_path while keeping IDs.
        QVERIFY2(store.relocateRoot(rootId, movedDir, &err), qPrintable(err));
        const auto onlineOpt = store.rootById(rootId);
        QVERIFY(onlineOpt.has_value());
        QVERIFY(onlineOpt->online);

        const auto movedFile = store.fileByPath(movedDir + QStringLiteral("/nested/shot2.png"));
        QVERIFY(movedFile.has_value());
        QCOMPARE(movedFile->id, preservedId);

        // Subsequent scan finds everything unchanged (0 added, 0 removed, 2 skipped).
        const LibraryScanResult rAfter = store.scanRoot(rootId, {QStringLiteral("PNG")});
        QCOMPARE(rAfter.status, LibraryScanResult::Status::Ok);
        QCOMPARE(rAfter.skipped, 2);
        QCOMPARE(rAfter.added, 0);
        QCOMPARE(rAfter.removed, 0);
    }

    // 4. Pause/resume and mid-scan cancel leave DB consistent and never prune unseen entries
    void pauseResumeAndCancelControlScanCleanly() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("lib.sqlite"));
        const QString dir = tmp.filePath(QStringLiteral("batch"));
        for (int i = 0; i < 40; ++i)
            writeTinyPng(dir + QStringLiteral("/img_%1.png").arg(i, 3, 10, QLatin1Char('0')));

        LibraryIndexStore store(dbPath);
        QVERIFY(store.open());
        const qint64 rootId = store.addRoot(dir);
        QVERIFY(rootId > 0);

        // Test pause -> resume completion on a worker thread.
        LibraryScanControl ctrl;
        std::atomic_bool sawPaused{false};
        ctrl.pause();
        auto fut = QtConcurrent::run([&] {
            LibraryIndexStore worker(dbPath);
            if (!worker.open()) return LibraryScanResult{LibraryScanResult::Status::DbError};
            return worker.scanRoot(rootId, {QStringLiteral("PNG")}, &ctrl,
                                   [&](const LibraryScanProgress& p) {
                                       if (p.paused) sawPaused.store(true, std::memory_order_release);
                                   });
        });
        QTRY_VERIFY_WITH_TIMEOUT(sawPaused.load(std::memory_order_acquire), 3000);
        QVERIFY(!fut.isFinished());
        ctrl.resume();
        fut.waitForFinished();
        const LibraryScanResult res = fut.result();
        QCOMPARE(res.status, LibraryScanResult::Status::Ok);
        QCOMPARE(res.added, 40);
        QCOMPARE(store.totalIndexedFiles(), 40);

        // Test immediate cancel on re-scan: must return Cancelled and keep all 40 indexed rows intact!
        LibraryScanControl cancelCtrl;
        cancelCtrl.cancel();
        const LibraryScanResult cancelRes =
            store.scanRoot(rootId, {QStringLiteral("PNG")}, &cancelCtrl);
        QCOMPARE(cancelRes.status, LibraryScanResult::Status::Cancelled);
        QCOMPARE(store.totalIndexedFiles(), 40);
    }

    // 5. Negative path: corrupt SQLite file detected explicitly and recovered via rebuild()
    void corruptDatabaseIsDetectedAndRebuiltCleanly() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("corrupt.sqlite"));
        const QString dir = tmp.filePath(QStringLiteral("pics"));
        writeTinyPng(dir + QStringLiteral("/ok.png"));

        // Write non-SQLite garbage to simulate corrupted index file.
        writeTextFile(dbPath, QByteArray(4096, 'X'));

        LibraryIndexStore store(dbPath);
        QString err;
        QVERIFY(!store.open(&err));
        QVERIFY(store.isCorrupt());
        QVERIFY(!err.isEmpty());

        QVERIFY2(store.rebuild({{dir, QStringLiteral("我的图库")}}, &err), qPrintable(err));
        QVERIFY(store.isOpen());
        QVERIFY(!store.isCorrupt());
        QVERIFY(store.checkIntegrity(&err));

        const auto rs = store.roots();
        QCOMPARE(rs.size(), 1);
        QCOMPARE(rs.first().label, QStringLiteral("我的图库"));
        const LibraryScanResult scanned = store.scanRoot(rs.first().id, {QStringLiteral("PNG")});
        QCOMPARE(scanned.status, LibraryScanResult::Status::Ok);
        QCOMPARE(scanned.added, 1);
    }

    // 6. UI E2E: FileBrowserWindow shows corrupt banner, rebuilds, adds root, detects offline & relocates
    void fileBrowserWindowLibraryLocationsUiFlow() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("ui_lib.sqlite"));
        const QString dirA = tmp.filePath(QStringLiteral("vacation"));
        const QString dirB = tmp.filePath(QStringLiteral("vacation_moved"));
        writeTinyPng(dirA + QStringLiteral("/p1.png"));
        writeTinyPng(dirA + QStringLiteral("/p2.png"));

        // Start with a corrupt DB to prove UI surfaces rebuild recovery instead of crashing.
        writeTextFile(dbPath, QByteArray(2048, '!'));

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("LibraryIndexTest"));
        cfg.set(QStringLiteral("library/dbPath"), dbPath);
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        janus::ui::FileBrowserWindow win(&ctx);
        win.resize(1100, 720);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));

        auto* corruptBar = win.findChild<QWidget*>(QStringLiteral("fbLibCorruptBar"));
        auto* corruptRebuild = win.findChild<QPushButton*>(QStringLiteral("fbLibCorruptRebuild"));
        auto* addBtn = win.findChild<QToolButton*>(QStringLiteral("fbLibAdd"));
        auto* list = win.findChild<QListWidget*>(QStringLiteral("fbLibList"));
        QVERIFY(corruptBar && corruptRebuild && addBtn && list);
        QVERIFY(corruptBar->isVisibleTo(&win));

        // Rebuild through UI button clears corrupt banner.
        corruptRebuild->click();
        QTRY_VERIFY_WITH_TIMEOUT(!corruptBar->isVisibleTo(&win), 3000);

        // Add root through UI button (drive QFileDialog modal cleanly).
        QTimer::singleShot(0, [dirA] {
            auto* dlg = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dlg) qFatal("expected QFileDialog for add root");
            dlg->setDirectory(dirA);
            dlg->selectFile(dirA);
            static_cast<QDialog*>(dlg)->accept();
        });
        addBtn->click();

        // Wait for background scan to finish and report "2 张".
        QTRY_VERIFY_WITH_TIMEOUT(
            list->count() == 1 && list->item(0)->text().contains(QStringLiteral("2")),
            5000);
        QCOMPARE(list->item(0)->data(Qt::UserRole + 2).toBool(), true);

        // Move folder to simulate offline drive, refresh, verify offline + relocate button appear.
        QVERIFY(QDir().rename(dirA, dirB));
        auto* rebuildBtn = win.findChild<QToolButton*>(QStringLiteral("fbLibRebuild"));
        QVERIFY(rebuildBtn);
        // Triggering directory navigation or reload detects offline state.
        win.setDirectory(tmp.path());
        QTRY_VERIFY_WITH_TIMEOUT(
            list->count() == 1 && list->item(0)->text().contains(QStringLiteral("离线")),
            3000);

        list->setCurrentRow(0);
        auto* relocateBtn = win.findChild<QPushButton*>(QStringLiteral("fbLibRelocate"));
        QVERIFY(relocateBtn);
        QTRY_VERIFY_WITH_TIMEOUT(relocateBtn->isVisibleTo(&win), 2000);

        QTimer::singleShot(0, [dirB] {
            auto* dlg = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            if (!dlg) qFatal("expected QFileDialog for relocate root");
            dlg->setDirectory(dirB);
            dlg->selectFile(dirB);
            static_cast<QDialog*>(dlg)->accept();
        });
        relocateBtn->click();

        QTRY_VERIFY_WITH_TIMEOUT(
            list->count() == 1
                && list->item(0)->data(Qt::UserRole + 2).toBool()
                && list->item(0)->text().contains(QStringLiteral("2")),
            5000);
    }

    // 7. B5-T2: Hierarchical keywords CRUD, rename preserves links, merge reparents + resolves collisions,
    //           negative paths reject blank/invalid/duplicate/cycle merges.
    void hierarchicalKeywordsRenameMergeAndNegativePaths() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("kw.sqlite"));
        const QString rootDir = tmp.filePath(QStringLiteral("album"));
        const QString p1 = rootDir + QStringLiteral("/kyoto.png");
        const QString p2 = rootDir + QStringLiteral("/osaka.png");
        const QString outside = tmp.filePath(QStringLiteral("outside.png"));
        writeTinyPng(p1);
        writeTinyPng(p2);
        writeTinyPng(outside);

        LibraryIndexStore store(dbPath);
        QVERIFY(store.open());
        const qint64 rootId = store.addRoot(rootDir);
        QVERIFY(rootId > 0);
        QCOMPARE(store.scanRoot(rootId, {QStringLiteral("PNG")}).added, 2);

        // Negative: invalid keyword names & bad parent
        QString err;
        QCOMPARE(store.createKeyword(QStringLiteral("   "), 0, &err), qint64(0));
        QVERIFY(!err.isEmpty());
        QCOMPARE(store.createKeyword(QStringLiteral("bad|pipe"), 0, &err), qint64(0));
        QVERIFY(!err.isEmpty());
        QCOMPARE(store.createKeyword(QStringLiteral("orphan"), 9999, &err), qint64(0));
        QVERIFY(!err.isEmpty());

        const qint64 placeId = store.createKeyword(QStringLiteral("地点"), 0, &err);
        QVERIFY2(placeId > 0, qPrintable(err));
        // Duplicate sibling rejected (case-insensitive)
        QCOMPARE(store.createKeyword(QStringLiteral("地点"), 0, &err), qint64(0));
        QVERIFY(!err.isEmpty());

        const qint64 jpId = store.createKeyword(QStringLiteral("日本"), placeId, &err);
        const qint64 kyotoId = store.createKeyword(QStringLiteral("京都"), jpId, &err);
        QVERIFY(jpId > 0 && kyotoId > 0);

        const qint64 travelId = store.createKeyword(QStringLiteral("旅行"), 0, &err);
        const qint64 travelJpId = store.createKeyword(QStringLiteral("日本"), travelId, &err);
        const qint64 osakaId = store.createKeyword(QStringLiteral("大阪"), travelJpId, &err);
        QVERIFY(travelId > 0 && travelJpId > 0 && osakaId > 0);

        // Tag files + verify unindexed/outside file rejected cleanly
        QCOMPARE(store.addKeywordsToFiles({p1}, {kyotoId}, &err), 1);
        QCOMPARE(store.addKeywordsToFiles({p2}, {osakaId}, &err), 1);
        QCOMPARE(store.addKeywordsToFiles({outside}, {kyotoId}, &err), 0);
        QVERIFY(!err.isEmpty());
        QCOMPARE(store.addKeywordsToFiles({rootDir + QStringLiteral("/ghost.png")}, {kyotoId}, &err), 0);
        QVERIFY(!err.isEmpty());

        // Rename preserves file associations
        QVERIFY2(store.renameKeyword(kyotoId, QStringLiteral("京都市"), &err), qPrintable(err));
        const auto p1Kws = store.keywordsForFile(p1);
        QCOMPARE(p1Kws.size(), 1);
        QCOMPARE(p1Kws.first().fullPath, QStringLiteral("地点|日本|京都市"));

        // Negative: merge into self or descendant rejected!
        QVERIFY(!store.mergeKeyword(placeId, placeId, &err));
        QVERIFY(!err.isEmpty());
        QVERIFY(!store.mergeKeyword(placeId, kyotoId, &err));
        QVERIFY(!err.isEmpty());

        // Merge "旅行" into "地点": colliding child "日本" merges recursively so both 京都市 & 大阪 live under 地点|日本!
        QVERIFY2(store.mergeKeyword(travelId, placeId, &err), qPrintable(err));
        const auto p2Kws = store.keywordsForFile(p2);
        QCOMPARE(p2Kws.size(), 1);
        QCOMPARE(p2Kws.first().fullPath, QStringLiteral("地点|日本|大阪"));

        // Filtering by top-level ancestor "地点" matches BOTH p1 and p2 via recursive CTE!
        LibraryFilter ancFilter;
        ancFilter.keywordIds = {placeId};
        const auto ancMatches = store.queryFiles(ancFilter);
        QCOMPARE(ancMatches.size(), 2);

        // Deleting a keyword removes it cleanly
        QVERIFY(store.deleteKeyword(osakaId, &err));
        QVERIFY(!store.deleteKeyword(osakaId, &err));
        QCOMPARE(store.queryFiles(ancFilter).size(), 1);
    }

    // 8. B5-T2: Combined filter (rating + verdict + format + keyword + text) + saved views + corrupt JSON resilience
    void combinedFilterSavedViewsAndCorruptJsonResilience() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("filter.sqlite"));
        const QString dir = tmp.filePath(QStringLiteral("shoot"));
        const QString p1 = dir + QStringLiteral("/sunset.png");
        const QString p2 = dir + QStringLiteral("/sunset.jpg");
        const QString p3 = dir + QStringLiteral("/portrait.png");
        writeTinyPng(p1);
        QImage img(16, 16, QImage::Format_RGB32);
        img.fill(Qt::green);
        QVERIFY(img.save(p2, "JPG"));
        writeTinyPng(p3);

        LibraryIndexStore store(dbPath);
        QVERIFY(store.open());
        const qint64 rootId = store.addRoot(dir);
        QCOMPARE(store.scanRoot(rootId, {QStringLiteral("PNG"), QStringLiteral("JPG")}).added, 3);

        const qint64 natureId = store.ensureKeywordPath(QStringLiteral("风景|日落"));
        QVERIFY(natureId > 0);
        QCOMPARE(store.addKeywordsToFiles({p1, p2}, {natureId}), 2);
        QVERIFY(store.setFileMetadata(p1, 5, 1, QStringLiteral("海边日落"), QStringLiteral("黄金时刻")));
        QVERIFY(store.setFileMetadata(p2, 3, 2, QStringLiteral("草稿日落"), QString()));
        QVERIFY(store.setFileMetadata(p3, 5, 1, QStringLiteral("人像"), QString()));

        LibraryFilter f;
        f.minRating = 4;
        f.verdict = 1;
        f.extUpper = QStringLiteral("PNG");
        f.keywordIds = {natureId};
        f.queryText = QStringLiteral("黄金");
        const auto res = store.queryFiles(f);
        QCOMPARE(res.size(), 1);
        QCOMPARE(res.first().fileName, QStringLiteral("sunset.png"));

        // Empty result filter works cleanly
        LibraryFilter none = f;
        none.extUpper = QStringLiteral("EXR");
        QCOMPARE(store.queryFiles(none).size(), 0);

        // Save view + reject blank name
        QString err;
        QCOMPARE(store.saveView(QStringLiteral("  "), f, &err), qint64(0));
        QVERIFY(!err.isEmpty());
        const qint64 vid = store.saveView(QStringLiteral("精选风景"), f, &err);
        QVERIFY2(vid > 0, qPrintable(err));

        // Negative: LibraryFilter::fromJson rejects malformed / out-of-range / wrong-type JSON
        QVERIFY(!LibraryFilter::fromJson(QByteArray(), &err).has_value());
        QVERIFY(!LibraryFilter::fromJson("{bad json", &err).has_value());
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":99})", &err).has_value());
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":1,"minRating":9})", &err).has_value());
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":1,"verdict":5})", &err).has_value());
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":1,"keywordIds":["bad"]})", &err).has_value());

        // Inject a corrupt saved_views row directly in SQLite -> savedViews() skips it safely and reports warning.
        {
            const QString conn = QStringLiteral("corrupt_view_probe");
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
                db.setDatabaseName(dbPath);
                QVERIFY(db.open());
                QSqlQuery ins(db);
                QVERIFY(ins.exec(QStringLiteral(
                    "INSERT INTO saved_views(name, filter_json, created_at) VALUES('broken', '{corrupt', 1)")));
                db.close();
            }
            QSqlDatabase::removeDatabase(conn);
        }

        QString warn;
        const auto views = store.savedViews(&warn);
        QCOMPARE(views.size(), 1);
        QCOMPARE(views.first().name, QStringLiteral("精选风景"));
        QCOMPARE(views.first().filter.minRating, 4);
        QVERIFY(!warn.isEmpty());

        QVERIFY(store.deleteSavedView(vid, &err));
        QVERIFY(!store.deleteSavedView(vid, &err));
    }

    // 9. B5-T2 UI E2E: filter bar + keyword click + saved view round-trip in FileBrowserWindow
    void fileBrowserWindowKeywordFilterAndSavedViewUiFlow() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("ui_kw.sqlite"));
        const QString dir = tmp.filePath(QStringLiteral("gallery"));
        const QString p1 = dir + QStringLiteral("/hero.png");
        const QString p2 = dir + QStringLiteral("/extra.png");
        writeTinyPng(p1);
        writeTinyPng(p2);

        {
            LibraryIndexStore seed(dbPath);
            QVERIFY(seed.open());
            const qint64 rid = seed.addRoot(dir);
            QCOMPARE(seed.scanRoot(rid, {QStringLiteral("PNG")}).added, 2);
            const qint64 kid = seed.ensureKeywordPath(QStringLiteral("作品|精选"));
            QCOMPARE(seed.addKeywordsToFiles({p1}, {kid}), 1);
            QVERIFY(seed.setFileRating(p1, 5));
        }

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("LibraryKwUiTest"));
        cfg.set(QStringLiteral("library/dbPath"), dbPath);
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        janus::ui::FileBrowserWindow win(&ctx);
        win.resize(1100, 720);
        win.setDirectory(dir);
        win.show();
        QVERIFY(QTest::qWaitForWindowExposed(&win));

        auto* kwTree = win.findChild<QTreeWidget*>(QStringLiteral("fbKwTree"));
        auto* statusLeft = win.findChild<QLabel*>(QStringLiteral("fbStatusLeft"));
        auto* filterBar = win.findChild<QWidget*>(QStringLiteral("fbLibraryFilterBar"));
        auto* ratingCombo = win.findChild<QComboBox*>(QStringLiteral("fbFilterRating"));
        auto* saveViewBtn = win.findChild<QPushButton*>(QStringLiteral("fbSaveViewBtn"));
        auto* savedViewsCombo = win.findChild<QComboBox*>(QStringLiteral("fbSavedViews"));
        auto* resetBtn = win.findChild<QPushButton*>(QStringLiteral("fbFilterResetBtn"));
        QVERIFY(kwTree && statusLeft && filterBar && ratingCombo && saveViewBtn && savedViewsCombo && resetBtn);
        QCOMPARE(kwTree->topLevelItemCount(), 1);

        // Click top-level keyword "作品" -> recursive CTE filters to 1 matching image (hero.png)
        emit kwTree->itemClicked(kwTree->topLevelItem(0), 0);
        QTRY_VERIFY_WITH_TIMEOUT(statusLeft->text().contains(QStringLiteral("筛选结果：1")), 3000);
        QVERIFY(filterBar->isVisibleTo(&win));

        // Combine with 5-star rating and save view
        ratingCombo->setCurrentIndex(ratingCombo->findData(5));
        QTRY_VERIFY_WITH_TIMEOUT(statusLeft->text().contains(QStringLiteral("筛选结果：1")), 2000);

        QTimer::singleShot(0, [] {
            auto* dlg = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            if (!dlg) qFatal("expected QInputDialog for save view");
            dlg->setTextValue(QStringLiteral("五星作品"));
            dlg->accept();
        });
        saveViewBtn->click();
        QTRY_VERIFY_WITH_TIMEOUT(savedViewsCombo->count() >= 2, 2000);

        // Reset restores normal folder view (2 images)
        resetBtn->click();
        QTRY_VERIFY_WITH_TIMEOUT(statusLeft->text().contains(QStringLiteral("2 张图片")), 3000);

        // Pick saved view restores 1-image filtered view
        savedViewsCombo->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(statusLeft->text().contains(QStringLiteral("筛选结果：1")), 3000);
    }

    // 10. Audit regressions: child-into-parent merge with same-named grandchild, self-overlapping
    //     relocateRoot, Windows case-only rename metadata preservation, and strict JSON schema check.
    void auditRegressionsMergeChildIntoParentRelocateOverlapAndCaseRename() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("audit.sqlite"));
        const QString rootDir = tmp.filePath(QStringLiteral("Photos"));
        const QString subDir = rootDir + QStringLiteral("/sub");
        const QString p1 = rootDir + QStringLiteral("/IMG_001.PNG");
        const QString p2 = subDir + QStringLiteral("/IMG_001.PNG");
        writeTinyPng(p1);
        writeTinyPng(p2);

        LibraryIndexStore store(dbPath);
        QVERIFY(store.open());
        const qint64 rid = store.addRoot(rootDir);
        QVERIFY(rid > 0);
        QCOMPARE(store.scanRoot(rid, {QStringLiteral("PNG")}).added, 2);

        // Regression A: Parent -> A (child) -> A (grandchild) -> B (great-grandchild).
        // Merging child A into Parent MUST NOT collide with child A itself and wipe grandchild A/B!
        QString err;
        const qint64 parentId = store.createKeyword(QStringLiteral("Parent"), 0, &err);
        const qint64 childA = store.createKeyword(QStringLiteral("A"), parentId, &err);
        const qint64 grandA = store.createKeyword(QStringLiteral("A"), childA, &err);
        const qint64 greatB = store.createKeyword(QStringLiteral("B"), grandA, &err);
        QVERIFY(parentId > 0 && childA > 0 && grandA > 0 && greatB > 0);
        QCOMPARE(store.addKeywordsToFiles({p1}, {grandA}, &err), 1);
        QCOMPARE(store.addKeywordsToFiles({p2}, {greatB}, &err), 1);

        QVERIFY2(store.mergeKeyword(childA, parentId, &err), qPrintable(err));
        const auto allKws = store.keywords();
        bool foundGrandA = false, foundGreatB = false;
        for (const auto& k : allKws) {
            if (k.id == grandA && k.parentId == parentId) foundGrandA = true;
            if (k.id == greatB && k.parentId == grandA) foundGreatB = true;
        }
        QVERIFY2(foundGrandA, "Grandchild A must survive merge into Parent");
        QVERIFY2(foundGreatB, "Great-grandchild B must survive merge into Parent");
        QVERIFY(!store.keywordsForFile(p1).isEmpty());
        QVERIFY(!store.keywordsForFile(p2).isEmpty());

        // Regression B: Relocating root into its own child subdirectory succeeds (two-phase abs_path).
        QVERIFY2(store.relocateRoot(rid, subDir, &err), qPrintable(err));
        QVERIFY2(store.relocateRoot(rid, rootDir, &err), qPrintable(err));

        // Regression C: Windows case-only rename preserves file metadata & keywords on incremental scan.
        QVERIFY(store.setFileRating(p1, 5, &err));
#ifdef Q_OS_WIN
        const QString lowerP1 = rootDir + QStringLiteral("/img_001.png");
        QVERIFY(QFile::rename(p1, rootDir + QStringLiteral("/tmp_case_swap.png")));
        QVERIFY(QFile::rename(rootDir + QStringLiteral("/tmp_case_swap.png"), lowerP1));
        const auto rescan = store.scanRoot(rid, {QStringLiteral("PNG")});
        QCOMPARE(rescan.status, LibraryScanResult::Status::Ok);
        QCOMPARE(rescan.removed, 0);
        const auto recAfter = store.fileByPath(lowerP1);
        QVERIFY(recAfter.has_value());
        QCOMPARE(recAfter->rating, 5);
        QVERIFY(!store.keywordsForFile(lowerP1).isEmpty());
#endif

        // Regression D: Non-integer "schema" in LibraryFilter::fromJson is rejected strictly.
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":"2","minRating":3})", &err).has_value());
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":2.5,"minRating":3})", &err).has_value());
        QVERIFY(!LibraryFilter::fromJson(R"({"schema":null,"minRating":3})", &err).has_value());

        // Regression E: Deep descendant merge (depth >= 2): A -> B1 -> C1 -> B2 -> C2 -> Leaf.
        // Merging C1 into A must vacate C1 unconditionally so B2->B1 recursion doesn't collide C2 into C1!
        const qint64 dA = store.createKeyword(QStringLiteral("DeepA"), 0, &err);
        const qint64 dB1 = store.createKeyword(QStringLiteral("DeepB"), dA, &err);
        const qint64 dC1 = store.createKeyword(QStringLiteral("DeepC"), dB1, &err);
        const qint64 dB2 = store.createKeyword(QStringLiteral("DeepB"), dC1, &err);
        const qint64 dC2 = store.createKeyword(QStringLiteral("DeepC"), dB2, &err);
        const qint64 dLeaf = store.createKeyword(QStringLiteral("DeepLeaf"), dC2, &err);
        QVERIFY(dA > 0 && dB1 > 0 && dC1 > 0 && dB2 > 0 && dC2 > 0 && dLeaf > 0);
        QCOMPARE(store.addKeywordsToFiles({p2}, {dC2}, &err), 1);
        QVERIFY2(store.mergeKeyword(dC1, dA, &err), qPrintable(err));
        bool foundLeaf = false;
        for (const auto& k : store.keywords()) {
            if (k.id == dLeaf) foundLeaf = true;
        }
        QVERIFY2(foundLeaf, "DeepLeaf must survive depth-2 merge without CASCADE loss");
        bool p2HasDeepC = false;
        for (const auto& k : store.keywordsForFile(p2)) {
            if (k.name == QStringLiteral("DeepC")) p2HasDeepC = true;
        }
        QVERIFY2(p2HasDeepC, "File tag on DeepC must survive depth-2 merge");
    }

    // 10. M6: Batched addKeywordsToFiles atomicity/rollback + targeted keywordsForFile ancestor resolution
    void addKeywordsToFilesRollsBackAtomicallyAndResolvesAncestors() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("kw_batch.sqlite"));
        const QString rootDir = tmp.filePath(QStringLiteral("photos"));
        const QString p1 = rootDir + QStringLiteral("/one.png");
        const QString p2 = rootDir + QStringLiteral("/two.png");
        const QString p3 = rootDir + QStringLiteral("/three.png");
        const QString outside = tmp.filePath(QStringLiteral("outside.png"));
        writeTinyPng(p1);
        writeTinyPng(p2);
        writeTinyPng(p3);
        writeTinyPng(outside);

        LibraryIndexStore store(dbPath);
        QString err;
        QVERIFY2(store.open(&err), qPrintable(err));
        const qint64 rid = store.addRoot(rootDir, QString(), &err);
        QVERIFY2(rid > 0, qPrintable(err));

        const qint64 kRoot = store.createKeyword(QStringLiteral("Nature"), 0, &err);
        const qint64 kSub = store.createKeyword(QStringLiteral("Mountain"), kRoot, &err);
        const qint64 kLeaf = store.createKeyword(QStringLiteral("Alps"), kSub, &err);
        const qint64 kUnrelated = store.createKeyword(QStringLiteral("Portrait"), 0, &err);
        QVERIFY(kRoot > 0 && kSub > 0 && kLeaf > 0 && kUnrelated > 0);

        // Mixed batch: unindexed valid files p1, p2 + outside path -> indexes & tags p1, p2 and reports error.
        err.clear();
        QCOMPARE(store.addKeywordsToFiles({p1, outside, p2}, {kLeaf}, &err), 2);
        QVERIFY(!err.isEmpty());
        QVERIFY(store.fileByPath(p1).has_value());
        QVERIFY(store.fileByPath(p2).has_value());

        const auto p1Kws = store.keywordsForFile(p1);
        QCOMPARE(p1Kws.size(), 1);
        QCOMPARE(p1Kws.first().id, kLeaf);
        QCOMPARE(p1Kws.first().fullPath, QStringLiteral("Nature|Mountain|Alps"));
        QCOMPARE(p1Kws.first().directFileCount, 2);

        // Simulated SQL failure during file_keywords insert must roll back newly inserted p3 in indexed_files.
        {
            const QString connName = QStringLiteral("abort_trigger_probe");
            {
                QSqlDatabase probeDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
                probeDb.setDatabaseName(dbPath);
                QVERIFY(probeDb.open());
                QSqlQuery trig(probeDb);
                QVERIFY(trig.exec(QStringLiteral(
                    "CREATE TRIGGER abort_fk_insert BEFORE INSERT ON file_keywords "
                    "BEGIN SELECT RAISE(ABORT, 'forced fk failure'); END;")));
                probeDb.close();
            }
            QSqlDatabase::removeDatabase(connName);

            err.clear();
            QCOMPARE(store.addKeywordsToFiles({p3}, {kUnrelated}, &err), 0);
            QVERIFY(!err.isEmpty());
            QVERIFY2(!store.fileByPath(p3).has_value(),
                     "Unindexed file must not leak into indexed_files when transaction rolls back");
        }
    }

#ifdef Q_OS_WIN
    // 11. Windows case-insensitive path matching in batched addKeywordsToFiles & keywordsForFile
    void addKeywordsToFilesMatchesWindowsCaseVariants() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("case_variants.sqlite"));
        const QString rootDir = tmp.filePath(QStringLiteral("RootAlpha"));
        const QString origPath = rootDir + QStringLiteral("/SubPhotos/CaseTest/MixedCase_Photo.PNG");
        const QString unindexed = rootDir + QStringLiteral("/SubPhotos/CaseTest/Unindexed_Mix.PNG");
        writeTinyPng(origPath);

        LibraryIndexStore store(dbPath);
        QString err;
        QVERIFY2(store.open(&err), qPrintable(err));
        const qint64 rid = store.addRoot(rootDir, QString(), &err);
        QVERIFY2(rid > 0, qPrintable(err));

        const LibraryScanResult scanRes = store.scanRoot(rid, {QStringLiteral("PNG")});
        QCOMPARE(scanRes.status, LibraryScanResult::Status::Ok);
        QCOMPARE(store.totalIndexedFiles(), 1);

        const qint64 kw1 = store.createKeyword(QStringLiteral("CaseTagOne"), 0, &err);
        const qint64 kw2 = store.createKeyword(QStringLiteral("CaseTagTwo"), 0, &err);
        QVERIFY(kw1 > 0 && kw2 > 0);

        err.clear();
        QCOMPARE(store.addKeywordsToFiles({origPath.toLower()}, {kw1}, &err), 1);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(store.totalIndexedFiles(), 1);
        QCOMPARE(store.roots().size(), 1);
        QCOMPARE(store.roots().first().fileCount, 1);
        QCOMPARE(store.keywordsForFile(origPath).size(), 1);
        QCOMPARE(store.keywordsForFile(origPath.toUpper()).size(), 1);

        // Tagging an unindexed file via lower-case then upper-case variants must not create a duplicate row.
        writeTinyPng(unindexed);
        err.clear();
        QCOMPARE(store.addKeywordsToFiles({unindexed.toLower()}, {kw1}, &err), 1);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(store.addKeywordsToFiles({unindexed.toUpper()}, {kw2}, &err), 1);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(store.totalIndexedFiles(), 2);
        QCOMPARE(store.keywordsForFile(unindexed).size(), 2);
    }
#endif

    // 12. M8: >256-file batch commit & 32-file progress, mid-scan vanish Offline guard,
    //     cancel-while-paused preserving committed rows, RootNotFound, closed-store DbError,
    //     and empty supportedExtsUpper fallback.
    void scanRootBatchProgressMidScanVanishCancelAndBoundaryPaths() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString dbPath = tmp.filePath(QStringLiteral("m8_scan.sqlite"));

        // Closed-store DbError
        {
            LibraryIndexStore closed(dbPath);
            const LibraryScanResult rClosed = closed.scanRoot(1, {});
            QCOMPARE(rClosed.status, LibraryScanResult::Status::DbError);
            QVERIFY(!rClosed.error.isEmpty());
        }

        LibraryIndexStore store(dbPath);
        QString err;
        QVERIFY2(store.open(&err), qPrintable(err));

        // RootNotFound (999999)
        {
            const LibraryScanResult rMissing = store.scanRoot(999999, {});
            QCOMPARE(rMissing.status, LibraryScanResult::Status::RootNotFound);
            QVERIFY(!rMissing.error.isEmpty());
        }

        // Empty supportedExtsUpper falls back to defaultImageExtensionsUpper()
        const QString fallbackDir = tmp.filePath(QStringLiteral("fallback"));
        writeTinyPng(fallbackDir + QStringLiteral("/sample.png"));
        writeTextFile(fallbackDir + QStringLiteral("/ignore.txt"), "text");
        const qint64 fallbackRoot = store.addRoot(fallbackDir, {}, &err);
        QVERIFY2(fallbackRoot > 0, qPrintable(err));
        const LibraryScanResult rFallback = store.scanRoot(fallbackRoot, {});
        QCOMPARE(rFallback.status, LibraryScanResult::Status::Ok);
        QCOMPARE(rFallback.added, 1);
        QCOMPARE(rFallback.scanned, 1);

        // Build minimal valid 1x1 PNG bytes once for fast 265-file batch creation
        QByteArray tinyPngBytes;
        {
            QImage img(1, 1, QImage::Format_RGB32);
            img.fill(Qt::green);
            QBuffer buf(&tinyPngBytes);
            QVERIFY(buf.open(QIODevice::WriteOnly));
            QVERIFY(img.save(&buf, "PNG"));
        }

        // >256-file batch (265 PNGs): verify 256-write batch commits & 32-file progress callbacks
        const QString batchDir = tmp.filePath(QStringLiteral("batch265"));
        QVERIFY(QDir().mkpath(batchDir));
        for (int i = 0; i < 265; ++i) {
            writeTextFile(batchDir + QStringLiteral("/f_%1.png").arg(i, 4, 10, QLatin1Char('0')),
                          tinyPngBytes);
        }
        const qint64 batchRoot = store.addRoot(batchDir, {}, &err);
        QVERIFY2(batchRoot > 0, qPrintable(err));

        QVector<int> progressScanned;
        const LibraryScanResult rBatch = store.scanRoot(
            batchRoot, {QStringLiteral("PNG")}, nullptr,
            [&](const LibraryScanProgress& p) { progressScanned.push_back(p.scanned); });
        QCOMPARE(rBatch.status, LibraryScanResult::Status::Ok);
        QCOMPARE(rBatch.scanned, 265);
        QCOMPARE(rBatch.added, 265);
        QCOMPARE(rBatch.removed, 0);
        // Expected progress at 32, 64, 96, 128, 160, 192, 224, 256, and final 265
        QCOMPARE(progressScanned, QVector<int>({32, 64, 96, 128, 160, 192, 224, 256, 265}));
        QCOMPARE(store.filesInRoot(batchRoot).size(), 265);

        // Cancel-while-paused on >256-file scan preserves committed rows without pruning
        const QString cancelDir = tmp.filePath(QStringLiteral("cancel270"));
        QVERIFY(QDir().mkpath(cancelDir));
        for (int i = 0; i < 270; ++i) {
            writeTextFile(cancelDir + QStringLiteral("/c_%1.png").arg(i, 4, 10, QLatin1Char('0')),
                          tinyPngBytes);
        }
        const qint64 cancelRoot = store.addRoot(cancelDir, {}, &err);
        QVERIFY2(cancelRoot > 0, qPrintable(err));

        LibraryScanControl ctrl;
        std::atomic_bool sawPaused{false};
        auto fut = QtConcurrent::run([&] {
            LibraryIndexStore worker(dbPath);
            if (!worker.open()) return LibraryScanResult{LibraryScanResult::Status::DbError};
            return worker.scanRoot(
                cancelRoot, {QStringLiteral("PNG")}, &ctrl,
                [&](const LibraryScanProgress& p) {
                    if (!p.paused && p.scanned == 256) {
                        ctrl.pause();
                    }
                    if (p.paused) {
                        sawPaused.store(true, std::memory_order_release);
                    }
                });
        });
        QTRY_VERIFY_WITH_TIMEOUT(sawPaused.load(std::memory_order_acquire), 5000);
        ctrl.cancel();
        fut.waitForFinished();
        const LibraryScanResult rCancelled = fut.result();
        QCOMPARE(rCancelled.status, LibraryScanResult::Status::Cancelled);
        QCOMPARE(rCancelled.removed, 0);
        QVERIFY(store.filesInRoot(cancelRoot).size() >= 256);

        // Mid-scan vanish: QDir().rename inside onProgress returns Status::Offline with 0 pruned rows
        const QString vanishDir = tmp.filePath(QStringLiteral("vanish_src"));
        const QString movedDir = tmp.filePath(QStringLiteral("vanish_moved"));
        QVERIFY(QDir().mkpath(vanishDir));
        for (int i = 0; i < 48; ++i) {
            writeTextFile(vanishDir + QStringLiteral("/v_%1.png").arg(i, 3, 10, QLatin1Char('0')),
                          tinyPngBytes);
        }
        const qint64 vanishRoot = store.addRoot(vanishDir, {}, &err);
        QVERIFY2(vanishRoot > 0, qPrintable(err));
        const LibraryScanResult rSeedVanish = store.scanRoot(vanishRoot, {QStringLiteral("PNG")});
        QCOMPARE(rSeedVanish.status, LibraryScanResult::Status::Ok);
        QCOMPARE(rSeedVanish.added, 48);

        bool renamed = false;
        const LibraryScanResult rVanished = store.scanRoot(
            vanishRoot, {QStringLiteral("PNG")}, nullptr,
            [&](const LibraryScanProgress& p) {
                if (!renamed && p.scanned >= 32) {
                    renamed = QDir().rename(vanishDir, movedDir);
                }
            });
        QVERIFY(renamed);
        QCOMPARE(rVanished.status, LibraryScanResult::Status::Offline);
        QCOMPARE(rVanished.removed, 0);
        QCOMPARE(store.filesInRoot(vanishRoot).size(), 48);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(LibraryIndex, LibraryIndexTest)
#include "LibraryIndexTest.moc"
