#include "ScreenshotCapture.h"

#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/plugin/IOcrService.h"
#include "janus/plugin/IQrCodeService.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/ScrollCaptureController.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QFuture>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QMessageBox>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QPolygonF>
#include <QRegion>
#include <QScreen>
#include <QShowEvent>
#include <QStringList>
#include <QTimer>
#include <QWheelEvent>
#include <QWidget>
#include <QWindow>
#include <QtConcurrentRun>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#include <wtsapi32.h>
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef DWMWA_TRANSITIONS_FORCEDISABLED
#define DWMWA_TRANSITIONS_FORCEDISABLED 3
#endif
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace janus::uikit {
namespace {

constexpr int kMinimumSelection = 2;
constexpr qint64 kMaximumOutputPixels = 64LL * 1024LL * 1024LL;

qreal saneDpr(const ScreenshotFrame& frame) {
    qreal dpr = (std::isfinite(frame.devicePixelRatio)
                 && frame.devicePixelRatio > 0.0)
                    ? frame.devicePixelRatio
                    : 1.0;
    if (!frame.image.isNull()) {
        if (frame.geometry.width() > 0)
            dpr = std::max(dpr, qreal(frame.image.width()) / frame.geometry.width());
        if (frame.geometry.height() > 0)
            dpr = std::max(dpr, qreal(frame.image.height()) / frame.geometry.height());
    }
    return std::max(1.0, dpr);
}

QImage imageFromPixelBuffer(const janus::spi::PixelBuffer& buf) {
    if (buf.empty()) return {};
    QImage::Format fmt = QImage::Format_Invalid;
    switch (buf.format) {
    case janus::spi::PixelFormat::Rgba8888: fmt = QImage::Format_RGBA8888; break;
    case janus::spi::PixelFormat::Bgra8888: fmt = QImage::Format_ARGB32; break;
    default: return {};
    }
    QImage img(int(buf.width), int(buf.height), fmt);
    if (img.isNull()) return {};
    const size_t srcStride = buf.strideBytes > 0 ? size_t(buf.strideBytes) : size_t(img.bytesPerLine());
    const size_t copyBytes = std::min(srcStride, size_t(img.bytesPerLine()));
    if (srcStride * size_t(buf.height) > buf.bytes.size()) return {};
    for (uint32_t y = 0; y < buf.height; ++y) {
        std::memcpy(img.scanLine(int(y)), buf.bytes.data() + size_t(y) * srcStride, copyBytes);
    }
    return img;
}

janus::spi::NativeWindowHandle makeOverlayNativeHandle(QWidget* widget) {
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

void bindWidgetToScreen(QWidget* widget, QScreen* screen) {
    if (!widget || !screen)
        return;
    widget->winId();
    if (QWindow* wh = widget->windowHandle()) {
        if (wh->screen() != screen)
            wh->setScreen(screen);
    }
}

#ifdef Q_OS_WIN
void setWin32DwmTransitionsDisabled(QWidget* widget, bool disabled) noexcept {
    if (!widget || !widget->testAttribute(Qt::WA_WState_Created))
        return;
    const HWND hwnd = reinterpret_cast<HWND>(widget->internalWinId());
    if (!hwnd || !IsWindow(hwnd))
        return;
    const BOOL flag = disabled ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_TRANSITIONS_FORCEDISABLED, &flag, sizeof(flag));
}

// wtsapi32.dll is not on janus-ui-kit's link line; resolve the two entry points once
// (same pattern as RtlGetVersion in ScreenshotCapture_win.cpp).
struct WtsSessionNotificationApi {
    BOOL (WINAPI* registerNotification)(HWND, DWORD) = nullptr;
    BOOL (WINAPI* unregisterNotification)(HWND) = nullptr;
    WtsSessionNotificationApi() {
        if (HMODULE mod = LoadLibraryW(L"wtsapi32.dll")) {
            registerNotification = reinterpret_cast<decltype(registerNotification)>(
                GetProcAddress(mod, "WTSRegisterSessionNotification"));
            unregisterNotification = reinterpret_cast<decltype(unregisterNotification)>(
                GetProcAddress(mod, "WTSUnRegisterSessionNotification"));
        }
    }
};

const WtsSessionNotificationApi& wtsSessionNotificationApi() {
    static const WtsSessionNotificationApi api;
    return api;
}

// WM_WTSSESSION_CHANGE goes to the HWND that registered for it. The session is anchored on the
// owner window (present through the overlay AND the scroll-capture phases) and observed through
// an application-wide native filter, so a lock cancels the session whichever overlay is up.
class SessionLockNativeFilter final : public QAbstractNativeEventFilter {
public:
    explicit SessionLockNativeFilter(std::function<void()> onSessionLocked)
        : m_onSessionLocked(std::move(onSessionLocked)) {}

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr*) override {
        if (eventType != QByteArrayLiteral("windows_generic_MSG"))
            return false;
        const auto* msg = static_cast<const MSG*>(message);
        if (msg->message == WM_WTSSESSION_CHANGE && msg->wParam == WTS_SESSION_LOCK)
            m_onSessionLocked();
        return false;
    }

private:
    std::function<void()> m_onSessionLocked;
};
#endif

ScreenshotDesktop grabDesktop() {
    janus::base::PerfScope perfScope("screenshot.grab_desktop");
    ScreenshotDesktop desktop;
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend) return desktop;
    // Immediately close any live OS screen-capture session (e.g. WinRT GraphicsCaptureSession)
    // as soon as the frozen desktop QImage buffers are copied, so Windows DWM never displays or
    // retains a screen-recording border while the selection overlay is open or after Esc/finish.
    const auto closeLiveSession = qScopeGuard([&backend]() noexcept {
        backend->releaseCaptureSession();
    });

    const auto frames = backend->captureAllDisplays();
    if (!frames.empty()) {
        for (const auto& src : frames) {
            if (src.w <= 0 || src.h <= 0 || src.pixels.empty()) continue;
            QImage img = imageFromPixelBuffer(src.pixels);
            if (img.isNull()) continue;
            ScreenshotFrame frame;
            frame.geometry = QRect(src.x, src.y, src.w, src.h);
            frame.image = std::move(img);
            frame.devicePixelRatio = src.dpr > 0.0 ? src.dpr : 1.0;
            frame.name = QString::fromUtf8(src.name.data(), qsizetype(src.name.size()));
            if (src.hasPhysicalBounds && src.physW > 0 && src.physH > 0) {
                frame.physicalGeometry = QRect(src.physX, src.physY, src.physW, src.physH);
                desktop.physicalGeometry = desktop.physicalGeometry.isNull()
                    ? frame.physicalGeometry
                    : desktop.physicalGeometry.united(frame.physicalGeometry);
            }
            desktop.frames.push_back(std::move(frame));
            desktop.geometry = desktop.geometry.isNull()
                                   ? frame.geometry
                                   : desktop.geometry.united(frame.geometry);
        }
        return desktop;
    }

    const janus::spi::PixelBuffer single = backend->captureDisplayOrPortal(true);
    if (!single.empty()) {
        QImage img = imageFromPixelBuffer(single);
        if (!img.isNull()) {
            ScreenshotFrame frame;
            frame.geometry = QRect(0, 0, int(single.width), int(single.height));
            frame.image = std::move(img);
            frame.devicePixelRatio = 1.0;
            desktop.geometry = frame.geometry;
            desktop.frames.push_back(std::move(frame));
        }
    }
    return desktop;
}

struct WindowHit {
    QRect   rect;
    QRect   unclippedRect;
    QRect   physicalRect;
    QRect   unclippedPhysicalRect;
    QSize   physical;
    QString title;
    QString sourceApp;
    quint64 nativeWindowId = 0;
    bool    isSubElement = false;
};

WindowHit windowHitFromSpi(const janus::spi::WindowHitRect& rect) {
    WindowHit hit;
    hit.rect = QRect(rect.x, rect.y, rect.w, rect.h);
    hit.unclippedRect = hit.rect;
    const double scale = (std::isfinite(rect.scale) && rect.scale > 0.0) ? rect.scale : 1.0;
    if (rect.hasPhysicalBounds && rect.physW > 0 && rect.physH > 0) {
        hit.physicalRect = QRect(rect.physX, rect.physY, rect.physW, rect.physH);
        hit.unclippedPhysicalRect = hit.physicalRect;
        hit.physical = hit.physicalRect.size();
    } else {
        hit.physical = QSize(qRound(double(rect.w) * scale), qRound(double(rect.h) * scale));
    }
    hit.title = QString::fromUtf8(rect.title.data(), qsizetype(rect.title.size()));
    hit.sourceApp = QString::fromUtf8(rect.ownerApp.data(), qsizetype(rect.ownerApp.size()));
    hit.nativeWindowId = rect.nativeWindowId;
    hit.isSubElement = rect.isSubElement;
    return hit;
}

std::vector<WindowHit> snapshotVisibleWindows() {
    std::vector<WindowHit> out;
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend) return out;
    for (const auto& hr : backend->enumerateVisibleWindows({})) {
        WindowHit wh = windowHitFromSpi(hr);
        if (!wh.rect.isEmpty() || !wh.physicalRect.isEmpty())
            out.push_back(std::move(wh));
    }
    return out;
}

WindowHit queryUiElementAtGlobalPoint(const QPoint& globalPt) {
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend) return {};
    janus::spi::WindowHitRect rect;
    if (backend->uiElementAtPoint(globalPt.x(), globalPt.y(), {}, rect))
        return windowHitFromSpi(rect);
    return {};
}

WindowHit queryUiElementAtPhysicalPoint(const QPoint& physPt,
                                        const janus::spi::NativeWindowHandle& excludeSelf) {
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend) return {};
    janus::spi::WindowHitRect rect;
    if (backend->uiElementAtPhysicalPoint(physPt.x(), physPt.y(), excludeSelf, rect))
        return windowHitFromSpi(rect);
    return {};
}

}  // namespace

// Non-modal corner countdown pill for 3s / 5s delayed screenshots (Esc cancels cleanly).
class ScreenshotCountdownPill final : public QWidget {
    Q_OBJECT
public:
    explicit ScreenshotCountdownPill(int seconds)
        : QWidget(nullptr), m_remaining(std::max(1, seconds)) {
        setObjectName(QStringLiteral("screenshotCountdownPill"));
#ifdef Q_OS_MACOS
        // Qt::Tool creates an NSPanel with hidesOnDeactivate=YES on Cocoa: hiding
        // the owner window (or tray Accessory residency) would instantly auto-hide
        // this window. A plain frameless top-level stays visible; the native bridge
        // raises it to NSScreenSaverWindowLevel above the menu bar.
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
#else
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
#endif
        setAttribute(Qt::WA_TranslucentBackground, true);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(210, 44);
        if (QScreen* scr = QGuiApplication::screenAt(QCursor::pos())) {
            bindWidgetToScreen(this, scr);
            const QRect avail = scr->availableGeometry();
            move(avail.right() - width() - 24, avail.top() + 24);
        }

        m_timer.setInterval(1000);
        connect(&m_timer, &QTimer::timeout, this, [this] {
            --m_remaining;
            if (m_remaining <= 0) {
                m_timer.stop();
                hide();
                emit finished();
                return;
            }
            update();
        });
        m_timer.start();
    }

signals:
    void finished();
    void cancelled();

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Escape) {
            m_timer.stop();
            hide();
            emit cancelled();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::RightButton) {
            m_timer.stop();
            hide();
            emit cancelled();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(255, 255, 255, 45), 1));
        p.setBrush(QColor(18, 20, 23, 232));
        p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 21, 21);

        QFont f = font();
        f.setPixelSize(13);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(rect(), Qt::AlignCenter,
                   qtTrId("%1 秒后截图（Esc 取消）").arg(m_remaining));
    }

private:
    int m_remaining = 3;
    QTimer m_timer;
};

bool ScreenshotDesktop::isValid() const noexcept {
    if ((geometry.isEmpty() && physicalGeometry.isEmpty()) || frames.isEmpty()) return false;
    return std::any_of(frames.cbegin(), frames.cend(), [](const ScreenshotFrame& frame) {
        return (!frame.geometry.isEmpty() || !frame.physicalGeometry.isEmpty())
            && !frame.image.isNull();
    });
}

bool ScreenshotDesktop::hasPhysicalLayout() const noexcept {
    if (physicalGeometry.isEmpty() || frames.isEmpty())
        return false;
    bool anyValid = false;
    for (const ScreenshotFrame& frame : frames) {
        if (frame.image.isNull() && frame.physicalGeometry.isEmpty() && frame.geometry.isEmpty())
            continue;
        if (frame.physicalGeometry.isEmpty())
            return false;
        anyValid = true;
    }
    return anyValid;
}

QImage ScreenshotDesktop::cropPhysical(const QRect& physicalRect) const {
    if (!isValid())
        return {};
    if (!hasPhysicalLayout())
        return crop(physicalRect);

    const QRect selected = physicalRect.normalized().intersected(physicalGeometry);
    if (selected.width() < kMinimumSelection || selected.height() < kMinimumSelection)
        return {};

    std::vector<const ScreenshotFrame*> hits;
    hits.reserve(size_t(frames.size()));
    qreal dominantDpr = 1.0;
    qint64 bestOverlapArea = -1;
    for (const ScreenshotFrame& frame : frames) {
        if (frame.image.isNull() || frame.physicalGeometry.isEmpty())
            continue;
        const QRect inter = frame.physicalGeometry.intersected(selected);
        if (inter.isEmpty())
            continue;
        hits.push_back(&frame);
        const qint64 area = qint64(inter.width()) * inter.height();
        const qreal dpr = saneDpr(frame);
        if (area > bestOverlapArea || (area == bestOverlapArea && dpr > dominantDpr)) {
            bestOverlapArea = area;
            dominantDpr = dpr;
        }
    }
    if (hits.empty())
        return {};

    const qint64 rawArea = qint64(selected.width()) * selected.height();
    if (rawArea <= 0)
        return {};

    // Fast path: selection lies completely inside a single monitor whose buffer matches its
    // native physical dimensions — direct 1:1 sub-image copy with zero resampling blur.
    if (hits.size() == 1
        && rawArea <= kMaximumOutputPixels
        && hits[0]->physicalGeometry.contains(selected)
        && hits[0]->image.size() == hits[0]->physicalGeometry.size()) {
        const QRect subRect(selected.topLeft() - hits[0]->physicalGeometry.topLeft(),
                            selected.size());
        QImage sub = hits[0]->image.copy(subRect);
        if (sub.isNull())
            return {};
        if (sub.format() != QImage::Format_RGBA8888)
            sub = sub.convertToFormat(QImage::Format_RGBA8888);
        sub.setDevicePixelRatio(saneDpr(*hits[0]));
        return sub;
    }

    qreal scale = 1.0;
    if (rawArea > kMaximumOutputPixels) {
        scale = std::sqrt(qreal(kMaximumOutputPixels) / qreal(rawArea));
    }
    const qint64 pixelWidth = qCeil(selected.width() * scale);
    const qint64 pixelHeight = qCeil(selected.height() * scale);
    if (pixelWidth <= 0 || pixelHeight <= 0
        || pixelWidth > std::numeric_limits<int>::max()
        || pixelHeight > std::numeric_limits<int>::max()
        || pixelWidth > kMaximumOutputPixels / pixelHeight) {
        return {};
    }

    QImage result(QSize(int(pixelWidth), int(pixelHeight)), QImage::Format_RGBA8888);
    if (result.isNull())
        return {};
    result.fill(Qt::transparent);

    QPainter painter(&result);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    if (scale != 1.0)
        painter.scale(scale, scale);
    for (const ScreenshotFrame* frame : hits) {
        const QRect targetRect(frame->physicalGeometry.topLeft() - selected.topLeft(),
                               frame->physicalGeometry.size());
        const bool exact1to1 = (scale == 1.0 && frame->image.size() == targetRect.size());
        painter.setRenderHint(QPainter::SmoothPixmapTransform, !exact1to1);
        if (exact1to1)
            painter.drawImage(targetRect.topLeft(), frame->image);
        else
            painter.drawImage(QRectF(targetRect), frame->image);
    }
    painter.end();
    result.setDevicePixelRatio(std::max<qreal>(1.0, dominantDpr * scale));
    return result;
}

QRect ScreenshotDesktop::physicalToGlobalLogicalRect(const QRect& physicalRect) const {
    const QRect norm = physicalRect.normalized();
    if (norm.isEmpty() || !hasPhysicalLayout())
        return norm;

    const ScreenshotFrame* best = nullptr;
    qint64 bestOverlap = -1;
    qint64 bestDistSq = std::numeric_limits<qint64>::max();
    const QPoint center = norm.center();
    for (const ScreenshotFrame& frame : frames) {
        if (frame.physicalGeometry.isEmpty() || frame.geometry.isEmpty())
            continue;
        const QRect inter = frame.physicalGeometry.intersected(norm);
        const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
        const QRect pg = frame.physicalGeometry;
        const int dx = (center.x() < pg.left()) ? (pg.left() - center.x())
                     : (center.x() > pg.right() ? (center.x() - pg.right()) : 0);
        const int dy = (center.y() < pg.top())  ? (pg.top() - center.y())
                     : (center.y() > pg.bottom() ? (center.y() - pg.bottom()) : 0);
        const qint64 d2 = qint64(dx) * dx + qint64(dy) * dy;
        if (area > bestOverlap || (area == bestOverlap && d2 < bestDistSq)) {
            bestOverlap = area;
            bestDistSq = d2;
            best = &frame;
        }
    }
    if (!best)
        return norm;

    const double sx = best->geometry.width() > 0
        ? double(best->physicalGeometry.width()) / double(best->geometry.width())
        : saneDpr(*best);
    const double sy = best->geometry.height() > 0
        ? double(best->physicalGeometry.height()) / double(best->geometry.height())
        : saneDpr(*best);
    const int lx = best->geometry.left()
                 + qRound((norm.left() - best->physicalGeometry.left()) / std::max(0.25, sx));
    const int ly = best->geometry.top()
                 + qRound((norm.top() - best->physicalGeometry.top()) / std::max(0.25, sy));
    const int lw = std::max(1, qRound(norm.width() / std::max(0.25, sx)));
    const int lh = std::max(1, qRound(norm.height() / std::max(0.25, sy)));
    return QRect(lx, ly, lw, lh);
}

QRect ScreenshotDesktop::globalLogicalToPhysicalRect(const QRect& logicalRect) const {
    const QRect norm = logicalRect.normalized();
    if (norm.isEmpty() || !hasPhysicalLayout())
        return norm;

    const ScreenshotFrame* best = nullptr;
    qint64 bestOverlap = -1;
    qint64 bestDistSq = std::numeric_limits<qint64>::max();
    const QPoint center = norm.center();
    for (const ScreenshotFrame& frame : frames) {
        if (frame.physicalGeometry.isEmpty() || frame.geometry.isEmpty())
            continue;
        const QRect inter = frame.geometry.intersected(norm);
        const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
        const QRect lg = frame.geometry;
        const int dx = (center.x() < lg.left()) ? (lg.left() - center.x())
                     : (center.x() > lg.right() ? (center.x() - lg.right()) : 0);
        const int dy = (center.y() < lg.top())  ? (lg.top() - center.y())
                     : (center.y() > lg.bottom() ? (center.y() - lg.bottom()) : 0);
        const qint64 d2 = qint64(dx) * dx + qint64(dy) * dy;
        if (area > bestOverlap || (area == bestOverlap && d2 < bestDistSq)) {
            bestOverlap = area;
            bestDistSq = d2;
            best = &frame;
        }
    }
    if (!best)
        return norm;

    const double sx = best->geometry.width() > 0
        ? double(best->physicalGeometry.width()) / double(best->geometry.width())
        : saneDpr(*best);
    const double sy = best->geometry.height() > 0
        ? double(best->physicalGeometry.height()) / double(best->geometry.height())
        : saneDpr(*best);
    const int px = best->physicalGeometry.left()
                 + qRound((norm.left() - best->geometry.left()) * std::max(0.25, sx));
    const int py = best->physicalGeometry.top()
                 + qRound((norm.top() - best->geometry.top()) * std::max(0.25, sy));
    const int pw = std::max(1, qRound(norm.width() * std::max(0.25, sx)));
    const int ph = std::max(1, qRound(norm.height() * std::max(0.25, sy)));
    return QRect(px, py, pw, ph);
}

