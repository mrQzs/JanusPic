#pragma once

#include "janus/uikit/janus_uikit_export.h"
#include "janus/uikit/ScrollCaptureController.h"
#include "janus/uikit/ScreenshotSession.h"
#include "janus/uikit/VectorAnnotationDoc.h"

#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>

#include <cstdint>
#include <functional>
#include <utility>

class QWidget;

namespace janus::uikit {

class ScreenshotOverlay;
class ScreenshotCountdownPill;
class ScrollCaptureController;

// One physical screen captured together with the logical desktop rectangle it
// occupies. Keeping the original frame avoids a second full-desktop copy while
// the user is selecting a region (important on multi-4K setups).
struct ScreenshotFrame {
    QRect geometry;
    QImage image;
    qreal devicePixelRatio = 1.0;
    QString name;
    QRect physicalGeometry = {};
};

// Immutable snapshot shown by the selector. Coordinates exposed to Qt callers are
// global logical coordinates, while physicalGeometry (when available, e.g. Win32
// Per-Monitor DPI v2) provides a contiguous hardware-pixel virtual desktop canvas
// free of Qt6 inter-screen logical coordinate gaps.
struct JANUS_UI_KIT_API ScreenshotDesktop {
    QRect geometry;
    QList<ScreenshotFrame> frames;
    QRect physicalGeometry = {};

    bool isValid() const noexcept;
    bool hasPhysicalLayout() const noexcept;
    QImage crop(const QRect& logicalRect) const;
    QImage cropPhysical(const QRect& physicalRect) const;
    QRect physicalToGlobalLogicalRect(const QRect& physicalRect) const;
    QRect globalLogicalToPhysicalRect(const QRect& logicalRect) const;
};

// Coordinates may arrive in either drag direction. This helper is deliberately
// public-to-the-module so selection and boundary behaviour can be unit tested
// without grabbing the real desktop.
JANUS_UI_KIT_API QRect normalizedScreenshotRect(const QPoint& start, const QPoint& end,
                                                const QRect& bounds);

class JANUS_UI_KIT_API ScreenshotCapture final : public QObject {
    Q_OBJECT
public:
    using Grabber = std::function<ScreenshotDesktop()>;

    explicit ScreenshotCapture(QWidget* owner);
    ~ScreenshotCapture() override;

    bool begin(ScreenshotMode mode = ScreenshotMode::Region);
    bool beginWithOptions(const ScreenshotCaptureOptions& options);
    bool isActive() const noexcept { return m_active; }
    QWidget* owner() const noexcept;
    const ScreenshotCaptureOutcome& lastOutcome() const noexcept { return m_lastOutcome; }

    void setGrabberForTest(Grabber grabber) { m_grabber = std::move(grabber); }
    void setCaptureDelayForTest(int delayMs) {
        m_captureDelayMs = qMax(0, delayMs);
        m_captureDelayOverridden = true;
    }
    void setScrollConfigurerForTest(std::function<void(ScrollCaptureController&)> configurer) {
        m_scrollConfigurer = std::move(configurer);
    }
    ScrollCaptureController* activeScrollController() const noexcept { return m_scrollController.data(); }

signals:
    void captured(const QImage& image);
    void captureRequested(const QImage& image, janus::uikit::ScreenshotAction action);
    void captureCompleted(const janus::uikit::ScreenshotCaptureOutcome& outcome);
    void cancelled();
    void failed(const QString& message);

private:
    void startCountdownOrAcquire(quint64 generation);
    void acquire(quint64 generation);
    void beginScrollCaptureFromOverlay(const QRect& globalLogicalRect,
                                       const QString& sourceApp,
                                       const QString& windowTitle);
    void finishScrollCapture(const QImage& stitchedImage,
                             const QRect& globalLogicalRect,
                             const QString& sourceApp,
                             const QString& windowTitle,
                             ScreenshotAction postAction = ScreenshotAction::Copy);
    void finishCapture(const QRect& logicalRect,
                       ScreenshotAction action = ScreenshotAction::Annotate,
                       quint64 targetNativeWindowId = 0,
                       bool includeWindowShadow = false,
                       const QString& sourceApp = {},
                       const QString& windowTitle = {},
                       const VectorAnnotationDoc& annotations = {},
                       const QString& recognizedOcrText = {},
                       const QRect& physicalRect = {},
                       const QRect& unclippedLogicalRect = {},
                       const QRect& unclippedPhysicalRect = {},
                       const QImage& prefetchedWindowImage = {},
                       bool prefetchedWindowAttempted = false);
    void finishCancelled();
    void finishFailed(const QString& message);
    void restoreOwner();

    QPointer<QWidget> m_owner;
    QPointer<ScreenshotOverlay> m_overlay;
    QPointer<ScreenshotCountdownPill> m_countdownPill;
    QPointer<ScrollCaptureController> m_scrollController;
    std::function<void(ScrollCaptureController&)> m_scrollConfigurer;
    ScreenshotDesktop m_desktop;
    Grabber m_grabber;
    ScreenshotCaptureOptions m_options;
    ScreenshotMode m_mode = ScreenshotMode::Region;
    ScreenshotCaptureOutcome m_lastOutcome;
    QElapsedTimer m_latencyTimer;
    qint64 m_firstPaintLatencyMs = 0;
    quint64 m_generation = 0;
    int m_captureDelayMs = 35;
    bool m_captureDelayOverridden = false;
    bool m_active = false;
    bool m_ownerWasVisible = false;
};

}  // namespace janus::uikit
