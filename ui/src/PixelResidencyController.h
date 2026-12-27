#pragma once

#include "janus/core/ExactImageBacking.h"
#include "janus/ui/janus_ui_export.h"
#include <QObject>
#include <functional>
#include <memory>

namespace janus::core { class EditorSession; class IDocumentSession; }
namespace janus::ui {
class ImageView;

// GUI coordinator. A single worker writes an immutable source at a time;
// session commits and actual-presentation acknowledgement stay on the GUI
// thread. The host supplies its editing/loading/save/modal eligibility guard.
class JANUS_UI_API PixelResidencyController final : public QObject {
    Q_OBJECT
public:
    struct Options {
        qint64 minimumSourceBytes = 64LL * 1024 * 1024;
        // When > 0, keep the active displayed source/MemoryPyramid resident in
        // RAM while (historyCpuBytes + currentSourceBytes) fits within this
        // budget; non-current undo/redo states >= minimumSourceBytes still
        // spill to ExactImageBacking first. 0 preserves unconditional spill.
        qint64 activeResidentBudgetBytes = 0;
        int idleDelayMs = 600;
        int presentationTimeoutMs = 5000;
        core::ExactImageBacking::CreateOptions backing;
    };
    PixelResidencyController(core::EditorSession* editor, core::IDocumentSession* document,
                             ImageView* view, std::function<bool()> eligible,
                             Options options, QObject* parent = nullptr);
    ~PixelResidencyController() override;
    void setEnabled(bool enabled);
    void setActiveResidentBudgetBytes(qint64 bytes);
    void request();
    void cancel();
    bool busy() const;
signals:
    void storageChanged();
    // Diagnostics only: failure keeps recoverable pixels and suppresses repeat
    // writes for this source/edit version. No modal error in an idle task.
    void attemptFinished(bool released);
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
} // namespace janus::ui