QImage ScreenshotDesktop::crop(const QRect& logicalRect) const {
    if (!isValid()) return {};
    const QRect selected = logicalRect.normalized().intersected(geometry);
    if (selected.width() < kMinimumSelection || selected.height() < kMinimumSelection)
        return {};

    qreal outputDpr = 1.0;
    bool hasPixels = false;
    for (const ScreenshotFrame& frame : frames) {
        if (!frame.image.isNull() && frame.geometry.intersects(selected)) {
            outputDpr = std::max(outputDpr, saneDpr(frame));
            hasPixels = true;
        }
    }
    if (!hasPixels) return {};

    const qreal logicalPixels = qreal(selected.width()) * selected.height();
    if (logicalPixels <= 0.0) return {};
    const qreal maxDpr = std::sqrt(qreal(kMaximumOutputPixels) / logicalPixels);
    outputDpr = std::clamp(outputDpr, 1.0, std::max(1.0, maxDpr));

    const qint64 pixelWidth = qCeil(selected.width() * outputDpr);
    const qint64 pixelHeight = qCeil(selected.height() * outputDpr);
    if (pixelWidth <= 0 || pixelHeight <= 0
        || pixelWidth > std::numeric_limits<int>::max()
        || pixelHeight > std::numeric_limits<int>::max()
        || pixelWidth > kMaximumOutputPixels / pixelHeight)
        return {};

    // Preserve 4-channel straight RGBA transparency across mixed-DPI virtual desktops.
    QImage result(QSize(int(pixelWidth), int(pixelHeight)), QImage::Format_RGBA8888);
    if (result.isNull()) return {};
    result.fill(Qt::transparent);

    QPainter painter(&result);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.scale(outputDpr, outputDpr);
    painter.setClipRect(QRect(QPoint(0, 0), selected.size()));
    for (const ScreenshotFrame& frame : frames) {
        const QRect visible = frame.geometry.intersected(selected);
        if (visible.isEmpty() || frame.image.isNull()) continue;
        const QRectF target(frame.geometry.topLeft() - selected.topLeft(),
                            frame.geometry.size());
        painter.drawImage(target, frame.image);
    }
    painter.end();
    result.setDevicePixelRatio(outputDpr);
    return result;
}

QRect normalizedScreenshotRect(const QPoint& start, const QPoint& end,
                               const QRect& bounds) {
    if (bounds.isEmpty()) return {};
    const int left = std::min(start.x(), end.x());
    const int top = std::min(start.y(), end.y());
    const int right = std::max(start.x(), end.x());
    const int bottom = std::max(start.y(), end.y());
    return QRect(left, top, right - left, bottom - top).intersected(bounds);
}

int chooseOverlayScreenIndex(const ScreenshotDesktop& desktop,
                             const QList<ScreenshotScreenCandidate>& screens) {
    if (!desktop.hasPhysicalLayout() || screens.isEmpty())
        return -1;
    // Only the part of a frame that lies on the physical desktop counts; ties keep the first
    // frame in enumeration order so the choice is deterministic for identical monitors.
    const ScreenshotFrame* best = nullptr;
    qint64 bestArea = 0;
    for (const ScreenshotFrame& frame : desktop.frames) {
        const QRect visible = frame.physicalGeometry.intersected(desktop.physicalGeometry);
        if (visible.isEmpty())
            continue;
        const qint64 area = qint64(visible.width()) * visible.height();
        if (area > bestArea) {
            bestArea = area;
            best = &frame;
        }
    }
    if (!best)
        return -1;
    if (!best->name.isEmpty()) {
        for (int i = 0; i < screens.size(); ++i)
            if (screens.at(i).name == best->name)
                return i;
    }
    if (!best->geometry.isEmpty()) {
        int bestIndex = -1;
        qint64 bestOverlap = 0;
        for (int i = 0; i < screens.size(); ++i) {
            const QRect overlap = screens.at(i).geometry.intersected(best->geometry);
            if (overlap.isEmpty())
                continue;
            const qint64 area = qint64(overlap.width()) * overlap.height();
            if (area > bestOverlap) {
                bestOverlap = area;
                bestIndex = i;
            }
        }
        if (bestIndex >= 0)
            return bestIndex;
    }
    return -1;
}

class ScreenshotOverlay final : public QWidget {
    Q_OBJECT
public:
    ScreenshotOverlay(ScreenshotDesktop desktop,
                      ScreenshotMode mode,
                      bool windowShadowDefault,
                      bool windowRoundedCornersDefault,
                      std::vector<WindowHit> windowSnapshot,
                      janus::base::IConfigStore* configStore = nullptr,
                      janus::plugin::IServiceLocator* services = nullptr)
        : QWidget(nullptr),
          m_desktop(std::move(desktop)),
          m_mode(mode),
          m_windowShadow(windowShadowDefault),
          m_windowRoundedCorners(windowRoundedCornersDefault),
          m_windowSnapshot(std::move(windowSnapshot)),
          m_services(services) {
        setObjectName(QStringLiteral("screenshotCaptureOverlay"));
        setWindowTitle(qtTrId("屏幕截图"));
        setAccessibleName(qtTrId("屏幕截图"));
#ifdef Q_OS_MACOS
        // Qt::Tool creates an NSPanel with hidesOnDeactivate=YES on Cocoa: hiding
        // the owner window (or tray Accessory residency) would instantly auto-hide
        // this window. A plain frameless top-level stays visible; the native bridge
        // raises it to NSScreenSaverWindowLevel above the menu bar.
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
#else
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
#endif
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground, false);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(isRegionLikeMode() ? Qt::CrossCursor
                                     : Qt::PointingHandCursor);
        m_usePhysicalCanvas = m_desktop.hasPhysicalLayout();
        if (m_usePhysicalCanvas) {
            bindWidgetToScreen(this, resolveInitialOverlayScreen());
            m_overlayDpr = std::max<qreal>(1.0, devicePixelRatioF());
            const QRect pv = m_desktop.physicalGeometry;
            const int logicalW = std::max(1, qCeil(qreal(pv.width()) / m_overlayDpr));
            const int logicalH = std::max(1, qCeil(qreal(pv.height()) / m_overlayDpr));
            setGeometry(pv.left(), pv.top(), logicalW, logicalH);
            applyNativeOverlayBounds();
        } else {
            setGeometry(m_desktop.geometry);
            m_overlayDpr = std::max<qreal>(1.0, devicePixelRatioF());
        }

