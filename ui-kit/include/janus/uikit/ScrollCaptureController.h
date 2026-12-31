#pragma once

#include "janus/uikit/ScreenshotSession.h"
#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QObject>
#include <QPoint>
#include <QRect>
#include <QString>

#include <functional>
#include <memory>

namespace janus::uikit {

enum class ScrollDriveMode {
    AutoWheel = 0,
    Manual,
};

enum class ScrollCaptureStepStatus {
    FirstFrame = 0,
    Appended,
    NoMovement,
    ReachedBottom,
    LostLock,
    LimitReached,
    InvalidInput,
};

struct ScrollCaptureStepInfo {
    ScrollCaptureStepStatus status         = ScrollCaptureStepStatus::InvalidInput;
    int                     deltaY         = 0;
    int                     stitchedHeight = 0;
    double                  confidence     = 0.0;
    QString                 detail;
};

class JANUS_UI_KIT_API IScrollFrameStitcher {
public:
    virtual ~IScrollFrameStitcher() = default;

    virtual void reset() = 0;
    virtual ScrollCaptureStepInfo feedFrame(const QImage& frame) = 0;
    virtual QImage resultImage() const = 0;
    virtual QImage previewImage(int maxWidth, int maxHeight) const = 0;
    virtual int frameCount() const noexcept = 0;
    virtual int currentHeight() const noexcept = 0;
    virtual int frameWidth() const noexcept = 0;
};

struct ScrollCaptureOptions {
    QRect            roiGlobalRect;
    ScrollDriveMode  driveMode                 = ScrollDriveMode::AutoWheel;
    ScreenshotAction postAction                = ScreenshotAction::Copy;
    int              autoIntervalMs            = 250;
    int              manualSampleIntervalMs    = 60;
    int              wheelDeltaPerStep         = -240;
    bool             autoFinishOnBottom        = true;
    bool             registerGlobalStopHotkeys = true;
    bool             showPreviewOverlay        = true;
    QString          sourceApp;
    QString          windowTitle;
};

// Orchestrates automatic wheel-driven and manual scrolling long-screenshot capture:
// - Hollow 2px outer ROI indicator + WDA_EXCLUDEFROMCAPTURE anti-self-capture protection
// - Temporary global Space (finish) / Esc (cancel) hotkeys so target windows cannot swallow keys
// - Live vertical thumbnail strip preview & gentle partial-stitch preservation on lock loss (FM-09)
class JANUS_UI_KIT_API ScrollCaptureController final : public QObject {
    Q_OBJECT
public:
    using StitcherFactory = std::function<std::unique_ptr<IScrollFrameStitcher>()>;
    using FrameGrabberFn  = std::function<QImage(const QRect& roiGlobalRect)>;
    using WheelInjectorFn = std::function<bool(const QPoint& globalCenter, int wheelDelta)>;

    static void registerDefaultStitcherFactory(StitcherFactory factory);
    static std::unique_ptr<IScrollFrameStitcher> createDefaultStitcher();

    explicit ScrollCaptureController(QObject* parent = nullptr);
    ~ScrollCaptureController() override;

    void setStitcher(std::unique_ptr<IScrollFrameStitcher> stitcher);
    void setFrameGrabberForTest(FrameGrabberFn grabber);
    void setWheelInjectorForTest(WheelInjectorFn injector);

    bool start(const ScrollCaptureOptions& options);
    bool isActive() const noexcept;

    ScrollDriveMode  driveMode() const noexcept;
    void             setDriveMode(ScrollDriveMode mode);
    ScreenshotAction postAction() const noexcept;
    void             setPostAction(ScreenshotAction action) noexcept;

    int    capturedFrameCount() const noexcept;
    int    stitchedHeight() const noexcept;
    bool   isLostLock() const noexcept;
    QImage currentResultImage() const;
    QImage currentPreviewImage(int maxWidth = 140, int maxHeight = 360) const;

public slots:
    void stopAndFinish();
    void stopAndFinishWithAction(janus::uikit::ScreenshotAction action);
    void cancel();

signals:
    void progressUpdated(int stitchedWidth,
                         int stitchedHeight,
                         int frameCount,
                         janus::uikit::ScrollCaptureStepStatus status);
    void lockLost(const QString& hintMessage);
    void completed(const QImage& stitchedImage);
    void cancelled();
    void failed(const QString& errorMessage);

private:
    class Private;
    std::unique_ptr<Private> d;
};

}  // namespace janus::uikit
