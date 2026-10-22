#include "ScreenshotCapture.h"

#include "janus/core/ThemeTokens.h"
#include "janus/ui/IconRepository.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRegion>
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

// 窗口模式下光标处的目标:逻辑范围 + 原生像素尺寸 + 标题(B4-02 标签)。
struct WindowHit {
    QRect rect;
    QSize physical;
    QString title;
};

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

WindowHit nativeWindowAtCursor() {
    POINT cursor{};
    if (!GetCursorPos(&cursor)) return {};

    // EnumWindows is top-to-bottom z order. The selector itself belongs to this
    // process, so skip all of our HWNDs and pick the first real visible window.
    struct Search {
        POINT cursor;
        RECT rect{};
        HWND hwnd = nullptr;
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
            s->hwnd = hwnd;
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
    WindowHit hit;
    hit.rect = QRect(topLeft,
                     QSize(bottomRight.x() - topLeft.x(),
                           bottomRight.y() - topLeft.y()))
                   .normalized();
    hit.physical = QSize(search.rect.right - search.rect.left,
                         search.rect.bottom - search.rect.top);
    wchar_t title[256] = {};
    const int length = GetWindowTextW(search.hwnd, title, 256);
    hit.title = QString::fromWCharArray(title, std::max(0, length));
    return hit;
}
#else
WindowHit nativeWindowAtCursor() {
    // Qt has no cross-process top-level-window enumeration API. A screen-sized
    // target keeps Window mode useful and deterministic on non-Windows hosts.
    WindowHit hit;
    if (QScreen* screen = QGuiApplication::screenAt(QCursor::pos())) {
        hit.rect = screen->geometry();
        hit.physical = (QSizeF(hit.rect.size()) * screen->devicePixelRatio()).toSize();
    }
    return hit;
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
        setAccessibleName(qtTrId("屏幕截图"));
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground, false);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(mode == ScreenshotMode::Region ? Qt::CrossCursor
                                                 : Qt::PointingHandCursor);
        setGeometry(m_desktop.geometry);

        // B4-01/02 配色:遮罩强调色随主题(绿白 = 青,红黑 = 品红),芯片与工具条用画布浮层底。
        const bool dark = qApp && qApp->palette().color(QPalette::Window).lightness() < 128;
        const auto themeMode = dark ? plugin::ThemeMode::Dark : plugin::ThemeMode::Light;
        m_accent = core::chromeColor(core::ChromeToken::OverlayAccent, themeMode);
        m_accentInk = core::chromeColor(core::ChromeToken::OverlayAccentInk, themeMode);
        m_mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Cascadia Mono"),
                            QStringLiteral("Consolas")});
        m_mono.setPixelSize(12);
        m_monoSmall = m_mono;
        m_monoSmall.setPixelSize(10);
        m_ui.setFamilies({QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Segoe UI")});
        m_ui.setPixelSize(12);
        m_uiBold = m_ui;
        m_uiBold.setWeight(QFont::DemiBold);

        m_buttons = {
            {ScreenshotAction::Copy, false, qtTrId("复制"), QStringLiteral("Ctrl+C"), QStringLiteral("copy")},
            {ScreenshotAction::Annotate, false, qtTrId("标注"), QStringLiteral("Enter"), QStringLiteral("annotate")},
            {ScreenshotAction::Save, false, qtTrId("保存…"), QStringLiteral("Ctrl+S"), QStringLiteral("save")},
            {ScreenshotAction::Annotate, true, qtTrId("取消"), QStringLiteral("Esc"), QStringLiteral("close")}};
        for (ToolButton& b : m_buttons) {
            const QColor ink = b.action == ScreenshotAction::Annotate && !b.cancel
                ? m_accentInk : QColor(0xF2, 0xF2, 0xF4);
            b.pixmap = IconRepository::pixmap(b.icon, ink, 15);
        }
        // 提示条图标也只渲染一次(空闲时每次移动都会重画提示条)。
        m_hintIcon = IconRepository::pixmap(
            mode == ScreenshotMode::Window ? QStringLiteral("win-max") : QStringLiteral("screenshot"),
            m_accent, 16);
    }

signals:
    void accepted(const QRect& logicalRect, janus::ui::ScreenshotAction action);
    void rejected();

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        raise();
        activateWindow();
        setFocus(Qt::ActiveWindowFocusReason);
        m_cursor = mapFromGlobal(QCursor::pos());
        m_cursorInside = rect().contains(m_cursor);
        if (m_mode == ScreenshotMode::Region) sampleMagnifier();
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

    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Escape) {
            rejectAndClose();
            return;
        }
        const bool adjusting = m_mode == ScreenshotMode::Region && m_state == State::Adjust
                               && validSelection();
        if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return) {
            if (adjusting) {
                acceptSelection(ScreenshotAction::Annotate);
            } else if (m_mode == ScreenshotMode::Window && !m_window.rect.isEmpty()) {
                acceptAndClose(m_window.rect, ScreenshotAction::Annotate);
            }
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
        if (event->button() == Qt::RightButton) {
            rejectAndClose();
            return;
        }
        if (event->button() != Qt::LeftButton) return;
        const QPoint pos = event->position().toPoint();
        if (m_mode == ScreenshotMode::Window) {
            updateWindowTarget();
            if (!m_window.rect.isEmpty()) acceptAndClose(m_window.rect, ScreenshotAction::Annotate);
            return;
        }
        if (m_state == State::Adjust) {
            m_pressedButton = buttonAt(pos);
            if (m_pressedButton >= 0) return;
            m_handle = handleAt(pos);
            if (m_handle >= 0) {
                m_drag = Drag::Resize;
                m_origin = m_selection;
                return;
            }
            if (m_selection.contains(pos)) {
                m_drag = Drag::Move;
                m_moveOffset = pos - m_selection.topLeft();
                return;
            }
        }
        // 空白处按下 = 重新框选
        m_state = State::Dragging;
        m_drag = Drag::Create;
        m_dragStart = pos;
        m_selection = {};
        refresh();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        const QPoint pos = event->position().toPoint();
        m_cursor = pos;
        m_cursorInside = true;
        if (m_mode == ScreenshotMode::Window) {
            updateWindowTarget();
            refresh();
            return;
        }
        switch (m_drag) {
            case Drag::Create:
                m_selection = normalizedScreenshotRect(m_dragStart, pos, rect());
                break;
            case Drag::Resize:
                m_selection = resized(m_origin, m_handle, pos);
                break;
            case Drag::Move: {
                QPoint topLeft = pos - m_moveOffset;
                topLeft.setX(std::clamp(topLeft.x(), 0, std::max(0, width() - m_selection.width())));
                topLeft.setY(std::clamp(topLeft.y(), 0, std::max(0, height() - m_selection.height())));
                m_selection.moveTopLeft(topLeft);
                break;
            }
            case Drag::None:
                if (m_state == State::Adjust) updateHoverCursor(pos);
                break;
        }
        if (m_state != State::Adjust) sampleMagnifier();
        else if (m_drag != Drag::None) layoutToolbar();   // 拉伸 / 移动时工具条跟着走
        refresh();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (m_mode != ScreenshotMode::Region || event->button() != Qt::LeftButton) return;
        const QPoint pos = event->position().toPoint();
        if (m_pressedButton >= 0) {
            const int pressed = std::exchange(m_pressedButton, -1);
            if (buttonAt(pos) == pressed) {
                const ToolButton& b = m_buttons.at(pressed);
                if (b.cancel) rejectAndClose();
                else acceptSelection(b.action);
            }
            return;
        }
        const Drag drag = std::exchange(m_drag, Drag::None);
        if (drag == Drag::Create)
            m_selection = normalizedScreenshotRect(m_dragStart, pos, rect());
        // 松手后进入调整态:选区留着,出现手柄与工具条(B4-01 adjust)。
        m_state = validSelection() ? State::Adjust : State::Idle;
        if (m_state == State::Idle) m_selection = {};
        layoutToolbar();
        updateHoverCursor(pos);
        refresh();
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        // 双击选区 = Enter(进入标注)
        if (m_mode == ScreenshotMode::Region && m_state == State::Adjust
            && event->button() == Qt::LeftButton
            && m_selection.contains(event->position().toPoint()) && validSelection()) {
            acceptSelection(ScreenshotAction::Annotate);
        }
    }

    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (frame.image.isNull()) continue;
            painter.drawImage(QRect(frame.geometry.topLeft() - m_desktop.geometry.topLeft(),
                                    frame.geometry.size()),
                              frame.image);
        }

        const QRect selected = m_mode == ScreenshotMode::Window
            ? m_window.rect.translated(-m_desktop.geometry.topLeft()) : m_selection;

        // 选区外压暗 50%;另一块显示器没有选区,整屏压暗。
        QPainterPath shade;
        shade.addRect(rect());
        if (!selected.isEmpty()) {
            QPainterPath hole;
            hole.addRect(selected);
            shade = shade.subtracted(hole);
        }
        painter.fillPath(shade, QColor(0, 0, 0, 128));
        painter.setRenderHint(QPainter::Antialiasing, true);

        if (!selected.isEmpty()) {
            // 描边画在选区外侧:区域 2px、窗口 3px。
            const int w = m_mode == ScreenshotMode::Window ? 3 : 2;
            painter.setPen(QPen(m_accent, w, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(selected).adjusted(-w / 2.0, -w / 2.0, w / 2.0, w / 2.0));
            if (m_mode == ScreenshotMode::Region) paintSizeChip(painter, selected);
            else paintWindowChip(painter, selected);
        }
        if (m_mode == ScreenshotMode::Region && m_state == State::Adjust) {
            paintHandles(painter);
            paintToolbar(painter);
        }
        if (magnifierVisible()) paintMagnifier(painter);
        paintHint(painter);
    }

