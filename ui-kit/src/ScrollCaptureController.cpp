#include "janus/uikit/ScrollCaptureController.h"

#include "ScreenshotCapture.h"
#include "janus/base/GlobalHotkeyManager.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QRegion>
#include <QScreen>
#include <QShowEvent>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <utility>

namespace janus::uikit {

namespace {

constexpr int kScrollFinishHotkeyId = 0x4A61; // Space: stop & finish
constexpr int kScrollCancelHotkeyId = 0x4A62; // Esc:   stop & cancel
constexpr quint32 kVkSpace  = 0x20;
constexpr quint32 kVkEscape = 0x1B;
constexpr int kBorderThickness = 2;
constexpr int kBorderPad       = 3;

std::mutex g_stitcherFactoryMutex;
std::once_flag g_stitcherFactoryCleanupOnce;
ScrollCaptureController::StitcherFactory g_defaultStitcherFactory;

void clearDefaultStitcherFactoryAtShutdown() {
    std::lock_guard<std::mutex> lock(g_stitcherFactoryMutex);
    g_defaultStitcherFactory = {};
}

janus::spi::NativeWindowHandle makeWidgetNativeHandle(QWidget* widget) {
    janus::spi::NativeWindowHandle h;
    if (!widget)
        return h;
    const QString plat = QGuiApplication::platformName().toLower();
    if (plat == QStringLiteral("windows")) {
        h.kind = janus::spi::NativeWindowHandle::Kind::Win32Hwnd;
        h.handle = static_cast<uint64_t>(widget->winId());
    } else if (plat == QStringLiteral("cocoa")) {
        h.kind = janus::spi::NativeWindowHandle::Kind::MacOsNSWindow;
        h.handle = static_cast<uint64_t>(widget->winId());
    } else if (plat == QStringLiteral("xcb")) {
        h.kind = janus::spi::NativeWindowHandle::Kind::X11Window;
        h.handle = static_cast<uint64_t>(widget->winId());
    } else if (plat.startsWith(QStringLiteral("wayland"))) {
        h.kind = janus::spi::NativeWindowHandle::Kind::WaylandSurface;
        h.handle = static_cast<uint64_t>(widget->winId());
    }
    return h;
}

void excludeWidgetFromCapture(QWidget* widget) {
    if (!widget)
        return;
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
        backend->setWindowExcludedFromCapture(makeWidgetNativeHandle(widget), true);
    }
}

void configureFloatingPersistence(QWidget* widget) {
    if (!widget)
        return;
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
        backend->configurePersistentFloatingWindow(makeWidgetNativeHandle(widget));
    }
}

QImage imageFromSpiBuffer(const janus::spi::PixelBuffer& buf) {
    if (buf.empty())
        return {};
    QImage::Format fmt = QImage::Format_Invalid;
    switch (buf.format) {
    case janus::spi::PixelFormat::Rgba8888: fmt = QImage::Format_RGBA8888; break;
    case janus::spi::PixelFormat::Bgra8888: fmt = QImage::Format_ARGB32; break;
    default: return {};
    }
    QImage img(int(buf.width), int(buf.height), fmt);
    if (img.isNull())
        return {};
    const std::size_t srcStride = buf.strideBytes > 0
        ? std::size_t(buf.strideBytes)
        : std::size_t(img.bytesPerLine());
    const std::size_t copyBytes = std::min(srcStride, std::size_t(img.bytesPerLine()));
    if (srcStride * std::size_t(buf.height) > buf.bytes.size())
        return {};
    for (uint32_t y = 0; y < buf.height; ++y) {
        std::memcpy(img.scanLine(int(y)), buf.bytes.data() + std::size_t(y) * srcStride, copyBytes);
    }
    return img;
}

void bindTopLevelWidgetToScreenAt(QWidget* widget, const QPoint& globalPt) {
    if (!widget)
        return;
    QScreen* scr = QGuiApplication::screenAt(globalPt);
    if (!scr)
        return;
    widget->winId();
    if (QWindow* wh = widget->windowHandle()) {
        if (wh->screen() != scr)
            wh->setScreen(scr);
    }
}

