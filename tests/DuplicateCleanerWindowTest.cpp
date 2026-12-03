#include "DuplicateCleanerWindow.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/ui/MainWindow.h"

#include <QtTest>
#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeWidget>

using namespace janus;

namespace {

QImage makePattern(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(30, 50, 90));
    QPainter p(&img);
    p.fillRect(0, 0, w / 2, h / 2, QColor(230, 180, 60));
    p.fillRect(w / 2, h / 2, w - w / 2, h - h / 2, QColor(200, 60, 80));
    return img;
}

}  // namespace

class DuplicateCleanerWindowTest : public QObject {
    Q_OBJECT

private slots:
    void scanGuardPolicySwitchAndSafeTrashFlow() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir root(tmp.path());

        const QString pHigh = root.filePath(QStringLiteral("highres.png"));
        const QString pCopy = root.filePath(QStringLiteral("highres_copy.png"));
        const QString pSmall = root.filePath(QStringLiteral("small.jpg"));
        QVERIFY(makePattern(240, 180).save(pHigh, "PNG"));
        QVERIFY(QFile::copy(pHigh, pCopy));
        QVERIFY(makePattern(120, 90).save(pSmall, "JPEG", 85));

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DupWinTest"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::DuplicateCleanerWindow win(&ctx, tmp.path());
        win.setSkipConfirmForTest(true);
        win.setTrashHandlerForTest([](const QString& p) { return QFile::remove(p); });
        win.show();

        QSignalSpy finishedSpy(&win, &ui::DuplicateCleanerWindow::scanFinished);
        win.startScan();
        QVERIFY2(finishedSpy.wait(10000), "duplicate scan should finish promptly");
        QCOMPARE(win.groups().size(), 1);
        QCOMPARE(win.resultTree()->topLevelItemCount(), 1);

        QTreeWidgetItem* grp = win.resultTree()->topLevelItem(0);
        QCOMPARE(grp->childCount(), 3);
        // Keeper (index 0) starts unchecked; duplicates (1, 2) start checked.
        QCOMPARE(grp->child(0)->checkState(0), Qt::Unchecked);
        QCOMPARE(grp->child(1)->checkState(0), Qt::Checked);
        QCOMPARE(grp->child(2)->checkState(0), Qt::Checked);
        QVERIFY(win.trashButton()->isEnabled());

        // Interactive keeper guard: checking the last unchecked item must be reverted.
        grp->child(0)->setCheckState(0, Qt::Checked);
        QCOMPARE(grp->child(0)->checkState(0), Qt::Unchecked);
        QVERIFY(win.summaryLabel()->text().contains(QStringLiteral("1")));

        // Policy switch: ShortestPath picks "small.jpg" (shortest filename) immediately without rescan.
        win.policyCombo()->setCurrentIndex(4);  // ShortestPath
        QCOMPARE(win.resultTree()->topLevelItem(0)->child(0)->text(0), QStringLiteral("small.jpg"));
        QCOMPARE(win.resultTree()->topLevelItem(0)->child(0)->checkState(0), Qt::Unchecked);

        // Switch back to HighestResolution -> keeper is 240x180, non-keepers moved to trash.
        win.policyCombo()->setCurrentIndex(0);
        QSignalSpy trashedSpy(&win, &ui::DuplicateCleanerWindow::filesMovedToTrash);
        win.trashButton()->click();
        QCOMPARE(trashedSpy.count(), 1);
        QCOMPARE(trashedSpy.at(0).at(0).toStringList().size(), 2);
        QCOMPARE(win.resultTree()->topLevelItemCount(), 0);
        QVERIFY(!win.trashButton()->isEnabled());
        QVERIFY(QFile::exists(pHigh) || QFile::exists(pCopy));
        QVERIFY(!QFile::exists(pSmall));
    }

    void trashFailurePreservesFilesAndReportsError() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString p1 = QDir(tmp.path()).filePath(QStringLiteral("dup1.png"));
        const QString p2 = QDir(tmp.path()).filePath(QStringLiteral("dup2.png"));
        QVERIFY(makePattern(80, 60).save(p1, "PNG"));
        QVERIFY(QFile::copy(p1, p2));

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DupWinFail"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::DuplicateCleanerWindow win(&ctx, tmp.path());
        win.setSkipConfirmForTest(true);
        win.setTrashHandlerForTest([](const QString&) { return false; });

        QSignalSpy finishedSpy(&win, &ui::DuplicateCleanerWindow::scanFinished);
        win.startScan();
        QVERIFY(finishedSpy.wait(10000));
        QCOMPARE(win.resultTree()->topLevelItemCount(), 1);

        win.trashButton()->click();
        QVERIFY(QFile::exists(p1));
        QVERIFY(QFile::exists(p2));
        QCOMPARE(win.resultTree()->topLevelItemCount(), 1);
        QVERIFY(win.summaryLabel()->text().contains(QStringLiteral("1")));
    }

    void mainWindowExposesDuplicateCleanerAction() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DupWinMenu"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow mw(&ctx);
        auto* act = mw.findChild<QAction*>(QStringLiteral("actDuplicateCleaner"));
        QVERIFY2(act != nullptr, "MainWindow must expose actDuplicateCleaner menu action");
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DuplicateCleanerWindow, DuplicateCleanerWindowTest)
#include "DuplicateCleanerWindowTest.moc"