        const auto themeMode = plugin::themeMode();
        m_accent = uikit::chromeColor(uikit::ChromeToken::OverlayAccent, themeMode);
        m_accentInk = uikit::chromeColor(uikit::ChromeToken::OverlayAccentInk, themeMode);
        m_mono = plugin::monoFont(m_mono, 12);
        m_monoSmall = plugin::monoFont(m_mono, 10);
        m_ui.setFamilies({QStringLiteral(".AppleSystemUIFont"), QStringLiteral("PingFang SC"), QStringLiteral("Noto Sans CJK SC"),
                          QStringLiteral("Ubuntu"), QStringLiteral("Noto Sans"), QStringLiteral("DejaVu Sans"),
                          QStringLiteral("Helvetica Neue"), QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Segoe UI")});
        m_ui.setPixelSize(12);
        m_uiBold = m_ui;
        m_uiBold.setWeight(QFont::DemiBold);
        m_chromeMono = m_mono;
        m_chromeMonoSmall = m_monoSmall;
        m_chromeUi = m_ui;
        m_chromeUiBold = m_uiBold;

        m_hintIcon = IconRepository::pixmap(QStringLiteral("screenshot"), m_accent, 16);
        m_chromeHintIcon = m_hintIcon;

        m_inlineBar = new InlineAnnotationBar(this, configStore);
        m_inlineBar->setActionVisible(InlineBarAction::ScrollCapture, true);
        m_inlineBar->setActionVisible(InlineBarAction::RecognizeOcrQr, true);
        m_inlineBar->hide();
        connect(m_inlineBar, &InlineAnnotationBar::activeToolChanged, this,
                [this](std::optional<VectorAnnotationType> tool) {
                    commitInlineText();
                    if (tool.has_value()) {
                        if (m_ocrMode)
                            setOcrRecognitionMode(false);
                        m_selectedAnnotationId = -1;
                        ensureCroppedBase();
                    }
                    layoutToolbar();
                    setFocus(Qt::OtherFocusReason);
                    refresh(true);
                });
        connect(m_inlineBar, &InlineAnnotationBar::styleChanged, this,
                [this](const VectorToolStyle& style) {
                    if (m_selectedAnnotationId >= 0) {
                        if (const auto* cur = m_annotationDoc.item(m_selectedAnnotationId)) {
                            VectorAnnotationItem next = *cur;
                            if (next.type != VectorAnnotationType::Mosaic
                                && next.type != VectorAnnotationType::GaussianBlur) {
                                next.color   = style.color;
                                next.opacity = style.opacity;
                            }
                            next.lineWidth     = style.lineWidth;
                            next.fillMode      = style.fillMode;
                            next.arrowCap      = style.arrowCap;
                            next.fontPointSize = style.fontPointSize;
                            next.textBackplate = style.textBackplate;
                            next.blurStrength  = style.blurStrength;
                            if (m_annotationDoc.updateItem(m_selectedAnnotationId, next)) {
                                m_inlineBar->setUndoRedoEnabled(
                                    m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                            }
                        }
                    }
                    layoutToolbar();
                    if (m_inlineTextEdit && m_inlineTextEdit->isVisible()) {
                        const qreal cropDpr = (!m_croppedBase.isNull()
                                               && std::isfinite(m_croppedBase.devicePixelRatio())
                                               && m_croppedBase.devicePixelRatio() > 0.0)
                            ? m_croppedBase.devicePixelRatio()
                            : 1.0;
                        const int fontPx = std::clamp(qRound(style.fontPointSize / cropDpr), 12, 42);
                        const int boxH = std::max(28, fontPx + 10);
                        m_inlineTextEdit->setStyleSheet(QStringLiteral(
                            "QLineEdit { background:rgba(18,22,30,228); color:%1; border:1px solid %1;"
                            " border-radius:4px; padding:2px 6px; font-size:%2px; }")
                            .arg(style.color.name())
                            .arg(fontPx));
                        QRect geo = m_inlineTextEdit->geometry();
                        geo.setHeight(boxH);
                        geo.moveTop(std::clamp(geo.top(), m_selection.top(),
                                               std::max(m_selection.top(), m_selection.bottom() - boxH)));
                        m_inlineTextEdit->setGeometry(geo);
                        m_inlineTextEdit->setFocus(Qt::OtherFocusReason);
                    } else {
                        setFocus(Qt::OtherFocusReason);
                    }
                    refresh(true);
                });
        connect(m_inlineBar, &InlineAnnotationBar::undoRequested, this, [this] {
            commitInlineText();
            m_annotationDoc.undo();
            if (m_selectedAnnotationId >= 0 && !m_annotationDoc.item(m_selectedAnnotationId))
                m_selectedAnnotationId = -1;
            m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            m_inlineBar->syncStyleFromSelectedItem(m_annotationDoc.item(m_selectedAnnotationId));
            setFocus(Qt::OtherFocusReason);
            refresh(true);
        });
        connect(m_inlineBar, &InlineAnnotationBar::redoRequested, this, [this] {
            commitInlineText();
            m_annotationDoc.redo();
            m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            setFocus(Qt::OtherFocusReason);
            refresh(true);
        });
        connect(m_inlineBar, &InlineAnnotationBar::actionTriggered, this,
                [this](InlineBarAction action) {
                    commitInlineText();
                    switch (action) {
                    case InlineBarAction::WindowShadow:
                        toggleWindowShadow();
                        setFocus(Qt::OtherFocusReason);
                        break;
                    case InlineBarAction::ScrollCapture:  triggerScrollCapture(); break;
                    case InlineBarAction::RecognizeOcrQr: setOcrRecognitionMode(!m_ocrMode); break;
                    case InlineBarAction::CopyDone:       acceptSelection(ScreenshotAction::Copy); break;
                    case InlineBarAction::Pin:            acceptSelection(ScreenshotAction::Pin); break;
                    case InlineBarAction::Save:           acceptSelection(ScreenshotAction::Save); break;
                    case InlineBarAction::OpenViewer:     acceptSelection(ScreenshotAction::OpenInViewer); break;
                    case InlineBarAction::Cancel:         rejectAndClose(); break;
                    }
                });
    }

    ~ScreenshotOverlay() override {
        cancelAndJoinOcrTask();
    }

signals:
    void firstFramePainted();
    void accepted(const QRect& logicalRect,
                  const QRect& physicalRect,
                  janus::uikit::ScreenshotAction action,
                  quint64 nativeWindowId,
                  bool includeShadow,
                  const QString& sourceApp,
                  const QString& windowTitle,
                  const janus::uikit::VectorAnnotationDoc& annotations,
                  const QString& recognizedOcrText,
                  const QRect& unclippedLogicalRect,
                  const QRect& unclippedPhysicalRect,
                  const QImage& prefetchedWindowImage,
                  bool prefetchedWindowAttempted);
    void scrollCaptureRequested(const QRect& globalLogicalRect,
                                const QString& sourceApp,
                                const QString& windowTitle);
    void rejected();

protected:
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override {
#ifdef Q_OS_WIN
        if (m_usePhysicalCanvas && message) {
            const auto* msg = static_cast<const MSG*>(message);
            if (msg->message == WM_DPICHANGED) {
                if (result)
                    *result = 0;
                return true;
            }
            if (msg->message == WM_GETMINMAXINFO && msg->lParam) {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(msg->lParam);
                const int needW = std::max<int>(GetSystemMetrics(SM_CXMAXTRACK),
                                                m_desktop.physicalGeometry.width() + 64);
                const int needH = std::max<int>(GetSystemMetrics(SM_CYMAXTRACK),
                                                m_desktop.physicalGeometry.height() + 64);
                mmi->ptMaxTrackSize.x = std::max<LONG>(mmi->ptMaxTrackSize.x, needW);
                mmi->ptMaxTrackSize.y = std::max<LONG>(mmi->ptMaxTrackSize.y, needH);
                mmi->ptMaxSize.x      = std::max<LONG>(mmi->ptMaxSize.x, needW);
                mmi->ptMaxSize.y      = std::max<LONG>(mmi->ptMaxSize.y, needH);
                if (result)
                    *result = 0;
                return true;
            }
        }
#endif
        return QWidget::nativeEvent(eventType, message, result);
    }

    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        applyNativeOverlayBounds();
        raise();
        activateWindow();
        setFocus(Qt::ActiveWindowFocusReason);
        syncCursorFromSystem();
        if (isRegionLikeMode()) {
            updateAutoHoverTarget();
            sampleMagnifier();
        }
        updateChromeScale();
    }

    void closeEvent(QCloseEvent* event) override {
        if (!m_resolved) {
            m_resolved = true;
            emit rejected();
        }
        QWidget::closeEvent(event);
    }

    void leaveEvent(QEvent* event) override {
        m_cursorInside = false;
        refresh();
        QWidget::leaveEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override {
        // Scroll wheel cycles between deepest UI sub-element and top-level window bounds.
        if (m_state == State::Idle) {
            const int dy = event->angleDelta().y();
            if (dy != 0) {
                m_preferSubElement = (dy > 0);
                updateAutoHoverTarget();
                refresh();
                event->accept();
                return;
            }
        }
        QWidget::wheelEvent(event);
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_inlineTextEdit && event->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(event);
            if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                commitInlineText();
                setFocus(Qt::OtherFocusReason);
                refresh(true);
                ke->accept();
                return true;
            }
            if (ke->key() == Qt::Key_Escape) {
                m_editingTextItemId = -1;
                m_inlineTextEdit->clear();
                m_inlineTextEdit->hide();
                setFocus(Qt::OtherFocusReason);
                refresh(true);
                ke->accept();
                return true;
            }
        }
        return QWidget::eventFilter(watched, event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (m_inlineTextEdit && m_inlineTextEdit->isVisible()) {
            if (event->key() == Qt::Key_Escape) {
                m_editingTextItemId = -1;
                m_inlineTextEdit->clear();
                m_inlineTextEdit->hide();
                setFocus(Qt::OtherFocusReason);
                refresh(true);
                return;
            }
            if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
                commitInlineText();
                setFocus(Qt::OtherFocusReason);
                refresh(true);
                return;
            }
            QWidget::keyPressEvent(event);
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            rejectAndClose();
            return;
        }
        if (event->key() == Qt::Key_Shift) {
            m_magColorMode = (m_magColorMode + 1) % 3;
            if (magnifierVisible())
                update(magnifierRect().adjusted(-2, -2, 2, 2));
            return;
        }
        if (event->key() == Qt::Key_C && event->modifiers() == Qt::NoModifier && magnifierVisible()) {
            const QString colorStr = formattedMagnifierColor();
            if (QGuiApplication::clipboard())
                QGuiApplication::clipboard()->setText(colorStr);
            m_copiedColorToast = colorStr;
            update(magnifierRect().adjusted(-2, -2, 2, 2));
            return;
        }
        const bool canToggleWindowShadow = hasSnappedTopLevelWindow()
            || (m_state == State::Idle && !m_autoHover.isSubElement && m_autoHover.nativeWindowId != 0);
        if (canToggleWindowShadow && event->key() == Qt::Key_S
            && event->modifiers() == Qt::NoModifier) {
            toggleWindowShadow();
            return;
        }

        const bool adjusting = isRegionLikeMode() && m_state == State::Adjust
                               && validSelection();

        if (adjusting && m_ocrMode) {
            if (event->matches(QKeySequence::SelectAll)) {
                selectAllAndCopyOcr();
                return;
            }
            if (event->matches(QKeySequence::Copy)) {
                copySelectedOrAllOcr();
                return;
            }
        }
        if (adjusting && event->key() == Qt::Key_G && (event->modifiers() & Qt::ControlModifier)) {
            triggerScrollCapture();
            return;
        }
        if (adjusting && event->key() == Qt::Key_O && (event->modifiers() & Qt::ControlModifier)) {
            setOcrRecognitionMode(!m_ocrMode);
            return;
        }

        if (adjusting && event->matches(QKeySequence::Undo)) {
            m_annotationDoc.undo();
            if (m_selectedAnnotationId >= 0 && !m_annotationDoc.item(m_selectedAnnotationId))
                m_selectedAnnotationId = -1;
            if (m_inlineBar) {
                m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                m_inlineBar->syncStyleFromSelectedItem(m_annotationDoc.item(m_selectedAnnotationId));
            }
            refresh(true);
            return;
        }
        if (adjusting && event->matches(QKeySequence::Redo)) {
            m_annotationDoc.redo();
            if (m_inlineBar)
                m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            refresh(true);
            return;
        }
        if (adjusting && (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
            && m_selectedAnnotationId >= 0) {
            if (m_annotationDoc.removeItem(m_selectedAnnotationId)) {
                m_selectedAnnotationId = -1;
                if (m_inlineBar) {
                    m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                    m_inlineBar->syncStyleFromSelectedItem(nullptr);
                }
                refresh(true);
            }
            return;
        }
        if (adjusting && event->key() == Qt::Key_T && (event->modifiers() & Qt::ControlModifier)) {
            acceptSelection(ScreenshotAction::Pin);
            return;
        }
        if (adjusting && event->modifiers() == Qt::NoModifier && m_inlineBar) {
            std::optional<VectorAnnotationType> quickTool;
            bool matchedToolKey = true;
            switch (event->key()) {
            case Qt::Key_R: quickTool = VectorAnnotationType::Rect; break;
            case Qt::Key_O: quickTool = VectorAnnotationType::Ellipse; break;
            case Qt::Key_A: quickTool = VectorAnnotationType::Arrow; break;
            case Qt::Key_L: quickTool = VectorAnnotationType::Line; break;
            case Qt::Key_P: quickTool = VectorAnnotationType::Freehand; break;
            case Qt::Key_H: quickTool = VectorAnnotationType::Highlight; break;
            case Qt::Key_T: quickTool = VectorAnnotationType::Text; break;
            case Qt::Key_N: quickTool = VectorAnnotationType::StepNumber; break;
            case Qt::Key_M: quickTool = VectorAnnotationType::Mosaic; break;
            case Qt::Key_B: quickTool = VectorAnnotationType::GaussianBlur; break;
            case Qt::Key_V: quickTool = std::nullopt; break;
            default: matchedToolKey = false; break;
            }
            if (matchedToolKey) {
                m_inlineBar->setActiveTool(quickTool);
                return;
            }
        }

        // 1px arrow-key nudging for selection or cursor.
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right
            || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
            const int dx = (event->key() == Qt::Key_Left) ? -1 : (event->key() == Qt::Key_Right ? 1 : 0);
            const int dy = (event->key() == Qt::Key_Up) ? -1 : (event->key() == Qt::Key_Down ? 1 : 0);
            if (adjusting && m_annotationDoc.isEmpty()) {
                const QRect prevPhys = m_physicalSelection;
                const QRect prevSel  = m_selection;
                if (m_usePhysicalCanvas) {
                    const QRect pv = m_desktop.physicalGeometry;
                    QRect next = m_physicalSelection;
                    if (event->modifiers() & Qt::ShiftModifier) {
                        next.setWidth(std::max(kMinimumSelection, next.width() + dx));
                        next.setHeight(std::max(kMinimumSelection, next.height() + dy));
                        next = next.intersected(pv);
                    } else {
                        QPoint tl = next.topLeft() + QPoint(dx, dy);
                        tl.setX(std::clamp(tl.x(), pv.left(),
                                           std::max(pv.left(), pv.left() + pv.width() - next.width())));
                        tl.setY(std::clamp(tl.y(), pv.top(),
                                           std::max(pv.top(), pv.top() + pv.height() - next.height())));
                        next.moveTopLeft(tl);
                    }
                    setPhysicalSelection(next);
                } else if (event->modifiers() & Qt::ShiftModifier) {
                    QRect next = m_selection;
                    next.setWidth(std::max(kMinimumSelection, next.width() + dx));
                    next.setHeight(std::max(kMinimumSelection, next.height() + dy));
                    m_selection = next.intersected(rect());
                } else {
                    QPoint tl = m_selection.topLeft() + QPoint(dx, dy);
                    tl.setX(std::clamp(tl.x(), 0, std::max(0, width() - m_selection.width())));
                    tl.setY(std::clamp(tl.y(), 0, std::max(0, height() - m_selection.height())));
                    m_selection.moveTopLeft(tl);
                }
                if (m_physicalSelection != prevPhys || m_selection != prevSel) {
                    clearSnappedWindowTarget();
                    m_capturedSourceApp.clear();
                    m_capturedWindowTitle.clear();
                    m_croppedBase = {};
                    m_croppedBaseSelection = {};
                    m_croppedBasePhysicalSelection = {};
                    clearOcrRecognitionState();
                }
                layoutToolbar();
                refresh();
            } else if (adjusting && m_selectedAnnotationId >= 0) {
                m_annotationDoc.moveItem(m_selectedAnnotationId, QPoint(dx, dy));
                if (m_inlineBar)
                    m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                refresh(true);
            } else {
                if (m_usePhysicalCanvas) {
                    int32_t px = 0, py = 0;
                    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
                    if (backend && backend->queryPhysicalCursorPos(px, py)) {
                        backend->setPhysicalCursorPos(px + dx, py + dy);
                        return;
                    }
                }
                QCursor::setPos(QCursor::pos() + QPoint(dx, dy));
            }
            return;
        }

        if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return) {
            if (adjusting)
                acceptSelection(ScreenshotAction::Copy);
            return;
        }
        if (adjusting && event->matches(QKeySequence::Copy)) {
            acceptSelection(ScreenshotAction::Copy);
            return;
        }
        if (adjusting && event->matches(QKeySequence::Save)) {
            acceptSelection(ScreenshotAction::Save);
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        commitInlineText();
        if (event->button() == Qt::RightButton) {
            if (isRegionLikeMode() && m_state == State::Adjust) {
                if (m_ocrMode) {
                    setOcrRecognitionMode(false);
                    refresh(true);
                    return;
                }
                if (m_inlineBar && m_inlineBar->activeTool().has_value()) {
                    m_inlineBar->setActiveTool(std::nullopt);
                    refresh();
                    return;
                }
                // Right-click in Adjust state resets selection back to Idle auto-detect;
                // a second right-click exits capture (Snipaste/PixPin ergonomics).
                resetInlineAnnotations();
                clearSnappedWindowTarget();
                m_state = State::Idle;
                m_selection = {};
                m_physicalSelection = {};
                m_capturedSourceApp.clear();
                m_capturedWindowTitle.clear();
                layoutToolbar();
                updateAutoHoverTarget();
                sampleMagnifier();
                refresh();
                return;
            }
            rejectAndClose();
            return;
        }
        if (event->button() != Qt::LeftButton) return;
        const QPointF posF = event->position();
        const QPoint pos = posF.toPoint();
        m_cursorF = posF;
        m_cursor = pos;
        m_cursorInside = true;
        if (m_state == State::Adjust) {
            if (m_ocrMode && m_selection.contains(pos)) {
                if (!m_ocrBusy) {
                    for (const auto& qr : std::as_const(m_qrItems)) {
                        if (qr.pillRect.contains(pos)
                            || qr.logicalPolygon.containsPoint(posF, Qt::OddEvenFill)) {
                            if (QGuiApplication::clipboard())
                                QGuiApplication::clipboard()->setText(qr.text);
                            const QString shortQr = QFontMetrics(m_chromeUi).elidedText(qr.text, Qt::ElideMiddle, cs(180));
                            m_ocrToast = qtTrId("已复制二维码：%1").arg(shortQr);
                            refresh(true);
                            return;
                        }
                    }
                    m_drag = Drag::OcrBoxSelect;
                    m_ocrBoxStart = pos;
                    m_ocrBoxRect = QRect(pos, QSize(1, 1));
                    updateOcrSelectionForRect(m_ocrBoxRect);
                    refresh(true);
                }
                return;
            }
            const auto activeTool = m_inlineBar ? m_inlineBar->activeTool() : std::nullopt;
            if (activeTool.has_value() && m_selection.contains(pos)) {
                ensureCroppedBase();
                const QPoint imgPos = selectionToImagePos(posF);
                if (*activeTool == VectorAnnotationType::StepNumber) {
                    VectorAnnotationItem it = buildInlineItem({imgPos});
                    it.type = VectorAnnotationType::StepNumber;
                    it.number = m_annotationDoc.nextStepNumber();
                    m_selectedAnnotationId = m_annotationDoc.addItem(it);
                    if (m_inlineBar)
                        m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                    refresh(true);
                    return;
                }
                if (*activeTool == VectorAnnotationType::Text) {
                    beginInlineText(imgPos);
                    return;
                }
                m_drag = Drag::AnnotateDraw;
                m_annStartImg = imgPos;
                m_annPathImg = {imgPos};
                refresh(true);
                return;
            }
            if (!activeTool.has_value() && !m_annotationDoc.isEmpty() && m_selection.contains(pos)) {
                ensureCroppedBase();
                const QPoint imgPos = selectionToImagePos(posF);
                const int hitId = m_annotationDoc.hitTest(imgPos);
                m_selectedAnnotationId = hitId;
                if (m_inlineBar)
                    m_inlineBar->syncStyleFromSelectedItem(m_annotationDoc.item(hitId));
                if (hitId >= 0) {
                    m_drag = Drag::AnnotateMove;
                    m_annLastMoveImg = imgPos;
                    m_activeAnnMergeId = m_annMergeCounter++;
                    refresh(true);
                    return;
                }
                refresh(true);
                return;
            }
            if (m_annotationDoc.isEmpty()) {
                m_handle = handleAt(pos);
                if (m_handle >= 0) {
                    m_drag = Drag::Resize;
                    m_origin = m_selection;
                    m_physicalOrigin = m_physicalSelection;
                    return;
                }
                if (m_selection.contains(pos)) {
                    m_drag = Drag::Move;
                    m_moveOffset = pos - m_selection.topLeft();
                    m_physMoveOffset = localToPhysicalPoint(posF) - m_physicalSelection.topLeft();
                    return;
                }
            } else if (!m_selection.contains(pos)) {
                return;
            }
        }
        resetInlineAnnotations();
        clearSnappedWindowTarget();
        m_capturedSourceApp.clear();
        m_capturedWindowTitle.clear();
        m_state = State::Dragging;
        m_drag = Drag::Create;
        m_dragStart = pos;
        m_physDragStart = localToPhysicalPoint(posF);
        m_selection = {};
        m_physicalSelection = {};
        layoutToolbar();
        refresh();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPointF posF = event->position();
        const QPoint pos = posF.toPoint();
        m_cursorF = posF;
        m_cursor = pos;
        m_cursorInside = true;
        m_copiedColorToast.clear();
        switch (m_drag) {
            case Drag::Create:
                if (m_usePhysicalCanvas) {
                    setPhysicalSelection(normalizedScreenshotRect(
                        m_physDragStart, localToPhysicalPoint(posF), m_desktop.physicalGeometry));
                } else {
                    m_selection = normalizedScreenshotRect(m_dragStart, pos, rect());
                }
                break;
            case Drag::Resize: {
                const QRect prevPhys = m_physicalSelection;
                const QRect prevSel  = m_selection;
                if (m_usePhysicalCanvas) {
                    setPhysicalSelection(resizedPhysical(
                        m_physicalOrigin, m_handle, localToPhysicalPoint(posF)));
                } else {
                    m_selection = resized(m_origin, m_handle, pos);
                }
                if (m_physicalSelection != prevPhys || m_selection != prevSel) {
                    clearSnappedWindowTarget();
                    m_capturedSourceApp.clear();
                    m_capturedWindowTitle.clear();
                    m_croppedBase = {};
                    m_croppedBaseSelection = {};
                    m_croppedBasePhysicalSelection = {};
                    clearOcrRecognitionState();
                }
                break;
            }
            case Drag::Move: {
                const QRect prevPhys = m_physicalSelection;
                const QRect prevSel  = m_selection;
                if (m_usePhysicalCanvas) {
                    const QRect pv = m_desktop.physicalGeometry;
                    QPoint physTl = localToPhysicalPoint(posF) - m_physMoveOffset;
                    physTl.setX(std::clamp(physTl.x(), pv.left(),
                                           std::max(pv.left(), pv.left() + pv.width() - m_physicalSelection.width())));
                    physTl.setY(std::clamp(physTl.y(), pv.top(),
                                           std::max(pv.top(), pv.top() + pv.height() - m_physicalSelection.height())));
                    QRect moved = m_physicalSelection;
                    moved.moveTopLeft(physTl);
                    setPhysicalSelection(moved);
                } else {
                    QPoint topLeft = pos - m_moveOffset;
                    topLeft.setX(std::clamp(topLeft.x(), 0, std::max(0, width() - m_selection.width())));
                    topLeft.setY(std::clamp(topLeft.y(), 0, std::max(0, height() - m_selection.height())));
                    m_selection.moveTopLeft(topLeft);
                }
                if (m_physicalSelection != prevPhys || m_selection != prevSel) {
                    clearSnappedWindowTarget();
                    m_capturedSourceApp.clear();
                    m_capturedWindowTitle.clear();
                    m_croppedBase = {};
                    m_croppedBaseSelection = {};
                    m_croppedBasePhysicalSelection = {};
                    clearOcrRecognitionState();
                }
                break;
            }
            case Drag::OcrBoxSelect: {
                m_ocrBoxRect = normalizedScreenshotRect(m_ocrBoxStart, pos, m_selection);
                updateOcrSelectionForRect(m_ocrBoxRect);
                break;
            }
            case Drag::AnnotateDraw: {
                const QPoint imgPos = selectionToImagePos(posF);
                const auto activeTool = m_inlineBar ? m_inlineBar->activeTool() : std::nullopt;
                if (activeTool.has_value()
                    && (*activeTool == VectorAnnotationType::Freehand
                        || *activeTool == VectorAnnotationType::Highlight)) {
                    if (m_annPathImg.isEmpty() || (imgPos - m_annPathImg.last()).manhattanLength() >= 2)
                        m_annPathImg.push_back(imgPos);
                } else {
                    m_annPathImg = {m_annStartImg, imgPos};
                }
                break;
            }
            case Drag::AnnotateMove: {
                if (m_selectedAnnotationId >= 0) {
                    const QPoint imgPos = selectionToImagePos(posF);
                    const QPoint delta = imgPos - m_annLastMoveImg;
                    if (!delta.isNull()) {
                        m_annotationDoc.moveItem(m_selectedAnnotationId, delta, m_activeAnnMergeId);
                        m_annLastMoveImg = imgPos;
                        if (m_inlineBar)
                            m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                    }
                }
                break;
            }
            case Drag::None:
                if (m_state == State::Adjust)
                    updateHoverCursor(pos);
                else
                    updateAutoHoverTarget();
                break;
        }
        const bool repaintAnnotationContent =
            (m_drag == Drag::AnnotateDraw || m_drag == Drag::AnnotateMove || m_drag == Drag::OcrBoxSelect);
        if (m_state != State::Adjust) sampleMagnifier();
        else if (m_drag == Drag::Resize || m_drag == Drag::Move) layoutToolbar();
        refresh(repaintAnnotationContent);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (!isRegionLikeMode() || event->button() != Qt::LeftButton) return;
        const QPointF posF = event->position();
        const QPoint pos = posF.toPoint();
        m_cursorF = posF;
        m_cursor = pos;
        const Drag drag = std::exchange(m_drag, Drag::None);
        if (drag == Drag::OcrBoxSelect) {
            if ((pos - m_ocrBoxStart).manhattanLength() < 4) {
                for (auto& ln : m_ocrLines)
                    ln.selected = ln.logicalRect.contains(pos);
            } else {
                m_ocrBoxRect = normalizedScreenshotRect(m_ocrBoxStart, pos, m_selection);
                updateOcrSelectionForRect(m_ocrBoxRect);
            }
            m_ocrBoxRect = {};
            copySelectedOcrLinesToClipboard();
            refresh(true);
            return;
        }
        if (drag == Drag::AnnotateDraw) {
            const QPoint imgPos = selectionToImagePos(posF);
            const auto activeTool = m_inlineBar ? m_inlineBar->activeTool() : std::nullopt;
            if (activeTool.has_value()
                && (*activeTool == VectorAnnotationType::Freehand
                    || *activeTool == VectorAnnotationType::Highlight)) {
                if (m_annPathImg.isEmpty() || m_annPathImg.last() != imgPos)
                    m_annPathImg.push_back(imgPos);
            } else {
                m_annPathImg = {m_annStartImg, imgPos};
            }
            const bool nonTrivial = (m_annPathImg.size() > 2)
                || (m_annPathImg.size() == 2 && (m_annPathImg[1] - m_annPathImg[0]).manhattanLength() >= 2);
            if (nonTrivial) {
                m_selectedAnnotationId = m_annotationDoc.addItem(buildInlineItem(m_annPathImg));
                if (m_inlineBar)
                    m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            }
            m_annPathImg.clear();
            refresh(true);
            return;
        }
        if (drag == Drag::AnnotateMove) {
            refresh(true);
            return;
        }
        if (drag == Drag::Create) {
            if (m_usePhysicalCanvas) {
                setPhysicalSelection(normalizedScreenshotRect(
                    m_physDragStart, localToPhysicalPoint(posF), m_desktop.physicalGeometry));
                if (!validSelection()) {
                    updateAutoHoverTarget();
                    if (!m_autoHover.physicalRect.isEmpty()) {
                        setPhysicalSelection(m_autoHover.physicalRect);
                        m_capturedSourceApp = m_autoHover.sourceApp;
                        m_capturedWindowTitle = m_autoHover.title;
                        snapToAutoHoveredWindow();
                    }
                } else {
                    clearSnappedWindowTarget();
                    resolveMetadataForSelection();
                }
            } else {
                m_selection = normalizedScreenshotRect(m_dragStart, pos, rect());
                // Click-without-drag snaps to auto-detected hovered window/element;
                // snapping a top-level window enables optional unoccluded handle + RGBA shadow capture.
                if (!validSelection()) {
                    updateAutoHoverTarget();
                    if (!m_autoHover.rect.isEmpty()) {
                        m_selection = m_autoHover.rect.translated(-m_desktop.geometry.topLeft()).intersected(rect());
                        m_capturedSourceApp = m_autoHover.sourceApp;
                        m_capturedWindowTitle = m_autoHover.title;
                        snapToAutoHoveredWindow();
                    }
                } else {
                    clearSnappedWindowTarget();
                    resolveMetadataForSelection();
                }
            }
        }
        m_state = validSelection() ? State::Adjust : State::Idle;
        if (m_state == State::Idle) {
            m_selection = {};
            m_physicalSelection = {};
        }
        if (m_mode == ScreenshotMode::ScrollRegion && m_state == State::Adjust) {
            const QRect globalLogicalSel = currentSelectionGlobalLogicalRect();
            if (globalLogicalSel.width() >= 16 && globalLogicalSel.height() >= 32) {
                triggerScrollCapture();
                return;
            }
        }
        layoutToolbar();
        updateHoverCursor(pos);
        refresh();
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        const QPointF posF = event->position();
        const QPoint pos = posF.toPoint();
        if (isRegionLikeMode() && m_state == State::Adjust && !m_ocrMode
            && (!m_inlineBar || !m_inlineBar->activeTool().has_value())
            && event->button() == Qt::LeftButton
            && m_selection.contains(pos) && validSelection()) {
            if (!m_annotationDoc.isEmpty()) {
                const QPoint imgPos = selectionToImagePos(posF);
                const int hitId = m_annotationDoc.hitTest(imgPos);
                if (const auto* hitItem = m_annotationDoc.item(hitId);
                    hitItem && hitItem->type == VectorAnnotationType::Text) {
                    m_drag = Drag::None;
                    m_selectedAnnotationId = hitId;
                    beginInlineText(hitItem->points.value(0, imgPos), hitId, hitItem->text);
                    refresh(true);
                    return;
                }
            }
            acceptSelection(ScreenshotAction::Copy);
        }
    }

    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        if (!m_firstPainted) {
            m_firstPainted = true;
            emit firstFramePainted();
        }

        QPainter painter(this);
        if (m_usePhysicalCanvas) {
            painter.save();
            painter.scale(1.0 / m_overlayDpr, 1.0 / m_overlayDpr);
            const QPoint pvTl = m_desktop.physicalGeometry.topLeft();
            for (const ScreenshotFrame& frame : m_desktop.frames) {
                if (frame.image.isNull() || frame.physicalGeometry.isEmpty())
                    continue;
                const QRect targetPhys(frame.physicalGeometry.topLeft() - pvTl,
                                       frame.physicalGeometry.size());
                const bool exact1to1 = (frame.image.size() == targetPhys.size());
                painter.setRenderHint(QPainter::SmoothPixmapTransform, !exact1to1);
                if (exact1to1)
                    painter.drawImage(targetPhys.topLeft(), frame.image);
                else
                    painter.drawImage(targetPhys, frame.image);
            }
            painter.restore();
        } else {
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            for (const ScreenshotFrame& frame : m_desktop.frames) {
                if (frame.image.isNull()) continue;
                painter.drawImage(QRect(frame.geometry.topLeft() - m_desktop.geometry.topLeft(),
                                        frame.geometry.size()),
                                  frame.image);
            }
        }

        const QRect selected = activeHighlightRect();
        const QRectF selectedF = activeHighlightRectF();
        const bool previewWindowShadow = isRegionLikeMode() && hasSnappedTopLevelWindow() && m_windowShadow;
        const bool hasInlineAnnotations = !m_annotationDoc.isEmpty() || m_drag == Drag::AnnotateDraw;

