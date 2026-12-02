#pragma once

#include "janus/core/janus_core_export.h"
#include "janus/core/ExactImageBacking.h"

#include <QImage>
#include <QMetaType>
#include <QString>
#include <QUuid>
#include <memory>

namespace janus::core {

// Value-only ticket: safe to capture in a worker, never an address or cacheKey.
// The editor identity prevents tickets from another window/session matching.
struct EditorVersion {
    QUuid session;
    quint64 document = 0;
    quint64 revision = 0;
    bool isValid() const { return !session.isNull() && document != 0 && revision != 0; }
    bool operator==(const EditorVersion&) const = default;
};

struct EditorSnapshot {
    QImage image; // implicitly shared; a worker's mutation detaches its copy
    QString path;
    int page = 0;
    bool fullResolution = false;
    bool animated = false;
    EditorVersion version;
    bool isValid() const { return version.isValid() && !image.isNull(); }
};

// Host-only recoverable view. Keep EditorSnapshot above unchanged: plugins
// return that existing type by value across the janus-plugin-2.3 ABI.
struct EditorPixelSnapshot {
    QImage image;
    QString path;
    int page = 0;
    bool fullResolution = false;
    bool animated = false;
    EditorVersion version;
    quint64 stateId = 0;
    std::shared_ptr<const ExactImageBacking> backing; // immutable worker lease
    bool isValid() const { return version.isValid() && (!image.isNull() || bool(backing)); }
    // Explicit worker operation. Never mutates the session or its revision.
    JANUS_CORE_API ExactImageBacking::ImageResult materialize(
        const std::atomic_bool* cancel = nullptr,
        qint64 byteBudget = ExactImageBacking::DefaultMaximumBytes) const;
};

class EditorStateResult;
class ExactImageBackingProof;
// Opaque value ticket: callers cannot substitute a different image/backing or
// forge identities. Copies lease the captured pixels/file until released.
class JANUS_CORE_API EditorStateRequest final {
public:
    enum class Kind { Invalid, AttachBacking, ReleaseCpu, Undo, Redo };
    EditorStateRequest() = default;
    bool isValid() const;
    Kind kind() const;
    quint64 stateId() const;
    EditorPixelSnapshot snapshot() const;
    EditorStateResult createBacking(const ExactImageBacking::CreateOptions& options = {},
                                   const std::atomic_bool* cancel = nullptr) const;
    // Worker-side adoption of an exact file created from this captured Qt
    // image owner. Different pixels/owners and non-attach tickets are rejected.
    // The result keeps only the file and opaque identity, never proof/source;
    // the session still validates its version/state/storage epoch at attach.
    EditorStateResult acceptProof(const ExactImageBackingProof& proof) const;
    EditorStateResult restore(const std::atomic_bool* cancel = nullptr,
                             qint64 byteBudget = ExactImageBacking::DefaultMaximumBytes) const;
private:
    struct Data;
    std::shared_ptr<const Data> d;
    friend class EditorSession;
    friend class EditorStateResult;
};

class JANUS_CORE_API EditorStateResult final {
public:
    EditorStateResult() = default;
    bool succeeded() const;
    ExactImageBacking::Error error() const;
    QString message() const;
    QImage image() const; // shared copy; caller edits detach from the result
    std::shared_ptr<const ExactImageBacking> backing() const;
private:
    struct Data;
    std::shared_ptr<const Data> d;
    friend class EditorStateRequest;
    friend class EditorSession;
};

struct EditorStorageStats {
    qint64 historyCpuBytes = 0; // excludes current resident state
    qint64 backingBytes = 0; // retained files, including current; excludes external-only leases
    qint64 historyBudgetBytes = 0;
    qint64 backingBudgetBytes = 0;
    int stateCount = 0;
    quint64 currentStateId = 0;
    quint64 savedStateId = 0;
    bool currentResident = false;
};

// Single source of truth for editable pixels/history. No widgets, decoder,
// EventBus or plugin knowledge. Mutations belong to the constructing thread;
// workers consume snapshots and return results to that thread for tryApply().
class JANUS_CORE_API EditorSession final {
public:
    enum class State { Closed, Loading, Ready, Error };
    explicit EditorSession(qint64 historyBudgetBytes = 512LL * 1024 * 1024);
    ~EditorSession();
    EditorSession(const EditorSession&) = delete;
    EditorSession& operator=(const EditorSession&) = delete;