QImage defaultGrabRoiFrame(const QRect& roiGlobalRect) {
    if (roiGlobalRect.isEmpty())
        return {};
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend)
        return {};

    const auto frames = backend->captureAllDisplays();
    if (!frames.empty()) {
        ScreenshotDesktop metaDesktop;
        for (const auto& src : frames) {
            if (src.w <= 0 || src.h <= 0 || src.pixels.empty())
                continue;
            ScreenshotFrame f;
            f.geometry = QRect(src.x, src.y, src.w, src.h);
            f.devicePixelRatio = src.dpr > 0.0 ? src.dpr : 1.0;
            if (src.hasPhysicalBounds && src.physW > 0 && src.physH > 0) {
                f.physicalGeometry = QRect(src.physX, src.physY, src.physW, src.physH);
                metaDesktop.physicalGeometry = metaDesktop.physicalGeometry.isNull()
                    ? f.physicalGeometry
                    : metaDesktop.physicalGeometry.united(f.physicalGeometry);
            }
            metaDesktop.frames.push_back(std::move(f));
            metaDesktop.geometry = metaDesktop.geometry.isNull()
                ? QRect(src.x, src.y, src.w, src.h)
                : metaDesktop.geometry.united(QRect(src.x, src.y, src.w, src.h));
        }

        const bool usePhys = !metaDesktop.physicalGeometry.isEmpty()
            && std::all_of(metaDesktop.frames.cbegin(), metaDesktop.frames.cend(),
                           [](const ScreenshotFrame& f) { return !f.physicalGeometry.isEmpty(); });
        const QRect physRoi = usePhys ? metaDesktop.globalLogicalToPhysicalRect(roiGlobalRect) : QRect{};

        ScreenshotDesktop desktop;
        for (const auto& src : frames) {
            if (src.w <= 0 || src.h <= 0 || src.pixels.empty())
                continue;
            const QRect frameRect(src.x, src.y, src.w, src.h);
            const QRect physFrameRect = (src.hasPhysicalBounds && src.physW > 0 && src.physH > 0)
                ? QRect(src.physX, src.physY, src.physW, src.physH)
                : QRect{};
            const bool needed = usePhys
                ? physFrameRect.intersects(physRoi)
                : frameRect.intersects(roiGlobalRect);
            if (!needed)
                continue;
            QImage img = imageFromSpiBuffer(src.pixels);
            if (img.isNull())
                continue;
            ScreenshotFrame f;
            f.geometry = frameRect;
            f.image = std::move(img);
            f.devicePixelRatio = src.dpr > 0.0 ? src.dpr : 1.0;
            f.physicalGeometry = physFrameRect;
            if (!physFrameRect.isEmpty()) {
                desktop.physicalGeometry = desktop.physicalGeometry.isNull()
                    ? physFrameRect
                    : desktop.physicalGeometry.united(physFrameRect);
            }
            desktop.frames.push_back(std::move(f));
            desktop.geometry = desktop.geometry.isNull()
                ? frameRect
                : desktop.geometry.united(frameRect);
        }
        if (desktop.isValid()) {
            return (usePhys && desktop.hasPhysicalLayout())
                ? desktop.cropPhysical(physRoi)
                : desktop.crop(roiGlobalRect);
        }
    }

    const janus::spi::PixelBuffer single = backend->captureDisplayOrPortal(false);
    QImage img = imageFromSpiBuffer(single);
    if (!img.isNull()) {
        ScreenshotDesktop desktop;
        ScreenshotFrame f;
        f.geometry = QRect(0, 0, img.width(), img.height());
        f.image = std::move(img);
        f.devicePixelRatio = 1.0;
        desktop.geometry = f.geometry;
        desktop.frames.push_back(std::move(f));
        return desktop.crop(roiGlobalRect);
    }
    return {};
}

bool defaultInjectWheel(const QPoint& globalCenter, int wheelDelta) {
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend)
        return false;
    return backend->injectMouseWheelAtGlobalPoint(globalCenter.x(), globalCenter.y(), wheelDelta);
}

QRect availableScreenForRect(const QRect& roi) {
    if (QScreen* s = QGuiApplication::screenAt(roi.center()))
        return s->availableGeometry();
    if (QScreen* p = QGuiApplication::primaryScreen())
        return p->availableGeometry();
    return QRect(0, 0, 1920, 1080);
}

}  // namespace