private:
    enum class State { Idle, Dragging, Adjust };
    enum class Drag { None, Create, Resize, Move };
    struct ToolButton {
        ScreenshotAction action;
        bool cancel;
        QString label;
        QString key;
        QString icon;
        QPixmap pixmap;
        QRect rect;
    };
    struct HintPart {
        QString key;
        QString text;
    };

    static constexpr int kHandle = 10;
    static constexpr int kMagW = 150;
    static constexpr int kMagH = 120;
    static constexpr int kMagFoot = 22;

    bool validSelection() const {
        return m_selection.width() >= kMinimumSelection
               && m_selection.height() >= kMinimumSelection;
    }

    void updateWindowTarget() {
        m_window = nativeWindowAtCursor();
        m_window.rect = m_window.rect.intersected(m_desktop.geometry);
    }

    void acceptSelection(ScreenshotAction action) {
        acceptAndClose(m_selection.translated(m_desktop.geometry.topLeft()), action);
    }

    void acceptAndClose(QRect logicalRect, ScreenshotAction action) {
        if (m_resolved) return;
        m_resolved = true;
        emit accepted(logicalRect.normalized().intersected(m_desktop.geometry), action);
        close();
    }

    void rejectAndClose() {
        if (m_resolved) return;
        m_resolved = true;
        emit rejected();
        close();
    }

    QRect selectedRect() const {
        return m_mode == ScreenshotMode::Window
            ? m_window.rect.translated(-m_desktop.geometry.topLeft()) : m_selection;
    }

    // 只重画变动的部分(规则 5):选区只重画新旧边框之间的一圈(内部像素没变),
    // 再加上芯片 / 工具条 / 放大镜 / 提示条的新旧位置;什么都没变就不重画。
    void refresh() {
        const QRect sel = selectedRect();
        const QRegion overlays = overlayRegion();
        QRegion dirty;
        if (overlays != m_lastOverlays) dirty = overlays.united(m_lastOverlays);
        // 状态切换(拖动 → 调整)时手柄出现在边框上,即使选区没动也要重画那一圈。
        if (sel != m_lastSel || m_state != m_lastState) {
            const auto outer = [](const QRect& r) {
                return r.isEmpty() ? QRegion() : QRegion(r.adjusted(-kHandle, -kHandle, kHandle, kHandle));
            };
            QRegion ring = outer(sel).united(outer(m_lastSel));
            if (!sel.isEmpty() && !m_lastSel.isEmpty()) {
                const QRect inner = sel.adjusted(kHandle, kHandle, -kHandle, -kHandle)
                    .intersected(m_lastSel.adjusted(kHandle, kHandle, -kHandle, -kHandle));
                if (!inner.isEmpty()) ring -= inner;
            }
            dirty += ring;
            // 重叠在选区内部的浮层也要补画
            dirty += overlays.united(m_lastOverlays);
        }
        if (!dirty.isEmpty()) update(dirty);
        m_lastSel = sel;
        m_lastOverlays = overlays;
        m_lastState = m_state;
    }

    QRegion overlayRegion() const {
        QRegion region;
        const QRect selected = selectedRect();
        if (!selected.isEmpty()) region += chipRect(selected).adjusted(-2, -2, 2, 2);
        if (m_state == State::Adjust) region += m_toolbar.adjusted(-2, -2, 2, 2);
        if (magnifierVisible()) region += magnifierRect().adjusted(-2, -2, 2, 2);
        region += hintRect().adjusted(-2, -2, 2, 2);
        return region;
    }

    // ---- 几何 ----
    QRect screenRectAt(const QPoint& local) const {
        const QPoint global = local + m_desktop.geometry.topLeft();
        for (const ScreenshotFrame& frame : m_desktop.frames)
            if (frame.geometry.contains(global))
                return frame.geometry.translated(-m_desktop.geometry.topLeft());
        return rect();
    }

    qreal dprFor(const QRect& local) const {
        const QRect global = local.translated(m_desktop.geometry.topLeft());
        qreal dpr = 1.0;
        for (const ScreenshotFrame& frame : m_desktop.frames)
            if (!frame.image.isNull() && frame.geometry.intersects(global))
                dpr = std::max(dpr, saneDpr(frame));
        return dpr;
    }

    QString sizeText(const QRect& selected) const {
        const qreal dpr = dprFor(selected);
        return QStringLiteral("%1 × %2").arg(qRound(selected.width() * dpr))
                                         .arg(qRound(selected.height() * dpr));
    }

    QRect chipRect(const QRect& selected) const {
        if (m_mode == ScreenshotMode::Window) {
            const QFontMetrics title(m_uiBold);
            const QFontMetrics mono(m_mono);
            const int w = 20 + title.horizontalAdvance(elidedTitle()) + 8
                          + mono.horizontalAdvance(windowSizeText());
            return QRect(selected.left() + 12, selected.top() + 12, w, 26);
        }
        const QFontMetrics mono(m_mono);
        const int w = mono.horizontalAdvance(sizeText(selected)) + 16;
        const QRect screen = screenRectAt(selected.topLeft());
        int y = selected.top() - 30;
        if (y < screen.top() + 4) y = selected.top() + 6;   // 贴屏幕顶边时放进选区内
        return QRect(selected.left(), y, w, 24);
    }

    QString windowSizeText() const {
        return QStringLiteral("%1 × %2").arg(m_window.physical.width()).arg(m_window.physical.height());
    }

    QString elidedTitle() const {
        return QFontMetrics(m_uiBold).elidedText(m_window.title, Qt::ElideRight, 420);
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
            if (std::abs(pos.x() - points[i].x()) <= kHandle - 2
                && std::abs(pos.y() - points[i].y()) <= kHandle - 2)
                return i;
        return -1;
    }

    QRect resized(const QRect& origin, int handle, const QPoint& pos) const {
        int l = origin.left(), t = origin.top();
        int r = origin.left() + origin.width(), b = origin.top() + origin.height();
        // 0 TL  1 T  2 TR  3 L  4 R  5 BL  6 B  7 BR
        if (handle == 0 || handle == 3 || handle == 5) l = pos.x();
        if (handle == 2 || handle == 4 || handle == 7) r = pos.x();
        if (handle == 0 || handle == 1 || handle == 2) t = pos.y();
        if (handle == 5 || handle == 6 || handle == 7) b = pos.y();
        return normalizedScreenshotRect(QPoint(l, t), QPoint(r, b), rect());
    }

    void updateHoverCursor(const QPoint& pos) {
        if (m_mode != ScreenshotMode::Region || m_state != State::Adjust) {
            setCursor(Qt::CrossCursor);
            return;
        }
        const int hover = buttonAt(pos);
        if (hover != m_hoverButton) {
            m_hoverButton = hover;
            update(m_toolbar.adjusted(-2, -2, 2, 2));
        }
        if (hover >= 0) { setCursor(Qt::PointingHandCursor); return; }
        switch (handleAt(pos)) {
            case 0: case 7: setCursor(Qt::SizeFDiagCursor); return;
            case 2: case 5: setCursor(Qt::SizeBDiagCursor); return;
            case 1: case 6: setCursor(Qt::SizeVerCursor); return;
            case 3: case 4: setCursor(Qt::SizeHorCursor); return;
            default: break;
        }
        setCursor(m_selection.contains(pos) ? Qt::SizeAllCursor : Qt::CrossCursor);
    }

    // 工具条贴选区右下(下方放不下就放上方,再不行放进选区内)。
    void layoutToolbar() {
        if (m_state != State::Adjust) { m_toolbar = {}; return; }
        const QFontMetrics ui(m_ui);
        const QFontMetrics mono(m_monoSmall);
        int x = 4;
        for (ToolButton& b : m_buttons) {
            const int w = 10 + 15 + 6 + ui.horizontalAdvance(b.label) + 6 + mono.horizontalAdvance(b.key) + 10;
            b.rect = QRect(x, 4, w, 30);
            x += w + 2;
        }
        const QSize size(x - 2 + 4, 38);
        const QRect screen = screenRectAt(m_selection.center());
        const int right = m_selection.left() + m_selection.width();
        const int bottom = m_selection.top() + m_selection.height();
        int left = std::max(screen.left() + 4, right - size.width());
        int top = bottom + 10;
        if (top + size.height() > screen.bottom() - 4) top = m_selection.top() - 10 - size.height();
        if (top < screen.top() + 4) top = bottom - 10 - size.height();
        m_toolbar = QRect(QPoint(left, top), size);
        for (ToolButton& b : m_buttons) b.rect.translate(m_toolbar.topLeft());
    }

    int buttonAt(const QPoint& pos) const {
        if (m_state != State::Adjust || !m_toolbar.contains(pos)) return -1;
        for (int i = 0; i < m_buttons.size(); ++i)
            if (m_buttons[i].rect.contains(pos)) return i;
        return -1;
    }

    bool magnifierVisible() const {
        return m_mode == ScreenshotMode::Region && m_state != State::Adjust && m_cursorInside
               && !m_magnified.isNull();
    }

    QRect magnifierRect() const {
        const QRect screen = screenRectAt(m_cursor);
        const QSize size(kMagW, kMagH + kMagFoot);
        int x = m_cursor.x() + 20;
        int y = m_cursor.y() + 20;
        if (x + size.width() > screen.right()) x = m_cursor.x() - 20 - size.width();
        if (y + size.height() > screen.bottom()) y = m_cursor.y() - 20 - size.height();
        return QRect(QPoint(x, y), size);
    }

    // 放大镜取样:光标处 15 × 12 个物理像素放大 10 倍(B4-01 drag)。
    void sampleMagnifier() {
        m_magnified = {};
        const QPoint global = m_cursor + m_desktop.geometry.topLeft();
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (frame.image.isNull() || !frame.geometry.contains(global)) continue;
            const qreal dpr = saneDpr(frame);
            const QPoint phys(int(std::floor((global.x() - frame.geometry.left()) * dpr)),
                              int(std::floor((global.y() - frame.geometry.top()) * dpr)));
            const QRect source(phys.x() - 7, phys.y() - 6, 15, 12);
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
        if (m_mode == ScreenshotMode::Window)
            return {{{}, qtTrId("移动鼠标选择窗口，单击捕获，Esc 取消")}};
        if (m_state == State::Adjust)
            return {{{}, qtTrId("拖动手柄调整选区")},
                    {QStringLiteral("Enter"), qtTrId("进入标注")},
                    {QStringLiteral("Esc"), qtTrId("取消")}};
        return {{{}, qtTrId("拖动鼠标选择截图区域，Esc 取消")}};
    }

    QRect hintRect() const {
        const QFontMetrics ui(m_ui);
        const QFontMetrics mono(m_monoSmall);
        int w = 16 + 16;
        for (const HintPart& part : hintParts()) {
            w += 12 + ui.horizontalAdvance(part.text);
            if (!part.key.isEmpty()) w += mono.horizontalAdvance(part.key) + 10 + 6;
        }
        w += 16;
        const QRect screen = screenRectAt(m_cursorInside ? m_cursor : QPoint(width() / 2, height() / 2));
        return QRect(screen.left() + (screen.width() - w) / 2, screen.bottom() - 60 - 34, w, 34);
    }

    // ---- 绘制 ----
    void paintChipBackground(QPainter& p, const QRect& r, qreal radius, int alpha) const {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, alpha));
        p.drawRoundedRect(r, radius, radius);
    }

    void paintSizeChip(QPainter& p, const QRect& selected) const {
        const QRect r = chipRect(selected);
        paintChipBackground(p, r, 6, 224);
        p.setFont(m_mono);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(r, Qt::AlignCenter, sizeText(selected));
    }

    void paintWindowChip(QPainter& p, const QRect& selected) const {
        if (m_window.title.isEmpty() && m_window.physical.isEmpty()) return;
        const QRect r = chipRect(selected);
        paintChipBackground(p, r, 6, 230);
        p.setFont(m_uiBold);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        const QString title = elidedTitle();
        const int tw = QFontMetrics(m_uiBold).horizontalAdvance(title);
        p.drawText(QRect(r.left() + 10, r.top(), tw, r.height()), Qt::AlignVCenter, title);
        p.setFont(m_mono);
        p.setPen(QColor(0xA9, 0xAC, 0xB5));
        p.drawText(QRect(r.left() + 10 + tw + 8, r.top(), r.width(), r.height()),
                   Qt::AlignVCenter, windowSizeText());
    }

    void paintHandles(QPainter& p) const {
        p.setBrush(Qt::white);
        p.setPen(QPen(m_accent, 1.5));
        for (const QPoint& pt : handlePoints())
            p.drawRect(QRectF(pt.x() - kHandle / 2.0, pt.y() - kHandle / 2.0, kHandle, kHandle));
    }

    void paintToolbar(QPainter& p) const {
        if (m_toolbar.isEmpty()) return;
        paintChipBackground(p, m_toolbar, 10, 235);
        for (int i = 0; i < m_buttons.size(); ++i) {
            const ToolButton& b = m_buttons[i];
            const bool primary = b.action == ScreenshotAction::Annotate && !b.cancel;
            if (primary || i == m_hoverButton) {
                p.setPen(Qt::NoPen);
                p.setBrush(primary ? m_accent : QColor(255, 255, 255, 30));
                p.drawRoundedRect(b.rect, 7, 7);
            }
            const QColor ink = primary ? m_accentInk : QColor(0xF2, 0xF2, 0xF4);
            int x = b.rect.left() + 10;
            p.drawPixmap(QRect(x, b.rect.center().y() - 7, 15, 15), b.pixmap);
            x += 15 + 6;
            p.setFont(primary ? m_uiBold : m_ui);
            p.setPen(ink);
            const int lw = QFontMetrics(primary ? m_uiBold : m_ui).horizontalAdvance(b.label);
            p.drawText(QRect(x, b.rect.top(), lw, b.rect.height()), Qt::AlignVCenter, b.label);
            x += lw + 6;
            QColor keyInk = ink;
            keyInk.setAlphaF(0.75);
            p.setFont(m_monoSmall);
            p.setPen(keyInk);
            p.drawText(QRect(x, b.rect.top(), b.rect.right() - x, b.rect.height()),
                       Qt::AlignVCenter, b.key);
        }
    }

    void paintMagnifier(QPainter& p) const {
        const QRect r = magnifierRect();
        QPainterPath clip;
        clip.addRoundedRect(r, 10, 10);
        p.save();
        p.setClipPath(clip, Qt::IntersectClip);
        p.fillRect(r, QColor(18, 20, 23, 235));
        const QRect zoom(r.topLeft(), QSize(kMagW, kMagH));
        p.setRenderHint(QPainter::SmoothPixmapTransform, false);
        p.drawImage(zoom, m_magnified);
        p.setPen(QPen(QColor(0, 0, 0, 30), 1));
        for (int x = zoom.left() + 10; x < zoom.right(); x += 10) p.drawLine(x, zoom.top(), x, zoom.bottom());
        for (int y = zoom.top() + 10; y < zoom.bottom(); y += 10) p.drawLine(zoom.left(), y, zoom.right(), y);
        // 当前像素:深色 + 白色双描边
        const QRectF cell(zoom.left() + 70, zoom.top() + 60, 10, 10);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0x12, 0x17, 0x22), 1.5));
        p.drawRect(cell);
        p.setPen(QPen(Qt::white, 1));
        p.drawRect(cell.adjusted(-1.5, -1.5, 1.5, 1.5));
        // 底行:物理坐标 · 色块 + 十六进制
        const QRect foot(r.left() + 8, zoom.bottom() + 1, kMagW - 16, kMagFoot);
        p.setFont(m_monoSmall);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("%1, %2").arg(m_magPhys.x()).arg(m_magPhys.y()));
        const QString hex = m_magColor.name(QColor::HexRgb).toUpper();
        const int hw = QFontMetrics(m_monoSmall).horizontalAdvance(hex);
        p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, hex);
        const QRect swatch(foot.right() - hw - 4 - 9, foot.center().y() - 4, 9, 9);
        p.fillRect(swatch, m_magColor);
        p.setPen(QPen(QColor(0xA9, 0xAC, 0xB5), 1));
        p.drawRect(swatch.adjusted(0, 0, -1, -1));
        p.restore();
    }

    void paintHint(QPainter& p) const {
        const QRect r = hintRect();
        paintChipBackground(p, r, r.height() / 2.0, 230);
        int x = r.left() + 16;
        p.drawPixmap(QRect(x, r.center().y() - 8, 16, 16), m_hintIcon);
        x += 16;
        const QFontMetrics ui(m_ui);
        const QFontMetrics mono(m_monoSmall);
        bool first = true;
        for (const HintPart& part : hintParts()) {
            x += 12;
            if (!part.key.isEmpty()) {
                const QRect cap(x, r.center().y() - 9, mono.horizontalAdvance(part.key) + 10, 18);
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(QColor(242, 242, 244, 90), 1));
                p.drawRoundedRect(QRectF(cap).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
                p.setFont(m_monoSmall);
                p.setPen(QColor(0xF2, 0xF2, 0xF4));
                p.drawText(cap, Qt::AlignCenter, part.key);
                x += cap.width() + 6;
            }
            p.setFont(m_ui);
            p.setPen(first ? QColor(0xF2, 0xF2, 0xF4) : QColor(0xA9, 0xAC, 0xB5));
            const int tw = ui.horizontalAdvance(part.text);
            p.drawText(QRect(x, r.top(), tw, r.height()), Qt::AlignVCenter, part.text);
            x += tw;
            first = false;
        }
    }

    ScreenshotDesktop m_desktop;
    ScreenshotMode m_mode;
    State m_state = State::Idle;
    Drag m_drag = Drag::None;
    QPoint m_dragStart;
    QPoint m_moveOffset;
    QRect m_selection;
    QRect m_origin;
    int m_handle = -1;
    WindowHit m_window;
    QList<ToolButton> m_buttons;
    QRect m_toolbar;
    int m_hoverButton = -1;
    int m_pressedButton = -1;
    QPoint m_cursor;
    bool m_cursorInside = false;
    QImage m_magnified;
    QPoint m_magPhys;
    QColor m_magColor;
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
            [this](const QRect& rect, ScreenshotAction action) { finishCapture(rect, action); });
    connect(overlay, &ScreenshotOverlay::rejected, this,
            &ScreenshotCapture::finishCancelled);
    connect(overlay, &QObject::destroyed, this, [this, overlay] {
        if (m_overlay == overlay) m_overlay = nullptr;
        // A platform may destroy the native window without delivering closeEvent.
        if (m_active) finishCancelled();
    });
    overlay->show();
}

void ScreenshotCapture::finishCapture(const QRect& logicalRect, ScreenshotAction action) {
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
    if (action == ScreenshotAction::Annotate) emit captured(image);
    else emit captureRequested(image, action);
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