        if (isRegionLikeMode() && m_state == State::Adjust && !selected.isEmpty()
            && (hasInlineAnnotations
                || (previewWindowShadow && !m_prefetchedWindowCapture.isNull()))) {
            ensureCroppedBase();
            if (!m_croppedBase.isNull()) {
                QImage composited = m_croppedBase;
                if (hasInlineAnnotations) {
                    VectorAnnotationDoc previewDoc = m_annotationDoc;
                    if (m_drag == Drag::AnnotateDraw && !m_annPathImg.isEmpty())
                        previewDoc.addItem(buildInlineItem(m_annPathImg));
                    composited = previewDoc.flatten(m_croppedBase);
                }
                if (m_usePhysicalCanvas && composited.size() == m_physicalSelection.size()) {
                    painter.save();
                    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
                    painter.scale(1.0 / m_overlayDpr, 1.0 / m_overlayDpr);
                    painter.drawImage(m_physicalSelection.topLeft() - m_desktop.physicalGeometry.topLeft(),
                                      composited);
                    painter.restore();
                } else {
                    painter.drawImage(selectedF, composited);
                }

                if (hasInlineAnnotations && m_selectedAnnotationId >= 0
                    && (!m_inlineBar || !m_inlineBar->activeTool().has_value())) {
                    painter.save();
                    painter.translate(selectedF.topLeft());
                    const qreal sx = selectedF.width() / std::max(1, m_croppedBase.width());
                    const qreal sy = selectedF.height() / std::max(1, m_croppedBase.height());
                    painter.scale(sx, sy);
                    m_annotationDoc.paintSelectionFrame(painter, m_selectedAnnotationId,
                                                        1.0 / std::max<qreal>(0.1, sx));
                    painter.restore();
                }
            }
        }

        if (isRegionLikeMode() && m_state == State::Adjust && m_ocrMode && !selected.isEmpty()) {
            paintOcrQrOverlay(painter, selected);
        }

        const qreal previewCornerR = (previewWindowShadow && m_windowRoundedCorners) ? 8.0 : 0.0;
        QPainterPath shade;
        shade.addRect(rect());
        if (!selectedF.isEmpty()) {
            QPainterPath hole;
            if (previewCornerR > 0.0)
                hole.addRoundedRect(selectedF, previewCornerR, previewCornerR);
            else
                hole.addRect(selectedF);
            shade = shade.subtracted(hole);
        }
        painter.setRenderHint(QPainter::Antialiasing, previewCornerR > 0.0);
        painter.fillPath(shade, QColor(0, 0, 0, 128));
        painter.setRenderHint(QPainter::Antialiasing, true);

        if (!selectedF.isEmpty()) {
            if (previewWindowShadow) {
                painter.save();
                QPainterPath outerClip;
                outerClip.addRect(rect());
                QPainterPath innerHole;
                if (previewCornerR > 0.0)
                    innerHole.addRoundedRect(selectedF, previewCornerR, previewCornerR);
                else
                    innerHole.addRect(selectedF);
                painter.setClipPath(outerClip.subtracted(innerHole));
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(0, 0, 0, 56));
                painter.drawRoundedRect(selectedF.adjusted(-8.0, -6.0, 8.0, 10.0),
                                        previewCornerR + 6.0, previewCornerR + 6.0);
                painter.setBrush(QColor(0, 0, 0, 82));
                painter.drawRoundedRect(selectedF.adjusted(-4.0, -3.0, 4.0, 5.0),
                                        previewCornerR + 3.0, previewCornerR + 3.0);
                painter.restore();
            }
            const bool isAutoPreview = (isRegionLikeMode() && m_state == State::Idle);
            const int w = isAutoPreview ? 3 : 2;
            const Qt::PenStyle penStyle = isAutoPreview ? Qt::DashLine : Qt::SolidLine;
            painter.setPen(QPen(m_accent, w, penStyle, Qt::SquareCap, Qt::MiterJoin));
            painter.setBrush(Qt::NoBrush);
            const QRectF frameRect = selectedF.adjusted(-w / 2.0, -w / 2.0, w / 2.0, w / 2.0);
            if (previewCornerR > 0.0)
                painter.drawRoundedRect(frameRect, previewCornerR, previewCornerR);
            else
                painter.drawRect(frameRect);
            if (isAutoPreview)
                paintWindowChip(painter, selected, m_autoHover);
            else
                paintSizeChip(painter, selected);
        }
        if (isRegionLikeMode() && m_state == State::Adjust && !m_ocrMode
            && (!m_inlineBar || !m_inlineBar->activeTool().has_value())
            && m_annotationDoc.isEmpty()) {
            paintHandles(painter);
        }
        if (magnifierVisible()) paintMagnifier(painter);
        paintHint(painter);
    }

