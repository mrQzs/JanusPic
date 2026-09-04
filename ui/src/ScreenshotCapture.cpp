#include "ScreenshotCapture.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QScreen>
#include <QShowEvent>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#ifdef Q_OS_WIN
#  include <dwmapi.h>
#  include <windows.h>
#endif

namespace janus::ui {
namespace {

constexpr int kMinimumSelection = 2;
constexpr qint64 kMaximumOutputPixels = 64LL * 1024LL * 1024LL;

qreal saneDpr(const ScreenshotFrame& frame) {
    qreal dpr = (std::isfinite(frame.devicePixelRatio)
                 && frame.devicePixelRatio > 0.0)
                    ? frame.devicePixelRatio
                    : 1.0;
    // Some platform plugins return a physical-sized grab whose pixmap DPR is
    // still 1. Derive it from both axes as a fallback so HiDPI pixels are not
    // silently discarded.
    if (!frame.image.isNull()) {
        if (frame.geometry.width() > 0)
            dpr = std::max(dpr, qreal(frame.image.width()) / frame.geometry.width());
        if (frame.geometry.height() > 0)
            dpr = std::max(dpr, qreal(frame.image.height()) / frame.geometry.height());
    }
    return std::max(1.0, dpr);
}

ScreenshotDesktop grabDesktop() {
    ScreenshotDesktop desktop;
    const QList<QScreen*> screens = QGuiApplication::screens();
    for (QScreen* screen : screens) {
        if (!screen || screen->geometry().isEmpty()) continue;
        const QPixmap pixmap = screen->grabWindow(0);
        if (pixmap.isNull()) continue;

        ScreenshotFrame frame;
        frame.geometry = screen->geometry();
        frame.image = pixmap.toImage();
        frame.devicePixelRatio = pixmap.devicePixelRatio();
        frame.name = screen->name();
        if (frame.devicePixelRatio <= 0.0)
            frame.devicePixelRatio = screen->devicePixelRatio();
        desktop.frames.push_back(std::move(frame));
        desktop.geometry = desktop.geometry.isNull()
                               ? screen->geometry()
                               : desktop.geometry.united(screen->geometry());
    }
    return desktop;
}

#ifdef Q_OS_WIN
bool isOwnProcessWindow(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid == GetCurrentProcessId();
}

bool isCloaked(HWND hwnd) {
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked,
                                           sizeof(cloaked)))
           && cloaked != 0;
}

QRect nativeWindowRectAtCursor() {
    POINT cursor{};
    if (!GetCursorPos(&cursor)) return {};

    // EnumWindows is top-to-bottom z order. The selector itself belongs to this
    // process, so skip all of our HWNDs and pick the first real visible window.
    struct Search {
        POINT cursor;
        RECT rect{};
        bool found = false;
    } search{cursor};
    EnumWindows(
        [](HWND hwnd, LPARAM data) -> BOOL {
            auto* s = reinterpret_cast<Search*>(data);
            if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || isOwnProcessWindow(hwnd)
                || isCloaked(hwnd))
                return TRUE;
            RECT rect{};
            if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS,
                                             &rect, sizeof(rect))))
                if (!GetWindowRect(hwnd, &rect)) return TRUE;
            if (rect.right <= rect.left || rect.bottom <= rect.top
                || !PtInRect(&rect, s->cursor))
                return TRUE;
            s->rect = rect;
            s->found = true;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&search));
    if (!search.found) return {};

    // Win32 supplies physical desktop pixels. Convert both corners through the
    // corresponding monitor so mixed-DPI desktops line up with Qt global DIPs.
    const auto logicalPoint = [](POINT point) -> QPoint {
        const HMONITOR monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return {point.x, point.y};

        QScreen* match = nullptr;
        const QString device = QString::fromWCharArray(info.szDevice);
        const auto normalizedDeviceName = [](QString name) {
            if (name.startsWith(QStringLiteral("\\\\.\\"))) name.remove(0, 4);
            return name;
        };
        for (QScreen* screen : QGuiApplication::screens()) {
            if (screen
                && normalizedDeviceName(screen->name()).compare(
                       normalizedDeviceName(device), Qt::CaseInsensitive) == 0) {
                match = screen;
                break;
            }
        }
        if (!match) {
            // screenAt consumes Qt logical coordinates and cannot map this point;
            // matching by monitor order is unsafe, so preserve coordinates as a
            // best-effort fallback on older Qt/platform plugins.
            return {point.x, point.y};
        }
        const QRect logical = match->geometry();
        const int nativeWidth = info.rcMonitor.right - info.rcMonitor.left;
        const int nativeHeight = info.rcMonitor.bottom - info.rcMonitor.top;
        const qreal sx = logical.width() > 0 ? qreal(nativeWidth) / logical.width() : 1.0;
        const qreal sy = logical.height() > 0 ? qreal(nativeHeight) / logical.height() : 1.0;
        return {logical.left() + qRound((point.x - info.rcMonitor.left) / sx),
                logical.top() + qRound((point.y - info.rcMonitor.top) / sy)};
    };

    const QPoint topLeft = logicalPoint(POINT{search.rect.left, search.rect.top});
    // QRect's exclusive bottom-right avoids adding an accidental pixel.
    const QPoint bottomRight = logicalPoint(
        POINT{search.rect.right, search.rect.bottom});
    return QRect(topLeft,
                 QSize(bottomRight.x() - topLeft.x(),
                       bottomRight.y() - topLeft.y()))
        .normalized();
}
#else
QRect nativeWindowRectAtCursor() {
    // Qt has no cross-process top-level-window enumeration API. A screen-sized
    // target keeps Window mode useful and deterministic on non-Windows hosts.
    if (QScreen* screen = QGuiApplication::screenAt(QCursor::pos()))
        return screen->geometry();
    return {};
}
#endif

}  // namespace

