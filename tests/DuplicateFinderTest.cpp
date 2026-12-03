#include "janus/core/DuplicateFinder.h"
#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>

#include <atomic>

using namespace janus;

namespace {

// Deterministic rich pattern so dHash has strong horizontal/vertical structure.
QImage makeSceneA(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(24, 40, 72));
    QPainter p(&img);
    p.fillRect(0, 0, w / 2, h / 2, QColor(235, 190, 80));
    p.fillRect(w / 2, h / 2, w - w / 2, h - h / 2, QColor(210, 70, 95));
    p.fillRect(w / 4, h / 4, w / 3, h / 2, QColor(45, 180, 150));
    return img;
}

QImage makeSceneB(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(240, 240, 240));
    QPainter p(&img);
    for (int i = 0; i < 6; ++i) {
        p.fillRect(0, (i * h) / 6, (i % 2 == 0) ? w / 3 : w, h / 12,
                   (i % 2 == 0) ? QColor(20, 20, 25) : QColor(40, 120, 220));
    }
    return img;
}

}  // namespace

class DuplicateFinderTest : public QObject {
    Q_OBJECT

private slots:
    void dHashSimilarityAndFlatColorGuard() {
        const QImage aBig = makeSceneA(320, 240);
        const QImage aSmall = makeSceneA(160, 120);
        const QImage b = makeSceneB(320, 240);

        const quint64 hA1 = core::computeDHash64(aBig);
        const quint64 hA2 = core::computeDHash64(aSmall);
        const quint64 hB = core::computeDHash64(b);

        QVERIFY(hA1 != 0);
        QVERIFY(core::hammingDistance64(hA1, hA2) <= 4);
        QVERIFY(core::hammingDistance64(hA1, hB) >= 12);
        QCOMPARE(core::computeDHash64(QImage()), quint64(0));

        // Flat solid black vs solid white both produce dHash==0; meanLuma guard must keep them separate.
        QImage black(64, 64, QImage::Format_RGB32);
        black.fill(Qt::black);
        QImage white(64, 64, QImage::Format_RGB32);
        white.fill(Qt::white);

        core::DuplicateEntry eBlack;
        eBlack.path = QStringLiteral("/tmp/black.png");
        eBlack.fileSize = 100;
        eBlack.dHash = core::computeDHash64WithLuma(black, &eBlack.meanLuma);
        eBlack.hasDHash = true;

        core::DuplicateEntry eWhite;
        eWhite.path = QStringLiteral("/tmp/white.png");
        eWhite.fileSize = 100;
        eWhite.dHash = core::computeDHash64WithLuma(white, &eWhite.meanLuma);
        eWhite.hasDHash = true;

        QCOMPARE(eBlack.dHash, quint64(0));
        QCOMPARE(eWhite.dHash, quint64(0));
        const auto groups = core::groupDuplicates({eBlack, eWhite}, true, 6,
                                                  core::DuplicateKeepPolicy::HighestResolution);
        QVERIFY2(groups.isEmpty(), "solid black and solid white must not be grouped as similar");
    }

    void keepPoliciesSelectExpectedKeeper() {
        QVector<core::DuplicateEntry> entries;

        core::DuplicateEntry e0;
        e0.path = QStringLiteral("/dir/longer_name_highres.png");
        e0.resolution = QSize(2000, 1000);
        e0.fileSize = 500;
        e0.modifiedMs = 2000;
        entries.push_back(e0);

        core::DuplicateEntry e1;
        e1.path = QStringLiteral("/dir/a.png");
        e1.resolution = QSize(800, 600);
        e1.fileSize = 900;
        e1.modifiedMs = 1000;
        entries.push_back(e1);

        core::DuplicateEntry e2;
        e2.path = QStringLiteral("/dir/newest_file.png");
        e2.resolution = QSize(1000, 1000);
        e2.fileSize = 400;
        e2.modifiedMs = 5000;
        entries.push_back(e2);

        QCOMPARE(core::chooseKeeperIndex(entries, core::DuplicateKeepPolicy::HighestResolution), 0);
        QCOMPARE(core::chooseKeeperIndex(entries, core::DuplicateKeepPolicy::LargestFile), 1);
        QCOMPARE(core::chooseKeeperIndex(entries, core::DuplicateKeepPolicy::OldestModified), 1);
        QCOMPARE(core::chooseKeeperIndex(entries, core::DuplicateKeepPolicy::NewestModified), 2);
        QCOMPARE(core::chooseKeeperIndex(entries, core::DuplicateKeepPolicy::ShortestPath), 1);
        QCOMPARE(core::chooseKeeperIndex({}, core::DuplicateKeepPolicy::HighestResolution), -1);
    }

