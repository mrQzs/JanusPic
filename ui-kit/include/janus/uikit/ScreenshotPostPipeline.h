#pragma once

#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QObject>
#include <QString>

#include <memory>

namespace janus::core { class ICoreContext; }

namespace janus::uikit {

namespace screenshot_topics {
inline constexpr const char* kScreenshotArchived = "screenshot.archived";
inline constexpr const char* kScreenshotLibraryOpen = "screenshot.library.open";
}  // namespace screenshot_topics

struct ScreenshotArchiveMetadata {
    QString sourceApp;
    QString windowTitle;
    QString annotationJson;
    QString tags;
    qint64  captureLatencyMs = 0;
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
    void submit(const QImage& rawBaseImage,
                const QImage& displayImage,
                const ScreenshotArchiveMetadata& metadata = {},
                bool copyToClipboard = true,
                bool archiveToLibrary = true);

    bool isBusy() const noexcept;
    void waitForIdle();

signals:
    void archived(const janus::core::ScreenshotRecord& record, bool fellBackToPng);
    void archiveFailed(const QString& errorMessage);

private:
    class Private;
    std::unique_ptr<Private> d;
};

}  // namespace janus::uikit
