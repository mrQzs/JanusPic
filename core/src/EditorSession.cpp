#include "janus/core/EditorSession.h"
#include "janus/core/ExactImageBackingProof.h"
#include "EditUndoStack.h"

#include <QThread>
#include <limits>
#include <utility>

namespace janus::core {

ExactImageBacking::ImageResult EditorPixelSnapshot::materialize(const std::atomic_bool* cancel,
                                                          qint64 byteBudget) const {
    using Error = ExactImageBacking::Error;
    if (!isValid()) return {{}, Error::InvalidInput, QStringLiteral("No recoverable editor state.")};
    if (cancel && cancel->load()) return {{}, Error::Canceled, QStringLiteral("Restore canceled.")};
    if (image.isNull()) return backing->materialize(cancel, byteBudget);
    if (image.sizeInBytes() > byteBudget)
        return {{}, Error::LimitExceeded, QStringLiteral("The image exceeds the restore budget.")};
    return {image, Error::None, {}, 0};
}

struct EditorStateRequest::Data {
    Kind kind = Kind::Invalid;
    EditorPixelSnapshot snapshot;
    quint64 currentStateId = 0;
    quint64 storageEpoch = 0;
};
struct EditorStateResult::Data {
    EditorStateRequest::Data ticket;
    ExactImageBacking::Error error = ExactImageBacking::Error::InvalidInput;
    QString message;
    QImage image;
    std::shared_ptr<const ExactImageBacking> backing;
};
bool EditorStateRequest::isValid() const {
    return d && d->kind != Kind::Invalid && d->currentStateId && d->snapshot.stateId
        && d->snapshot.isValid();
}
EditorStateRequest::Kind EditorStateRequest::kind() const { return d ? d->kind : Kind::Invalid; }
quint64 EditorStateRequest::stateId() const { return d ? d->snapshot.stateId : 0; }
EditorPixelSnapshot EditorStateRequest::snapshot() const { return d ? d->snapshot : EditorPixelSnapshot{}; }
EditorStateResult EditorStateRequest::createBacking(const ExactImageBacking::CreateOptions& options,
                                                    const std::atomic_bool* cancel) const {
    EditorStateResult result;
    auto data = std::make_shared<EditorStateResult::Data>();
    result.d = data;
    if (!isValid() || kind() != Kind::AttachBacking || d->snapshot.image.isNull()) {
        data->message = QStringLiteral("This ticket cannot create a backing.");
        return result;
    }
    data->ticket = *d;
    // A completed create keeps no source-image lease. The worker/request owner
    // must also drop its request copy before expecting CPU memory to be freed.
    data->ticket.snapshot.image = {};
    data->ticket.snapshot.backing.reset();
    const auto created = ExactImageBacking::create(d->snapshot.image, options, cancel);
    data->backing = created.backing;
    data->error = created.error;
    data->message = created.message;
    return result;
}
EditorStateResult EditorStateRequest::acceptProof(const ExactImageBackingProof& proof) const {
    EditorStateResult result;
    auto data = std::make_shared<EditorStateResult::Data>();
    result.d = data;
    if (!isValid() || kind() != Kind::AttachBacking || d->snapshot.image.isNull()
        || !proof.matchesSource(d->snapshot.image)) {
        data->message = QStringLiteral("The proof does not match this backing ticket's source.");
        return result;
    }
    data->ticket = *d;
    data->ticket.snapshot.image = {};
    data->ticket.snapshot.backing.reset();
    data->backing = proof.backing();
    data->error = ExactImageBacking::Error::None;
    return result;
}
EditorStateResult EditorStateRequest::restore(const std::atomic_bool* cancel, qint64 budget) const {
    EditorStateResult result;
    auto data = std::make_shared<EditorStateResult::Data>();
    result.d = data;
    if (!isValid() || (kind() != Kind::Undo && kind() != Kind::Redo)) {
        data->message = QStringLiteral("This ticket cannot move history.");
        return result;
    }
    data->ticket = *d;
    data->ticket.snapshot.image = {};
    data->ticket.snapshot.backing.reset();
    const auto restored = d->snapshot.materialize(cancel, budget);
    data->image = restored.image;
    data->backing = d->snapshot.backing;
    data->error = restored.error;
    data->message = restored.message;
    return result;
}
bool EditorStateResult::succeeded() const {
    if (!d || d->error != ExactImageBacking::Error::None) return false;
    return d->ticket.kind == EditorStateRequest::Kind::AttachBacking ? bool(d->backing)
        : (d->ticket.kind == EditorStateRequest::Kind::Undo || d->ticket.kind == EditorStateRequest::Kind::Redo)
            && !d->image.isNull();
}
ExactImageBacking::Error EditorStateResult::error() const {
    return d ? d->error : ExactImageBacking::Error::InvalidInput;
}
QString EditorStateResult::message() const { return d ? d->message : QStringLiteral("No result."); }
QImage EditorStateResult::image() const { return d ? d->image : QImage(); }
std::shared_ptr<const ExactImageBacking> EditorStateResult::backing() const { return d ? d->backing : nullptr; }

struct EditorSession::Impl {
    explicit Impl(qint64 budget) : history(budget) {}
    const QThread* owner = QThread::currentThread();
    EditorVersion version{QUuid::createUuid(), 0, 1};
    State state = State::Closed;
    QString path;
    int page = 0;
    QImage image;
    std::shared_ptr<const ExactImageBacking> backing;
    bool full = false;
    bool animated = false;
    bool pagePending = false;
    EditUndoStack history;
    quint64 savedStateId = 0;
    bool pendingModified = false;