    void opened(const QString& path, int page, const QImage& image,
                bool fullResolution, quint64 documentRevision);
    void loading(quint64 documentRevision, bool pageChange);
    void failed(quint64 documentRevision, bool pageChange);
    void closed(quint64 documentRevision);

    State state() const;
    QString path() const;
    int page() const;
    bool pagePending() const;
    EditorVersion version() const;
    EditorSnapshot snapshot(quint64 documentRevision) const;
    EditorPixelSnapshot recoverableSnapshot(quint64 documentRevision) const;
    bool isCurrent(const EditorVersion& expected, quint64 documentRevision) const;
    bool tryApply(const QImage& image, const EditorVersion& expected,
                  quint64 documentRevision);
    bool promoteFullResolution(const QImage& image, const EditorVersion& expected,
                               quint64 documentRevision);
    // B7-T5 RAW 显影:用新显影出的全尺寸图替换「原图」,清掉撤销历史;新底图算作已保存
    // (显影参数存在编辑记录里,原文件不改,不该被当成未保存的改动)。
    bool rebase(const QImage& image, const EditorVersion& expected, quint64 documentRevision);
    bool startAnimation(const QImage& frame, const EditorVersion& expected,
                        quint64 documentRevision);
    void animationFrame(const QImage& frame, quint64 documentRevision);

    // Tracks pixel edits relative to the last successful save or source open.
    // View-only transforms and animation playback do not change this baseline.
    bool isModified() const;
    // Call only after the exact captured version was successfully written.
    // A stale save completion must never clear newer edits.
    bool markSaved(const EditorVersion& expected, quint64 documentRevision);

    bool canUndo() const;
    bool canRedo() const;
    QImage undo(quint64 documentRevision);
    QImage redo(quint64 documentRevision);
    QImage originalImage() const; // resident pixels only; null if backed-only or evicted
    bool originalAvailable() const; // retained and recoverable; no file I/O
    EditorPixelSnapshot originalSnapshot(quint64 documentRevision) const;
    void setHistoryBudget(qint64 bytes);

    // Backing storage defaults to 4 GiB, independently of the CPU history
    // budget. The current state survives a later reduction below its size.
    // External worker leases may delay physical file deletion after eviction.
    void setBackingBudget(qint64 bytes);
    EditorStorageStats storageStats() const;
    QList<quint64> retainedStateIds() const;
    // No I/O. Reuses a privately verified resident/backing pair, including a
    // restored undo state, without writing a duplicate file. The short-lived
    // proof pins its source until all consumers finish validating it.
    std::shared_ptr<const ExactImageBackingProof> residentBackingProof(
        quint64 stateId, quint64 documentRevision) const;
    EditorStateRequest prepareBacking(quint64 stateId, quint64 documentRevision) const;
    bool attachBacking(const EditorStateResult& result, quint64 documentRevision);
    EditorStateRequest prepareCpuRelease(quint64 stateId, quint64 documentRevision) const;
    bool releaseCpu(const EditorStateRequest& ticket, quint64 documentRevision);
    // prepare -> worker restore -> commit. Failures/stale completions leave
    // pixels, history cursor, dirty baseline and revision unchanged.
    EditorStateRequest prepareUndo(quint64 documentRevision) const;
    EditorStateRequest prepareRedo(quint64 documentRevision) const;
    bool commitHistoryMove(const EditorStateResult& result, quint64 documentRevision);

    // Multi-tab state handoff (F45): swaps internal state while keeping the
    // EditorSession pointer address stable for observers such as PixelResidencyController.
    void swapState(EditorSession& other);
    // Rebinds a restored ready session to a newer document stateRevision after
    // reopening the tab's backing file, advancing the editor version monotonically.
    bool adoptDocumentRevision(quint64 documentRevision);

private:
    EditorStateRequest prepareState(EditorStateRequest::Kind kind, quint64 stateId,
                                    quint64 documentRevision) const;
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace janus::core

Q_DECLARE_METATYPE(janus::core::EditorVersion)
