#include "janus/core/LibraryIndexStore.h"
#include "janus/core/CoreContext.h"
#include "janus/ui/FileBrowserWindow.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QtConcurrent>
#include <QtTest/QtTest>

using janus::core::LibraryIndexStore;
using janus::core::LibraryRoot;
using janus::core::LibraryScanControl;
using janus::core::LibraryScanProgress;
using janus::core::LibraryScanResult;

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
};

QTEST_MAIN(LibraryIndexTest)
#include "LibraryIndexTest.moc"