private:
    enum class State { Idle, Dragging, Adjust };
    enum class Drag { None, Create, Resize, Move, AnnotateDraw, AnnotateMove, OcrBoxSelect };
    struct HintPart {
        QString key;
        QString text;
    };
    struct OcrOverlayLine {
        QString text;
        QRect   logicalRect;
        bool    selected = false;
    };
    struct QrOverlayItem {
        QString   text;
        QPolygonF logicalPolygon;
        QRect     pillRect;
    };

    static constexpr int kHandle = 10;
    static constexpr int kMagW = 166;
    static constexpr int kMagH = 120;
    static constexpr int kMagFoot = 24;

    bool isRegionLikeMode() const noexcept {
        return m_mode == ScreenshotMode::Region
            || m_mode == ScreenshotMode::Window
            || m_mode == ScreenshotMode::ScrollRegion;
    }

    bool hasSnappedTopLevelWindow() const noexcept {
        return m_state == State::Adjust && m_snappedNativeWindowId != 0 && validSelection();
    }

    void syncWindowShadowAction() {
        if (!m_inlineBar)
            return;
        m_inlineBar->setActionVisible(InlineBarAction::WindowShadow, m_snappedNativeWindowId != 0);
        m_inlineBar->setWindowShadowChecked(m_windowShadow);
    }

    void snapToAutoHoveredWindow() {
        if (!m_autoHover.isSubElement && m_autoHover.nativeWindowId != 0) {
            m_snappedNativeWindowId = m_autoHover.nativeWindowId;
            m_snappedUnclippedLogicalRect = !m_autoHover.unclippedRect.isEmpty()
                ? m_autoHover.unclippedRect
                : currentSelectionGlobalLogicalRect();
            m_snappedUnclippedPhysicalRect = !m_autoHover.unclippedPhysicalRect.isEmpty()
                ? m_autoHover.unclippedPhysicalRect
                : m_physicalSelection;
        } else {
            m_snappedNativeWindowId = 0;
            m_snappedUnclippedLogicalRect = {};
            m_snappedUnclippedPhysicalRect = {};
        }
        m_prefetchedWindowCapture = {};
        m_prefetchedWindowId = 0;
        m_prefetchedWindowAttempted = false;
        m_croppedBaseFromWindowHandle = false;
        syncWindowShadowAction();
    }

    void clearSnappedWindowTarget() {
        if (m_snappedNativeWindowId == 0
            && m_snappedUnclippedLogicalRect.isEmpty()
            && m_snappedUnclippedPhysicalRect.isEmpty()) {
            return;
        }
        m_snappedNativeWindowId = 0;
        m_snappedUnclippedLogicalRect = {};
        m_snappedUnclippedPhysicalRect = {};
        m_prefetchedWindowCapture = {};
        m_prefetchedWindowId = 0;
        m_prefetchedWindowAttempted = false;
        if (m_croppedBaseFromWindowHandle) {
            m_croppedBase = {};
            m_croppedBaseSelection = {};
            m_croppedBasePhysicalSelection = {};
            m_croppedBaseFromWindowHandle = false;
        }
        syncWindowShadowAction();
    }

    void toggleWindowShadow() {
        m_windowShadow = !m_windowShadow;
        syncWindowShadowAction();
        m_croppedBase = {};
        m_croppedBaseSelection = {};
        m_croppedBasePhysicalSelection = {};
        m_croppedBaseFromWindowHandle = false;
        if (m_ocrMode) {
            setOcrRecognitionMode(true);
        }
        layoutToolbar();
        refresh(true);
    }

    QScreen* resolveInitialOverlayScreen() const {
        if (m_usePhysicalCanvas) {
            // Windows assigns a window the DPI of the monitor it overlaps most; the overlay is
            // created on that monitor (bindWidgetToScreen, before setGeometry stretches it
            // over the desktop) so Qt's scale and Windows' agree on mixed-DPI setups.
            const QList<QScreen*> screens = QGuiApplication::screens();
            QList<ScreenshotScreenCandidate> candidates;
            candidates.reserve(screens.size());
            for (QScreen* screen : screens)
                if (screen) candidates.push_back({screen->name(), screen->geometry()});
            const int index = chooseOverlayScreenIndex(m_desktop, candidates);
            if (index >= 0 && index < screens.size() && screens.at(index))
                return screens.at(index);

            // Fallback: the frame under the physical cursor.
            int32_t px = 0, py = 0;
            const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
            if (backend && backend->queryPhysicalCursorPos(px, py)) {
                const QPoint physCur(px, py);
                for (const ScreenshotFrame& frame : m_desktop.frames) {
                    if (!frame.physicalGeometry.contains(physCur))
                        continue;
                    if (!frame.name.isEmpty()) {
                        for (QScreen* s : QGuiApplication::screens()) {
                            if (s && s->name() == frame.name)
                                return s;
                        }
                    }
                    if (!frame.geometry.isEmpty()) {
                        if (QScreen* s = QGuiApplication::screenAt(frame.geometry.center()))
                            return s;
                    }
                }
            }
        }
        if (QScreen* s = QGuiApplication::screenAt(QCursor::pos()))
            return s;
        return QGuiApplication::primaryScreen();
    }

    void applyNativeOverlayBounds() {
        if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
            const QRect targetBounds = m_usePhysicalCanvas
                ? m_desktop.physicalGeometry
                : m_desktop.geometry;
            if (!targetBounds.isEmpty()) {
                backend->configureVirtualDesktopOverlayWindow(
                    makeOverlayNativeHandle(this),
                    targetBounds.left(),
                    targetBounds.top(),
                    targetBounds.width(),
                    targetBounds.height());
            }
        }
        if (m_usePhysicalCanvas)
            m_overlayDpr = std::max<qreal>(1.0, devicePixelRatioF());
    }

    void syncCursorFromSystem() {
        if (m_usePhysicalCanvas) {
            int32_t px = 0, py = 0;
            const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
            if (backend && backend->queryPhysicalCursorPos(px, py)) {
                m_cursorF = QPointF(
                    qreal(px - m_desktop.physicalGeometry.left()) / m_overlayDpr,
                    qreal(py - m_desktop.physicalGeometry.top())  / m_overlayDpr);
                m_cursor = m_cursorF.toPoint();
                m_cursorInside = m_desktop.physicalGeometry.contains(QPoint(px, py));
                return;
            }
            const QPoint physFallback = m_desktop
                .globalLogicalToPhysicalRect(QRect(QCursor::pos(), QSize(1, 1)))
                .topLeft();
            m_cursorF = QPointF(
                qreal(physFallback.x() - m_desktop.physicalGeometry.left()) / m_overlayDpr,
                qreal(physFallback.y() - m_desktop.physicalGeometry.top())  / m_overlayDpr);
            m_cursor = m_cursorF.toPoint();
            m_cursorInside = rect().contains(m_cursor);
            return;
        }
        m_cursor = mapFromGlobal(QCursor::pos());
        m_cursorF = QPointF(m_cursor);
        m_cursorInside = rect().contains(m_cursor);
    }

    QPointF localToPhysicalPointF(const QPointF& localPt) const noexcept {
        const QPoint pvTl = m_desktop.physicalGeometry.topLeft();
        return QPointF(qreal(pvTl.x()) + localPt.x() * m_overlayDpr,
                       qreal(pvTl.y()) + localPt.y() * m_overlayDpr);
    }

    QPoint localToPhysicalPoint(const QPointF& localPt) const noexcept {
        const QPointF pf = localToPhysicalPointF(localPt);
        return QPoint(qRound(pf.x()), qRound(pf.y()));
    }

    QRectF physicalToLocalRectF(const QRect& physRect) const noexcept {
        if (physRect.isEmpty())
            return {};
        const QPoint pvTl = m_desktop.physicalGeometry.topLeft();
        return QRectF(qreal(physRect.left() - pvTl.x()) / m_overlayDpr,
                      qreal(physRect.top()  - pvTl.y()) / m_overlayDpr,
                      qreal(physRect.width())           / m_overlayDpr,
                      qreal(physRect.height())          / m_overlayDpr);
    }

    QRect physicalToLocalRect(const QRect& physRect) const noexcept {
        if (physRect.isEmpty())
            return {};
        const QRectF rf = physicalToLocalRectF(physRect);
        const int l = qRound(rf.left());
        const int t = qRound(rf.top());
        const int r = qRound(rf.left() + rf.width());
        const int b = qRound(rf.top()  + rf.height());
        return QRect(l, t, std::max(1, r - l), std::max(1, b - t));
    }

    void setPhysicalSelection(const QRect& physRect) {
        m_physicalSelection = physRect.normalized().intersected(m_desktop.physicalGeometry);
        if (m_physicalSelection.width() < kMinimumSelection
            || m_physicalSelection.height() < kMinimumSelection) {
            m_selection = {};
            return;
        }
        m_selection = physicalToLocalRect(m_physicalSelection).intersected(rect());
    }

    QRect currentSelectionGlobalLogicalRect() const {
        if (m_usePhysicalCanvas)
            return m_desktop.physicalToGlobalLogicalRect(m_physicalSelection);
        return m_selection.translated(m_desktop.geometry.topLeft());
    }

    bool validSelection() const {
        if (m_usePhysicalCanvas) {
            return m_physicalSelection.width() >= kMinimumSelection
                   && m_physicalSelection.height() >= kMinimumSelection
                   && !m_selection.isEmpty();
        }
        return m_selection.width() >= kMinimumSelection
               && m_selection.height() >= kMinimumSelection;
    }

    WindowHit hitSnapshotAtGlobal(const QPoint& globalPt) const {
        for (const WindowHit& w : m_windowSnapshot) {
            if (w.rect.contains(globalPt))
                return w;
        }
        return {};
    }

    WindowHit hitSnapshotAtPhysical(const QPoint& physPt) const {
        for (const WindowHit& w : m_windowSnapshot) {
            const QRect wr = !w.physicalRect.isEmpty()
                ? w.physicalRect
                : m_desktop.globalLogicalToPhysicalRect(w.rect);
            if (wr.contains(physPt)) {
                WindowHit out = w;
                out.physicalRect = wr;
                if (out.unclippedPhysicalRect.isEmpty())
                    out.unclippedPhysicalRect = wr;
                if (out.rect.isEmpty())
                    out.rect = m_desktop.physicalToGlobalLogicalRect(wr);
                if (out.unclippedRect.isEmpty())
                    out.unclippedRect = out.rect;
                if (out.physical.isEmpty())
                    out.physical = wr.size();
                return out;
            }
        }
        return {};
    }

    void normalizeWindowHitForCanvas(WindowHit& hit) const {
        if (m_usePhysicalCanvas) {
            if (hit.physicalRect.isEmpty() && !hit.rect.isEmpty())
                hit.physicalRect = m_desktop.globalLogicalToPhysicalRect(hit.rect);
            if (hit.unclippedPhysicalRect.isEmpty())
                hit.unclippedPhysicalRect = hit.physicalRect;
            if (hit.unclippedRect.isEmpty() && !hit.unclippedPhysicalRect.isEmpty())
                hit.unclippedRect = m_desktop.physicalToGlobalLogicalRect(hit.unclippedPhysicalRect);
            hit.physicalRect = hit.physicalRect.intersected(m_desktop.physicalGeometry);
            if (!hit.physicalRect.isEmpty()) {
                hit.rect = m_desktop.physicalToGlobalLogicalRect(hit.physicalRect);
                hit.physical = hit.physicalRect.size();
            } else {
                hit.rect = {};
            }
        } else {
            if (hit.unclippedRect.isEmpty())
                hit.unclippedRect = hit.rect;
            hit.rect = hit.rect.intersected(m_desktop.geometry);
        }
    }

    void updateAutoHoverTarget() {
        if (!m_cursorInside) {
            m_autoHover = {};
            return;
        }
        if (m_usePhysicalCanvas) {
            const QPoint physPt = localToPhysicalPoint(m_cursorF);
            if (m_preferSubElement) {
                m_autoHover = queryUiElementAtPhysicalPoint(physPt, makeOverlayNativeHandle(this));
            } else {
                m_autoHover = hitSnapshotAtPhysical(physPt);
            }
            normalizeWindowHitForCanvas(m_autoHover);
            return;
        }
        const QPoint globalPt = m_cursor + m_desktop.geometry.topLeft();
        if (m_preferSubElement) {
            m_autoHover = queryUiElementAtGlobalPoint(globalPt);
        } else {
            m_autoHover = hitSnapshotAtGlobal(globalPt);
        }
        if (m_autoHover.unclippedRect.isEmpty())
            m_autoHover.unclippedRect = m_autoHover.rect;
        m_autoHover.rect = m_autoHover.rect.intersected(m_desktop.geometry);
    }

    void resolveMetadataForSelection() {
        if (!m_capturedSourceApp.isEmpty() || !m_capturedWindowTitle.isEmpty())
            return;
        if (m_usePhysicalCanvas) {
            const WindowHit hit = hitSnapshotAtPhysical(m_physicalSelection.center());
            m_capturedSourceApp = hit.sourceApp;
            m_capturedWindowTitle = hit.title;
            return;
        }
        const QPoint globalCenter = m_selection.center() + m_desktop.geometry.topLeft();
        const WindowHit hit = hitSnapshotAtGlobal(globalCenter);
        m_capturedSourceApp = hit.sourceApp;
        m_capturedWindowTitle = hit.title;
    }

    void triggerScrollCapture() {
        if (!validSelection() || m_resolved)
            return;
        commitInlineText();
        resolveMetadataForSelection();
        m_resolved = true;
        emit scrollCaptureRequested(currentSelectionGlobalLogicalRect(),
                                    m_capturedSourceApp,
                                    m_capturedWindowTitle);
        close();
    }

    void acceptSelection(ScreenshotAction action) {
        commitInlineText();
        resolveMetadataForSelection();
        const bool useWindowHandle = hasSnappedTopLevelWindow() && m_windowShadow;
        const bool havePrefetched = useWindowHandle
            && m_prefetchedWindowAttempted
            && m_prefetchedWindowId == m_snappedNativeWindowId;
        acceptAndClose(currentSelectionGlobalLogicalRect(),
                       m_usePhysicalCanvas ? m_physicalSelection : QRect{},
                       action,
                       useWindowHandle ? m_snappedNativeWindowId : 0,
                       useWindowHandle,
                       m_capturedSourceApp, m_capturedWindowTitle,
                       m_annotationDoc, m_recognizedOcrText,
                       useWindowHandle ? m_snappedUnclippedLogicalRect : QRect{},
                       useWindowHandle ? m_snappedUnclippedPhysicalRect : QRect{},
                       havePrefetched ? m_prefetchedWindowCapture : QImage{},
                       havePrefetched);
    }

    void acceptAndClose(QRect logicalRect,
                        QRect physicalRect,
                        ScreenshotAction action,
                        quint64 nativeWindowId,
                        bool includeShadow,
                        const QString& sourceApp,
                        const QString& windowTitle,
                        const VectorAnnotationDoc& annotations = {},
                        const QString& recognizedOcrText = {},
                        const QRect& unclippedLogicalRect = {},
                        const QRect& unclippedPhysicalRect = {},
                        const QImage& prefetchedWindowImage = {},
                        bool prefetchedWindowAttempted = false) {
        if (m_resolved) return;
        m_resolved = true;
        const QRect clippedPhys = m_usePhysicalCanvas
            ? physicalRect.normalized().intersected(m_desktop.physicalGeometry)
            : QRect{};
        const QRect clippedLog = m_usePhysicalCanvas
            ? (!logicalRect.isEmpty()
                   ? logicalRect.normalized()
                   : m_desktop.physicalToGlobalLogicalRect(clippedPhys))
            : logicalRect.normalized().intersected(m_desktop.geometry);
        emit accepted(clippedLog, clippedPhys,
                      action, nativeWindowId, includeShadow, sourceApp, windowTitle,
                      annotations, recognizedOcrText,
                      unclippedLogicalRect.normalized(),
                      m_usePhysicalCanvas ? unclippedPhysicalRect.normalized() : QRect{},
                      prefetchedWindowImage,
                      prefetchedWindowAttempted);
        close();
    }

    void rejectAndClose() {
        if (m_resolved) return;
        m_resolved = true;
        emit rejected();
        close();
    }

    QRectF activeHighlightRectF() const {
        if (m_usePhysicalCanvas) {
            if (m_state == State::Idle && !m_autoHover.physicalRect.isEmpty())
                return physicalToLocalRectF(m_autoHover.physicalRect);
            return physicalToLocalRectF(m_physicalSelection);
        }
        return QRectF(activeHighlightRect());
    }

    QRect activeHighlightRect() const {
        if (m_usePhysicalCanvas) {
            if (m_state == State::Idle && !m_autoHover.physicalRect.isEmpty())
                return physicalToLocalRect(m_autoHover.physicalRect).intersected(rect());
            return m_selection;
        }
        if (m_state == State::Idle && !m_autoHover.rect.isEmpty())
            return m_autoHover.rect.translated(-m_desktop.geometry.topLeft());
        return m_selection;
    }

    void refresh(bool invalidateSelectionContent = false) {
        updateChromeScale();
        const QRect sel = activeHighlightRect();
        const QRegion overlays = overlayRegion();
        QRegion dirty;
        if (overlays != m_lastOverlays) dirty = overlays.united(m_lastOverlays);
        const int hs = handleSize();
        if (invalidateSelectionContent && !sel.isEmpty()) {
            dirty += sel.adjusted(-hs, -hs, hs, hs);
        }
        if (sel != m_lastSel || m_state != m_lastState) {
            const auto outer = [hs](const QRect& r) {
                return r.isEmpty() ? QRegion() : QRegion(r.adjusted(-hs, -hs, hs, hs));
            };
            QRegion ring = outer(sel).united(outer(m_lastSel));
            if (!sel.isEmpty() && !m_lastSel.isEmpty()) {
                const QRect inner = sel.adjusted(hs, hs, -hs, -hs)
                    .intersected(m_lastSel.adjusted(hs, hs, -hs, -hs));
                if (!inner.isEmpty()) ring -= inner;
            }
            dirty += ring;
            dirty += overlays.united(m_lastOverlays);
        }
        if (!dirty.isEmpty()) update(dirty);
        m_lastSel = sel;
        m_lastOverlays = overlays;
        m_lastState = m_state;
    }

    QRegion overlayRegion() const {
        QRegion region;
        const QRect selected = activeHighlightRect();
        if (!selected.isEmpty()) {
            region += chipRect(selected).adjusted(-cs(2), -cs(2), cs(2), cs(2));
            if (hasSnappedTopLevelWindow() && m_windowShadow) {
                QRegion halo(selected.adjusted(-cs(12), -cs(10), cs(12), cs(14)));
                const QRect inner = selected.adjusted(cs(10), cs(10), -cs(10), -cs(10));
                if (!inner.isEmpty())
                    halo -= inner;
                region += halo;
            }
        }
        if (m_state == State::Adjust) region += m_toolbar.adjusted(-cs(2), -cs(2), cs(2), cs(2));
        if (magnifierVisible()) region += magnifierRect().adjusted(-cs(2), -cs(2), cs(2), cs(2));
        region += hintRect().adjusted(-cs(2), -cs(2), cs(2), cs(2));
        return region;
    }

    QRect screenRectAt(const QPoint& local) const {
        if (m_usePhysicalCanvas) {
            const QPoint physPt = localToPhysicalPoint(QPointF(local));
            const ScreenshotFrame* best = nullptr;
            qint64 bestDistSq = std::numeric_limits<qint64>::max();
            for (const ScreenshotFrame& frame : m_desktop.frames) {
                if (frame.physicalGeometry.isEmpty())
                    continue;
                if (frame.physicalGeometry.contains(physPt))
                    return physicalToLocalRect(frame.physicalGeometry).intersected(rect());
                const QRect pg = frame.physicalGeometry;
                const int dx = (physPt.x() < pg.left()) ? (pg.left() - physPt.x())
                             : (physPt.x() > pg.right() ? (physPt.x() - pg.right()) : 0);
                const int dy = (physPt.y() < pg.top())  ? (pg.top() - physPt.y())
                             : (physPt.y() > pg.bottom() ? (physPt.y() - pg.bottom()) : 0);
                const qint64 d2 = qint64(dx) * dx + qint64(dy) * dy;
                if (d2 < bestDistSq) {
                    bestDistSq = d2;
                    best = &frame;
                }
            }
            if (best)
                return physicalToLocalRect(best->physicalGeometry).intersected(rect());
            return rect();
        }
        const QPoint global = local + m_desktop.geometry.topLeft();
        for (const ScreenshotFrame& frame : m_desktop.frames)
            if (frame.geometry.contains(global))
                return frame.geometry.translated(-m_desktop.geometry.topLeft());
        return rect();
    }

    qreal dprFor(const QRect& local) const {
        if (m_usePhysicalCanvas)
            return m_overlayDpr;
        const QRect global = local.translated(m_desktop.geometry.topLeft());
        qreal dpr = 1.0;
        for (const ScreenshotFrame& frame : m_desktop.frames)
            if (!frame.image.isNull() && frame.geometry.intersects(global))
                dpr = std::max(dpr, saneDpr(frame));
        return dpr;
    }

    QString sizeText(const QRect& selected) const {
        if (m_usePhysicalCanvas && !m_physicalSelection.isEmpty()) {
            return QStringLiteral("%1 × %2")
                .arg(m_physicalSelection.width())
                .arg(m_physicalSelection.height());
        }
        const qreal dpr = dprFor(selected);
        return QStringLiteral("%1 × %2").arg(qRound(selected.width() * dpr))
                                         .arg(qRound(selected.height() * dpr));
    }

    QRect chipRect(const QRect& selected) const {
        const bool hasAutoHover = m_usePhysicalCanvas
            ? !m_autoHover.physicalRect.isEmpty()
            : !m_autoHover.rect.isEmpty();
        const bool showWinTitle = isRegionLikeMode() && m_state == State::Idle && hasAutoHover;
        if (showWinTitle) {
            const WindowHit& target = m_autoHover;
            const QFontMetrics title(m_chromeUiBold);
            const QFontMetrics mono(m_chromeMono);
            const int w = cs(24) + title.horizontalAdvance(elidedTitle(target)) + cs(8)
                          + mono.horizontalAdvance(windowSizeText(target));
            return QRect(selected.left() + cs(12), selected.top() + cs(12), w, cs(26));
        }
        const QFontMetrics mono(m_chromeMono);
        const int w = mono.horizontalAdvance(sizeText(selected)) + cs(16);
        const QRect screen = screenRectAt(selected.topLeft());
        int y = selected.top() - cs(30);
        if (y < screen.top() + cs(4)) y = selected.top() + cs(6);
        return QRect(selected.left(), y, w, cs(24));
    }

    static QString windowSizeText(const WindowHit& w) {
        return QStringLiteral("%1 × %2").arg(w.physical.width()).arg(w.physical.height());
    }

    QString elidedTitle(const WindowHit& w) const {
        const QString raw = !w.title.isEmpty() ? w.title : w.sourceApp;
        return QFontMetrics(m_chromeUiBold).elidedText(raw, Qt::ElideRight, cs(420));
    }

    QList<QPoint> handlePoints() const {
        const QRect& s = m_selection;
        const int l = s.left(), t = s.top(), r = s.left() + s.width(), b = s.top() + s.height();
        const int cx = l + s.width() / 2, cy = t + s.height() / 2;
        return {{l, t}, {cx, t}, {r, t}, {l, cy}, {r, cy}, {l, b}, {cx, b}, {r, b}};
    }

    int handleAt(const QPoint& pos) const {
        const QList<QPoint> points = handlePoints();
        for (int i = 0; i < points.size(); ++i)
            if (std::abs(pos.x() - points[i].x()) <= handleTolerance()
                && std::abs(pos.y() - points[i].y()) <= handleTolerance())
                return i;
        return -1;
    }

    QRect resized(const QRect& origin, int handle, const QPoint& pos) const {
        int l = origin.left(), t = origin.top();
        int r = origin.left() + origin.width(), b = origin.top() + origin.height();
        if (handle == 0 || handle == 3 || handle == 5) l = pos.x();
        if (handle == 2 || handle == 4 || handle == 7) r = pos.x();
        if (handle == 0 || handle == 1 || handle == 2) t = pos.y();
        if (handle == 5 || handle == 6 || handle == 7) b = pos.y();
        return normalizedScreenshotRect(QPoint(l, t), QPoint(r, b), rect());
    }

    QRect resizedPhysical(const QRect& physOrigin, int handle, const QPoint& physPos) const {
        int l = physOrigin.left(), t = physOrigin.top();
        int r = physOrigin.left() + physOrigin.width(), b = physOrigin.top() + physOrigin.height();
        if (handle == 0 || handle == 3 || handle == 5) l = physPos.x();
        if (handle == 2 || handle == 4 || handle == 7) r = physPos.x();
        if (handle == 0 || handle == 1 || handle == 2) t = physPos.y();
        if (handle == 5 || handle == 6 || handle == 7) b = physPos.y();
        return normalizedScreenshotRect(QPoint(l, t), QPoint(r, b), m_desktop.physicalGeometry);
    }

    void updateHoverCursor(const QPoint& pos) {
        if (!isRegionLikeMode() || m_state != State::Adjust) {
            setCursor(Qt::CrossCursor);
            return;
        }
        if (m_inlineBar && m_inlineBar->isVisible() && m_inlineBar->geometry().contains(pos)) {
            setCursor(Qt::ArrowCursor);
            return;
        }
        if (m_ocrMode) {
            for (const auto& qr : std::as_const(m_qrItems)) {
                if (qr.pillRect.contains(pos)
                    || qr.logicalPolygon.containsPoint(QPointF(pos), Qt::OddEvenFill)) {
                    setCursor(Qt::PointingHandCursor);
                    return;
                }
            }
            setCursor(m_selection.contains(pos) ? Qt::IBeamCursor : Qt::ArrowCursor);
            return;
        }
        if (m_inlineBar && m_inlineBar->activeTool().has_value()) {
            setCursor(m_selection.contains(pos) ? Qt::CrossCursor : Qt::ArrowCursor);
            return;
        }
        if (!m_annotationDoc.isEmpty()) {
            setCursor(m_selection.contains(pos) ? Qt::PointingHandCursor : Qt::ArrowCursor);
            return;
        }
        switch (handleAt(pos)) {
            case 0: case 7: setCursor(Qt::SizeFDiagCursor); return;
            case 2: case 5: setCursor(Qt::SizeBDiagCursor); return;
            case 1: case 6: setCursor(Qt::SizeVerCursor); return;
            case 3: case 4: setCursor(Qt::SizeHorCursor); return;
            default: break;
        }
        setCursor(m_selection.contains(pos) ? Qt::SizeAllCursor : Qt::CrossCursor);
    }

    void layoutToolbar() {
        if (!m_inlineBar) {
            m_toolbar = {};
            return;
        }
        if (!isRegionLikeMode() || m_state != State::Adjust || !validSelection()) {
            m_inlineBar->hide();
            m_toolbar = {};
            return;
        }
        const QRect screen = screenRectAt(m_selection.center());
        m_inlineBar->placeAroundRect(m_selection, screen);
        m_inlineBar->show();
        m_inlineBar->raise();
        m_toolbar = m_inlineBar->geometry();
    }

    bool needsUnoccludedWindowPixelBase() const {
        if (!hasSnappedTopLevelWindow() || !m_windowShadow)
            return false;
        if (m_ocrMode)
            return true;
        if (m_inlineBar && m_inlineBar->activeTool().has_value()) {
            const auto tool = *m_inlineBar->activeTool();
            if (tool == VectorAnnotationType::Mosaic || tool == VectorAnnotationType::GaussianBlur)
                return true;
        }
        for (int id : m_annotationDoc.idsByZ()) {
            if (const auto* it = m_annotationDoc.item(id)) {
                if (it->type == VectorAnnotationType::Mosaic
                    || it->type == VectorAnnotationType::GaussianBlur) {
                    return true;
                }
            }
        }
        return false;
    }

    QImage cropPrefetchedSnappedWindowToSelection() {
        if (!hasSnappedTopLevelWindow() || !m_windowShadow)
            return {};
        if (!m_prefetchedWindowAttempted || m_prefetchedWindowId != m_snappedNativeWindowId) {
            m_prefetchedWindowAttempted = true;
            m_prefetchedWindowId = m_snappedNativeWindowId;
            m_prefetchedWindowCapture = {};
            if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
                const janus::spi::PixelBuffer buf = backend->captureWindow(
                    m_snappedNativeWindowId, /*includeShadow=*/true, m_windowRoundedCorners);
                if (!buf.empty())
                    m_prefetchedWindowCapture = imageFromPixelBuffer(buf);
            }
        }
        if (m_prefetchedWindowCapture.isNull())
            return {};

        qreal targetDpr = 1.0;
        QSize unclippedPxSize;
        QPoint clipOffsetPx;
        QSize selPxSize;
        if (m_usePhysicalCanvas) {
            const QRect unclippedPhys = !m_snappedUnclippedPhysicalRect.isEmpty()
                ? m_snappedUnclippedPhysicalRect
                : m_physicalSelection;
            unclippedPxSize = unclippedPhys.size();
            clipOffsetPx = QPoint(std::max(0, m_physicalSelection.left() - unclippedPhys.left()),
                                  std::max(0, m_physicalSelection.top() - unclippedPhys.top()));
            selPxSize = m_physicalSelection.size();
            qint64 bestArea = 0;
            for (const ScreenshotFrame& frame : m_desktop.frames) {
                if (frame.image.isNull() || frame.physicalGeometry.isEmpty())
                    continue;
                const QRect inter = frame.physicalGeometry.intersected(m_physicalSelection);
                const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
                if (area > bestArea) {
                    bestArea = area;
                    targetDpr = saneDpr(frame);
                }
            }
        } else {
            const QRect curLog = currentSelectionGlobalLogicalRect();
            const QRect unclippedLog = !m_snappedUnclippedLogicalRect.isEmpty()
                ? m_snappedUnclippedLogicalRect
                : curLog;
            for (const ScreenshotFrame& frame : m_desktop.frames) {
                if (!frame.image.isNull() && frame.geometry.intersects(curLog))
                    targetDpr = std::max(targetDpr, saneDpr(frame));
            }
            unclippedPxSize = QSize(qRound(unclippedLog.width() * targetDpr),
                                    qRound(unclippedLog.height() * targetDpr));
            clipOffsetPx = QPoint(
                std::max(0, qRound((curLog.left() - unclippedLog.left()) * targetDpr)),
                std::max(0, qRound((curLog.top() - unclippedLog.top()) * targetDpr)));
            selPxSize = QSize(qRound(curLog.width() * targetDpr),
                              qRound(curLog.height() * targetDpr));
        }

        int padX = 0;
        int padY = 0;
        if (unclippedPxSize.width() > 0 && unclippedPxSize.height() > 0
            && m_prefetchedWindowCapture.width() > unclippedPxSize.width()
            && m_prefetchedWindowCapture.height() > unclippedPxSize.height()) {
            padX = (m_prefetchedWindowCapture.width() - unclippedPxSize.width()) / 2;
            padY = (m_prefetchedWindowCapture.height() - unclippedPxSize.height()) / 2;
        }
        const QRect subRect = QRect(QPoint(padX + clipOffsetPx.x(), padY + clipOffsetPx.y()),
                                    selPxSize)
                                  .intersected(m_prefetchedWindowCapture.rect());
        if (subRect.isEmpty())
            return {};
        QImage sub = m_prefetchedWindowCapture.copy(subRect);
        if (!sub.isNull()) {
            if (sub.format() != QImage::Format_RGBA8888)
                sub = sub.convertToFormat(QImage::Format_RGBA8888);
            sub.setDevicePixelRatio(targetDpr);
        }
        return sub;
    }

    void ensureCroppedBase() {
        if (!validSelection()) {
            m_croppedBase = {};
            m_croppedBaseSelection = {};
            m_croppedBasePhysicalSelection = {};
            m_croppedBaseFromWindowHandle = false;
            return;
        }
        const bool wantUnoccluded = needsUnoccludedWindowPixelBase();
        if (m_usePhysicalCanvas) {
            if (!m_croppedBase.isNull()
                && m_croppedBasePhysicalSelection == m_physicalSelection
                && (!wantUnoccluded || m_croppedBaseFromWindowHandle)) {
                return;
            }
            if (wantUnoccluded) {
                QImage winSub = cropPrefetchedSnappedWindowToSelection();
                if (!winSub.isNull()) {
                    m_croppedBase = std::move(winSub);
                    m_croppedBaseSelection = m_selection;
                    m_croppedBasePhysicalSelection = m_physicalSelection;
                    m_croppedBaseFromWindowHandle = true;
                    return;
                }
            }
            m_croppedBase = m_desktop.cropPhysical(m_physicalSelection);
            m_croppedBaseSelection = m_selection;
            m_croppedBasePhysicalSelection = m_physicalSelection;
            m_croppedBaseFromWindowHandle = false;
            return;
        }
        if (!m_croppedBase.isNull()
            && m_croppedBaseSelection == m_selection
            && (!wantUnoccluded || m_croppedBaseFromWindowHandle)) {
            return;
        }
        if (wantUnoccluded) {
            QImage winSub = cropPrefetchedSnappedWindowToSelection();
            if (!winSub.isNull()) {
                m_croppedBase = std::move(winSub);
                m_croppedBaseSelection = m_selection;
                m_croppedBaseFromWindowHandle = true;
                return;
            }
        }
        m_croppedBase = m_desktop.crop(m_selection.translated(m_desktop.geometry.topLeft()));
        m_croppedBaseSelection = m_selection;
        m_croppedBaseFromWindowHandle = false;
    }

    QPoint selectionToImagePos(const QPointF& localPos) {
        ensureCroppedBase();
        if (m_croppedBase.isNull())
            return {};
        qreal rx = 0.0;
        qreal ry = 0.0;
        if (m_usePhysicalCanvas) {
            if (m_physicalSelection.width() <= 0 || m_physicalSelection.height() <= 0)
                return {};
            const QPointF physPt = localToPhysicalPointF(localPos);
            rx = (physPt.x() - qreal(m_physicalSelection.left()))
               / qreal(m_physicalSelection.width());
            ry = (physPt.y() - qreal(m_physicalSelection.top()))
               / qreal(m_physicalSelection.height());
        } else {
            if (m_selection.width() <= 0 || m_selection.height() <= 0)
                return {};
            rx = (localPos.x() - qreal(m_selection.left())) / qreal(m_selection.width());
            ry = (localPos.y() - qreal(m_selection.top()))  / qreal(m_selection.height());
        }
        const int ix = std::clamp(static_cast<int>(std::lround(rx * (m_croppedBase.width() - 1))),
                                  0, std::max(0, m_croppedBase.width() - 1));
        const int iy = std::clamp(static_cast<int>(std::lround(ry * (m_croppedBase.height() - 1))),
                                  0, std::max(0, m_croppedBase.height() - 1));
        return QPoint(ix, iy);
    }

    VectorAnnotationItem buildInlineItem(const QVector<QPoint>& pts) const {
        VectorAnnotationItem it;
        const VectorAnnotationType t = (m_inlineBar && m_inlineBar->activeTool().has_value())
            ? *m_inlineBar->activeTool()
            : VectorAnnotationType::Rect;
        const VectorToolStyle st = m_inlineBar
            ? m_inlineBar->currentStyle()
            : VectorToolStyle::defaultForTool(t);

        it.type          = t;
        it.points        = pts;
        it.color         = st.color;
        it.lineWidth     = st.lineWidth;
        it.opacity       = st.opacity;
        it.fillMode      = st.fillMode;
        it.arrowCap      = st.arrowCap;
        it.fontPointSize = st.fontPointSize;
        it.textBackplate = st.textBackplate;
        it.blurStrength  = st.blurStrength;
        it.blurMode      = (t == VectorAnnotationType::Mosaic)
            ? VectorBlurMode::Mosaic
            : VectorBlurMode::Gaussian;
        it.smooth          = true;
        it.highlightStroke = (t == VectorAnnotationType::Highlight);
        return it;
    }

    void beginInlineText(const QPoint& imagePos,
                         int editItemId = -1,
                         const QString& initialText = {}) {
        commitInlineText();
        m_pendingTextImgPos = imagePos;
        m_editingTextItemId = editItemId;
        if (!m_inlineTextEdit) {
            m_inlineTextEdit = new QLineEdit(this);
            m_inlineTextEdit->setObjectName(QStringLiteral("overlayInlineTextEdit"));
            m_inlineTextEdit->installEventFilter(this);
            connect(m_inlineTextEdit, &QLineEdit::returnPressed, this, [this] {
                commitInlineText();
                setFocus(Qt::OtherFocusReason);
                refresh(true);
            });
        }

        VectorToolStyle st = m_inlineBar
            ? m_inlineBar->currentStyle()
            : VectorToolStyle::defaultForTool(VectorAnnotationType::Text);
        if (const auto* existing = m_annotationDoc.item(editItemId)) {
            st.color = existing->color;
            st.fontPointSize = existing->fontPointSize;
        }
        const int lx = m_selection.left()
                     + qRound(double(imagePos.x()) / std::max(1, m_croppedBase.width()) * m_selection.width());
        const int ly = m_selection.top()
                     + qRound(double(imagePos.y()) / std::max(1, m_croppedBase.height()) * m_selection.height());
        const qreal cropDpr = (!m_croppedBase.isNull()
                               && std::isfinite(m_croppedBase.devicePixelRatio())
                               && m_croppedBase.devicePixelRatio() > 0.0)
            ? m_croppedBase.devicePixelRatio()
            : 1.0;
        const int fontPx = std::clamp(qRound(st.fontPointSize / cropDpr), 12, 42);
        const int boxH = std::max(28, fontPx + 10);
        m_inlineTextEdit->setStyleSheet(QStringLiteral(
            "QLineEdit { background:rgba(18,22,30,228); color:%1; border:1px solid %1;"
            " border-radius:4px; padding:2px 6px; font-size:%2px; }")
            .arg(st.color.name())
            .arg(fontPx));
        const int boxW = std::clamp(m_selection.right() - lx - 4, 96, 280);
        m_inlineTextEdit->setGeometry(
            std::max(m_selection.left(), std::min(lx, m_selection.right() - boxW)),
            std::clamp(ly - boxH / 2, m_selection.top(), std::max(m_selection.top(), m_selection.bottom() - boxH)),
            boxW, boxH);
        m_inlineTextEdit->setText(initialText);
        if (!initialText.isEmpty())
            m_inlineTextEdit->selectAll();
        m_inlineTextEdit->show();
        m_inlineTextEdit->raise();
        m_inlineTextEdit->setFocus();
    }

    void commitInlineText() {
        if (!m_inlineTextEdit || !m_inlineTextEdit->isVisible())
            return;
        const int editingId = std::exchange(m_editingTextItemId, -1);
        const QString text = m_inlineTextEdit->text().trimmed();
        m_inlineTextEdit->hide();
        if (editingId >= 0) {
            if (const auto* cur = m_annotationDoc.item(editingId)) {
                if (text.isEmpty()) {
                    m_annotationDoc.removeItem(editingId);
                    if (m_selectedAnnotationId == editingId)
                        m_selectedAnnotationId = -1;
                } else {
                    VectorAnnotationItem next = *cur;
                    next.text = text;
                    m_annotationDoc.updateItem(editingId, next);
                    m_selectedAnnotationId = editingId;
                }
                if (m_inlineBar)
                    m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            }
            return;
        }
        if (text.isEmpty())
            return;

        VectorAnnotationItem it = buildInlineItem({m_pendingTextImgPos});
        it.type = VectorAnnotationType::Text;
        it.text = text;
        m_selectedAnnotationId = m_annotationDoc.addItem(it);
        if (m_inlineBar)
            m_inlineBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
    }

    void cancelAndJoinOcrTask() {
        if (m_ocrCancel)
            m_ocrCancel->store(true, std::memory_order_release);
        if (m_ocrFuture.isValid())
            m_ocrFuture.waitForFinished();
        m_ocrCancel.reset();
    }

    void clearOcrRecognitionState() {
        ++m_ocrTaskGen;
        if (m_ocrCancel)
            m_ocrCancel->store(true, std::memory_order_release);
        m_ocrMode  = false;
        m_ocrBusy  = false;
        m_ocrLines.clear();
        m_qrItems.clear();
        m_ocrBoxRect = {};
        m_ocrToast.clear();
        m_recognizedOcrText.clear();
        if (m_inlineBar)
            m_inlineBar->setRecognizeOcrChecked(false);
    }

    void setOcrRecognitionMode(bool enabled) {
        if (!enabled) {
            clearOcrRecognitionState();
            refresh(true);
            return;
        }
        if (!validSelection())
            return;

        commitInlineText();
        if (m_inlineBar) {
            m_inlineBar->setActiveTool(std::nullopt);
            m_inlineBar->setRecognizeOcrChecked(true);
        }
        m_ocrMode = true;
        m_ocrLines.clear();
        m_qrItems.clear();
        m_ocrBoxRect = {};

        ensureCroppedBase();
        const QImage targetImage = m_annotationDoc.hasVisibleItems()
            ? m_annotationDoc.flatten(m_croppedBase)
            : m_croppedBase;
        if (targetImage.isNull()) {
            m_ocrBusy = false;
            m_ocrToast = qtTrId("选区画面为空");
            refresh(true);
            return;
        }

        auto* ocrSvc = m_services ? m_services->get<janus::plugin::IOcrService>() : nullptr;
        auto* qrSvc  = m_services ? m_services->get<janus::plugin::IQrCodeService>() : nullptr;
        if (!ocrSvc && !qrSvc) {
            m_ocrBusy = false;
            m_ocrToast = qtTrId("未找到可用的离线识别服务");
            refresh(true);
            return;
        }

        cancelAndJoinOcrTask();
        m_ocrBusy = true;
        m_ocrToast = qtTrId("正在识别文字与二维码…");
        refresh(true);

        const quint64 gen = ++m_ocrTaskGen;
        auto cancelFlag = std::make_shared<std::atomic_bool>(false);
        m_ocrCancel = cancelFlag;
        QPointer<ScreenshotOverlay> guard(this);
        m_ocrFuture = QtConcurrent::run([guard, gen, targetImage, ocrSvc, qrSvc, cancelFlag] {
            janus::base::HeavyWorkPermit permit;
            if (cancelFlag->load(std::memory_order_acquire))
                return;
            janus::plugin::OcrServiceResult ocrRes;
            janus::plugin::QrDecodeServiceResult qrRes;
            if (ocrSvc && !cancelFlag->load(std::memory_order_acquire))
                ocrRes = ocrSvc->recognize(targetImage, {}, cancelFlag.get());
            if (qrSvc && !cancelFlag->load(std::memory_order_acquire))
                qrRes = qrSvc->decode(targetImage, cancelFlag.get());

            if (!guard || cancelFlag->load(std::memory_order_acquire))
                return;
            QMetaObject::invokeMethod(
                guard.data(),
                [guard, gen, imgSize = targetImage.size(),
                 ocrRes = std::move(ocrRes), qrRes = std::move(qrRes)]() {
                    if (!guard || !guard->m_ocrMode || guard->m_ocrTaskGen != gen)
                        return;
                    guard->applyOcrRecognitionOutcome(imgSize, ocrRes, qrRes);
                },
                Qt::QueuedConnection);
        });
    }

    void applyOcrRecognitionOutcome(const QSize& imgSize,
                                    const janus::plugin::OcrServiceResult& ocrRes,
                                    const janus::plugin::QrDecodeServiceResult& qrRes) {
        m_ocrBusy = false;
        m_ocrLines.clear();
        m_qrItems.clear();

        const double sx = double(m_selection.width()) / std::max(1, imgSize.width());
        const double sy = double(m_selection.height()) / std::max(1, imgSize.height());

        QStringList combinedSegments;
        if (ocrRes.ok()) {
            for (const auto& line : ocrRes.lines) {
                const QString trimmed = line.text.trimmed();
                if (trimmed.isEmpty())
                    continue;
                combinedSegments.push_back(trimmed);
                QRectF b = line.bounds;
                if (b.isNull())
                    b = QRectF(0, 0, imgSize.width(), 24);
                const QRect logRect(
                    m_selection.left() + qRound(b.left() * sx),
                    m_selection.top() + qRound(b.top() * sy),
                    std::max(8, qRound(b.width() * sx)),
                    std::max(12, qRound(b.height() * sy)));
                m_ocrLines.push_back({trimmed, logRect.intersected(m_selection), false});
            }
            if (m_ocrLines.isEmpty() && !ocrRes.text.trimmed().isEmpty()) {
                const QString t = ocrRes.text.trimmed();
                combinedSegments.push_back(t);
                m_ocrLines.push_back({t, m_selection.adjusted(4, 4, -4, -4), false});
            }
        }

        if (qrRes.ok()) {
            const QFontMetrics fm(m_chromeUi);
            for (const auto& code : qrRes.codes) {
                const QString t = code.text.trimmed();
                if (t.isEmpty())
                    continue;
                if (!combinedSegments.contains(t))
                    combinedSegments.push_back(t);

                QPolygonF poly;
                for (const QPointF& pt : code.corners) {
                    poly.push_back(QPointF(m_selection.left() + pt.x() * sx,
                                           m_selection.top() + pt.y() * sy));
                }
                const QRect polyBounds = poly.isEmpty()
                    ? QRect(m_selection.center() - QPoint(24, 24), QSize(48, 48))
                    : poly.boundingRect().toAlignedRect();
                const QString label = qtTrId("二维码：%1 [复制]")
                                          .arg(fm.elidedText(t, Qt::ElideMiddle, cs(150)));
                const int pillW = std::min(m_selection.width() - cs(8), fm.horizontalAdvance(label) + cs(18));
                const int pillX = std::clamp(polyBounds.center().x() - pillW / 2,
                                             m_selection.left() + cs(4),
                                             std::max(m_selection.left() + cs(4), m_selection.right() - pillW - cs(3)));
                int pillY = polyBounds.bottom() + cs(4);
                if (pillY + cs(22) > m_selection.bottom() - cs(2))
                    pillY = std::max(m_selection.top() + cs(4), polyBounds.top() - cs(26));
                m_qrItems.push_back({t, std::move(poly), QRect(pillX, pillY, std::max(cs(48), pillW), cs(22))});
            }
        }

        m_recognizedOcrText = combinedSegments.join(QLatin1Char('\n')).trimmed();
        if (m_ocrLines.isEmpty() && m_qrItems.isEmpty()) {
            m_ocrToast = !ocrRes.error.isEmpty()
                ? ocrRes.error
                : qtTrId("未识别到文字或二维码");
        } else {
            m_ocrToast = qtTrId("框选文字或点击二维码即可复制 (Ctrl+A 全选复制)");
        }
        refresh(true);
    }

    void updateOcrSelectionForRect(const QRect& box) {
        for (auto& ln : m_ocrLines)
            ln.selected = !box.isEmpty() && ln.logicalRect.intersects(box);
    }

    void copySelectedOcrLinesToClipboard() {
        QVector<const OcrOverlayLine*> picked;
        for (const auto& ln : std::as_const(m_ocrLines)) {
            if (ln.selected)
                picked.push_back(&ln);
        }
        if (picked.isEmpty())
            return;
        std::sort(picked.begin(), picked.end(),
                  [](const OcrOverlayLine* a, const OcrOverlayLine* b) {
                      if (std::abs(a->logicalRect.top() - b->logicalRect.top()) > 8)
                          return a->logicalRect.top() < b->logicalRect.top();
                      return a->logicalRect.left() < b->logicalRect.left();
                  });
        QStringList texts;
        texts.reserve(picked.size());
        for (const auto* p : picked)
            texts.push_back(p->text);
        const QString joined = texts.join(QLatin1Char('\n'));
        if (QGuiApplication::clipboard())
            QGuiApplication::clipboard()->setText(joined);
        m_ocrToast = qtTrId("已复制 %1 行文字").arg(picked.size());
    }

    void selectAllAndCopyOcr() {
        for (auto& ln : m_ocrLines)
            ln.selected = true;
        if (!m_recognizedOcrText.isEmpty()) {
            if (QGuiApplication::clipboard())
                QGuiApplication::clipboard()->setText(m_recognizedOcrText);
            m_ocrToast = qtTrId("已复制全部识别内容");
        }
        refresh(true);
    }

    void copySelectedOrAllOcr() {
        bool anySel = false;
        for (const auto& ln : std::as_const(m_ocrLines)) {
            if (ln.selected) {
                anySel = true;
                break;
            }
        }
        if (anySel)
            copySelectedOcrLinesToClipboard();
        else
            selectAllAndCopyOcr();
        refresh(true);
    }

    void paintOcrQrOverlay(QPainter& p, const QRect& selected) const {
        p.save();
        p.setClipRect(selected);
        p.setRenderHint(QPainter::Antialiasing, true);

        for (const auto& ln : m_ocrLines) {
            if (ln.logicalRect.isEmpty())
                continue;
            const QColor fill = ln.selected
                ? QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 92)
                : QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 34);
            const QColor border = ln.selected
                ? m_accent
                : QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 145);
            p.setPen(QPen(border, ln.selected ? 1.6 : 1.0));
            p.setBrush(fill);
            p.drawRoundedRect(QRectF(ln.logicalRect), 3.0, 3.0);
        }

        if (!m_ocrBoxRect.isEmpty()) {
            p.setPen(QPen(m_accent, 1.2, Qt::DashLine));
            p.setBrush(QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 26));
            p.drawRect(QRectF(m_ocrBoxRect));
        }

        const QFontMetrics fm(m_chromeUi);
        for (const auto& qr : m_qrItems) {
            if (!qr.logicalPolygon.isEmpty()) {
                p.setPen(QPen(QColor(0x36, 0xB3, 0x7E), 2.2));
                p.setBrush(QColor(0x36, 0xB3, 0x7E, 44));
                p.drawPolygon(qr.logicalPolygon);
            }
            if (!qr.pillRect.isEmpty()) {
                p.setPen(QPen(QColor(0x36, 0xB3, 0x7E), 1.0));
                p.setBrush(QColor(16, 20, 26, 236));
                p.drawRoundedRect(QRectF(qr.pillRect), cs(6), cs(6));
                p.setFont(m_chromeUi);
                p.setPen(QColor(0xE8, 0xF8, 0xF0));
                const QString label = qtTrId("二维码：%1 [复制]")
                                          .arg(fm.elidedText(qr.text, Qt::ElideMiddle, cs(150)));
                p.drawText(qr.pillRect.adjusted(cs(6), 0, -cs(6), 0), Qt::AlignCenter, label);
            }
        }

        if (!m_ocrToast.isEmpty()) {
            const int tw = std::min(selected.width() - cs(12), fm.horizontalAdvance(m_ocrToast) + cs(22));
            if (tw > cs(24) && selected.height() > cs(28)) {
                const QRect banner(selected.left() + cs(6), selected.top() + cs(6), tw, cs(24));
                p.setPen(QPen(QColor(m_accent.red(), m_accent.green(), m_accent.blue(), 140), 1.0));
                p.setBrush(QColor(18, 20, 25, 232));
                p.drawRoundedRect(QRectF(banner), cs(6), cs(6));
                p.setFont(m_chromeUi);
                p.setPen(QColor(0xF2, 0xF2, 0xF4));
                p.drawText(banner.adjusted(cs(8), 0, -cs(8), 0), Qt::AlignVCenter | Qt::AlignLeft, m_ocrToast);
            }
        }
        p.restore();
    }

    void resetInlineAnnotations() {
        commitInlineText();
        clearOcrRecognitionState();
        m_editingTextItemId = -1;
        m_annotationDoc = VectorAnnotationDoc{};
        m_selectedAnnotationId = -1;
        m_annPathImg.clear();
        m_croppedBase = {};
        m_croppedBaseSelection = {};
        m_croppedBasePhysicalSelection = {};
        if (m_inlineBar) {
            m_inlineBar->setActiveTool(std::nullopt);
            m_inlineBar->setUndoRedoEnabled(false, false);
            m_inlineBar->syncStyleFromSelectedItem(nullptr);
        }
    }

    bool magnifierVisible() const {
        return isRegionLikeMode() && m_state != State::Adjust && m_cursorInside
               && !m_magnified.isNull();
    }

    QRect magnifierRect() const {
        const QRect screen = screenRectAt(m_cursor);
        const QSize size(magWidth(), magHeight() + magFoot());
        int x = m_cursor.x() + cs(20);
        int y = m_cursor.y() + cs(20);
        if (x + size.width() > screen.right()) x = m_cursor.x() - cs(20) - size.width();
        if (y + size.height() > screen.bottom()) y = m_cursor.y() - cs(20) - size.height();
        return QRect(QPoint(x, y), size);
    }

    // ---- chrome scale ---------------------------------------------------------------
    // Chrome (toolbar, magnifier, hint bar, size/window chips, handles, OCR pills) is laid out in
    // the overlay's logical space, i.e. in the DPI of ONE monitor. On a mixed-DPI desktop it must
    // scale by monitorDpr / overlayDpr to keep its apparent size on whichever monitor the
    // selection — or, before there is one, the cursor — is on. The scale and the fonts/pixmaps
    // derived from it are cached and recomputed only when that monitor changes; paint and mouse
    // paths only read them.
    int cs(int px) const noexcept { return std::max(1, qRound(px * m_chromeScale)); }
    int handleSize() const noexcept { return cs(kHandle); }
    int handleTolerance() const noexcept { return std::max(3, handleSize() - 2); }
    int magWidth() const noexcept { return cs(kMagW); }
    int magHeight() const noexcept { return cs(kMagH); }
    int magFoot() const noexcept { return cs(kMagFoot); }

    void updateChromeScale() {
        const bool hasSelection = (m_state == State::Adjust || m_state == State::Dragging)
                                  && (m_usePhysicalCanvas ? !m_physicalSelection.isEmpty() : !m_selection.isEmpty());
        QRect anchorPhys;
        QRect anchorLog;
        if (hasSelection) {
            anchorPhys = m_usePhysicalCanvas
                ? m_physicalSelection
                : m_desktop.globalLogicalToPhysicalRect(m_selection.translated(m_desktop.geometry.topLeft()));
            anchorLog = m_usePhysicalCanvas
                ? m_desktop.physicalToGlobalLogicalRect(m_physicalSelection)
                : m_selection.translated(m_desktop.geometry.topLeft());
        } else {
            const QRect cursorLog(QPoint(m_cursor + m_desktop.geometry.topLeft()), QSize(1, 1));
            anchorLog = cursorLog;
            anchorPhys = m_usePhysicalCanvas
                ? QRect(localToPhysicalPoint(m_cursorF), QSize(1, 1))
                : m_desktop.globalLogicalToPhysicalRect(cursorLog);
        }
        int index = -1;
        qint64 best = 0;
        for (int i = 0; i < m_desktop.frames.size(); ++i) {
            const ScreenshotFrame& frame = m_desktop.frames.at(i);
            if (frame.image.isNull())
                continue;
            const QRect inter = (m_usePhysicalCanvas ? frame.physicalGeometry : frame.geometry)
                                    .intersected(m_usePhysicalCanvas ? anchorPhys : anchorLog);
            const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
            if (area > best) {
                best = area;
                index = i;
            }
        }
        if (index < 0)
            return;
        const qreal scale = saneDpr(m_desktop.frames.at(index)) / std::max<qreal>(1.0, m_overlayDpr);
        if (index == m_chromeFrameIndex && qFuzzyCompare(scale, m_chromeScale))
            return;
        m_chromeFrameIndex = index;
        m_chromeScale = scale;
        m_chromeMono = plugin::monoFont(m_mono, cs(12));
        m_chromeMonoSmall = plugin::monoFont(m_mono, cs(10));
        m_chromeUi = m_ui;
        m_chromeUi.setPixelSize(cs(12));
        m_chromeUiBold = m_chromeUi;
        m_chromeUiBold.setWeight(QFont::DemiBold);
        m_chromeHintIcon = IconRepository::pixmap(QStringLiteral("screenshot"), m_accent, cs(16), m_overlayDpr);
        if (m_inlineBar) {
            m_inlineBar->setUiScale(scale);
            if (m_state == State::Adjust)
                layoutToolbar();
        }
    }

    QString formattedMagnifierColor() const {
        if (m_magColorMode == 1) {
            return QStringLiteral("%1,%2,%3")
                .arg(m_magColor.red())
                .arg(m_magColor.green())
                .arg(m_magColor.blue());
        }
        if (m_magColorMode == 2) {
            auto srgbToLin = [](double c) noexcept {
                return (c <= 0.04045) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
            };
            const double r = srgbToLin(m_magColor.redF());
            const double g = srgbToLin(m_magColor.greenF());
            const double b = srgbToLin(m_magColor.blueF());
            const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
            const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
            const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
            const double okL = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s;
            const double okA = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s;
            const double okB = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s;
            const double C = std::hypot(okA, okB);
            double H = std::atan2(okB, okA) * (180.0 / M_PI);
            if (H < 0.0)
                H += 360.0;
            if (C < 1e-4)
                H = 0.0;
            return QStringLiteral("oklch(%1% %2 %3)")
                .arg(qRound(std::clamp(okL * 100.0, 0.0, 100.0)))
                .arg(QString::number(C, 'f', 2))
                .arg(qRound(H));
        }
        return m_magColor.name(QColor::HexRgb).toUpper();
    }

    void sampleMagnifier() {
        m_magnified = {};
        if (m_usePhysicalCanvas) {
            const QRect pv = m_desktop.physicalGeometry;
            const QPoint desktopPhys(
                pv.left() + int(std::floor(m_cursorF.x() * m_overlayDpr)),
                pv.top()  + int(std::floor(m_cursorF.y() * m_overlayDpr)));
            for (const ScreenshotFrame& frame : m_desktop.frames) {
                if (frame.image.isNull() || !frame.physicalGeometry.contains(desktopPhys))
                    continue;
                QPoint phys = desktopPhys - frame.physicalGeometry.topLeft();
                if (frame.image.size() != frame.physicalGeometry.size()
                    && frame.physicalGeometry.width() > 0
                    && frame.physicalGeometry.height() > 0) {
                    phys.setX(int(std::floor(qreal(phys.x()) * frame.image.width()
                                             / frame.physicalGeometry.width())));
                    phys.setY(int(std::floor(qreal(phys.y()) * frame.image.height()
                                             / frame.physicalGeometry.height())));
                }
                const QRect source(phys.x() - 8, phys.y() - 6, 17, 12);
                QImage sample(source.size(), QImage::Format_RGB32);
                sample.fill(Qt::black);
                const QRect clipped = source.intersected(frame.image.rect());
                if (!clipped.isEmpty()) {
                    QPainter p(&sample);
                    p.drawImage(clipped.topLeft() - source.topLeft(), frame.image, clipped);
                }
                m_magnified = sample;
                m_magPhys = desktopPhys;
                m_magColor = frame.image.rect().contains(phys)
                    ? frame.image.pixelColor(phys)
                    : QColor(Qt::black);
                return;
            }
            return;
        }
        const QPoint global = m_cursor + m_desktop.geometry.topLeft();
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (frame.image.isNull() || !frame.geometry.contains(global)) continue;
            const qreal dpr = saneDpr(frame);
            const QPoint phys(int(std::floor((global.x() - frame.geometry.left()) * dpr)),
                              int(std::floor((global.y() - frame.geometry.top()) * dpr)));
            const QRect source(phys.x() - 8, phys.y() - 6, 17, 12);
            QImage sample(source.size(), QImage::Format_RGB32);
            sample.fill(Qt::black);
            const QRect clipped = source.intersected(frame.image.rect());
            if (!clipped.isEmpty()) {
                QPainter p(&sample);
                p.drawImage(clipped.topLeft() - source.topLeft(), frame.image, clipped);
            }
            m_magnified = sample;
            m_magPhys = phys;
            m_magColor = frame.image.rect().contains(phys) ? frame.image.pixelColor(phys) : QColor(Qt::black);
            return;
        }
    }

    QList<HintPart> hintParts() const {
        if (m_state == State::Adjust) {
            if (hasSnappedTopLevelWindow()) {
                return {{{}, qtTrId("拖动手柄或方向键微调")},
                        {QStringLiteral("S"), m_windowShadow ? qtTrId("圆角阴影:开") : qtTrId("圆角阴影:关")},
                        {QStringLiteral("Enter"), qtTrId("完成")},
                        {QStringLiteral("Ctrl+C"), qtTrId("复制")},
                        {QStringLiteral("Esc"), qtTrId("取消")}};
            }
            return {{{}, qtTrId("拖动手柄或方向键微调")},
                    {QStringLiteral("Enter"), qtTrId("完成")},
                    {QStringLiteral("Ctrl+C"), qtTrId("复制")},
                    {QStringLiteral("Esc"), qtTrId("取消")}};
        }
        if (!m_autoHover.isSubElement && m_autoHover.nativeWindowId != 0) {
            return {{{}, qtTrId("拖动框选或单击吸附窗口")},
                    {QStringLiteral("S"), m_windowShadow ? qtTrId("圆角阴影:开") : qtTrId("圆角阴影:关")},
                    {qtTrId("滚轮"), qtTrId("控件/窗口")},
                    {QStringLiteral("C"), qtTrId("复制色值")},
                    {QStringLiteral("Esc"), qtTrId("取消")}};
        }
        return {{{}, qtTrId("拖动框选或单击吸附窗口")},
                {QStringLiteral("C"), qtTrId("复制色值")},
                {QStringLiteral("Shift"), qtTrId("HEX/RGB")},
                {QStringLiteral("Esc"), qtTrId("取消")}};
    }

    QRect hintRect() const {
        const QFontMetrics ui(m_chromeUi);
        const QFontMetrics mono(m_chromeMonoSmall);
        int w = cs(16 + 16);
        for (const HintPart& part : hintParts()) {
            w += cs(12) + ui.horizontalAdvance(part.text);
            if (!part.key.isEmpty()) w += mono.horizontalAdvance(part.key) + cs(10 + 6);
        }
        w += cs(16);
        const QRect screen = screenRectAt(m_cursorInside ? m_cursor : QPoint(width() / 2, height() / 2));
        return QRect(screen.left() + (screen.width() - w) / 2, screen.bottom() - cs(60) - cs(34), w, cs(34));
    }

    void paintChipBackground(QPainter& p, const QRect& r, qreal radius, int alpha) const {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, alpha));
        p.drawRoundedRect(r, radius, radius);
    }

    void paintSizeChip(QPainter& p, const QRect& selected) const {
        const QRect r = chipRect(selected);
        paintChipBackground(p, r, cs(6), 224);
        p.setFont(m_chromeMono);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(r, Qt::AlignCenter, sizeText(selected));
    }

    void paintWindowChip(QPainter& p, const QRect& selected, const WindowHit& w) const {
        if (w.title.isEmpty() && w.sourceApp.isEmpty() && w.physical.isEmpty()) return;
        const QRect r = chipRect(selected);
        paintChipBackground(p, r, cs(6), 230);
        p.setFont(m_chromeUiBold);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        const QString title = elidedTitle(w);
        const int tw = QFontMetrics(m_chromeUiBold).horizontalAdvance(title);
        p.drawText(QRect(r.left() + cs(10), r.top(), tw, r.height()), Qt::AlignVCenter, title);
        p.setFont(m_chromeMono);
        p.setPen(QColor(0xA9, 0xAC, 0xB5));
        p.drawText(QRect(r.left() + cs(10) + tw + cs(8), r.top(), r.width(), r.height()),
                   Qt::AlignVCenter, windowSizeText(w));
    }

    void paintHandles(QPainter& p) const {
        p.setBrush(Qt::white);
        p.setPen(QPen(m_accent, std::max(1.0, 1.5 * m_chromeScale)));
        const qreal hs = handleSize();
        for (const QPoint& pt : handlePoints())
            p.drawRect(QRectF(pt.x() - hs / 2.0, pt.y() - hs / 2.0, hs, hs));
    }

    void paintMagnifier(QPainter& p) const {
        const QRect r = magnifierRect();
        QPainterPath clip;
        clip.addRoundedRect(r, cs(10), cs(10));
        p.save();
        p.setClipPath(clip, Qt::IntersectClip);
        p.fillRect(r, QColor(18, 20, 23, 235));
        const QRect zoom(r.topLeft(), QSize(magWidth(), magHeight()));
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(zoom, m_magnified);
        p.setPen(QPen(QColor(0, 0, 0, 30), 1));
        const qreal cellW = qreal(magWidth()) / 17.0;
        const qreal cellH = qreal(magHeight()) / 12.0;
        for (int i = 1; i < 17; ++i)
            p.drawLine(QPointF(zoom.left() + i * cellW, zoom.top()),
                       QPointF(zoom.left() + i * cellW, zoom.bottom()));
        for (int j = 1; j < 12; ++j)
            p.drawLine(QPointF(zoom.left(), zoom.top() + j * cellH),
                       QPointF(zoom.right(), zoom.top() + j * cellH));

        const QRectF cell(zoom.left() + 8 * cellW, zoom.top() + 6 * cellH, cellW, cellH);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0x12, 0x17, 0x22), 1.5));
        p.drawRect(cell);
        p.setPen(QPen(Qt::white, 1));
        p.drawRect(cell.adjusted(-1.5, -1.5, 1.5, 1.5));

        const QRect foot(r.left() + cs(7), zoom.bottom() + cs(1), magWidth() - cs(14), magFoot());
        p.setFont(m_chromeMonoSmall);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        if (!m_copiedColorToast.isEmpty()) {
            p.setPen(m_accent);
            p.drawText(foot, Qt::AlignCenter, qtTrId("已复制 %1").arg(m_copiedColorToast));
        } else {
            p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1,%2").arg(m_magPhys.x()).arg(m_magPhys.y()));
            const QString colorText = formattedMagnifierColor();
            const int cw = QFontMetrics(m_chromeMonoSmall).horizontalAdvance(colorText);
            p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, colorText);
            const QRect swatch(foot.right() - cw - cs(4) - cs(9), foot.center().y() - cs(4), cs(9), cs(9));
            p.fillRect(swatch, m_magColor);
            p.setPen(QPen(QColor(0xA9, 0xAC, 0xB5), 1));
            p.drawRect(swatch.adjusted(0, 0, -1, -1));
        }
        p.restore();
    }

    void paintHint(QPainter& p) const {
        const QRect r = hintRect();
        paintChipBackground(p, r, r.height() / 2.0, 230);
        int x = r.left() + cs(16);
        p.drawPixmap(QRect(x, r.center().y() - cs(8), cs(16), cs(16)), m_chromeHintIcon);
        x += cs(16);
        const QFontMetrics ui(m_chromeUi);
        const QFontMetrics mono(m_chromeMonoSmall);
        bool first = true;
        for (const HintPart& part : hintParts()) {
            x += cs(12);
            if (!part.key.isEmpty()) {
                const QRect cap(x, r.center().y() - cs(9), mono.horizontalAdvance(part.key) + cs(10), cs(18));
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(QColor(242, 242, 244, 90), 1));
                p.drawRoundedRect(QRectF(cap).adjusted(0.5, 0.5, -0.5, -0.5), cs(4), cs(4));
                p.setFont(m_chromeMonoSmall);
                p.setPen(QColor(0xF2, 0xF2, 0xF4));
                p.drawText(cap, Qt::AlignCenter, part.key);
                x += cap.width() + cs(6);
            }
            p.setFont(m_chromeUi);
            p.setPen(first ? QColor(0xF2, 0xF2, 0xF4) : QColor(0xA9, 0xAC, 0xB5));
            const int tw = ui.horizontalAdvance(part.text);
            p.drawText(QRect(x, r.top(), tw, r.height()), Qt::AlignVCenter, part.text);
            x += tw;
            first = false;
        }
    }

    ScreenshotDesktop m_desktop;
    ScreenshotMode m_mode;
    bool m_windowShadow = true;
    bool m_windowRoundedCorners = true;
    std::vector<WindowHit> m_windowSnapshot;
    janus::plugin::IServiceLocator* m_services = nullptr;
    State m_state = State::Idle;
    Drag m_drag = Drag::None;
    bool m_usePhysicalCanvas = false;
    qreal m_overlayDpr = 1.0;
    QPoint m_dragStart;
    QPoint m_physDragStart;
    QPoint m_moveOffset;
    QPoint m_physMoveOffset;
    QRect m_selection;
    QRect m_physicalSelection;
    QRect m_origin;
    QRect m_physicalOrigin;
    int m_handle = -1;
    WindowHit m_autoHover;
    quint64 m_snappedNativeWindowId = 0;
    QRect m_snappedUnclippedLogicalRect;
    QRect m_snappedUnclippedPhysicalRect;
    QImage m_prefetchedWindowCapture;
    quint64 m_prefetchedWindowId = 0;
    bool m_prefetchedWindowAttempted = false;
    bool m_croppedBaseFromWindowHandle = false;
    bool m_preferSubElement = false;
    QString m_capturedSourceApp;
    QString m_capturedWindowTitle;
    InlineAnnotationBar* m_inlineBar = nullptr;
    QLineEdit* m_inlineTextEdit = nullptr;
    QPoint m_pendingTextImgPos;
    int m_editingTextItemId = -1;
    VectorAnnotationDoc m_annotationDoc;
    QImage m_croppedBase;
    QRect m_croppedBaseSelection;
    QRect m_croppedBasePhysicalSelection;
    int m_selectedAnnotationId = -1;
    int m_annMergeCounter = 1;
    int m_activeAnnMergeId = -1;
    QPoint m_annStartImg;
    QPoint m_annLastMoveImg;
    QVector<QPoint> m_annPathImg;
    bool m_ocrMode = false;
    bool m_ocrBusy = false;
    quint64 m_ocrTaskGen = 0;
    std::shared_ptr<std::atomic_bool> m_ocrCancel;
    QFuture<void> m_ocrFuture;
    QVector<OcrOverlayLine> m_ocrLines;
    QVector<QrOverlayItem> m_qrItems;
    QPoint m_ocrBoxStart;
    QRect m_ocrBoxRect;
    QString m_ocrToast;
    QString m_recognizedOcrText;
    QRect m_toolbar;
    QPoint m_cursor;
    QPointF m_cursorF;
    bool m_cursorInside = false;
    QImage m_magnified;
    QPoint m_magPhys;
    QColor m_magColor;
    int m_magColorMode = 0; // 0 = HEX, 1 = RGB, 2 = OKLCH
    QString m_copiedColorToast;
    QRect m_lastSel;
    QRegion m_lastOverlays;
    State m_lastState = State::Idle;
    QColor m_accent;
    QColor m_accentInk;
    QPixmap m_hintIcon;
    QFont m_mono;
    QFont m_monoSmall;
    QFont m_ui;
    QFont m_uiBold;
    qreal m_chromeScale = 1.0;
    int m_chromeFrameIndex = -1;
    QFont m_chromeMono;
    QFont m_chromeMonoSmall;
    QFont m_chromeUi;
    QFont m_chromeUiBold;
    QPixmap m_chromeHintIcon;
    bool m_firstPainted = false;
    bool m_resolved = false;
};

