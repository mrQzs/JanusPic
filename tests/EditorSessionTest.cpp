#include "janus/core/EditorSession.h"
#include "janus/core/ExactImageBackingProof.h"

#include <QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <future>

using namespace janus::core;
namespace {
struct LegacyPluginSnapshot {
    QImage image;
    QString path;
    int page;
    bool fullResolution;
    bool animated;
    EditorVersion version;
};
static_assert(sizeof(EditorSnapshot) == sizeof(LegacyPluginSnapshot));
static_assert(alignof(EditorSnapshot) == alignof(LegacyPluginSnapshot));
QImage tile(Qt::GlobalColor color) {
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
void open(EditorSession& session, quint64 revision = 1) {
    session.opened(QStringLiteral("a.png"), 0, tile(Qt::blue), true, revision);
}
bool spill(EditorSession& session, quint64 id, quint64 revision = 1) {
    const auto result = session.prepareBacking(id, revision).createBacking();
    return result.succeeded() && session.attachBacking(result, revision)
        && session.releaseCpu(session.prepareCpuRelease(id, revision), revision);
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
    void recoverableStateKeepsSavedIdentityAndExactMetadata() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("source.raw"));
        { QFile file(path); QVERIFY(file.open(QIODevice::WriteOnly)); QVERIFY(file.write("source") > 0); }
        QImage image(7, 5, QImage::Format_RGBA64);
        image.fill(QColor::fromRgba64(12345, 23456, 34567, 45678));
        image.setColorSpace(QColorSpace::DisplayP3);
        image.setDevicePixelRatio(1.5);
        image.setDotsPerMeterX(3780);
        image.setDotsPerMeterY(4724);
        image.setOffset({4, -7});
        image.setText(QStringLiteral("caption"), QStringLiteral("exact metadata"));
        EditorSession s;
        s.opened(path, 3, image, true, 1);
        const auto version = s.version();
        const auto before = s.storageStats();
        const auto request = s.prepareBacking(before.currentStateId, 1);
        QVERIFY(request.isValid());
        auto future = std::async(std::launch::async, [request] { return request.createBacking(); });
        const auto result = future.get();
        QVERIFY(result.succeeded());
        QVERIFY(s.attachBacking(result, 1));
        const auto release = s.prepareCpuRelease(before.currentStateId, 1);
        QVERIFY(release.snapshot().image.isNull()); // ticket does not pin CPU pixels
        QVERIFY(s.releaseCpu(release, 1));
        QCOMPARE(s.version(), version);
        QCOMPARE(s.storageStats().currentStateId, before.currentStateId);
        QCOMPARE(s.storageStats().savedStateId, before.savedStateId);
        QVERIFY(!s.storageStats().currentResident);
        QVERIFY(!s.isModified());
        QCOMPARE(s.state(), EditorSession::State::Ready);
        QVERIFY(s.isCurrent(version, 1));
        QVERIFY(!s.snapshot(1).isValid()); // existing plugin ABI remains resident-only
        QVERIFY(s.originalAvailable());
        QVERIFY(s.originalImage().isNull());
        const auto pixels = s.recoverableSnapshot(1);
        QVERIFY(pixels.isValid());
        QVERIFY(pixels.image.isNull());
        QVERIFY(QFile::remove(path));
        const auto restored = std::async(std::launch::async, [pixels] { return pixels.materialize(); }).get();
        QVERIFY(restored.succeeded());
        QCOMPARE(restored.image, image);
        QCOMPARE(restored.image.format(), image.format());
        QCOMPARE(restored.image.colorSpace(), image.colorSpace());
        QCOMPARE(restored.image.devicePixelRatio(), image.devicePixelRatio());
        QCOMPARE(restored.image.dotsPerMeterX(), image.dotsPerMeterX());
        QCOMPARE(restored.image.dotsPerMeterY(), image.dotsPerMeterY());
        QCOMPARE(restored.image.offset(), image.offset());
        QCOMPARE(restored.image.text(QStringLiteral("caption")), image.text(QStringLiteral("caption")));
        QCOMPARE(s.version(), version); // worker materialization does not repopulate owners
        QVERIFY(s.recoverableSnapshot(1).image.isNull());
    }
    void twoPhaseUndoRedoKeepsSavedBaselineAndRejectsDuplicateCommit() {
        EditorSession s; open(s);
        const auto originalId = s.storageStats().currentStateId;
        QVERIFY(spill(s, originalId));
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        QVERIFY(s.markSaved(s.version(), 1));
        const auto savedId = s.storageStats().currentStateId;
        QVERIFY(spill(s, savedId));
        const auto version = s.version();
        QVERIFY(s.undo(1).isNull()); // no synchronous disk I/O, no cursor move
        QCOMPARE(s.version(), version);
        QCOMPARE(s.storageStats().currentStateId, savedId);
        const auto request = s.prepareUndo(1);
        auto result = std::async(std::launch::async, [request] { return request.restore(); }).get();
        QVERIFY(result.succeeded());
        QImage callerCopy = result.image();
        callerCopy.fill(Qt::green); // cannot substitute the result's exact pixels
        QVERIFY(s.commitHistoryMove(result, 1));
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(s.storageStats().currentStateId, originalId);
        QVERIFY(s.isModified());
        const auto moved = s.version();
        QVERIFY(!s.commitHistoryMove(result, 1));
        QCOMPARE(s.version(), moved);
        QVERIFY(s.redo(1).isNull());
        QCOMPARE(s.version(), moved);
        const auto redo = s.prepareRedo(1).restore();
        QVERIFY(redo.succeeded());
        QVERIFY(s.commitHistoryMove(redo, 1));
        QCOMPARE(s.storageStats().currentStateId, savedId);
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(!s.isModified());
    }
    void backingAndReleaseTicketsRejectStaleSessionsAndAba() {
        EditorSession s, other; open(s); open(other);
        const auto id = s.storageStats().currentStateId;
        const auto first = s.prepareBacking(id, 1).createBacking();
        const auto second = s.prepareBacking(id, 1).createBacking();
        QVERIFY(first.succeeded() && second.succeeded());
        const auto version = s.version();
        QVERIFY(!other.attachBacking(first, 1));
        QVERIFY(!s.attachBacking(first, 2));
        QCOMPARE(s.version(), version);
        QVERIFY(s.attachBacking(first, 1));
        QVERIFY(!s.attachBacking(second, 1)); // storage epoch consumes first completion
        const auto release = s.prepareCpuRelease(id, 1);
        QVERIFY(!other.releaseCpu(release, 1));
        QVERIFY(!s.releaseCpu(release, 2));
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        s.undo(1);
        QCOMPARE(s.storageStats().currentStateId, id);
        const auto afterAba = s.version();
        QVERIFY(!s.releaseCpu(release, 1));
        QVERIFY(!s.attachBacking(second, 1));
        QCOMPARE(s.version(), afterAba);
        QVERIFY(s.snapshot(1).isValid());
        const auto fresh = s.prepareCpuRelease(id, 1);
        QVERIFY(s.releaseCpu(fresh, 1));
        QVERIFY(!s.releaseCpu(fresh, 1));
        QCOMPARE(s.version(), afterAba);
        s.closed(2);
        open(s, 3);
        QVERIFY(!s.releaseCpu(fresh, 3));
        QVERIFY(!s.attachBacking(first, 3));
    }
    void staleCreateAfterNewEditAndWorkerCommitDoNotMutate() {
        EditorSession s; open(s);
        const auto pending = s.prepareBacking(s.storageStats().currentStateId, 1);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto result = pending.createBacking();
        QVERIFY(result.succeeded());
        const auto version = s.version();
        QVERIFY(!s.attachBacking(result, 1));
        const auto fresh = s.prepareBacking(s.storageStats().currentStateId, 1).createBacking();
        QVERIFY(std::async(std::launch::async, [&s, fresh] {
            return !s.attachBacking(fresh, 1) && !s.prepareUndo(1).isValid()
                && !s.recoverableSnapshot(1).isValid();
        }).get());
        QCOMPARE(s.version(), version);
        QVERIFY(s.storageStats().currentResident);
        QCOMPARE(s.storageStats().backingBytes, qint64(0));
    }
    void cancellationAndCorruptionNeverMoveCursorOrLoseCurrent() {
        EditorSession s; open(s);
        const auto id = s.storageStats().currentStateId;
        std::atomic_bool cancel{true};
        const auto canceledCreate = s.prepareBacking(id, 1).createBacking({}, &cancel);
        QCOMPARE(canceledCreate.error(), ExactImageBacking::Error::Canceled);
        QVERIFY(!s.attachBacking(canceledCreate, 1));
        QVERIFY(spill(s, id));
        const auto original = s.originalSnapshot(1);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto version = s.version();
        const auto current = s.storageStats().currentStateId;
        const auto canceled = s.prepareUndo(1).restore(&cancel);
        QCOMPARE(canceled.error(), ExactImageBacking::Error::Canceled);
        QVERIFY(!s.commitHistoryMove(canceled, 1));
        const auto tooSmall = s.prepareUndo(1).restore(nullptr, 1);
        QCOMPARE(tooSmall.error(), ExactImageBacking::Error::LimitExceeded);
        QVERIFY(!s.commitHistoryMove(tooSmall, 1));
        { QFile file(original.backing->filePath()); QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate)); }
        QVERIFY(s.originalAvailable()); // availability/queries never read the file
        QVERIFY(s.originalSnapshot(1).isValid());
        const auto corrupt = s.prepareUndo(1).restore();
        QVERIFY(!corrupt.succeeded());
        QVERIFY(!s.commitHistoryMove(corrupt, 1));
        QCOMPARE(s.version(), version);
        QCOMPARE(s.storageStats().currentStateId, current);
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(s.canUndo());
        QVERIFY(s.isModified());
    }
    void preparedMoveRejectsVersionTargetEvictionAndOtherSession() {
        EditorSession s, other; open(s); open(other);
        QVERIFY(spill(s, s.storageStats().currentStateId));
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        auto request = s.prepareUndo(1);
        auto result = request.restore();
        QVERIFY(result.succeeded());
        const QString file = request.snapshot().backing->filePath();
        QVERIFY(!other.commitHistoryMove(result, 1));
        const auto version = s.version();
        QVERIFY(!s.commitHistoryMove(result, 2));
        QVERIFY(std::async(std::launch::async, [&s, result] { return !s.commitHistoryMove(result, 1); }).get());
        s.setBackingBudget(0); // removes the historical target; current stays
        QVERIFY(!s.canUndo());
        QVERIFY(!s.commitHistoryMove(result, 1));
        QCOMPARE(s.version(), version);
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(QFile::exists(file)); // in-flight worker/result leases defer cleanup
        request = {};
        QVERIFY(QFile::exists(file));
        result = {};
        QVERIFY(!QFile::exists(file));
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        const auto oldMove = s.prepareUndo(1).restore();
        QVERIFY(oldMove.succeeded());
        s.undo(1);
        QVERIFY(s.tryApply(tile(Qt::yellow), s.version(), 1));
        const auto replacement = s.version();
        QVERIFY(!s.commitHistoryMove(oldMove, 1));
        QCOMPARE(s.version(), replacement);
        QVERIFY(!s.canRedo());
    }
    void cpuAndBackingBudgetsAreIndependentAndCurrentIsProtected() {
        EditorSession s; open(s);
        QVERIFY(spill(s, s.storageStats().currentStateId));
        const qint64 oneFile = s.storageStats().backingBytes;
        QVERIFY(oneFile > 0);
        QCOMPARE(s.storageStats().backingBudgetBytes, qint64(4ll * 1024 * 1024 * 1024));
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        s.setHistoryBudget(0);
        QVERIFY(s.canUndo()); // backed history has no resident image charge
        QCOMPARE(s.storageStats().historyCpuBytes, qint64(0));
        QVERIFY(spill(s, s.storageStats().currentStateId));
        QCOMPARE(s.storageStats().backingBytes, oneFile * 2);
        const auto version = s.version();
        const auto id = s.storageStats().currentStateId;
        s.setBackingBudget(-1);
        QCOMPARE(s.storageStats().backingBudgetBytes, qint64(0));
        QCOMPARE(s.storageStats().stateCount, 1);
        QCOMPARE(s.storageStats().backingBytes, oneFile); // protected current can exceed a reduced budget
        QCOMPARE(s.storageStats().currentStateId, id);
        QCOMPARE(s.version(), version);
        QVERIFY(s.recoverableSnapshot(1).materialize().succeeded());
        QVERIFY(s.isModified());
        QVERIFY(!s.originalAvailable());
    }
    void backingAdmissionFailureAndInvalidKindsAreAtomic() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto version = s.version();
        const auto states = s.retainedStateIds();
        const auto request = s.prepareBacking(states.first(), 1);
        const auto result = request.createBacking();
        QVERIFY(result.succeeded());
        s.setBackingBudget(result.backing()->storedBytes() - 1);
        QVERIFY(!s.attachBacking(result, 1));
        QCOMPARE(s.retainedStateIds(), states);
        QCOMPARE(s.version(), version);
        QVERIFY(!request.restore().succeeded());
        QVERIFY(!s.prepareUndo(1).createBacking().succeeded());
        QVERIFY(!s.releaseCpu(request, 1));
        QVERIFY(!s.commitHistoryMove(result, 1));
        QVERIFY(!s.prepareBacking(0, 1).isValid());
        QVERIFY(!s.prepareCpuRelease(states.last(), 1).isValid());
        QCOMPARE(s.retainedStateIds(), states);
        QCOMPARE(s.version(), version);
    }
    void backedPageFailurePreservesCleanAndDirtyStates() {
        for (bool edited : {false, true}) {
            EditorSession s; open(s);
            if (edited) QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
            QVERIFY(spill(s, s.storageStats().currentStateId));
            const qint64 backingBytes = s.storageStats().backingBytes;
            s.loading(2, true);
            QCOMPARE(s.storageStats().backingBytes, backingBytes);
            QVERIFY(!s.recoverableSnapshot(2).isValid());
            s.failed(3, true);
            QCOMPARE(s.storageStats().backingBytes, backingBytes);
            QCOMPARE(s.state(), EditorSession::State::Ready);
            QCOMPARE(s.isModified(), edited);
            QVERIFY(!s.snapshot(3).isValid());
            const auto restored = s.recoverableSnapshot(3).materialize();
            QVERIFY(restored.succeeded());
            QCOMPARE(restored.image.pixelColor(0, 0), QColor(edited ? Qt::red : Qt::blue));
            QVERIFY(s.tryApply(tile(Qt::green), s.version(), 3));
            const auto move = s.prepareUndo(3).restore();
            QVERIFY(move.succeeded());
            QVERIFY(s.commitHistoryMove(move, 3));
            QCOMPARE(s.snapshot(3).image.pixelColor(0, 0), restored.image.pixelColor(0, 0));
        }
    }
    void explicitReleaseDropsOwnersButWorkerLeaseKeepsPixelsAlive() {
        struct Allocation { uchar* bytes; std::shared_ptr<std::atomic_int> freed; };
        const auto freed = std::make_shared<std::atomic_int>(0);
        auto* allocation = new Allocation{new uchar[16 * 16 * 4], freed};
        QImage external(allocation->bytes, 16, 16, 16 * 4, QImage::Format_ARGB32,
            [](void* context) {
                auto* data = static_cast<Allocation*>(context);
                delete[] data->bytes;
                ++*data->freed;
                delete data;
            }, allocation);
        external.fill(Qt::blue);
        EditorSession s;
        s.opened(QStringLiteral("external"), 0, external, true, 1);
        external = {};
        auto workerLease = s.recoverableSnapshot(1);
        const auto id = workerLease.stateId;
        const auto completed = s.prepareBacking(id, 1).createBacking();
        QVERIFY(completed.succeeded());
        QVERIFY(s.attachBacking(completed, 1));
        const auto release = s.prepareCpuRelease(id, 1);
        QVERIFY(s.releaseCpu(release, 1));
        QCOMPARE(freed->load(), 0);
        QCOMPARE(workerLease.image.pixelColor(0, 0), QColor(Qt::blue));
        workerLease = {};
        QCOMPARE(freed->load(), 1); // completion and release ticket do not pin QImage
        QVERIFY(completed.backing());
        QVERIFY(s.recoverableSnapshot(1).materialize().succeeded());
    }
    void restoredSnapshotSurvivesSessionCloseAndDoesNotBecomeAnEditTicket() {
        EditorSession s; open(s);
        QVERIFY(spill(s, s.storageStats().currentStateId));
        auto lease = s.recoverableSnapshot(1);
        const QString file = lease.backing->filePath();
        s.closed(2);
        QVERIFY(QFile::exists(file));
        const auto image = lease.materialize();
        QVERIFY(image.succeeded());
        QVERIFY(!s.tryApply(image.image, lease.version, 2));
        open(s, 3);
        QVERIFY(!s.tryApply(image.image, lease.version, 3));
        lease = {};
        QVERIFY(!QFile::exists(file));
    }
    void storageChangesInvalidateAnOutstandingHistoryRestore() {
        EditorSession s; open(s);
        const auto base = s.storageStats().currentStateId;
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        const auto version = s.version();
        const auto current = s.storageStats().currentStateId;
        auto old = s.prepareUndo(1).restore();
        QVERIFY(old.succeeded());
        const auto backing = s.prepareBacking(base, 1).createBacking();
        QVERIFY(backing.succeeded());
        QVERIFY(s.attachBacking(backing, 1));
        QVERIFY(!s.commitHistoryMove(old, 1)); // same version and IDs, changed storage epoch
        QCOMPARE(s.version(), version);
        QCOMPARE(s.storageStats().currentStateId, current);
        old = s.prepareUndo(1).restore();
        QVERIFY(old.succeeded());
        QVERIFY(s.releaseCpu(s.prepareCpuRelease(base, 1), 1));
        QVERIFY(!s.commitHistoryMove(old, 1));
        QCOMPARE(s.version(), version);
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
        const auto fresh = s.prepareUndo(1).restore();
        QVERIFY(fresh.succeeded());
        QVERIFY(s.commitHistoryMove(fresh, 1));
        QCOMPARE(s.snapshot(1).image.pixelColor(0, 0), QColor(Qt::blue));
        s.redo(1);
        const auto afterAba = s.version();
        QVERIFY(!s.commitHistoryMove(fresh, 1)); // same current and neighbor IDs after undo-redo
        QCOMPARE(s.version(), afterAba);
    }
    void sharedProofPreservesOwnerIdentityAndExactState() {
        QImage source(7, 5, QImage::Format_RGBA64);
        source.fill(QColor::fromRgba64(12345, 23456, 34567, 45678));
        source.setColorSpace(QColorSpace::DisplayP3);
        source.setDevicePixelRatio(1.75);
        source.setDotsPerMeterX(4724);
        source.setOffset({2, -3});
        source.setText(QStringLiteral("caption"), QStringLiteral("shared backing"));
        EditorSession first, second;
        first.opened(QStringLiteral("a.tif"), 2, source, true, 1);
        second.opened(QStringLiteral("a.tif"), 2, source, true, 1);
        const auto firstBefore = first.storageStats();
        const auto secondBefore = second.storageStats();
        const auto firstVersion = first.version();
        const auto secondVersion = second.version();
        const auto proof = ExactImageBackingProof::create(source);
        QVERIFY(proof.succeeded());
        const auto firstRequest = first.prepareBacking(firstBefore.currentStateId, 1);
        const auto secondRequest = second.prepareBacking(secondBefore.currentStateId, 1);
        const auto firstResult = std::async(std::launch::async, [firstRequest, proof] {
            return firstRequest.acceptProof(*proof.proof);
        }).get();
        const auto secondResult = secondRequest.acceptProof(*proof.proof);
        QVERIFY(firstResult.succeeded());
        QVERIFY(secondResult.succeeded());
        QCOMPARE(firstResult.backing(), proof.proof->backing());
        QCOMPARE(secondResult.backing(), firstResult.backing());
        QVERIFY(firstResult.image().isNull());
        QVERIFY(secondResult.image().isNull());
        // Shared source identity permits sharing a file, never session tickets.
        QVERIFY(!first.attachBacking(secondResult, 1));
        QVERIFY(!second.attachBacking(firstResult, 1));
        QVERIFY(first.attachBacking(firstResult, 1));
        QVERIFY(second.attachBacking(secondResult, 1));
        QVERIFY(first.releaseCpu(first.prepareCpuRelease(firstBefore.currentStateId, 1), 1));
        QVERIFY(second.releaseCpu(second.prepareCpuRelease(secondBefore.currentStateId, 1), 1));
        QCOMPARE(first.version(), firstVersion);
        QCOMPARE(second.version(), secondVersion);
        QCOMPARE(first.storageStats().savedStateId, firstBefore.savedStateId);
        QCOMPARE(second.storageStats().savedStateId, secondBefore.savedStateId);
        QVERIFY(!first.isModified());
        QVERIFY(!second.isModified());
        const auto restored = first.recoverableSnapshot(1).materialize();
        QVERIFY(restored.succeeded());
        QCOMPARE(restored.image, source);
        QCOMPARE(restored.image.format(), source.format());
        QCOMPARE(restored.image.colorSpace(), source.colorSpace());
        QCOMPARE(restored.image.devicePixelRatio(), source.devicePixelRatio());
        QCOMPARE(restored.image.dotsPerMeterX(), source.dotsPerMeterX());
        QCOMPARE(restored.image.offset(), source.offset());
        QCOMPARE(restored.image.text(QStringLiteral("caption")), source.text(QStringLiteral("caption")));
        QCOMPARE(second.recoverableSnapshot(1).materialize().image, source);
    }
    void sharedProofRejectsOtherSourceAndWrongTicketKind() {
        const QImage source = tile(Qt::blue);
        const auto proof = ExactImageBackingProof::create(source);
        QVERIFY(proof.succeeded());
        EditorSession copied;
        copied.opened(QStringLiteral("same.png"), 0, source.copy(), true, 1);
        const auto copiedVersion = copied.version();
        const auto request = copied.prepareBacking(copied.storageStats().currentStateId, 1);
        const auto wrongOwner = request.acceptProof(*proof.proof);
        QVERIFY(!wrongOwner.succeeded());
        QCOMPARE(wrongOwner.error(), ExactImageBacking::Error::InvalidInput);
        QVERIFY(!copied.attachBacking(wrongOwner, 1));
        QCOMPARE(copied.version(), copiedVersion);
        QCOMPARE(copied.storageStats().backingBytes, 0);
        QVERIFY(!EditorStateRequest{}.acceptProof(*proof.proof).succeeded());

        EditorSession session;
        session.opened(QStringLiteral("same.png"), 0, source, true, 1);
        const auto originalId = session.storageStats().currentStateId;
        QVERIFY(session.tryApply(tile(Qt::red), session.version(), 1));
        const auto before = session.version();
        const auto changedRequest = session.prepareBacking(session.storageStats().currentStateId, 1);
        QVERIFY(!changedRequest.acceptProof(*proof.proof).succeeded());
        const auto undo = session.prepareUndo(1);
        QVERIFY(undo.isValid());
        QVERIFY(!undo.acceptProof(*proof.proof).succeeded());
        const auto originalResult = session.prepareBacking(originalId, 1).acceptProof(*proof.proof);
        QVERIFY(originalResult.succeeded());
        QVERIFY(session.attachBacking(originalResult, 1));
        const auto release = session.prepareCpuRelease(originalId, 1);
        QVERIFY(release.isValid());
        QVERIFY(!release.acceptProof(*proof.proof).succeeded());
        QCOMPARE(session.version(), before);
        QCOMPARE(session.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
    }
    void sharedProofCompletionStillChecksVersionAndStorageEpoch() {
        const QImage source = tile(Qt::blue);
        const auto proof = ExactImageBackingProof::create(source);
        QVERIFY(proof.succeeded());
        EditorSession session;
        session.opened(QStringLiteral("source.png"), 0, source, true, 1);
        const auto base = session.storageStats().currentStateId;
        const auto oldRequest = session.prepareBacking(base, 1);
        const auto oldResult = oldRequest.acceptProof(*proof.proof);
        QVERIFY(oldResult.succeeded());
        QVERIFY(session.tryApply(tile(Qt::red), session.version(), 1));
        const auto version = session.version();
        const auto current = session.storageStats().currentStateId;
        QVERIFY(!session.attachBacking(oldResult, 1));
        const auto late = oldRequest.acceptProof(*proof.proof);
        QVERIFY(late.succeeded()); // Worker cannot inspect the live session.
        QVERIFY(!session.attachBacking(late, 1));
        const auto freshRequest = session.prepareBacking(base, 1);
        const auto accepted = freshRequest.acceptProof(*proof.proof);
        const auto duplicate = freshRequest.acceptProof(*proof.proof);
        QVERIFY(session.attachBacking(accepted, 1));
        QVERIFY(!session.attachBacking(duplicate, 1));
        QVERIFY(session.releaseCpu(session.prepareCpuRelease(base, 1), 1));
        QVERIFY(!session.attachBacking(duplicate, 1));
        QCOMPARE(session.version(), version);
        QCOMPARE(session.storageStats().currentStateId, current);
        QVERIFY(session.isModified());
        QCOMPARE(session.snapshot(1).image.pixelColor(0, 0), QColor(Qt::red));
    }
    void sharedProofCompletionDoesNotRetainProofOrSource() {
        struct Allocation { uchar* bytes; std::shared_ptr<std::atomic_int> freed; };
        const auto freed = std::make_shared<std::atomic_int>(0);
        auto* allocation = new Allocation{new uchar[16 * 16 * 4], freed};
        QImage source(allocation->bytes, 16, 16, 16 * 4, QImage::Format_ARGB32,
            [](void* context) {
                auto* data = static_cast<Allocation*>(context);
                delete[] data->bytes;
                ++*data->freed;
                delete data;
            }, allocation);
        source.fill(Qt::blue);
        EditorSession first, second;
        first.opened(QStringLiteral("external"), 0, source, true, 1);
        second.opened(QStringLiteral("external"), 0, source, true, 1);
        auto proof = ExactImageBackingProof::create(source);
        QVERIFY(proof.succeeded());
        const QString file = proof.proof->backing()->filePath();
        auto firstRequest = first.prepareBacking(first.storageStats().currentStateId, 1);
        auto secondRequest = second.prepareBacking(second.storageStats().currentStateId, 1);
        auto firstResult = firstRequest.acceptProof(*proof.proof);
        auto secondResult = secondRequest.acceptProof(*proof.proof);
        QVERIFY(first.attachBacking(firstResult, 1));
        QVERIFY(second.attachBacking(secondResult, 1));
        const auto firstRelease = first.prepareCpuRelease(first.storageStats().currentStateId, 1);
        const auto secondRelease = second.prepareCpuRelease(second.storageStats().currentStateId, 1);
        QVERIFY(first.releaseCpu(firstRelease, 1));
        QVERIFY(second.releaseCpu(secondRelease, 1));
        source = {};
        firstRequest = {};
        secondRequest = {};
        QCOMPARE(freed->load(), 0); // Only the explicit short-lived proof pins the source.
        proof = {};
        QCOMPARE(freed->load(), 1); // Both completions and release tickets remain alive.
        QVERIFY(QFile::exists(file));
        const auto restored = first.recoverableSnapshot(1).materialize();
        QVERIFY(restored.succeeded());
        QCOMPARE(restored.image.pixelColor(0, 0), QColor(Qt::blue));
        QCOMPARE(firstResult.backing(), secondResult.backing());
    }
    void newEditTruncatesBackedSavedRedoAndDelaysDeletionForLease() {
        EditorSession s; open(s);
        QVERIFY(s.tryApply(tile(Qt::red), s.version(), 1));
        QVERIFY(s.markSaved(s.version(), 1));
        const auto savedId = s.storageStats().savedStateId;
        QVERIFY(spill(s, savedId));
        s.undo(1);
        auto redo = s.prepareRedo(1);
        const QString file = redo.snapshot().backing->filePath();
        QVERIFY(s.tryApply(tile(Qt::green), s.version(), 1));
        QVERIFY(!s.canRedo());
        QVERIFY(s.isModified());
        QCOMPARE(s.storageStats().savedStateId, savedId);
        QVERIFY(s.storageStats().currentStateId != savedId);
        auto old = redo.restore();
        QVERIFY(old.succeeded());
        const auto version = s.version();
        QVERIFY(!s.commitHistoryMove(old, 1));
        QCOMPARE(s.version(), version);
        QVERIFY(QFile::exists(file));
        old = {};
        redo = {};
        QVERIFY(!QFile::exists(file));
        s.undo(1);
        QVERIFY(s.isModified()); // saved red branch no longer exists
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(EditorSession, EditorSessionTest)
#include "EditorSessionTest.moc"