// Hollow 2px outer ROI frame: interior is physically masked out so clicks/wheel pass straight
// to the target application and pixels inside roiGlobalRect are never occluded.
class ScrollSelectionBorderWindow final : public QWidget {
    Q_OBJECT
public:
    explicit ScrollSelectionBorderWindow(const QRect& roiGlobalRect, const QColor& accent)
        : QWidget(nullptr,
                  Qt::Tool | Qt::FramelessWindowHint
                      | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus),
          m_accent(accent) {
        setObjectName(QStringLiteral("scrollSelectionBorderWindow"));
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_TranslucentBackground, false);
        setFocusPolicy(Qt::NoFocus);

        const QRect outer = roiGlobalRect.adjusted(-kBorderPad, -kBorderPad, kBorderPad, kBorderPad);
        bindTopLevelWidgetToScreenAt(this, roiGlobalRect.center());
        setGeometry(outer);
        const QRect innerHole(kBorderPad, kBorderPad, roiGlobalRect.width(), roiGlobalRect.height());
        setMask(QRegion(QRect(0, 0, outer.width(), outer.height())) - QRegion(innerHole));
    }

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        excludeWidgetFromCapture(this);
        configureFloatingPersistence(this);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.fillRect(rect(), m_accent);
        p.setPen(QPen(QColor(18, 20, 24, 210), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }

private:
    QColor m_accent;
};

class ScrollPreviewCanvas final : public QWidget {
    Q_OBJECT
public:
    explicit ScrollPreviewCanvas(const QColor& accent, QWidget* parent = nullptr)
        : QWidget(parent), m_accent(accent) {
        setObjectName(QStringLiteral("scrollPreviewCanvas"));
        setFixedSize(148, 260);
        setFocusPolicy(Qt::NoFocus);
        setStyleSheet(QStringLiteral("background: transparent;"));
    }

    void setPreviewImage(const QImage& img) {
        m_preview = img;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRectF box(0.5, 0.5, width() - 1.0, height() - 1.0);
        QPainterPath clip;
        clip.addRoundedRect(box, 7.0, 7.0);
        p.save();
        p.setClipPath(clip);
        p.fillRect(rect(), QColor(24, 27, 33, 240));

        if (!m_preview.isNull()) {
            const QSize scaled = m_preview.size().scaled(
                QSize(width() - 10, height() - 10), Qt::KeepAspectRatio);
            const QRect target((width() - scaled.width()) / 2,
                               5,
                               scaled.width(),
                               scaled.height());
            p.drawImage(target, m_preview);
        }
        p.restore();

        p.setPen(QPen(QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 130), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box, 7.0, 7.0);
    }

private:
    QImage m_preview;
    QColor m_accent;
};

class ScrollPreviewPanel final : public QWidget {
    Q_OBJECT
public:
    explicit ScrollPreviewPanel(const QRect& roiGlobalRect, ScrollDriveMode initialMode)
        : QWidget(nullptr,
                  Qt::Tool | Qt::FramelessWindowHint
                      | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
        setObjectName(QStringLiteral("scrollCapturePreviewPanel"));
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_StyledBackground, true);
        setFocusPolicy(Qt::NoFocus);

        const auto mode = janus::plugin::themeMode();
        const QColor accent    = chromeColor(ChromeToken::OverlayAccent, mode);
        const QColor accentInk = chromeColor(ChromeToken::OverlayAccentInk, mode);

        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(10, 10, 10, 10);
        root->setSpacing(6);

        m_canvas = new ScrollPreviewCanvas(accent, this);
        root->addWidget(m_canvas, 0, Qt::AlignHCenter);

        m_sizeLabel = new QLabel(this);
        m_sizeLabel->setObjectName(QStringLiteral("scrollPreviewSizeLabel"));
        m_sizeLabel->setAlignment(Qt::AlignCenter);
        root->addWidget(m_sizeLabel);

        m_hintLabel = new QLabel(this);
        m_hintLabel->setObjectName(QStringLiteral("scrollPreviewHintLabel"));
        m_hintLabel->setAlignment(Qt::AlignCenter);
        m_hintLabel->setWordWrap(true);
        m_hintLabel->setFixedWidth(148);
        root->addWidget(m_hintLabel, 0, Qt::AlignHCenter);

