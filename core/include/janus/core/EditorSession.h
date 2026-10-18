#pragma once

#include "janus/core/janus_core_export.h"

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
    bool isCurrent(const EditorVersion& expected, quint64 documentRevision) const;
    bool tryApply(const QImage& image, const EditorVersion& expected,
                  quint64 documentRevision);
    bool promoteFullResolution(const QImage& image, const EditorVersion& expected,
                               quint64 documentRevision);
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
    QImage originalImage() const; // null if the original was evicted
    void setHistoryBudget(qint64 bytes);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace janus::core

Q_DECLARE_METATYPE(janus::core::EditorVersion)
