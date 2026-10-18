#include "janus/core/EditorSession.h"
#include "EditUndoStack.h"

#include <QThread>

namespace janus::core {

struct EditorSession::Impl {
    explicit Impl(qint64 budget) : history(budget) {}
    const QThread* owner = QThread::currentThread();
    EditorVersion version{QUuid::createUuid(), 0, 1};
    State state = State::Closed;
    QString path;
    int page = 0;
    QImage image;
    bool full = false;
    bool animated = false;
    bool pagePending = false;
    EditUndoStack history;
    quint64 savedStateId = 0;
    bool pendingModified = false;

    bool onOwnerThread() const { return QThread::currentThread() == owner; }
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
    d->advance(documentRevision);
    d->state = image.isNull() ? State::Error : State::Ready;
    d->path = path;
    d->page = page;
    d->image = image;
    d->full = full;
    d->animated = false;
    d->pagePending = false;
    d->history.reset(image);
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
    if (pageChange && !d->image.isNull()) {
        d->state = State::Ready;
        if (!d->animated) d->history.reset(d->image);
        // The page transition discarded history, but a failed transition must
        // not silently declare the retained edited pixels saved.
        d->savedStateId = wasModified ? 0 : d->history.currentStateId();
    } else {
        d->state = State::Error;
        d->image = {};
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
        && !d->image.isNull();
}

EditorSnapshot EditorSession::snapshot(quint64 documentRevision) const {
    if (!d->onOwnerThread() || !isCurrent(d->version, documentRevision)) return {};
    return {d->image, d->path, d->page, d->full, d->animated, d->version};
}

bool EditorSession::tryApply(const QImage& image, const EditorVersion& expected,
                             quint64 documentRevision) {
    if (image.isNull() || !isCurrent(expected, documentRevision) || !d->full) return false;
    d->advance(documentRevision);
    d->image = image;
    d->animated = false;
    d->history.pushState(image);
    return true;
}

bool EditorSession::promoteFullResolution(const QImage& image, const EditorVersion& expected,
                                          quint64 documentRevision) {
    // The synchronous decoder has just advanced the document revision. Validate
    // the old editor ticket before adopting that new decoded revision.
    if (!d->onOwnerThread() || image.isNull() || expected != d->version
        || d->state != State::Ready || d->full || documentRevision < expected.document)
        return false;
    d->advance(documentRevision);
    d->image = image;
    d->full = true;
    d->history.reset(image);
    d->savedStateId = d->history.currentStateId();
    return true;
}

bool EditorSession::startAnimation(const QImage& frame, const EditorVersion& expected,
                                   quint64 documentRevision) {
    if (frame.isNull() || !isCurrent(expected, documentRevision)) return false;
    d->advance(documentRevision);
    d->image = frame;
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
    d->image = d->history.undo();
    d->advance(documentRevision);
    return d->image;
}
QImage EditorSession::redo(quint64 documentRevision) {
    if (!d->onOwnerThread() || !isCurrent(d->version, documentRevision) || !canRedo()) return {};
    d->image = d->history.redo();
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

} // namespace janus::core
