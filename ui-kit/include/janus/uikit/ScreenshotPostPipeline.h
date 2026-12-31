#pragma once

#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QObject>
#include <QString>

#include <functional>
#include <memory>
#include <optional>

namespace janus::core { class ICoreContext; }

namespace janus::uikit {

namespace screenshot_topics {
inline constexpr const char* kScreenshotArchived    = "screenshot.archived";
inline constexpr const char* kScreenshotOcrIndexed  = "screenshot.ocr_indexed";
inline constexpr const char* kScreenshotSyncChanged = "screenshot.sync_changed";
inline constexpr const char* kScreenshotLibraryOpen = "screenshot.library.open";
inline constexpr const char* kPinOpenInViewer       = "screenshot.pin.open_viewer";
}  // namespace screenshot_topics

struct ScreenshotArchiveMetadata {
    QString sourceApp;
    QString windowTitle;
    QString annotationJson;
    QString ocrText; // Pre-recognized overlay OCR/QR text when already extracted interactively
    QString tags;
    qint64  captureLatencyMs = 0;
};

struct ScreenshotWorkbenchHandoff {
    quint64                       handoffId = 0;
    quint64                       archiveJobId = 0;
    QImage                        rawBaseImage;
    QImage                        expectedDisplayImage;
    QString                       annotationJson;
    QString                       libraryRootDir;
    QString                       databasePath;
    bool                          archiveSettled = false;
    bool                          archiveSucceeded = false;
    janus::core::ScreenshotRecord archivedRecord;
};

enum class ScreenshotWorkbenchCommitStatus {
    NotFound,
    SyncedToLibrary,
    DeferredPendingArchive,
    UpdatedLocalOnly,
};

// Non-blocking Dual-Track Post-Capture Pipeline:
// Track 1 (Hot Exit, GUI thread, < 15 ms): Writes RGBA + PNG to system clipboard immediately.
// Track 2 (Cold Archive, Worker thread): Encodes Modular lossless .jxl (effort=2, keep_invisible=1)
// with automatic .png fallback, generates .webp thumbnail, indexes into SQLite + FTS5, and
// runs configured retention cleanup without ever blocking the user interface.
class JANUS_UI_KIT_API ScreenshotPostPipeline final : public QObject {
    Q_OBJECT
public:
    explicit ScreenshotPostPipeline(janus::core::ICoreContext* context,
                                    QObject* parent = nullptr);
    ~ScreenshotPostPipeline() override;

    // Writes displayImage to clipboard immediately (if copyToClipboard == true) and enqueues
    // rawBaseImage + metadata for asynchronous lossless archival into Screenshots Library.
    // Returns a non-zero jobId when queued for archival (or 0 if archival was skipped).
    quint64 submit(const QImage& rawBaseImage,
                   const QImage& displayImage,
                   const ScreenshotArchiveMetadata& metadata = {},
                   bool copyToClipboard = true,
                   bool archiveToLibrary = true);

    bool isBusy() const noexcept;
    void cancelBackgroundWork() noexcept;
    void resumeBackgroundWork() noexcept;
    void waitForIdle();

    // Atomically generates (or overwrites) a .webp (.png fallback) thumbnail inside
    // <libraryRootDir>/.thumbs/<stem>.webp and returns its clean file path.
    static QString generateThumbnailFile(const QImage& displayImage,
                                         const QString& libraryRootDir,
                                         const QString& stem);

    // Cross-plugin workbench handoff bridge (ScreenshotOverlay -> Enter/OpenViewer -> AnnotationDialog):
    // Preserves clean un-burned rawBaseImage + inline vector layers across the temporary capture PNG
    // and synchronizes AnnotationDialog edits back to ScreenshotLibraryStore whether background
    // archiving completes before or after AnnotationDialog accepts.
    static quint64 createWorkbenchHandoff(const QImage& rawBaseImage,
                                          const QImage& expectedDisplayImage,
                                          const QString& annotationJson,
                                          quint64 archiveJobId,
                                          const QString& libraryRootDir = {},
                                          const QString& databasePath = {});
    static bool bindWorkbenchHandoffPath(quint64 handoffId, const QString& tempCapturePath);
    static void markWorkbenchHandoffOpened(const QString& tempCapturePath);
    static void discardWorkbenchHandoff(quint64 handoffId);
    static void discardWorkbenchHandoffForPath(const QString& tempCapturePath);
    static int  reapSettledWorkbenchHandoffs(const QString& activeDocPath,
                                             const QString& pendingAnnotationPath = {});
    static std::optional<ScreenshotWorkbenchHandoff> findWorkbenchHandoff(const QString& openPath);
    static ScreenshotWorkbenchCommitStatus commitWorkbenchHandoffUpdate(
        const QString& openPath,
        const QString& newAnnotationJson,
        const QImage& newCompositedImage,
        janus::core::ScreenshotRecord* settledRecordOut = nullptr,
        QString* libraryRootDirOut = nullptr,
        QString* databasePathOut = nullptr);
    static QString resolveArchivedOrigPathForOpenPath(const QString& openPath);
    static void setArchiveWorkerHookForTest(std::function<void()> hook);

signals:
    void archived(const janus::core::ScreenshotRecord& record, bool fellBackToPng);
    void jobArchived(quint64 jobId, const janus::core::ScreenshotRecord& record, bool fellBackToPng);
    void ocrIndexed(qint64 recordId, const QString& ocrText);
    void cloudSyncCompleted(qint64 recordId, int syncState, bool ok, bool deduplicatedBlob);
    void archiveFailed(const QString& errorMessage);

private:
    class Private;
    std::unique_ptr<Private> d;
};

}  // namespace janus::uikit
