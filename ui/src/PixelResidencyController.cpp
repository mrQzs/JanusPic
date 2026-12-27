#include "PixelResidencyController.h"
#include "ImageView.h"
#include "janus/core/EditorSession.h"
#include "janus/core/ExactImageBackingProof.h"
#include "janus/core/IDocumentPixelStorage.h"
#include "janus/core/IDocumentSession.h"
#include <QEvent>
#include <QFutureWatcher>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QtConcurrentRun>
#include <algorithm>
#include <limits>
#include <utility>

namespace janus::ui {
using namespace janus::core;
namespace {
bool sameOwner(const QImage& a, const QImage& b) {
    return !a.isNull() && !b.isNull() && a.cacheKey() == b.cacheKey()
        && a.constBits() == b.constBits();
}
struct Candidate {
    EditorVersion version;
    quint64 viewToken = 0;
    qint64 sourceKey = 0;
    QImage source, current;
    std::shared_ptr<const ExactImageBackingProof> existingProof;
    DocumentBackingRequest document;
    bool releaseDocument = false;
    QList<EditorStateRequest> editors;
    QList<quint64> stateIds;
};
struct Prepared {
    EditorVersion version;
    quint64 viewToken = 0;
    qint64 sourceKey = 0;
    std::shared_ptr<const ExactImageBackingProof> proof;
    DocumentBackingResult document;
    bool releaseDocument = false, touchesCurrent = false;
    QList<EditorStateResult> editors;
    QList<quint64> stateIds;
    QImage preview;
    bool succeeded = false;
};
Prepared prepare(Candidate& candidate, const ExactImageBacking::CreateOptions& options,
                 const std::atomic_bool* cancel) {
    Prepared out;
    out.version = candidate.version;
    out.viewToken = candidate.viewToken;
    out.sourceKey = candidate.sourceKey;
    try {
        if (cancel->load()) return out;
        out.proof = candidate.existingProof;
        if (!out.proof) out.proof = ExactImageBackingProof::create(candidate.source, options, cancel).proof;
        if (!out.proof || cancel->load()) return out;
        out.touchesCurrent = out.proof->matchesSource(candidate.current);
        out.releaseDocument = candidate.releaseDocument;
        out.stateIds = candidate.stateIds;
        if (candidate.document.isValid()) {
            out.document = candidate.document.acceptProof(*out.proof, cancel);
            if (!out.document.succeeded()) return out;
        }
        for (const auto& request : candidate.editors) {
            auto result = request.acceptProof(*out.proof);
            if (!result.succeeded() || cancel->load()) return out;
            out.editors.append(std::move(result));
        }
        if (out.touchesCurrent) {
            const auto previewSource = candidate.source.width() > 512 || candidate.source.height() > 512
                ? candidate.source.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                : candidate.source;
            out.preview = previewSource.convertToFormat(QImage::Format_ARGB32_Premultiplied).copy();
            out.preview.setDevicePixelRatio(1);
            if (out.preview.isNull()) return out;
        }
        out.succeeded = !cancel->load();
    } catch (...) {
        // Background optimization is optional. Never let an allocation or
        // metadata exception cross the worker boundary and lose the CPU path.
    }
    return out;
}
}

struct PixelResidencyController::Impl {
    PixelResidencyController* q;
    EditorSession* editor;
    IDocumentSession* document;
    IDocumentPixelStorage* storage;
    QPointer<ImageView> view;
    std::function<bool()> eligible;
    Options options;
    QTimer idle, deadline;
    bool enabled = false;
    QFutureWatcher<Prepared>* worker = nullptr;
    std::shared_ptr<std::atomic_bool> cancellation;
    EditorVersion failureVersion;
    QSet<qint64> failedSources;
    quint64 nextPresentation = 1;
    struct Pending {
        EditorVersion version;
        quint64 sourceToken = 0, presentation = 0;
        qint64 sourceKey = 0;
        bool document = false;
        QList<quint64> states;
    } pending;