ScreenshotCapture::ScreenshotCapture(QWidget* owner)
    : QObject(nullptr), m_owner(owner), m_grabber(grabDesktop) {
    if (owner) {
        connect(owner, &QObject::destroyed, this, [this] {
            m_owner = nullptr;
            if (m_active) finishCancelled();
        });
    }
}

ScreenshotCapture::~ScreenshotCapture() {
    const bool wasActive = m_active;
    m_active = false;
    ++m_generation;
    disarmEnvironmentWatch();
    if (m_scrollController) {
        auto* sc = m_scrollController.data();
        m_scrollController = nullptr;
        sc->disconnect(this);
        sc->cancel();
        delete sc;
    }
    if (wasActive) {
        if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend())
            backend->releaseCaptureSession();
    }
    if (m_countdownPill) {
        auto* pill = m_countdownPill.data();
        m_countdownPill = nullptr;
        pill->disconnect(this);
        pill->hide();
        delete pill;
    }
    if (m_overlay) {
        auto* overlay = m_overlay.data();
        m_overlay = nullptr;
        overlay->disconnect(this);
        overlay->setAttribute(Qt::WA_DeleteOnClose, false);
        overlay->hide();
        delete overlay;
    }
    restoreOwner();
}

QWidget* ScreenshotCapture::owner() const noexcept { return m_owner.data(); }