bool ScreenshotDesktop::isValid() const noexcept {
    if (geometry.isEmpty() || frames.isEmpty()) return false;
    return std::any_of(frames.cbegin(), frames.cend(), [](const ScreenshotFrame& frame) {
        return !frame.geometry.isEmpty() && !frame.image.isNull();
    });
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

    // Keep a hostile/malformed provider or an extreme virtual desktop from
    // requesting multi-gigabyte QImages. Real captures retain full resolution
    // until the 256 MiB ARGB ceiling, then degrade uniformly.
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

    QImage result(QSize(int(pixelWidth), int(pixelHeight)), QImage::Format_RGB32);
    if (result.isNull()) return {};
    result.fill(Qt::black);   // physical gaps in an irregular virtual desktop

    QPainter painter(&result);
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
    // QPoint-based QRect includes both ends; use half-open drag geometry so a
    // 100-pixel mouse delta means exactly 100 logical pixels.
    const int left = std::min(start.x(), end.x());
    const int top = std::min(start.y(), end.y());
    const int right = std::max(start.x(), end.x());
    const int bottom = std::max(start.y(), end.y());
    return QRect(left, top, right - left, bottom - top).intersected(bounds);
}

class ScreenshotOverlay final : public QWidget {
    Q_OBJECT
public:
    ScreenshotOverlay(ScreenshotDesktop desktop, ScreenshotMode mode)
        : QWidget(nullptr), m_desktop(std::move(desktop)), m_mode(mode) {
        setObjectName(QStringLiteral("screenshotCaptureOverlay"));
        setWindowTitle(qtTrId("屏幕截图"));
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground, false);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(mode == ScreenshotMode::Region ? Qt::CrossCursor
                                                 : Qt::PointingHandCursor);
        setGeometry(m_desktop.geometry);
    }

signals:
    void accepted(const QRect& logicalRect);
    void rejected();

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        raise();
        activateWindow();
        setFocus(Qt::ActiveWindowFocusReason);
    }

    void closeEvent(QCloseEvent* event) override {
        if (!m_resolved) {
            m_resolved = true;
            emit rejected();
        }
        QWidget::closeEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Escape) {
            rejectAndClose();
            return;
        }
        if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return) {
            if (m_mode == ScreenshotMode::Region && validSelection()) {
                acceptAndClose(m_selection.translated(m_desktop.geometry.topLeft()));
            } else if (m_mode == ScreenshotMode::Window
                       && !m_windowTarget.isEmpty()) {
                acceptAndClose(m_windowTarget);
            }
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::RightButton) {
            rejectAndClose();
            return;
        }
        if (event->button() != Qt::LeftButton) return;
        if (m_mode == ScreenshotMode::Window) {
            updateWindowTarget();
            if (!m_windowTarget.isEmpty()) acceptAndClose(m_windowTarget);
            return;
        }
        m_dragging = true;
        m_dragStart = event->position().toPoint();
        m_selection = {};
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (m_mode == ScreenshotMode::Window) {
            Q_UNUSED(event);
            updateWindowTarget();
            update();
            return;
        }
        if (!m_dragging) return;
        m_selection = normalizedScreenshotRect(
            m_dragStart, event->position().toPoint(), rect());
        update();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (m_mode != ScreenshotMode::Region || event->button() != Qt::LeftButton
            || !m_dragging)
            return;
        m_dragging = false;
        m_selection = normalizedScreenshotRect(
            m_dragStart, event->position().toPoint(), rect());
        if (validSelection())
            acceptAndClose(m_selection.translated(m_desktop.geometry.topLeft()));
        else
            update();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (frame.image.isNull()) continue;
            painter.drawImage(QRect(frame.geometry.topLeft() - m_desktop.geometry.topLeft(),
                                    frame.geometry.size()),
                              frame.image);
        }

        QRect selected;
        if (m_mode == ScreenshotMode::Window)
            selected = m_windowTarget.translated(-m_desktop.geometry.topLeft());
        else
            selected = m_selection;

        QPainterPath shade;
        shade.addRect(rect());
        if (!selected.isEmpty()) {
            QPainterPath hole;
            hole.addRect(selected);
            shade = shade.subtracted(hole);
        }
        painter.fillPath(shade, QColor(9, 13, 22, 145));

        if (!selected.isEmpty()) {
            QPen cyan(QColor(58, 183, 216), 2);
            cyan.setCosmetic(true);
            painter.setPen(cyan);
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(selected.adjusted(0, 0, -1, -1));

            if (m_mode == ScreenshotMode::Region) {
                const QString dimensions = QStringLiteral("%1 × %2")
                                               .arg(selected.width())
                                               .arg(selected.height());
                const QRect textRect = painter.fontMetrics().boundingRect(dimensions)
                                           .adjusted(-8, -4, 8, 4)
                                           .translated(selected.left(),
                                                       std::max(4, selected.top() - 28));
                painter.fillRect(textRect, QColor(15, 18, 24, 220));
                painter.setPen(Qt::white);
                painter.drawText(textRect, Qt::AlignCenter, dimensions);
            }
        }

        const QString hint = m_mode == ScreenshotMode::Region
            ? qtTrId("拖动鼠标选择截图区域，Esc 取消")
            : qtTrId("移动鼠标选择窗口，单击捕获，Esc 取消");
        const QRect hintBounds = painter.fontMetrics().boundingRect(hint)
                                     .adjusted(-14, -8, 14, 8);
        QRect hintRect(QPoint((width() - hintBounds.width()) / 2,
                              height() - hintBounds.height() - 24),
                       hintBounds.size());
        painter.fillRect(hintRect, QColor(15, 18, 24, 220));
        painter.setPen(Qt::white);
        painter.drawText(hintRect, Qt::AlignCenter, hint);
    }

