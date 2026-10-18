#include "janus/core/EditorSession.h"

#include <QtTest>
#include <future>

using namespace janus::core;
namespace {
QImage tile(Qt::GlobalColor color) {
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
void open(EditorSession& session, quint64 revision = 1) {
    session.opened(QStringLiteral("a.png"), 0, tile(Qt::blue), true, revision);
}
}

class EditorSessionTest final : public QObject {
    Q_OBJECT
private slots:
    void emptySessionRejectsResults() {
        EditorSession s;
        QVERIFY(!s.snapshot(1).isValid());
        QVERIFY(!s.tryApply(tile(Qt::red), {}, 1));
        QVERIFY(!s.canUndo());
    }
    void snapshotIsIndependentOfWorkerEdits() {
        EditorSession s; open(s);
        auto snapshot = s.snapshot(1);
        QVERIFY(snapshot.isValid());
        QCOMPARE(snapshot.path, QStringLiteral("a.png"));
        snapshot.image.fill(Qt::red);
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::blue));
    }
    void firstCompletionWins() {
        EditorSession s; open(s);
        const auto ticket = s.snapshot(1).version;
        QVERIFY(s.tryApply(tile(Qt::red), ticket, 1));
        QVERIFY(!s.tryApply(tile(Qt::green), ticket, 1));
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
    }
    void oldOrDuplicateDocumentEventsDoNotResetEdits() {
        EditorSession s; open(s, 3);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 3));
        const auto version = s.version();
        open(s, 3); // duplicate opened
        open(s, 2); // delayed earlier document
        s.loading(2, false);
        s.failed(2, false);
        s.closed(2);
        QVERIFY(s.isCurrent(version, 3));
        QCOMPARE(s.snapshot(3).image.pixelColor(0, 0), QColor(Qt::red));
    }
    void undoRedoNeverRevivesTicket() {
        EditorSession s; open(s);
        const auto before = s.snapshot(1);
        QVERIFY(s.tryApply(tile(Qt::red), before.version, 1));
        const auto edited = s.snapshot(1);
        QCOMPARE(s.undo(1).cacheKey(), before.image.cacheKey());
        QVERIFY(!s.isCurrent(before.version, 1));
        QCOMPARE(s.redo(1).cacheKey(), edited.image.cacheKey());
        QVERIFY(!s.isCurrent(edited.version, 1));
        QVERIFY(s.version().revision > edited.version.revision);
    }
    void successfulSaveDefinesUndoRedoBaseline() {
        EditorSession s; open(s);
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        QVERIFY(s.isModified());
        s.undo(1);
        QVERIFY(!s.isModified());
        s.redo(1);
        QVERIFY(s.isModified());
        const auto saved = s.version();
        QVERIFY(s.markSaved(saved, 1));
        QVERIFY(!s.isModified());
        QCOMPARE(s.version(), saved); // saving pixels does not invalidate work
        s.undo(1);
        QVERIFY(s.isModified()); // the original now differs from the saved file
        s.redo(1);
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        QVERIFY(s.isModified());
        s.undo(1);
        QVERIFY(!s.isModified());
    }
    void staleSaveCannotClearNewerEditsOrAnotherSession() {
        EditorSession s, other; open(s); open(other);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto saving = s.version();
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        QVERIFY(!s.markSaved(saving, 1));
        QVERIFY(!s.markSaved(s.version(), 2));
        QVERIFY(!s.markSaved(other.version(), 1));
        QVERIFY(s.isModified());
        s.undo(1);
        QVERIFY(!s.markSaved(saving, 1)); // even undo cannot revive a save ticket
        QVERIFY(s.isModified());
        QVERIFY(s.markSaved(s.version(), 1));
        QVERIFY(!s.isModified());
    }
    void replacementRedoBranchCannotReuseSavedIdentity() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        QVERIFY(s.markSaved(s.version(), 1));
        s.undo(1);
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        QVERIFY(!s.canRedo());
        QVERIFY(s.isModified()); // same cursor, different history entry
        s.undo(1);
        QVERIFY(s.isModified()); // the saved red branch no longer exists
    }
    void historyEvictionDoesNotLoseDirtyStateOrMisidentifySavedEntry() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        QVERIFY(s.markSaved(s.version(), 1));
        s.setHistoryBudget(1);
        QVERIFY(!s.canUndo());
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        QVERIFY(!s.canUndo());
        QVERIFY(s.isModified());
        QVERIFY(s.markSaved(s.version(), 1));
        QVERIFY(!s.isModified());
    }
    void navigationInvalidatesBeforeQueuedUiUpdate() {
        EditorSession s; open(s);
        const auto old = s.snapshot(1);
        QVERIFY(!s.snapshot(2).isValid());
        QVERIFY(!s.tryApply(tile(Qt::red), old.version, 2));
        QVERIFY(s.undo(2).isNull());
        s.opened(old.path, old.page, old.image, true, 2); // even identical/cache hit
        QVERIFY(!s.isCurrent(old.version, 2));
    }
    void closeReopenAndDifferentEditorsRejectTickets() {
        EditorSession a, b; open(a); open(b);
        const auto old = a.version();
        QVERIFY(!b.isCurrent(old, 1));
        a.closed(2);
        QVERIFY(!a.snapshot(2).isValid());
        open(a, 3);
        QVERIFY(!a.isCurrent(old, 3));
    }
    void pageLoadingFailureRestoresEditedPixelsNotDecoderBase() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto old = s.version();
        s.loading(2, true);
        QVERIFY(s.pagePending());
        QVERIFY(!s.snapshot(2).isValid());
        QVERIFY(!s.canUndo());
        s.failed(3, true);
        QVERIFY(!s.pagePending());
        QCOMPARE(s.snapshot(3).image.pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(!s.isCurrent(old, 3));
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 3));
        QCOMPARE(s.undo(3).pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(s.isModified());
        QVERIFY(s.markSaved(s.version(), 3));
        QVERIFY(!s.isModified());
    }
    void failedPageChangeKeepsCleanSourceClean() {
        EditorSession s; open(s);
        s.loading(2, true);
        s.failed(3, true);
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 3));
        QVERIFY(s.isModified());
        s.undo(3);
        QVERIFY(!s.isModified());
    }
    void replacementSourceAndCloseResetSavedBaseline() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto old = s.version();
        s.loading(2, false);
        QVERIFY(!s.markSaved(old, 2));
        s.opened(QStringLiteral("b.png"), 0, tile(Qt::green), true, 3);
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 3));
        QVERIFY(s.isModified());
        s.closed(4);
        QVERIFY(!s.isModified());
        QVERIFY(!s.markSaved(s.version(), 4));
    }
    void pageSwitchAndFileFailureClearHistory() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        s.loading(2, true);
        s.opened(QStringLiteral("a.png"), 1, tile(Qt::green), true, 3);
        QCOMPARE(s.snapshot(3).page, 1);
        QVERIFY(!s.canUndo());
        s.loading(4, false);
        s.failed(5, false);
        QCOMPARE(s.state(), EditorSession::State::Error);
        QVERIFY(!s.snapshot(5).isValid());
        QVERIFY(s.originalImage().isNull());
    }
    void previewCannotBeEditedAndUpgradeInvalidatesTicket() {
        EditorSession s;
        s.opened(QStringLiteral("big.png"), 0, tile(Qt::blue), false, 1);
        const auto preview = s.version();
        QVERIFY(!s.tryApply(tile(Qt::red), preview, 1));
        QVERIFY(!s.promoteFullResolution({}, preview, 2));
        QCOMPARE(s.version(), preview);
        QImage full(32, 32, QImage::Format_ARGB32); full.fill(Qt::blue);
        QVERIFY(s.promoteFullResolution(full, preview, 2));
        QVERIFY(!s.isCurrent(preview, 2));
        QVERIFY(s.snapshot(2).fullResolution);
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 2));
        QCOMPARE(s.undo(2).size(), full.size());
    }
    void animationCycleAlsoAdvancesRevision() {
        EditorSession s; open(s);
        const QImage frame = tile(Qt::red);
        QVERIFY(s.startAnimation(frame, s.version(), 1));
        const auto old = s.snapshot(1);
        s.animationFrame(tile(Qt::blue), 1);
        s.animationFrame(frame, 1);
        QCOMPARE(s.snapshot(1).image.cacheKey(), old.image.cacheKey());
        QVERIFY(!s.isCurrent(old.version, 1));
        QVERIFY(!s.canUndo());
        QVERIFY(!s.isModified());
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        QVERIFY(s.isModified());
        s.animationFrame(frame, 1); // frozen edit cannot be overwritten
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::green));
    }
    void historyBudgetKeepsCurrentPixels() {
        EditorSession s(1); open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        QVERIFY(s.originalImage().isNull());
        QVERIFY(!s.canUndo());
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
    }
    void workerMustReturnToOwnerThreadToCommit() {
        EditorSession s; open(s);
        const auto snapshot = s.snapshot(1);
        auto result = std::async(std::launch::async, [&s, snapshot] {
            return !s.snapshot(1).isValid() && !s.tryApply(tile(Qt::red), snapshot.version, 1)
                && !s.isModified() && !s.markSaved(snapshot.version, 1);
        });
        QVERIFY(result.get());
        QVERIFY(s.isCurrent(snapshot.version, 1));
    }
};

QTEST_GUILESS_MAIN(EditorSessionTest)
#include "EditorSessionTest.moc"