        m_modeBtn = new QPushButton(this);
        m_modeBtn->setObjectName(QStringLiteral("scrollModeToggleBtn"));
        m_modeBtn->setFocusPolicy(Qt::NoFocus);
        m_modeBtn->setCursor(Qt::PointingHandCursor);
        m_modeBtn->setAccessibleName(qtTrId("切换自动或手动滚动模式"));
        root->addWidget(m_modeBtn);

        auto* btnRow = new QHBoxLayout;
        btnRow->setSpacing(6);

        m_cancelBtn = new QPushButton(qtTrId("取消"), this);
        m_cancelBtn->setObjectName(QStringLiteral("scrollCancelBtn"));
        m_cancelBtn->setFocusPolicy(Qt::NoFocus);
        m_cancelBtn->setCursor(Qt::PointingHandCursor);
        m_cancelBtn->setToolTip(qtTrId("取消长截图 (Esc)"));
        m_cancelBtn->setAccessibleName(qtTrId("取消长截图"));

        m_finishBtn = new QPushButton(qtTrId("完成"), this);
        m_finishBtn->setObjectName(QStringLiteral("scrollFinishBtn"));
        m_finishBtn->setProperty("janusScrollPrimary", true);
        m_finishBtn->setFocusPolicy(Qt::NoFocus);
        m_finishBtn->setCursor(Qt::PointingHandCursor);
        m_finishBtn->setToolTip(qtTrId("结束并完成长截图 (Space)"));
        m_finishBtn->setAccessibleName(qtTrId("完成长截图"));

        btnRow->addWidget(m_cancelBtn, 1);
        btnRow->addWidget(m_finishBtn, 1);
        root->addLayout(btnRow);

        setStyleSheet(QStringLiteral(
            "QWidget#scrollCapturePreviewPanel {"
            " background:rgba(18, 20, 24, 242); border:1px solid rgba(255, 255, 255, 42); border-radius:10px; }"
            "QLabel#scrollPreviewSizeLabel { color:#F2F2F4; font-size:11px; font-weight:600; background:transparent; }"
            "QLabel#scrollPreviewHintLabel { color:#A9ACB5; font-size:11px; background:transparent; }"
            "QLabel#scrollPreviewHintLabel[warning=\"true\"] { color:#F2A93B; font-weight:600; }"
            "QPushButton {"
            " background:rgba(255, 255, 255, 24); color:#F2F2F4; border:1px solid rgba(255, 255, 255, 45);"
            " border-radius:6px; padding:4px 8px; font-size:11px; }"
            "QPushButton:hover { border-color:%1; }"
            "QPushButton[janusScrollPrimary=\"true\"] {"
            " background:%1; color:%2; border:none; font-weight:600; }")
            .arg(accent.name(), accentInk.name()));

        connect(m_modeBtn, &QPushButton::clicked, this, &ScrollPreviewPanel::toggleModeRequested);
        connect(m_finishBtn, &QPushButton::clicked, this, &ScrollPreviewPanel::finishRequested);
        connect(m_cancelBtn, &QPushButton::clicked, this, &ScrollPreviewPanel::cancelRequested);

        updateModeLabel(initialMode, false);
        placeOutsideRoi(roiGlobalRect);
    }

    void updatePreview(const QImage& preview, int fullW, int fullH, int frames) {
        if (m_canvas)
            m_canvas->setPreviewImage(preview);
        if (m_sizeLabel) {
            m_sizeLabel->setText(QStringLiteral("%1 × %2 (%3)")
                                     .arg(fullW)
                                     .arg(fullH)
                                     .arg(frames));
        }
    }

    void updateModeLabel(ScrollDriveMode mode, bool warningActive, const QString& customHint = {}) {
        if (m_modeBtn) {
            m_modeBtn->setText(mode == ScrollDriveMode::AutoWheel
                                   ? qtTrId("模式：自动滚轮")
                                   : qtTrId("模式：手动滚动"));
        }
        if (m_hintLabel) {
            const QString hint = !customHint.isEmpty()
                ? customHint
                : (mode == ScrollDriveMode::AutoWheel
                       ? qtTrId("Space 完成 · Esc 取消")
                       : qtTrId("请滚动窗口 · Space 完成"));
            m_hintLabel->setProperty("warning", warningActive);
            m_hintLabel->setText(hint);
            m_hintLabel->style()->unpolish(m_hintLabel);
            m_hintLabel->style()->polish(m_hintLabel);
        }
    }

