#pragma once

#include "janus/uikit/janus_uikit_export.h"
#include "janus/uikit/ScreenshotSession.h"

#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QString>

#include <functional>
#include <utility>

class QWidget;

namespace janus::uikit {

class ScreenshotOverlay;

// One physical screen captured together with the logical desktop rectangle it
// occupies. Keeping the original frame avoids a second full-desktop copy while
// the user is selecting a region (important on multi-4K setups).
struct ScreenshotFrame {
    QRect geometry;
    QImage image;
    qreal devicePixelRatio = 1.0;
    QString name;
};

// Immutable snapshot shown by the selector. Coordinates exposed to the UI are
// Qt global logical coordinates; crop() composes only the accepted region at
// the highest DPR of the screens it intersects.
struct JANUS_UI_KIT_API ScreenshotDesktop {
    QRect geometry;
    QList<ScreenshotFrame> frames;

    bool isValid() const noexcept;
    QImage crop(const QRect& logicalRect) const;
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
    bool isActive() const noexcept { return m_active; }
    QWidget* owner() const noexcept;

    void setGrabberForTest(Grabber grabber) { m_grabber = std::move(grabber); }
    void setCaptureDelayForTest(int delayMs) { m_captureDelayMs = qMax(0, delayMs); }

signals:
    void captured(const QImage& image);
    void captureRequested(const QImage& image, janus::uikit::ScreenshotAction action);
    void cancelled();
    void failed(const QString& message);

private:
    void acquire(quint64 generation);
    void finishCapture(const QRect& logicalRect,
                       ScreenshotAction action = ScreenshotAction::Annotate);
    void finishCancelled();
    void finishFailed(const QString& message);
    void restoreOwner();

    QPointer<QWidget> m_owner;
    QPointer<ScreenshotOverlay> m_overlay;
    ScreenshotDesktop m_desktop;
    Grabber m_grabber;
    ScreenshotMode m_mode = ScreenshotMode::Region;
    quint64 m_generation = 0;
    int m_captureDelayMs = 120;
    bool m_active = false;
    bool m_ownerWasVisible = false;
};

}  // namespace janus::uikit