    void scanFindsExactAndSimilarAndSkipsCorrupt() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());
        QVERIFY(root.mkdir(QStringLiteral("sub")));

        const QString pOrig = root.filePath(QStringLiteral("sceneA_orig.png"));
        const QString pExactCopy = root.filePath(QStringLiteral("sub/sceneA_copy.png"));
        const QString pSimilarJpg = root.filePath(QStringLiteral("sceneA_small.jpg"));
        const QString pDistinct = root.filePath(QStringLiteral("sceneB.png"));
        const QString pCorrupt = root.filePath(QStringLiteral("broken.png"));
        const QString pText = root.filePath(QStringLiteral("notes.txt"));

        QVERIFY(makeSceneA(320, 240).save(pOrig, "PNG"));
        QVERIFY(QFile::copy(pOrig, pExactCopy));
        QVERIFY(makeSceneA(160, 120).save(pSimilarJpg, "JPEG", 85));
        QVERIFY(makeSceneB(320, 240).save(pDistinct, "PNG"));
        {
            QFile bad(pCorrupt);
            QVERIFY(bad.open(QIODevice::WriteOnly));
            bad.write("not a valid png file at all");
        }
        {
            QFile txt(pText);
            QVERIFY(txt.open(QIODevice::WriteOnly));
            txt.write("ignored text");
        }

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DuplicateFinderTest"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        // 1) Exact-only recursive scan: finds {sceneA_orig.png, sub/sceneA_copy.png} only.
        core::DuplicateScanOptions exactOpts;
        exactOpts.rootDir = tmp.path();
        exactOpts.recursive = true;
        exactOpts.includeSimilar = false;
        const auto exactRes = core::scanDuplicates(exactOpts, ctx.imageSources());
        QVERIFY(exactRes.ok);
        QVERIFY(!exactRes.canceled);
        QCOMPARE(exactRes.totalFilesDiscovered, 5);
        QCOMPARE(exactRes.groups.size(), 1);
        QCOMPARE(exactRes.groups[0].kind, core::DuplicateMatchKind::Exact);
        QCOMPARE(exactRes.groups[0].entries.size(), 2);

        // 2) Similar + exact recursive scan: unifies {orig, copy, small.jpg}, skips corrupt, keeps sceneB separate.
        core::DuplicateScanOptions simOpts;
        simOpts.rootDir = tmp.path();
        simOpts.recursive = true;
        simOpts.includeSimilar = true;
        simOpts.maxHammingDistance = 6;
        simOpts.keepPolicy = core::DuplicateKeepPolicy::HighestResolution;

        int progressCallbacks = 0;
        const auto simRes = core::scanDuplicates(
            simOpts, ctx.imageSources(), nullptr,
            [&](const core::DuplicateScanProgress&) { ++progressCallbacks; });
        QVERIFY(simRes.ok);
        QVERIFY(progressCallbacks > 0);
        QCOMPARE(simRes.unreadableFiles, 1);
        QCOMPARE(simRes.groups.size(), 1);
        QCOMPARE(simRes.groups[0].kind, core::DuplicateMatchKind::Similar);
        QCOMPARE(simRes.groups[0].entries.size(), 3);
        QCOMPARE(simRes.groups[0].keeperIndex, 0);
        QCOMPARE(simRes.groups[0].entries[0].resolution, QSize(320, 240));
        QVERIFY(simRes.groups[0].entries[0].recommendedKeep);
        QVERIFY(!simRes.groups[0].entries[1].recommendedKeep);
        QVERIFY(!simRes.groups[0].entries[2].recommendedKeep);
        QVERIFY(simRes.totalReclaimableBytes() > 0);

        // 3) Non-recursive scan omits sub/sceneA_copy.png -> only {orig, small.jpg} grouped.
        simOpts.recursive = false;
        const auto flatRes = core::scanDuplicates(simOpts, ctx.imageSources());
        QVERIFY(flatRes.ok);
        QCOMPARE(flatRes.groups.size(), 1);
        QCOMPARE(flatRes.groups[0].entries.size(), 2);
    }

    void negativeInputsCancellationAndKeeperGuard() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DuplicateFinderNeg"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        // 1) Nonexistent folder fails with explicit error.
        core::DuplicateScanOptions badOpts;
        badOpts.rootDir = QDir(tmp.path()).filePath(QStringLiteral("does_not_exist"));
        const auto badRes = core::scanDuplicates(badOpts, ctx.imageSources());
        QVERIFY(!badRes.ok);
        QVERIFY(!badRes.error.isEmpty());

        // 2) Empty folder succeeds with 0 groups.
        core::DuplicateScanOptions emptyOpts;
        emptyOpts.rootDir = tmp.path();
        const auto emptyRes = core::scanDuplicates(emptyOpts, ctx.imageSources());
        QVERIFY(emptyRes.ok);
        QCOMPARE(emptyRes.totalFilesDiscovered, 0);
        QVERIFY(emptyRes.groups.isEmpty());

        // 3) Cancellation exits cleanly.
        const QString f1 = QDir(tmp.path()).filePath(QStringLiteral("a.png"));
        const QString f2 = QDir(tmp.path()).filePath(QStringLiteral("b.png"));
        QVERIFY(makeSceneA(64, 64).save(f1, "PNG"));
        QVERIFY(QFile::copy(f1, f2));
        std::atomic_bool cancel{true};
        const auto canceledRes = core::scanDuplicates(emptyOpts, ctx.imageSources(), &cancel);
        QVERIFY(!canceledRes.ok);
        QVERIFY(canceledRes.canceled);

        // 4) Keeper guard rejects deleting ALL items in a group (both validateDeletePlan and moveDuplicatesToTrash).
        const auto res = core::scanDuplicates(emptyOpts, ctx.imageSources());
        QVERIFY(res.ok);
        QCOMPARE(res.groups.size(), 1);
        const QSet<QString> deleteAll{f1.toUpper(), f2};
        QString reason;
        QVERIFY(!core::validateDeletePlan(res.groups, deleteAll, &reason));
        QVERIFY(!reason.isEmpty());

        QStringList trashed;
        const auto guardReport = core::moveDuplicatesToTrash(
            res.groups, deleteAll, [&](const QString& p) {
                trashed.push_back(p);
                return QFile::remove(p);
            });
        QCOMPARE(guardReport.skippedKeeperGuard, 1);
        QCOMPARE(guardReport.movedToTrash, 1);
        QCOMPARE(guardReport.failed, 0);
        QVERIFY2(QFile::exists(res.groups[0].entries[0].path),
                 "recommended keeper must survive when deleteAll is forced");

        // 5) Missing file & controlled trash failure propagate explicit errors.
        const QString f3 = QDir(tmp.path()).filePath(QStringLiteral("c.png"));
        const QString f4 = QDir(tmp.path()).filePath(QStringLiteral("d.png"));
        QVERIFY(makeSceneA(64, 64).save(f3, "PNG"));
        QVERIFY(QFile::copy(f3, f4));
        core::DuplicateGroup g;
        core::DuplicateEntry eKeep; eKeep.path = f3;
        core::DuplicateEntry eFail; eFail.path = f4;
        core::DuplicateEntry eMiss; eMiss.path = QDir(tmp.path()).filePath(QStringLiteral("gone.png"));
        g.entries = {eKeep, eFail, eMiss};
        const QSet<QString> plan{f4, eMiss.path};
        QVERIFY(core::validateDeletePlan({g}, plan));
        const auto failReport = core::moveDuplicatesToTrash(
            {g}, plan, [](const QString&) { return false; });
        QCOMPARE(failReport.movedToTrash, 0);
        QCOMPARE(failReport.failed, 2);
        QCOMPARE(failReport.failedPaths.size(), 2);
        QCOMPARE(failReport.errors.size(), 2);
        QVERIFY(QFile::exists(f4));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(DuplicateFinder, DuplicateFinderTest)
#include "DuplicateFinderTest.moc"