private:
    bool validSelection() const {
        return m_selection.width() >= kMinimumSelection
               && m_selection.height() >= kMinimumSelection;
    }

    void updateWindowTarget() {
        m_windowTarget = nativeWindowRectAtCursor().intersected(m_desktop.geometry);
    }

    void acceptAndClose(QRect logicalRect) {
        if (m_resolved) return;
        m_resolved = true;
        emit accepted(logicalRect.normalized().intersected(m_desktop.geometry));
        close();
    }

    void rejectAndClose() {
        if (m_resolved) return;
        m_resolved = true;
        emit rejected();
        close();
    }

    ScreenshotDesktop m_desktop;
    ScreenshotMode m_mode;
    QPoint m_dragStart;
    QRect m_selection;
    QRect m_windowTarget;
    bool m_dragging = false;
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
    ++m_generation;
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
    if (m_active) return false;   // key-repeat while the selector is open: no-op
    // A previous selector normally dies through deleteLater after its input
    // handler returns. A new invocation is a later event and can reap it now;
    // this also guarantees no plugin-owned widget survives a rapid restart.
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
    m_mode = mode;
    m_ownerWasVisible = m_owner && m_owner->isVisible();
    if (m_ownerWasVisible) m_owner->hide();
    const quint64 generation = ++m_generation;
    QTimer::singleShot(m_captureDelayMs, this,
                       [this, generation] { acquire(generation); });
    return true;
}

void ScreenshotCapture::acquire(quint64 generation) {
    if (!m_active || generation != m_generation) return;
    try {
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
        finishCapture(m_desktop.geometry);
        return;
    }

    auto* overlay = new ScreenshotOverlay(m_desktop, m_mode);
    m_overlay = overlay;
    connect(overlay, &ScreenshotOverlay::accepted, this,
            [this](const QRect& rect) { finishCapture(rect); });
    connect(overlay, &ScreenshotOverlay::rejected, this,
            &ScreenshotCapture::finishCancelled);
    connect(overlay, &QObject::destroyed, this, [this, overlay] {
        if (m_overlay == overlay) m_overlay = nullptr;
        // A platform may destroy the native window without delivering closeEvent.
        if (m_active) finishCancelled();
    });
    overlay->show();
}

void ScreenshotCapture::finishCapture(const QRect& logicalRect) {
    if (!m_active) return;
    const QImage image = m_desktop.crop(logicalRect);
    if (image.isNull()) {
        finishFailed(qtTrId("无法捕获所选区域"));
        return;
    }

    m_active = false;
    ++m_generation;
    m_desktop = {};
    if (m_overlay) {
        m_overlay->disconnect(this);
        m_overlay->close();
    }
    restoreOwner();
    emit captured(image);
}

void ScreenshotCapture::finishCancelled() {
    if (!m_active) return;
    m_active = false;
    ++m_generation;
    m_desktop = {};
    if (m_overlay) {
        m_overlay->disconnect(this);
        m_overlay->close();
    }
    restoreOwner();
    emit cancelled();
}

void ScreenshotCapture::finishFailed(const QString& message) {
    if (!m_active) return;
    m_active = false;
    ++m_generation;
    m_desktop = {};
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
        m_owner->raise();
        m_owner->activateWindow();
    }
    m_ownerWasVisible = false;
}

}  // namespace janus::ui

#include "ScreenshotCapture.moc"