bool ScreenshotCapture::begin(ScreenshotMode mode) {
    ScreenshotCaptureOptions opts;
    opts.mode = mode;
    opts.hideOwnerWindow = true;
    return beginWithOptions(opts);
}

bool ScreenshotCapture::beginWithOptions(const ScreenshotCaptureOptions& options) {
    if (m_active) return false;
    if (m_scrollController) {
        auto* sc = m_scrollController.data();
        m_scrollController = nullptr;
        sc->disconnect(this);
        sc->cancel();
        delete sc;
    }
    if (m_countdownPill) {
        auto* pill = m_countdownPill.data();
        m_countdownPill = nullptr;
        pill->disconnect(this);
        delete pill;
    }
    if (m_overlay) {
        auto* overlay = m_overlay.data();
        m_overlay = nullptr;
        overlay->setAttribute(Qt::WA_DeleteOnClose, false);
        delete overlay;
    }
    if (!qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        emit failed(qtTrId("当前环境无法截图"));
        return false;
    }

    m_active = true;
    m_options = options;
    m_mode = options.mode;
    m_firstPaintLatencyMs = 0;
    m_lastOutcome = {};
    const quint64 generation = ++m_generation;

    if (options.delaySeconds > 0) {
        auto* pill = new ScreenshotCountdownPill(options.delaySeconds);
        m_countdownPill = pill;
        connect(pill, &ScreenshotCountdownPill::finished, this, [this, generation, pill] {
            if (m_countdownPill == pill)
                m_countdownPill = nullptr;
            pill->deleteLater();
            startCountdownOrAcquire(generation);
        });
        connect(pill, &ScreenshotCountdownPill::cancelled, this, [this, pill] {
            if (m_countdownPill == pill)
                m_countdownPill = nullptr;
            pill->deleteLater();
            finishCancelled();
        });
        pill->show();
        return true;
    }

    startCountdownOrAcquire(generation);
    return true;
}

void ScreenshotCapture::startCountdownOrAcquire(quint64 generation) {
    if (!m_active || generation != m_generation) return;

    // macOS TCC gate: actively request screen-recording permission BEFORE hiding
    // the owner. Without CGRequestScreenCaptureAccess the app never even appears
    // in System Settings > Privacy & Security > Screen Recording, and the user
    // only ever sees the dead-end "没有可捕获的屏幕" failure.
    if (QGuiApplication::platformName().compare(QLatin1String("cocoa"), Qt::CaseInsensitive) == 0) {
        const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
        if (backend && backend->requiresUserPermissionGrant() && !backend->hasCapturePermission()) {
            backend->requestCapturePermission();
            if (!backend->hasCapturePermission()) {
                showCapturePermissionGuidance(generation);
                return;
            }
        }
    }

    m_latencyTimer.restart();
    // Dismiss any active dropdown/context popup without DWM fade-out ghosting
    // (e.g. clicking "截图 ▾ ▸ 全屏截图 / 滚动长截图").
    for (int guard = 0; guard < 8; ++guard) {
        QWidget* popup = QApplication::activePopupWidget();
        if (!popup) break;
#ifdef Q_OS_WIN
        setWin32DwmTransitionsDisabled(popup, true);
#endif
        popup->close();
        popup->hide();
    }

    m_ownerWasVisible = m_options.hideOwnerWindow && m_owner && m_owner->isVisible();
    if (m_ownerWasVisible) {
#ifdef Q_OS_WIN
        // Disable Win10/Win11 DWM ~200 ms fade-out transition BEFORE SW_HIDE:
        // otherwise DWM keeps compositing a semi-transparent ghost of MainWindow
        // (leaving a bright white rectangle over the background where ImageView was).
        setWin32DwmTransitionsDisabled(m_owner.data(), true);
        for (QWidget* top : QApplication::topLevelWidgets()) {
            if (!top || top == m_owner.data() || !top->isVisible()) continue;
            for (QWidget* p = top->parentWidget(); p; p = p->parentWidget()) {
                if (p == m_owner.data()) {
                    setWin32DwmTransitionsDisabled(top, true);
                    break;
                }
            }
        }
#endif
#ifdef Q_OS_MACOS
        if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
            backend->hideWindowForCapture(makeOverlayNativeHandle(m_owner.data()));
        }
#endif
        m_owner->hide();
#ifdef Q_OS_WIN
        if (!m_captureDelayOverridden) {
            QCoreApplication::sendPostedEvents(m_owner.data(), 0);
            DwmFlush();
        }
#endif
    }

    // Hotkey / background / non-hiding captures wait 0 ms (immediate next-tick acquire);
    // owner-hide captures wait one composition window after DwmFlush so WGC FrameArrived
    // receives the post-unmap desktop scanout with zero fade residue.
    const int delayMs = m_captureDelayOverridden
        ? m_captureDelayMs
        : (m_ownerWasVisible ? m_captureDelayMs : 0);
    QTimer::singleShot(delayMs, this, [this, generation] { acquire(generation); });
}