signals:
    void toggleModeRequested();
    void finishRequested();
    void cancelRequested();

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        excludeWidgetFromCapture(this);
        configureFloatingPersistence(this);
    }

private:
    void placeOutsideRoi(const QRect& roi) {
        bindTopLevelWidgetToScreenAt(this, roi.center());
        adjustSize();
        const QSize sz = sizeHint().expandedTo(QSize(168, 370));
        resize(sz);
        const QRect avail = availableScreenForRect(roi);
        int x = roi.right() + 14;
        if (x + sz.width() > avail.right() - 4) {
            const int leftX = roi.left() - 14 - sz.width();
            if (leftX >= avail.left() + 4)
                x = leftX;
            else
                x = std::max(avail.left() + 4, avail.right() - sz.width() - 4);
        }
        const int y = std::clamp(roi.top(),
                                 avail.top() + 8,
                                 std::max(avail.top() + 8, avail.bottom() - sz.height() - 8));
        move(x, y);
    }

    ScrollPreviewCanvas* m_canvas    = nullptr;
    QLabel*              m_sizeLabel = nullptr;
    QLabel*              m_hintLabel = nullptr;
    QPushButton*         m_modeBtn   = nullptr;
    QPushButton*         m_finishBtn = nullptr;
    QPushButton*         m_cancelBtn = nullptr;
};

class ScrollCaptureController::Private final {
public:
    explicit Private(ScrollCaptureController* owner)
        : q(owner),
          frameGrabber(defaultGrabRoiFrame),
          wheelInjector(defaultInjectWheel) {
        sampleTimer.setSingleShot(true);
        QObject::connect(&sampleTimer, &QTimer::timeout, q, [this] { onTimerTick(); });
        QObject::connect(&hotkeys, &janus::base::GlobalHotkeyManager::hotkeyPressed,
                         q, [this](int id) {
                             if (!active)
                                 return;
                             if (id == kScrollFinishHotkeyId)
                                 q->stopAndFinish();
                             else if (id == kScrollCancelHotkeyId)
                                 q->cancel();
                         });
    }