    bool onOwnerThread() const { return QThread::currentThread() == owner; }
    bool hasPixels() const { return !image.isNull() || bool(backing); }
    void adoptCurrentStorage() {
        const auto current = history.currentLease();
        image = current.image;
        backing = current.backing;
    }
    void advance(quint64 documentRevision) {
        version.document = documentRevision;
        ++version.revision; // never reset, including undo/redo and A -> B -> A
    }
};

EditorSession::EditorSession(qint64 budget) : d(std::make_unique<Impl>(budget)) {}
EditorSession::~EditorSession() = default;

void EditorSession::opened(const QString& path, int page, const QImage& image,
                           bool full, quint64 documentRevision) {
    if (!d->onOwnerThread()) return;
    if (documentRevision == 0 || documentRevision < d->version.document
        || (documentRevision == d->version.document && d->state == State::Ready)) return;
    if (!d->history.reset(image)) return;
    d->advance(documentRevision);
    d->state = image.isNull() ? State::Error : State::Ready;
    d->path = path;
    d->page = page;
    d->image = image;
    d->backing.reset();
    d->full = full;
    d->animated = false;
    d->pagePending = false;
    d->savedStateId = d->history.currentStateId();
    d->pendingModified = false;
}

void EditorSession::loading(quint64 documentRevision, bool pageChange) {
    if (!d->onOwnerThread()) return;
    if (documentRevision == 0 || documentRevision < d->version.document) return;
    if (d->state == State::Ready)
        d->pendingModified = isModified();
    else if (d->state != State::Loading)
        d->pendingModified = false;
    d->advance(documentRevision);
    d->state = State::Loading;
    d->pagePending = pageChange;
    // Keep old displayed pixels for the loading grace period/page failure,
    // but neither export them nor permit editing/undo during the transition.
    d->history.clear();
}

void EditorSession::failed(quint64 documentRevision, bool pageChange) {
    if (!d->onOwnerThread()) return;
    if (documentRevision == 0 || documentRevision < d->version.document) return;
    const bool wasModified = d->state == State::Loading ? d->pendingModified : isModified();
    d->advance(documentRevision);
    d->pagePending = false;
    if (pageChange && d->hasPixels()) {
        d->state = State::Ready;
        if (!d->animated) d->history.reset(d->image, d->backing);
        // The page transition discarded history, but a failed transition must
        // not silently declare the retained edited pixels saved.
        d->savedStateId = wasModified ? 0 : d->history.currentStateId();
    } else {
        d->state = State::Error;
        d->image = {};
        d->backing.reset();
        d->history.clear();
        d->savedStateId = 0;
        d->full = d->animated = false;
    }
    d->pendingModified = false;
}

void EditorSession::closed(quint64 documentRevision) {
    if (!d->onOwnerThread()) return;
    if (documentRevision == 0 || documentRevision < d->version.document) return;
    d->advance(documentRevision);
    d->state = State::Closed;
    d->path.clear();
    d->page = 0;
    d->image = {};
    d->backing.reset();
    d->full = d->animated = d->pagePending = false;
    d->history.clear();
    d->savedStateId = 0;
    d->pendingModified = false;
}

EditorSession::State EditorSession::state() const {
    return d->onOwnerThread() ? d->state : State::Closed;
}
QString EditorSession::path() const { return d->onOwnerThread() ? d->path : QString(); }
int EditorSession::page() const { return d->onOwnerThread() ? d->page : 0; }
bool EditorSession::pagePending() const { return d->onOwnerThread() && d->pagePending; }
EditorVersion EditorSession::version() const {
    return d->onOwnerThread() ? d->version : EditorVersion{};
}

bool EditorSession::isCurrent(const EditorVersion& expected, quint64 documentRevision) const {
    return d->onOwnerThread() && expected.isValid() && expected == d->version
        && expected.document == documentRevision && d->state == State::Ready
        && d->hasPixels();
}

EditorSnapshot EditorSession::snapshot(quint64 documentRevision) const {
    if (!d->onOwnerThread() || !isCurrent(d->version, documentRevision) || d->image.isNull()) return {};
    return {d->image, d->path, d->page, d->full, d->animated, d->version};
}
EditorPixelSnapshot EditorSession::recoverableSnapshot(quint64 documentRevision) const {
    if (!d->onOwnerThread() || !isCurrent(d->version, documentRevision)) return {};
    return {d->image, d->path, d->page, d->full, d->animated, d->version,
            d->history.currentStateId(), d->backing};
}

bool EditorSession::tryApply(const QImage& image, const EditorVersion& expected,
                             quint64 documentRevision) {
    if (image.isNull() || !isCurrent(expected, documentRevision) || !d->full) return false;
    if (!d->history.pushState(image)) return false;
    d->advance(documentRevision);
    d->adoptCurrentStorage();
    d->animated = false;
    return true;
}

bool EditorSession::promoteFullResolution(const QImage& image, const EditorVersion& expected,
                                          quint64 documentRevision) {
    // The synchronous decoder has just advanced the document revision. Validate
    // the old editor ticket before adopting that new decoded revision.
    if (!d->onOwnerThread() || image.isNull() || expected != d->version
        || d->state != State::Ready || d->full || documentRevision < expected.document)
        return false;
    if (!d->history.reset(image)) return false;
    d->advance(documentRevision);
    d->image = image;
    d->backing.reset();
    d->full = true;
    d->savedStateId = d->history.currentStateId();
    return true;
}

bool EditorSession::rebase(const QImage& image, const EditorVersion& expected, quint64 documentRevision) {
    if (!d->onOwnerThread() || image.isNull() || d->animated || !isCurrent(expected, documentRevision)) return false;
    if (!d->history.reset(image)) return false;
    d->advance(documentRevision);
    d->image = image;
    d->backing.reset();
    d->full = true;
    d->savedStateId = d->history.currentStateId();
    return true;
}

bool EditorSession::startAnimation(const QImage& frame, const EditorVersion& expected,
                                   quint64 documentRevision) {
    if (frame.isNull() || !isCurrent(expected, documentRevision)) return false;
    d->advance(documentRevision);
    d->image = frame;
    d->backing.reset();
    d->animated = d->full = true;
    d->history.clear();
    d->savedStateId = 0;
    return true;
}

void EditorSession::animationFrame(const QImage& frame, quint64 documentRevision) {
    if (!d->onOwnerThread() || !d->animated || frame.isNull()
        || !isCurrent(d->version, documentRevision)) return;
    d->advance(documentRevision); // loops to the same cached frame still invalidate tickets
    d->image = frame;
}

bool EditorSession::isModified() const {
    return d->onOwnerThread() && d->state == State::Ready
        && d->history.currentStateId() != d->savedStateId;
}

bool EditorSession::markSaved(const EditorVersion& expected, quint64 documentRevision) {
    if (!isCurrent(expected, documentRevision)) return false;
    d->savedStateId = d->history.currentStateId();
    return true;
}

bool EditorSession::canUndo() const { return d->onOwnerThread() && d->state == State::Ready && d->history.canUndo(); }
bool EditorSession::canRedo() const { return d->onOwnerThread() && d->state == State::Ready && d->history.canRedo(); }
QImage EditorSession::undo(quint64 documentRevision) {
    if (!d->onOwnerThread() || !isCurrent(d->version, documentRevision) || !canUndo()) return {};
    const QImage image = d->history.undo();
    if (image.isNull()) return {};
    d->adoptCurrentStorage();
    d->advance(documentRevision);
    return d->image;
}
QImage EditorSession::redo(quint64 documentRevision) {
    if (!d->onOwnerThread() || !isCurrent(d->version, documentRevision) || !canRedo()) return {};
    const QImage image = d->history.redo();
    if (image.isNull()) return {};
    d->adoptCurrentStorage();
    d->advance(documentRevision);
    return d->image;
}
QImage EditorSession::originalImage() const {
    return d->onOwnerThread() && d->history.originalRetained() ? d->history.baseState() : QImage();
}
void EditorSession::setHistoryBudget(qint64 bytes) {
    if (!d->onOwnerThread()) return;
    d->history.setBudgetBytes(bytes);
}

bool EditorSession::originalAvailable() const {
    return d->onOwnerThread() && d->state == State::Ready && d->history.originalLease().isValid();
}
EditorPixelSnapshot EditorSession::originalSnapshot(quint64 revision) const {
    if (!d->onOwnerThread() || !isCurrent(d->version, revision) || !originalAvailable()) return {};
    const auto original = d->history.originalLease();
    return {original.image, d->path, d->page, d->full, false, d->version, original.id, original.backing};
}
void EditorSession::setBackingBudget(qint64 bytes) {
    if (d->onOwnerThread()) d->history.setBackingBudgetBytes(bytes);
}
EditorStorageStats EditorSession::storageStats() const {
    if (!d->onOwnerThread()) return {};
    qint64 backingBytes = d->history.backingBytes();
    // Loading clears editable history but keeps the old displayed/current
    // backing for a failed page transition. It is still session-owned storage.
    if (d->backing && d->history.currentLease().backing != d->backing) {
        const qint64 bytes = d->backing->storedBytes();
        backingBytes = bytes > std::numeric_limits<qint64>::max() - backingBytes
            ? std::numeric_limits<qint64>::max() : backingBytes + bytes;
    }
    return {d->history.historyCpuBytes(), backingBytes, d->history.budgetBytes(),
        d->history.backingBudgetBytes(), d->history.stateCount(), d->history.currentStateId(),
        d->savedStateId, !d->image.isNull()};
}
QList<quint64> EditorSession::retainedStateIds() const {
    return d->onOwnerThread() ? d->history.stateIds() : QList<quint64>{};
}
std::shared_ptr<const ExactImageBackingProof> EditorSession::residentBackingProof(
        quint64 id, quint64 revision) const {
    if (!d->onOwnerThread() || !isCurrent(d->version, revision) || d->animated) return {};
    const auto state = d->history.lease(id);
    return state.isValid() && state.id == id && !state.image.isNull() && state.backing
        ? ExactImageBackingProof::fromTrustedOwner(state.image, state.backing) : nullptr;
}
EditorStateRequest EditorSession::prepareState(EditorStateRequest::Kind kind, quint64 id,
                                              quint64 revision) const {
    EditorStateRequest result;
    if (!d->onOwnerThread() || !isCurrent(d->version, revision) || d->animated) return result;
    const auto state = d->history.lease(id);
    if (!state.isValid()) return result;
    using Kind = EditorStateRequest::Kind;
    if (kind == Kind::AttachBacking && (state.image.isNull() || state.backing)) return result;
    if (kind == Kind::ReleaseCpu && (state.image.isNull() || !state.backing)) return result;
    if (kind == Kind::Undo && d->history.undoStateId() != id) return result;
    if (kind == Kind::Redo && d->history.redoStateId() != id) return result;
    auto data = std::make_shared<EditorStateRequest::Data>();
    data->kind = kind;
    data->currentStateId = d->history.currentStateId();
    data->storageEpoch = state.storageEpoch;
    data->snapshot = {state.image, d->path, d->page, d->full, false, d->version, id, state.backing};
    // The release ticket itself must not pin the pixels it authorizes dropping.
    if (kind == Kind::ReleaseCpu) data->snapshot.image = {};
    result.d = std::move(data);
    return result;
}
EditorStateRequest EditorSession::prepareBacking(quint64 id, quint64 revision) const {
    return prepareState(EditorStateRequest::Kind::AttachBacking, id, revision);
}
EditorStateRequest EditorSession::prepareCpuRelease(quint64 id, quint64 revision) const {
    return prepareState(EditorStateRequest::Kind::ReleaseCpu, id, revision);
}
EditorStateRequest EditorSession::prepareUndo(quint64 revision) const {
    if (!d->onOwnerThread()) return {};
    return prepareState(EditorStateRequest::Kind::Undo, d->history.undoStateId(), revision);
}
EditorStateRequest EditorSession::prepareRedo(quint64 revision) const {
    if (!d->onOwnerThread()) return {};
    return prepareState(EditorStateRequest::Kind::Redo, d->history.redoStateId(), revision);
}
bool EditorSession::attachBacking(const EditorStateResult& result, quint64 revision) {
    if (!d->onOwnerThread() || !result.succeeded()) return false;
    const auto& ticket = result.d->ticket;
    if (ticket.kind != EditorStateRequest::Kind::AttachBacking
        || !isCurrent(ticket.snapshot.version, revision)
        || d->history.currentStateId() != ticket.currentStateId) return false;
    if (!d->history.attachBacking(ticket.snapshot.stateId, ticket.storageEpoch, result.d->backing)) return false;
    d->adoptCurrentStorage();
    return true;
}
bool EditorSession::releaseCpu(const EditorStateRequest& request, quint64 revision) {
    if (!d->onOwnerThread() || !request.isValid()) return false;
    const auto& ticket = *request.d;
    if (ticket.kind != EditorStateRequest::Kind::ReleaseCpu
        || !isCurrent(ticket.snapshot.version, revision)
        || d->history.currentStateId() != ticket.currentStateId) return false;
    if (!d->history.releaseCpu(ticket.snapshot.stateId, ticket.storageEpoch)) return false;
    d->adoptCurrentStorage();
    return true;
}
bool EditorSession::commitHistoryMove(const EditorStateResult& result, quint64 revision) {
    if (!d->onOwnerThread() || !result.succeeded()) return false;
    const auto& ticket = result.d->ticket;
    using Kind = EditorStateRequest::Kind;
    if ((ticket.kind != Kind::Undo && ticket.kind != Kind::Redo)
        || !isCurrent(ticket.snapshot.version, revision)
        || d->history.currentStateId() != ticket.currentStateId
        || d->history.lease(ticket.snapshot.stateId).storageEpoch != ticket.storageEpoch
        || (ticket.kind == Kind::Undo && d->history.undoStateId() != ticket.snapshot.stateId)
        || (ticket.kind == Kind::Redo && d->history.redoStateId() != ticket.snapshot.stateId)) return false;
    if (!d->history.commitMove(ticket.currentStateId, ticket.snapshot.stateId, result.d->image)) return false;
    d->adoptCurrentStorage();
    d->advance(revision);
    return true;
}

void EditorSession::swapState(EditorSession& other) {
    if (this == &other) return;
    if (!d->onOwnerThread() || !other.d->onOwnerThread()) return;
    std::swap(d, other.d);
}

bool EditorSession::adoptDocumentRevision(quint64 documentRevision) {
    if (!d->onOwnerThread()) return false;
    if (documentRevision == 0 || documentRevision < d->version.document) return false;
    if (d->state != State::Ready || !d->hasPixels()) return false;
    d->advance(documentRevision);
    d->pagePending = false;
    return true;
}

} // namespace janus::core
