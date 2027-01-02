#include "janus/uikit/ScreenshotSession.h"
#include "ScreenshotCapture.h"

namespace janus::uikit {

class ScreenshotSession::Private final {
public:
    explicit Private(QWidget* owner) : capture(owner) {}
    ScreenshotCapture capture;
};

ScreenshotSession::ScreenshotSession(QWidget* owner, QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(owner)) {
    connect(&d->capture, &ScreenshotCapture::captured,
            this, &ScreenshotSession::captured);
    connect(&d->capture, &ScreenshotCapture::captureRequested,
            this, &ScreenshotSession::captureRequested);
    connect(&d->capture, &ScreenshotCapture::captureCompleted,
            this, &ScreenshotSession::captureCompleted);
    connect(&d->capture, &ScreenshotCapture::cancelled,
            this, &ScreenshotSession::cancelled);
    connect(&d->capture, &ScreenshotCapture::cancelNotice,
            this, &ScreenshotSession::cancelNotice);
    connect(&d->capture, &ScreenshotCapture::failed,
            this, &ScreenshotSession::failed);
}

ScreenshotSession::~ScreenshotSession() = default;

bool ScreenshotSession::begin(ScreenshotMode mode) {
    return d->capture.begin(mode);
}

bool ScreenshotSession::beginWithOptions(const ScreenshotCaptureOptions& options) {
    return d->capture.beginWithOptions(options);
}

bool ScreenshotSession::isActive() const noexcept {
    return d->capture.isActive();
}

QWidget* ScreenshotSession::owner() const noexcept {
    return d->capture.owner();
}

const ScreenshotCaptureOutcome& ScreenshotSession::lastOutcome() const noexcept {
    return d->capture.lastOutcome();
}

}  // namespace janus::uikit