    void teardownOverlaysAndHotkeys() {
        sampleTimer.stop();
        hotkeys.unregisterHotkey(kScrollFinishHotkeyId);
        hotkeys.unregisterHotkey(kScrollCancelHotkeyId);
        if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend())
            backend->releaseCaptureSession();
        if (borderWin) {
            borderWin->hide();
            borderWin->deleteLater();
            borderWin = nullptr;
        }
        if (previewPanel) {
            previewPanel->disconnect(q);
            previewPanel->hide();
            previewPanel->deleteLater();
            previewPanel = nullptr;
        }
    }

    void refreshPreviewUi() {
        if (!previewPanel || !stitcher)
            return;
        previewPanel->updatePreview(stitcher->previewImage(138, 250),
                                    stitcher->frameWidth(),
                                    stitcher->currentHeight(),
                                    stitcher->frameCount());
    }

    void scheduleNextTick(int delayMs) {
        if (!active)
            return;
        sampleTimer.start(std::max(10, delayMs));
    }

    int effectiveWheelDelta() const noexcept {
        const int raw = options.wheelDeltaPerStep;
        if (raw == 0)
            return -120;
        const int sign = (raw < 0) ? -1 : 1;
        const int mag  = std::abs(raw);
        const int roiH = options.roiGlobalRect.height();
        // Scale maximum wheel impulse to ROI logical height so 1 step never jumps > 85% of short ROIs.
        const int maxMag = (roiH < 200) ? 60 : ((roiH < 480) ? 120 : mag);
        return sign * std::min(mag, maxMag);
    }

    int nextAutoWheelCooldownMs() const noexcept {
        return std::clamp(options.autoIntervalMs / 4, 15, 75);
    }

    void onTimerTick() {
        if (!active || !stitcher)
            return;

        if (options.driveMode == ScrollDriveMode::AutoWheel && !awaitingWheelSample) {
            const bool injected = wheelInjector
                && wheelInjector(options.roiGlobalRect.center(), effectiveWheelDelta());
            if (!injected) {
                ++wheelInjectFailures;
                if (wheelInjectFailures >= 2) {
                    // Graceful degradation when automatic wheel injection is unsupported or blocked:
                    // switch to Manual sampling instead of terminating via false ReachedBottom.
                    options.driveMode   = ScrollDriveMode::Manual;
                    awaitingWheelSample = false;
                    settleRetries       = 0;
                    if (previewPanel)
                        previewPanel->updateModeLabel(options.driveMode, false);
                    scheduleNextTick(options.manualSampleIntervalMs);
                    return;
                }
            } else {
                wheelInjectFailures = 0;
            }
            awaitingWheelSample = true;
            settleRetries = 0;
            scheduleNextTick(options.autoIntervalMs);
            return;
        }

        const QImage frame = frameGrabber ? frameGrabber(options.roiGlobalRect) : QImage{};
        if (frame.isNull()) {
            // Transient empty capture frame: retry on next cycle without dropping stitched progress.
            awaitingWheelSample = false;
            scheduleNextTick(options.driveMode == ScrollDriveMode::AutoWheel
                                 ? options.autoIntervalMs
                                 : options.manualSampleIntervalMs);
            return;
        }

        const ScrollCaptureStepInfo step = stitcher->feedFrame(frame);
        switch (step.status) {
        case ScrollCaptureStepStatus::FirstFrame:
        case ScrollCaptureStepStatus::Appended:
            lostLock = false;
            settleRetries = 0;
            awaitingWheelSample = false;
            refreshPreviewUi();
            if (previewPanel)
                previewPanel->updateModeLabel(options.driveMode, false);
            emit q->progressUpdated(stitcher->frameWidth(),
                                    stitcher->currentHeight(),
                                    stitcher->frameCount(),
                                    step.status);
            scheduleNextTick(options.driveMode == ScrollDriveMode::AutoWheel
                                 ? nextAutoWheelCooldownMs()
                                 : options.manualSampleIntervalMs);
            return;

        case ScrollCaptureStepStatus::NoMovement:
            settleRetries = 0;
            awaitingWheelSample = false;
            emit q->progressUpdated(stitcher->frameWidth(),
                                    stitcher->currentHeight(),
                                    stitcher->frameCount(),
                                    step.status);
            scheduleNextTick(options.driveMode == ScrollDriveMode::AutoWheel
                                 ? nextAutoWheelCooldownMs()
                                 : options.manualSampleIntervalMs);
            return;

        case ScrollCaptureStepStatus::ReachedBottom:
            awaitingWheelSample = false;
            refreshPreviewUi();
            emit q->progressUpdated(stitcher->frameWidth(),
                                    stitcher->currentHeight(),
                                    stitcher->frameCount(),
                                    step.status);
            if (options.driveMode == ScrollDriveMode::AutoWheel && options.autoFinishOnBottom) {
                q->stopAndFinish();
                return;
            }
            options.driveMode = ScrollDriveMode::Manual;
            if (previewPanel)
                previewPanel->updateModeLabel(options.driveMode, false, qtTrId("已到底部 · Space 完成"));
            return;

        case ScrollCaptureStepStatus::LimitReached:
            awaitingWheelSample = false;
            refreshPreviewUi();
            emit q->progressUpdated(stitcher->frameWidth(),
                                    stitcher->currentHeight(),
                                    stitcher->frameCount(),
                                    step.status);
            if (options.autoFinishOnBottom) {
                q->stopAndFinish();
                return;
            }
            options.driveMode = ScrollDriveMode::Manual;
            if (previewPanel)
                previewPanel->updateModeLabel(options.driveMode, true, qtTrId("已达长图上限 · Space 完成"));
            return;

        case ScrollCaptureStepStatus::LostLock: {
            if (options.driveMode == ScrollDriveMode::AutoWheel && settleRetries < 2) {
                // Smooth-scroll animation may still be in flight; extend wait before declaring lock loss.
                ++settleRetries;
                scheduleNextTick(80);
                return;
            }
            awaitingWheelSample = false;
            settleRetries = 0;
            const bool newlyLost = !lostLock;
            lostLock = true;
            // Pause automatic wheel injection so we never scroll past recoverable overlap (FM-09).
            options.driveMode = ScrollDriveMode::Manual;
            const QString hint = qtTrId("滚动过快，请微调回滚");
            if (previewPanel)
                previewPanel->updateModeLabel(options.driveMode, true, hint);
            if (newlyLost)
                emit q->lockLost(hint);
            emit q->progressUpdated(stitcher->frameWidth(),
                                    stitcher->currentHeight(),
                                    stitcher->frameCount(),
                                    step.status);
            scheduleNextTick(options.manualSampleIntervalMs);
            return;
        }

        case ScrollCaptureStepStatus::InvalidInput:
            awaitingWheelSample = false;
            scheduleNextTick(options.manualSampleIntervalMs);
            return;
        }
    }

    ScrollCaptureController*               q = nullptr;
    ScrollCaptureOptions                   options;
    std::unique_ptr<IScrollFrameStitcher>  stitcher;
    FrameGrabberFn                         frameGrabber;
    WheelInjectorFn                        wheelInjector;
    janus::base::GlobalHotkeyManager       hotkeys;
    QTimer                                 sampleTimer;
    QPointer<ScrollSelectionBorderWindow>  borderWin;
    QPointer<ScrollPreviewPanel>           previewPanel;
    bool                                   active              = false;
    bool                                   awaitingWheelSample = false;
    bool                                   lostLock            = false;
    int                                    settleRetries       = 0;
    int                                    wheelInjectFailures = 0;
};