void ScreenshotCapture::showCapturePermissionGuidance(quint64 generation) {
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    auto* box = new QMessageBox(
        QMessageBox::Information, qtTrId("需要录屏权限"),
        qtTrId("macOS 需要开启「录屏与系统录音」权限才能截取屏幕与窗口。"),
        QMessageBox::NoButton, m_owner ? m_owner.data() : nullptr);
    box->setObjectName(QStringLiteral("capturePermissionGuidance"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setModal(true);
    QPushButton* openBtn = box->addButton(qtTrId("打开系统设置"), QMessageBox::ActionRole);
    QPushButton* retryBtn = box->addButton(qtTrId("已开启，立即重试"), QMessageBox::ActionRole);
    QPushButton* restartBtn = box->addButton(qtTrId("重启软件"), QMessageBox::ActionRole);
    box->addButton(QMessageBox::Cancel);
    connect(openBtn, &QPushButton::clicked, box, [backend] {
        if (backend) backend->openSystemCapturePermissionSettings();
    });
    connect(retryBtn, &QPushButton::clicked, box, [this, box, generation, backend] {
        if (backend && backend->hasCapturePermission()) {
            box->done(QDialog::Accepted);
            if (m_active && generation == m_generation)
                startCountdownOrAcquire(generation);
        } else {
            box->setText(qtTrId("仍未获得录屏权限。若刚在系统设置中开启，请重启软件后重试。"));
        }
    });
    connect(restartBtn, &QPushButton::clicked, box, [this, box] {
        box->done(QDialog::Accepted);
        finishCancelled();
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
        QCoreApplication::quit();
    });
    connect(box, &QMessageBox::finished, this, [this](int result) {
        // Esc / cancel dismissal ends the pending capture; owner was never hidden.
        if (result == QDialog::Rejected && m_active)
            finishCancelled();
    });
    box->show();
    box->raise();
    box->activateWindow();
}

void ScreenshotCapture::acquire(quint64 generation) {
    if (!m_active || generation != m_generation) return;

#ifdef Q_OS_WIN
    if (m_ownerWasVisible && !m_captureDelayOverridden) {
        DwmFlush();
    }
#endif
    std::vector<WindowHit> windowSnapshot;
    try {
        windowSnapshot = snapshotVisibleWindows();
        m_desktop = m_grabber ? m_grabber() : ScreenshotDesktop{};
    } catch (...) {
        finishFailed(qtTrId("无法捕获屏幕"));
        return;
    }
    if (!m_desktop.isValid()) {
        finishFailed(qtTrId("没有可捕获的屏幕"));
        return;
    }

    if (m_mode == ScreenshotMode::FullScreen) {
        m_firstPaintLatencyMs = std::max<qint64>(1, m_latencyTimer.elapsed());
        finishCapture(m_desktop.geometry, ScreenshotAction::Annotate, 0, false, {}, {}, {}, {},
                      m_desktop.hasPhysicalLayout() ? m_desktop.physicalGeometry : QRect{});
        return;
    }

    auto* overlay = new ScreenshotOverlay(
        m_desktop, m_mode, m_options.windowIncludeShadow, m_options.windowRoundedCorners,
        std::move(windowSnapshot), m_options.configStore, m_options.services);
    m_overlay = overlay;
    connect(overlay, &ScreenshotOverlay::firstFramePainted, this, [this] {
        m_firstPaintLatencyMs = std::max<qint64>(1, m_latencyTimer.elapsed());
        janus::base::perfCounter("screenshot.hotkey_to_first_frame_ms", m_firstPaintLatencyMs);
    });
    connect(overlay, &ScreenshotOverlay::accepted, this,
            [this](const QRect& rect,
                   const QRect& physicalRect,
                   ScreenshotAction action,
                   quint64 nativeWindowId,
                   bool includeShadow,
                   const QString& sourceApp,
                   const QString& windowTitle,
                   const VectorAnnotationDoc& annotations,
                   const QString& recognizedOcrText,
                   const QRect& unclippedLogicalRect,
                   const QRect& unclippedPhysicalRect,
                   const QImage& prefetchedWindowImage,
                   bool prefetchedWindowAttempted) {
                finishCapture(rect, action, nativeWindowId, includeShadow,
                              sourceApp, windowTitle, annotations, recognizedOcrText,
                              physicalRect, unclippedLogicalRect, unclippedPhysicalRect,
                              prefetchedWindowImage, prefetchedWindowAttempted);
            });
    connect(overlay, &ScreenshotOverlay::scrollCaptureRequested, this,
            [this](const QRect& globalLogicalRect,
                   const QString& sourceApp,
                   const QString& windowTitle) {
                beginScrollCaptureFromOverlay(globalLogicalRect, sourceApp, windowTitle);
            });
    connect(overlay, &ScreenshotOverlay::rejected, this, [this] { finishCancelled(); });
    connect(overlay, &QObject::destroyed, this, [this, overlay] {
        if (m_overlay == overlay) m_overlay = nullptr;
        if (m_active && !m_scrollController) finishCancelled();
    });
    armEnvironmentWatch();
    overlay->show();
}

void ScreenshotCapture::beginScrollCaptureFromOverlay(const QRect& globalLogicalRect,
                                                      const QString& sourceApp,
                                                      const QString& windowTitle) {
    if (!m_active)
        return;

    m_desktop = {};
    if (m_overlay) {
        auto* overlay = m_overlay.data();
        m_overlay = nullptr;
        overlay->disconnect(this);
        overlay->close();
    }

    auto* controller = new ScrollCaptureController(this);
    m_scrollController = controller;
    if (m_scrollConfigurer)
        m_scrollConfigurer(*controller);

    connect(controller, &ScrollCaptureController::completed, this,
            [this, controller, globalLogicalRect, sourceApp, windowTitle](const QImage& stitched) {
                const ScreenshotAction postAct = controller->postAction();
                if (m_scrollController == controller)
                    m_scrollController = nullptr;
                controller->deleteLater();
                finishScrollCapture(stitched, globalLogicalRect, sourceApp, windowTitle, postAct);
            });
    connect(controller, &ScrollCaptureController::cancelled, this,
            [this, controller] {
                if (m_scrollController == controller)
                    m_scrollController = nullptr;
                controller->deleteLater();
                finishCancelled();
            });
    connect(controller, &ScrollCaptureController::failed, this,
            [this, controller](const QString& msg) {
                if (m_scrollController == controller)
                    m_scrollController = nullptr;
                controller->deleteLater();
                finishFailed(msg);
            });

    ScrollCaptureOptions scrollOpts;
    scrollOpts.roiGlobalRect = globalLogicalRect;
    scrollOpts.driveMode     = ScrollDriveMode::AutoWheel;
    scrollOpts.sourceApp     = sourceApp;
    scrollOpts.windowTitle   = windowTitle;

    const quint64 generation = m_generation;
    QTimer::singleShot(30, this, [this, generation, controller, scrollOpts] {
        if (!m_active || generation != m_generation || m_scrollController != controller)
            return;
        controller->start(scrollOpts);
    });
}

void ScreenshotCapture::finishScrollCapture(const QImage& stitchedImage,
                                            const QRect& globalLogicalRect,
                                            const QString& sourceApp,
                                            const QString& windowTitle,
                                            ScreenshotAction postAction) {
    if (!m_active)
        return;
    if (stitchedImage.isNull()) {
        finishFailed(qtTrId("无法生成滚动长截图"));
        return;
    }

    m_lastOutcome.rawBaseImage        = stitchedImage;
    m_lastOutcome.image               = stitchedImage;
    m_lastOutcome.annotationJson.clear();
    m_lastOutcome.ocrText.clear();
    m_lastOutcome.selectionGlobalRect = globalLogicalRect;
    m_lastOutcome.action              = postAction;
    m_lastOutcome.sourceApp           = sourceApp;
    m_lastOutcome.windowTitle         = windowTitle;
    m_lastOutcome.hasAlpha            = janus::core::JxlLosslessCodec::detectEffectiveAlpha(stitchedImage);
    m_lastOutcome.captureLatencyMs    = m_firstPaintLatencyMs > 0
        ? m_firstPaintLatencyMs
        : std::max<qint64>(1, m_latencyTimer.elapsed());

    m_active = false;
    ++m_generation;
    disarmEnvironmentWatch();
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend())
        backend->releaseCaptureSession();
    restoreOwner();
    emit captureCompleted(m_lastOutcome);
    emit captured(stitchedImage);
    emit captureRequested(stitchedImage, postAction);
}

void ScreenshotCapture::finishCapture(const QRect& logicalRect,
                                      ScreenshotAction action,
                                      quint64 targetNativeWindowId,
                                      bool includeWindowShadow,
                                      const QString& sourceApp,
                                      const QString& windowTitle,
                                      const VectorAnnotationDoc& annotations,
                                      const QString& recognizedOcrText,
                                      const QRect& physicalRect,
                                      const QRect& unclippedLogicalRect,
                                      const QRect& unclippedPhysicalRect,
                                      const QImage& prefetchedWindowImage,
                                      bool prefetchedWindowAttempted) {
    if (!m_active) return;

    QImage rawBase;
    QPoint shadowPadOffset;
    QPoint annotationShift;
    const QRect unclippedLog = !unclippedLogicalRect.isEmpty() ? unclippedLogicalRect : logicalRect;
    const QRect unclippedPhys = (m_desktop.hasPhysicalLayout() && !unclippedPhysicalRect.isEmpty())
        ? unclippedPhysicalRect
        : physicalRect;
    qreal expectedDpr = 1.0;
    QSize unclippedPixelSize;
    QPoint clipOffsetPx;
    if (m_desktop.hasPhysicalLayout() && !physicalRect.isEmpty()) {
        unclippedPixelSize = unclippedPhys.size();
        clipOffsetPx = QPoint(std::max(0, physicalRect.left() - unclippedPhys.left()),
                              std::max(0, physicalRect.top()  - unclippedPhys.top()));
        qint64 bestArea = 0;
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (frame.image.isNull() || frame.physicalGeometry.isEmpty())
                continue;
            const QRect inter = frame.physicalGeometry.intersected(physicalRect);
            const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
            if (area > bestArea) {
                bestArea = area;
                expectedDpr = saneDpr(frame);
            }
        }
    } else if (!logicalRect.isEmpty()) {
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (!frame.image.isNull() && frame.geometry.intersects(logicalRect))
                expectedDpr = std::max(expectedDpr, saneDpr(frame));
        }
        unclippedPixelSize = QSize(qRound(unclippedLog.width() * expectedDpr),
                                   qRound(unclippedLog.height() * expectedDpr));
        clipOffsetPx = QPoint(
            std::max(0, qRound((logicalRect.left() - unclippedLog.left()) * expectedDpr)),
            std::max(0, qRound((logicalRect.top()  - unclippedLog.top())  * expectedDpr)));
    }

    bool capturedViaWindowHandle = false;
    if (targetNativeWindowId != 0) {
        if (prefetchedWindowAttempted) {
            rawBase = prefetchedWindowImage;
        } else if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
            const janus::spi::PixelBuffer winBuf = backend->captureWindow(
                targetNativeWindowId, includeWindowShadow, m_options.windowRoundedCorners);
            if (!winBuf.empty())
                rawBase = imageFromPixelBuffer(winBuf);
        }
        if (!rawBase.isNull()) {
            capturedViaWindowHandle = true;
            rawBase.setDevicePixelRatio(expectedDpr);
            if (includeWindowShadow
                && unclippedPixelSize.width() > 0 && unclippedPixelSize.height() > 0
                && rawBase.width() > unclippedPixelSize.width()
                && rawBase.height() > unclippedPixelSize.height()) {
                shadowPadOffset = QPoint(
                    (rawBase.width() - unclippedPixelSize.width()) / 2,
                    (rawBase.height() - unclippedPixelSize.height()) / 2);
            }
            annotationShift = clipOffsetPx + shadowPadOffset;
        }
    }
    if (rawBase.isNull()) {
        shadowPadOffset = {};
        annotationShift = {};
        rawBase = (m_desktop.hasPhysicalLayout() && !physicalRect.isEmpty())
            ? m_desktop.cropPhysical(physicalRect)
            : m_desktop.crop(logicalRect);
    }
    if (rawBase.isNull()) {
        finishFailed(qtTrId("无法捕获所选区域"));
        return;
    }

    VectorAnnotationDoc effectiveAnnotations = annotations;
    if (!effectiveAnnotations.isEmpty() && !annotationShift.isNull()) {
        for (int id : effectiveAnnotations.idsByZ())
            effectiveAnnotations.moveItem(id, annotationShift);
        effectiveAnnotations.clearUndoStack();
    }

    const QImage finalImage = effectiveAnnotations.hasVisibleItems()
        ? effectiveAnnotations.flatten(rawBase)
        : rawBase;

    QRect effectiveGlobalRect = capturedViaWindowHandle ? unclippedLog : logicalRect;
    if (capturedViaWindowHandle && !shadowPadOffset.isNull()
        && expectedDpr > 0.0 && !effectiveGlobalRect.isEmpty()) {
        const int logPadX = qRound(qreal(shadowPadOffset.x()) / expectedDpr);
        const int logPadY = qRound(qreal(shadowPadOffset.y()) / expectedDpr);
        effectiveGlobalRect.adjust(-logPadX, -logPadY, logPadX, logPadY);
    }

    m_lastOutcome.rawBaseImage        = rawBase;
    m_lastOutcome.image               = finalImage;
    m_lastOutcome.annotationJson      = effectiveAnnotations.isEmpty()
        ? QString{}
        : effectiveAnnotations.toJson();
    m_lastOutcome.ocrText             = recognizedOcrText.trimmed();
    m_lastOutcome.selectionGlobalRect = effectiveGlobalRect;
    m_lastOutcome.action              = action;
    m_lastOutcome.sourceApp           = sourceApp;
    m_lastOutcome.windowTitle         = windowTitle;
    m_lastOutcome.hasAlpha            = janus::core::JxlLosslessCodec::detectEffectiveAlpha(rawBase);
    m_lastOutcome.captureLatencyMs    = m_firstPaintLatencyMs > 0
        ? m_firstPaintLatencyMs
        : std::max<qint64>(1, m_latencyTimer.elapsed());

    m_active = false;
    ++m_generation;
    m_desktop = {};
    disarmEnvironmentWatch();
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend())
        backend->releaseCaptureSession();
    if (m_overlay) {
        m_overlay->disconnect(this);
        m_overlay->close();
    }
    restoreOwner();
    emit captureCompleted(m_lastOutcome);
    emit captured(finalImage);
    emit captureRequested(finalImage, action);
}

void ScreenshotCapture::finishCancelled(const QString& notice) {
    if (!m_active) return;
    m_active = false;
    ++m_generation;
    m_desktop = {};
    disarmEnvironmentWatch();
    if (m_scrollController) {
        auto* sc = m_scrollController.data();
        m_scrollController = nullptr;
        sc->disconnect(this);
        sc->cancel();
        sc->deleteLater();
    }
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend())
        backend->releaseCaptureSession();
    if (m_countdownPill) {
        m_countdownPill->disconnect(this);
        m_countdownPill->close();
        m_countdownPill = nullptr;
    }
    if (m_overlay) {
        m_overlay->disconnect(this);
        m_overlay->close();
    }
    restoreOwner();
    if (!notice.isEmpty())
        emit cancelNotice(notice);
    emit cancelled();
}

void ScreenshotCapture::finishFailed(const QString& message) {
    if (!m_active) return;
    m_active = false;
    ++m_generation;
    disarmEnvironmentWatch();
    m_desktop = {};
    if (m_scrollController) {
        auto* sc = m_scrollController.data();
        m_scrollController = nullptr;
        sc->disconnect(this);
        sc->cancel();
        sc->deleteLater();
    }
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend())
        backend->releaseCaptureSession();
    if (m_countdownPill) {
        m_countdownPill->disconnect(this);
        m_countdownPill->close();
        m_countdownPill = nullptr;
    }
    if (m_overlay) {
        m_overlay->disconnect(this);
        m_overlay->close();
    }
    restoreOwner();
    emit failed(message);
}

void ScreenshotCapture::restoreOwner() {
    if (m_ownerWasVisible && m_owner) {
        m_owner->show();
#ifdef Q_OS_WIN
        setWin32DwmTransitionsDisabled(m_owner.data(), false);
        for (QWidget* top : QApplication::topLevelWidgets()) {
            if (!top || top == m_owner.data()) continue;
            for (QWidget* p = top->parentWidget(); p; p = p->parentWidget()) {
                if (p == m_owner.data()) {
                    setWin32DwmTransitionsDisabled(top, false);
                    break;
                }
            }
        }
#endif
        m_owner->raise();
        m_owner->activateWindow();
    }
    m_ownerWasVisible = false;
}

void ScreenshotCapture::armEnvironmentWatch() {
    if (m_envWatchArmed)
        return;
    m_envWatchArmed = true;
    // QScreen carries no devicePixelRatioChanged in Qt 6; a scale change arrives as
    // geometryChanged (logical size) plus physicalDotsPerInchChanged (the DPR property's notify).
    m_envWatchConnections = {
        connect(qApp, &QGuiApplication::screenRemoved, this, &ScreenshotCapture::onDisplayLayoutChanged),
        connect(qApp, &QGuiApplication::screenAdded, this, &ScreenshotCapture::onDisplayLayoutChanged),
    };
    for (QScreen* screen : QGuiApplication::screens()) {
        m_envWatchConnections << connect(screen, &QScreen::geometryChanged,
                                         this, &ScreenshotCapture::onDisplayLayoutChanged);
        m_envWatchConnections << connect(screen, &QScreen::physicalDotsPerInchChanged,
                                         this, &ScreenshotCapture::onDisplayLayoutChanged);
    }
#ifdef Q_OS_WIN
    if (!m_sessionLockFilter)
        m_sessionLockFilter = std::make_unique<SessionLockNativeFilter>([this] { onSessionLocked(); });
    qApp->installNativeEventFilter(m_sessionLockFilter.get());
    if (m_owner && m_owner->testAttribute(Qt::WA_WState_Created)) {
        const HWND hwnd = reinterpret_cast<HWND>(m_owner->internalWinId());
        if (hwnd && IsWindow(hwnd)
            && wtsSessionNotificationApi().registerNotification(hwnd, NOTIFY_FOR_THIS_SESSION)) {
            m_wtsRegisteredWindow = reinterpret_cast<quintptr>(hwnd);
        }
    }
#endif
}

void ScreenshotCapture::disarmEnvironmentWatch() {
    if (!m_envWatchArmed)
        return;
    m_envWatchArmed = false;
    for (const QMetaObject::Connection& connection : std::as_const(m_envWatchConnections))
        disconnect(connection);
    m_envWatchConnections.clear();
#ifdef Q_OS_WIN
    if (m_sessionLockFilter)
        qApp->removeNativeEventFilter(m_sessionLockFilter.get());
    if (m_wtsRegisteredWindow != 0) {
        const HWND hwnd = reinterpret_cast<HWND>(m_wtsRegisteredWindow);
        if (IsWindow(hwnd))
            wtsSessionNotificationApi().unregisterNotification(hwnd);
        m_wtsRegisteredWindow = 0;
    }
#endif
}

void ScreenshotCapture::onDisplayLayoutChanged() {
    finishCancelled(qtTrId("截图已取消：显示器布局已变化"));
}

void ScreenshotCapture::onSessionLocked() {
    // Runs inside our own native event filter; teardown removes that filter, so defer the
    // cancel to the next event-loop iteration rather than pulling it out from under itself.
    QMetaObject::invokeMethod(this, [this] { finishCancelled(qtTrId("截图已取消：屏幕已锁定")); },
                              Qt::QueuedConnection);
}

}  // namespace janus::uikit

#include "ScreenshotCapture.moc"