    bool canRun() const {
        return enabled && editor && document && storage && document->isOpen() && view && view->isVisible()
            && !view->animPlayback() && !view->compareEnabled() && !view->cropSelectionActive()
            && (!eligible || eligible());
    }
    bool current(const EditorVersion& version, quint64 sourceToken) const {
        return canRun() && view->sourcePresentationToken() == sourceToken
            && editor->isCurrent(version, document->stateRevision());
    }
    bool large(const QImage& image) const {
        return !image.isNull() && image.sizeInBytes() >= options.minimumSourceBytes
            && !failedSources.contains(image.cacheKey());
    }
    Candidate capture() {
        Candidate out;
        if (!canRun()) return out;
        const auto snapshot = editor->recoverableSnapshot(document->stateRevision());
        if (!snapshot.isValid() || snapshot.animated || !snapshot.fullResolution) return out;
        if (failureVersion != snapshot.version) {
            failureVersion = snapshot.version;
            failedSources.clear();
        }
        const QImage docImage = storage && storage->pixelStorageState().fullImageResident
            ? document->currentImage() : QImage();
        QList<EditorStateRequest> requests;
        for (const auto id : editor->retainedStateIds()) {
            auto request = editor->prepareBacking(id, document->stateRevision());
            if (request.isValid()) requests.append(std::move(request));
        }
        if (options.activeResidentBudgetBytes > 0) {
            if (!sameOwner(docImage, snapshot.image) && large(docImage)) {
                out.source = docImage;
            } else {
                for (const auto& request : requests) {
                    const auto image = request.snapshot().image;
                    if (!sameOwner(image, snapshot.image) && large(image)) {
                        out.source = image;
                        break;
                    }
                }
            }
            if (out.source.isNull()) {
                const qint64 historyBytes = std::max<qint64>(0, editor->storageStats().historyCpuBytes);
                const qint64 activeBytes = std::max<qint64>(0, snapshot.image.sizeInBytes());
                const bool exceedsActiveBudget = activeBytes > options.activeResidentBudgetBytes
                    || historyBytes > options.activeResidentBudgetBytes - activeBytes;
                if (exceedsActiveBudget) {
                    if (large(docImage)) out.source = docImage;
                    else if (large(snapshot.image)) out.source = snapshot.image;
                }
            }
        } else {
            if (large(docImage)) out.source = docImage;
            else if (large(snapshot.image)) out.source = snapshot.image;
            else for (const auto& request : requests) {
                const auto image = request.snapshot().image;
                if (large(image)) { out.source = image; break; }
            }
        }
        if (out.source.isNull()) return {};
        out.version = snapshot.version;
        out.viewToken = view->sourcePresentationToken();
        out.sourceKey = out.source.cacheKey();
        out.current = snapshot.image;
        if (sameOwner(docImage, out.source)) {
            out.releaseDocument = true;
            out.document = storage->prepareExactBacking();
            out.existingProof = storage->residentBackingProof();
            if (!out.document.isValid() && !out.existingProof) return {};
        }
        for (const auto& request : requests) {
            if (sameOwner(request.snapshot().image, out.source)) {
                out.editors.append(request);
                out.stateIds.append(request.stateId());
            }
        }
        for (const auto id : editor->retainedStateIds()) {
            if (out.stateIds.contains(id)) continue;
            auto proof = editor->residentBackingProof(id, document->stateRevision());
            if (proof && proof->matchesSource(out.source)) {
                out.stateIds.append(id);
                if (!out.existingProof) out.existingProof = std::move(proof);
            }
        }
        if (!out.releaseDocument && out.stateIds.isEmpty()) return {};
        return out;
    }
    void fail(qint64 sourceKey) {
        failedSources.insert(sourceKey);
        QPointer<PixelResidencyController> guard(q);
        emit q->attemptFinished(false);
        if (guard) q->request(); // Other source groups may still fit the budgets.
    }
    void release() {
        const auto ticket = std::exchange(pending, {});
        deadline.stop();
        if (!current(ticket.version, ticket.sourceToken)) { q->request(); return; }
        bool changed = false;
        if (ticket.document && storage->pixelStorageState().fullImageResident) {
            if (!storage->releaseCpuPixels(storage->prepareCpuRelease())) {
                fail(ticket.sourceKey);
                return;
            }
            changed = true;
        }
        for (const auto state : ticket.states) {
            const auto request = editor->prepareCpuRelease(state, document->stateRevision());
            if (request.isValid()) changed |= editor->releaseCpu(request, document->stateRevision());
        }
        QPointer<PixelResidencyController> guard(q);
        if (changed) emit q->storageChanged();
        if (!guard) return;
        emit q->attemptFinished(changed);
        if (guard) q->request();
    }
    void accept(const Prepared& result) {
        // A request made for the new image while this worker was running could
        // not start another worker. Re-evaluate that image after discarding the
        // stale completion instead of waiting for an unrelated UI action.
        if (!current(result.version, result.viewToken)) { q->request(); return; }
        if (!result.succeeded || !result.proof) { fail(result.sourceKey); return; }
        if (result.document.succeeded() && !storage->attachExactBacking(result.document)) {
            fail(result.sourceKey); return;
        }
        for (const auto& completion : result.editors) {
            if (!editor->attachBacking(completion, document->stateRevision())) {
                fail(result.sourceKey); return;
            }
        }
        pending = {result.version, result.viewToken, 0, result.sourceKey,
                   result.releaseDocument, result.stateIds};
        if (!result.touchesCurrent) { release(); return; }
        if (!nextPresentation) { pending = {}; fail(result.sourceKey); return; }
        const quint64 token = nextPresentation++;
        pending.presentation = token;
        QPointer<PixelResidencyController> guard(q);
        const bool installed = view->tryReplaceSourceWithExactBacking(
            *result.proof, result.preview, result.viewToken, token);
        if (!guard) return;
        if (!installed) {
            // A verified replacement may already exist after a hide/cancel.
            // Reuse it and its exact file, never serialize another copy.
            const bool retried = view && view->requestExactBackingPresentation(
                result.proof->backing(), result.viewToken, token);
            if (!guard) return;
            if (!retried) {
                pending = {};
                if (canRun()) fail(result.sourceKey);
                return;
            }
        }
        if (pending.presentation == token) deadline.start(options.presentationTimeoutMs);
    }
    void start() {
        if (worker || pending.presentation || !canRun()) return;
        // Restoring undo/redo makes its former current state resident history.
        // Its previously verified file can release that CPU lease immediately;
        // no current/compare presentation depends on it under canRun().
        const auto before = editor->recoverableSnapshot(document->stateRevision());
        bool historyChanged = false;
        if (before.isValid()) for (const auto id : editor->retainedStateIds()) {
            if (id == before.stateId) continue;
            auto proof = editor->residentBackingProof(id, document->stateRevision());
            if (proof && proof->backing()->descriptor().pixelBytes >= options.minimumSourceBytes) {
                const auto request = editor->prepareCpuRelease(id, document->stateRevision());
                if (request.isValid()) historyChanged |= editor->releaseCpu(request, document->stateRevision());
            }
        }
        if (historyChanged) {
            QPointer<PixelResidencyController> guard(q);
            emit q->storageChanged();
            if (!guard || !canRun()) return;
        }
        Candidate candidate = capture();
        if (candidate.source.isNull()) return;
        cancellation = std::make_shared<std::atomic_bool>(false);
        auto cancel = cancellation;
        auto* watcher = new QFutureWatcher<Prepared>(q);
        worker = watcher;
        QObject::connect(watcher, &QFutureWatcher<Prepared>::finished, q, [this, watcher, cancel] {
            worker = nullptr;
            cancellation.reset();
            auto result = watcher->result();
            watcher->deleteLater();
            if (!cancel->load()) accept(result);
            else q->request();
        });
        watcher->setFuture(QtConcurrent::run([candidate = std::move(candidate),
                                              options = options.backing, cancel]() mutable {
            auto result = prepare(candidate, options, cancel.get());
            candidate = {}; // Future functors must not retain source/request leases.
            return result;
        }));
    }
};

PixelResidencyController::PixelResidencyController(EditorSession* editor, IDocumentSession* document,
        ImageView* view, std::function<bool()> eligible, Options options, QObject* parent)
    : QObject(parent), d(std::make_unique<Impl>()) {
    d->q = this; d->editor = editor; d->document = document;
    d->storage = dynamic_cast<IDocumentPixelStorage*>(document);
    d->view = view; d->eligible = std::move(eligible); d->options = std::move(options);
    d->options.minimumSourceBytes = std::max<qint64>(1, d->options.minimumSourceBytes);
    d->options.activeResidentBudgetBytes = std::max<qint64>(0, d->options.activeResidentBudgetBytes);
    d->options.idleDelayMs = std::max(0, d->options.idleDelayMs);
    d->options.presentationTimeoutMs = std::max(1, d->options.presentationTimeoutMs);
    d->idle.setSingleShot(true); d->deadline.setSingleShot(true);
    connect(&d->idle, &QTimer::timeout, this, [this] { d->start(); });
    connect(&d->deadline, &QTimer::timeout, this, [this] {
        const auto key = d->pending.sourceKey;
        QPointer<PixelResidencyController> guard(this);
        cancel();
        if (guard) d->fail(key);
    });
    if (view) {
        view->installEventFilter(this);
        connect(view, &ImageView::exactSourcePresented, this, [this](quint64 token) {
            if (token && token == d->pending.presentation) d->release();
        });
        connect(view, &ImageView::exactSourceReplacementCanceled, this, [this](quint64 token) {
            if (token == d->pending.presentation) {
                d->deadline.stop();
                d->pending = {};
                request();
            }
        });
    }
}
PixelResidencyController::~PixelResidencyController() { cancel(); }
void PixelResidencyController::setEnabled(bool enabled) {
    d->enabled = enabled;
    if (enabled) request(); else cancel();
}
void PixelResidencyController::setActiveResidentBudgetBytes(qint64 bytes) {
    const qint64 clamped = std::max<qint64>(0, bytes);
    if (d->options.activeResidentBudgetBytes == clamped) return;
    d->options.activeResidentBudgetBytes = clamped;
    if (d->enabled) request();
}
void PixelResidencyController::request() {
    if (!d->canRun()) { cancel(); return; }
    if (!d->worker && !d->pending.presentation && !d->idle.isActive())
        d->idle.start(d->options.idleDelayMs);
}
void PixelResidencyController::cancel() {
    d->idle.stop(); d->deadline.stop();
    if (d->cancellation) d->cancellation->store(true);
    const auto token = std::exchange(d->pending.presentation, 0);
    d->pending = {};
    if (token && d->view) d->view->cancelExactBackingPresentation(token);
}
bool PixelResidencyController::busy() const { return d->worker || d->pending.presentation || d->idle.isActive(); }
bool PixelResidencyController::eventFilter(QObject* watched, QEvent* event) {
    if (watched == d->view) {
        if (event->type() == QEvent::Hide) cancel();
        else if (event->type() == QEvent::Show) request();
    }
    return QObject::eventFilter(watched, event);
}
} // namespace janus::ui