void ScrollCaptureController::registerDefaultStitcherFactory(StitcherFactory factory) {
    std::call_once(g_stitcherFactoryCleanupOnce, [] {
        qAddPostRoutine(clearDefaultStitcherFactoryAtShutdown);
    });
    std::lock_guard<std::mutex> lock(g_stitcherFactoryMutex);
    g_defaultStitcherFactory = std::move(factory);
}

std::unique_ptr<IScrollFrameStitcher> ScrollCaptureController::createDefaultStitcher() {
    StitcherFactory factory;
    {
        std::lock_guard<std::mutex> lock(g_stitcherFactoryMutex);
        factory = g_defaultStitcherFactory;
    }
    return factory ? factory() : nullptr;
}

ScrollCaptureController::ScrollCaptureController(QObject* parent)
    : QObject(parent), d(std::make_unique<Private>(this)) {}

ScrollCaptureController::~ScrollCaptureController() {
    d->active = false;
    d->teardownOverlaysAndHotkeys();
}

void ScrollCaptureController::setStitcher(std::unique_ptr<IScrollFrameStitcher> stitcher) {
    if (d->active)
        return;
    d->stitcher = std::move(stitcher);
}

void ScrollCaptureController::setFrameGrabberForTest(FrameGrabberFn grabber) {
    d->frameGrabber = grabber ? std::move(grabber) : FrameGrabberFn(defaultGrabRoiFrame);
}

void ScrollCaptureController::setWheelInjectorForTest(WheelInjectorFn injector) {
    d->wheelInjector = injector ? std::move(injector) : WheelInjectorFn(defaultInjectWheel);
}

bool ScrollCaptureController::start(const ScrollCaptureOptions& options) {
    if (d->active)
        return false;
    if (options.roiGlobalRect.width() < 16 || options.roiGlobalRect.height() < 32) {
        emit failed(qtTrId("滚动长截图选区过小（至少 16×32 像素）"));
        return false;
    }

    if (!d->stitcher)
        d->stitcher = createDefaultStitcher();
    if (!d->stitcher) {
        emit failed(qtTrId("滚动拼接引擎未就绪"));
        return false;
    }

    d->stitcher->reset();
    d->options             = options;
    d->awaitingWheelSample = false;
    d->lostLock            = false;
    d->settleRetries       = 0;
    d->wheelInjectFailures = 0;

    const QImage firstFrame = d->frameGrabber ? d->frameGrabber(options.roiGlobalRect) : QImage{};
    if (firstFrame.isNull()) {
        emit failed(qtTrId("无法捕获滚动起始画面"));
        return false;
    }

    const ScrollCaptureStepInfo firstStep = d->stitcher->feedFrame(firstFrame);
    if (firstStep.status != ScrollCaptureStepStatus::FirstFrame) {
        emit failed(firstStep.detail.isEmpty() ? qtTrId("无法初始化滚动拼接缓冲") : firstStep.detail);
        return false;
    }

    d->active = true;

    if (options.showPreviewOverlay) {
        const auto theme = janus::plugin::themeMode();
        const QColor accent = chromeColor(ChromeToken::OverlayAccent, theme);
        auto* border = new ScrollSelectionBorderWindow(options.roiGlobalRect, accent);
        d->borderWin = border;
        border->show();

        auto* panel = new ScrollPreviewPanel(options.roiGlobalRect, options.driveMode);
        d->previewPanel = panel;
        connect(panel, &ScrollPreviewPanel::toggleModeRequested, this, [this] {
            setDriveMode(d->options.driveMode == ScrollDriveMode::AutoWheel
                             ? ScrollDriveMode::Manual
                             : ScrollDriveMode::AutoWheel);
        });
        connect(panel, &ScrollPreviewPanel::finishRequested,
                this, &ScrollCaptureController::stopAndFinish);
        connect(panel, &ScrollPreviewPanel::cancelRequested,
                this, &ScrollCaptureController::cancel);
        d->refreshPreviewUi();
        panel->show();
    }

    if (options.registerGlobalStopHotkeys
        && QGuiApplication::platformName().compare(QLatin1String("offscreen"), Qt::CaseInsensitive) != 0) {
        d->hotkeys.registerHotkey(kScrollFinishHotkeyId, kVkSpace, 0);
        d->hotkeys.registerHotkey(kScrollCancelHotkeyId, kVkEscape, 0);
    }

    emit progressUpdated(d->stitcher->frameWidth(),
                         d->stitcher->currentHeight(),
                         d->stitcher->frameCount(),
                         firstStep.status);

    d->scheduleNextTick(options.driveMode == ScrollDriveMode::AutoWheel
                            ? 40
                            : options.manualSampleIntervalMs);
    return true;
}

bool ScrollCaptureController::isActive() const noexcept {
    return d->active;
}

ScrollDriveMode ScrollCaptureController::driveMode() const noexcept {
    return d->options.driveMode;
}

ScreenshotAction ScrollCaptureController::postAction() const noexcept {
    return d->options.postAction;
}

void ScrollCaptureController::setPostAction(ScreenshotAction action) noexcept {
    d->options.postAction = action;
}

void ScrollCaptureController::stopAndFinishWithAction(ScreenshotAction action) {
    d->options.postAction = action;
    stopAndFinish();
}

void ScrollCaptureController::setDriveMode(ScrollDriveMode mode) {
    if (d->options.driveMode == mode)
        return;
    d->options.driveMode   = mode;
    d->awaitingWheelSample = false;
    d->settleRetries       = 0;
    d->wheelInjectFailures = 0;
    if (mode == ScrollDriveMode::AutoWheel)
        d->lostLock = false;
    if (d->previewPanel)
        d->previewPanel->updateModeLabel(mode, d->lostLock);
    if (d->active) {
        d->scheduleNextTick(mode == ScrollDriveMode::AutoWheel
                                ? 40
                                : d->options.manualSampleIntervalMs);
    }
}

int ScrollCaptureController::capturedFrameCount() const noexcept {
    return d->stitcher ? d->stitcher->frameCount() : 0;
}

int ScrollCaptureController::stitchedHeight() const noexcept {
    return d->stitcher ? d->stitcher->currentHeight() : 0;
}

bool ScrollCaptureController::isLostLock() const noexcept {
    return d->lostLock;
}

QImage ScrollCaptureController::currentResultImage() const {
    return d->stitcher ? d->stitcher->resultImage() : QImage{};
}

QImage ScrollCaptureController::currentPreviewImage(int maxWidth, int maxHeight) const {
    return d->stitcher ? d->stitcher->previewImage(maxWidth, maxHeight) : QImage{};
}

void ScrollCaptureController::stopAndFinish() {
    if (!d->active)
        return;
    d->active = false;
    d->teardownOverlaysAndHotkeys();
    const QImage finalImg = d->stitcher ? d->stitcher->resultImage() : QImage{};
    if (finalImg.isNull()) {
        emit failed(qtTrId("滚动长截图结果为空"));
        return;
    }
    emit completed(finalImg);
}

void ScrollCaptureController::cancel() {
    if (!d->active)
        return;
    d->active = false;
    d->teardownOverlaysAndHotkeys();
    emit cancelled();
}

}  // namespace janus::uikit

#include "ScrollCaptureController.moc"
