#include "ScreenshotCapture.h"

#include "janus/base/PerfTrace.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#include <QApplication>
#include <QClipboard>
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
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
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

ScreenshotDesktop grabDesktop() {
    janus::base::PerfScope perfScope("screenshot.grab_desktop");
    ScreenshotDesktop desktop;
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend) return desktop;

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
            desktop.frames.push_back(std::move(frame));
            desktop.geometry = desktop.geometry.isNull()
                                   ? frame.geometry
                                   : desktop.geometry.united(frame.geometry);
        }
        return desktop;
    }

    const janus::spi::PixelBuffer single = backend->captureDisplayOrPortal(false);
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
    QSize   physical;
    QString title;
    QString sourceApp;
    quint64 nativeWindowId = 0;
    bool    isSubElement = false;
};

WindowHit windowHitFromSpi(const janus::spi::WindowHitRect& rect) {
    WindowHit hit;
    hit.rect = QRect(rect.x, rect.y, rect.w, rect.h);
    const double scale = (std::isfinite(rect.scale) && rect.scale > 0.0) ? rect.scale : 1.0;
    hit.physical = QSize(qRound(double(rect.w) * scale), qRound(double(rect.h) * scale));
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
        if (!wh.rect.isEmpty())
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

WindowHit nativeWindowAtCursor() {
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend) return {};
    janus::spi::WindowHitRect rect;
    if (backend->windowAtCursor({}, rect))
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
        setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setFocusPolicy(Qt::StrongFocus);
        setFixedSize(210, 44);
        if (QScreen* scr = QGuiApplication::screenAt(QCursor::pos())) {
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

class ScreenshotOverlay final : public QWidget {
    Q_OBJECT
public:
    ScreenshotOverlay(ScreenshotDesktop desktop,
                      ScreenshotMode mode,
                      bool windowShadowDefault,
                      std::vector<WindowHit> windowSnapshot)
        : QWidget(nullptr),
          m_desktop(std::move(desktop)),
          m_mode(mode),
          m_windowShadow(windowShadowDefault),
          m_windowSnapshot(std::move(windowSnapshot)) {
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
        m_hintIcon = IconRepository::pixmap(
            mode == ScreenshotMode::Window ? QStringLiteral("win-max") : QStringLiteral("screenshot"),
            m_accent, 16);
    }

signals:
    void firstFramePainted();
    void accepted(const QRect& logicalRect,
                  janus::uikit::ScreenshotAction action,
                  quint64 nativeWindowId,
                  bool includeShadow,
                  const QString& sourceApp,
                  const QString& windowTitle);
    void rejected();

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        raise();
        activateWindow();
        setFocus(Qt::ActiveWindowFocusReason);
        m_cursor = mapFromGlobal(QCursor::pos());
        m_cursorInside = rect().contains(m_cursor);
        if (m_mode == ScreenshotMode::Window)
            updateWindowTarget();
        else if (m_mode == ScreenshotMode::Region) {
            updateAutoHoverTarget();
            sampleMagnifier();
        }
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
                if (m_mode == ScreenshotMode::Window)
                    updateWindowTarget();
                else
                    updateAutoHoverTarget();
                refresh();
                event->accept();
                return;
            }
        }
        QWidget::wheelEvent(event);
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Escape) {
            rejectAndClose();
            return;
        }
        if (event->key() == Qt::Key_Shift) {
            m_showRgbDecimal = !m_showRgbDecimal;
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
        if (m_mode == ScreenshotMode::Window && event->key() == Qt::Key_S
            && event->modifiers() == Qt::NoModifier) {
            m_windowShadow = !m_windowShadow;
            update(hintRect().adjusted(-4, -4, 4, 4));
            return;
        }

        const bool adjusting = m_mode == ScreenshotMode::Region && m_state == State::Adjust
                               && validSelection();

        // 1px arrow-key nudging for selection or cursor.
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right
            || event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
            const int dx = (event->key() == Qt::Key_Left) ? -1 : (event->key() == Qt::Key_Right ? 1 : 0);
            const int dy = (event->key() == Qt::Key_Up) ? -1 : (event->key() == Qt::Key_Down ? 1 : 0);
            if (adjusting) {
                if (event->modifiers() & Qt::ShiftModifier) {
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
                layoutToolbar();
                refresh();
            } else {
                QCursor::setPos(QCursor::pos() + QPoint(dx, dy));
            }
            return;
        }

        if (event->key() == Qt::Key_Enter || event->key() == Qt::Key_Return) {
            if (adjusting) {
                acceptSelection(ScreenshotAction::Annotate);
            } else if (m_mode == ScreenshotMode::Window && !m_window.rect.isEmpty()) {
                acceptAndClose(m_window.rect, ScreenshotAction::Annotate,
                               m_window.isSubElement ? 0 : m_window.nativeWindowId,
                               m_windowShadow, m_window.sourceApp, m_window.title);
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
            if (m_mode == ScreenshotMode::Region && m_state == State::Adjust) {
                // Right-click in Adjust state resets selection back to Idle auto-detect;
                // a second right-click exits capture (Snipaste/PixPin ergonomics).
                m_state = State::Idle;
                m_selection = {};
                m_toolbar = {};
                updateAutoHoverTarget();
                sampleMagnifier();
                refresh();
                return;
            }
            rejectAndClose();
            return;
        }
        if (event->button() != Qt::LeftButton) return;
        const QPoint pos = event->position().toPoint();
        if (m_mode == ScreenshotMode::Window) {
            updateWindowTarget();
            if (!m_window.rect.isEmpty()) {
                acceptAndClose(m_window.rect, ScreenshotAction::Annotate,
                               m_window.isSubElement ? 0 : m_window.nativeWindowId,
                               m_windowShadow, m_window.sourceApp, m_window.title);
            }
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
        m_copiedColorToast.clear();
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
                if (m_state == State::Adjust)
                    updateHoverCursor(pos);
                else
                    updateAutoHoverTarget();
                break;
        }
        if (m_state != State::Adjust) sampleMagnifier();
        else if (m_drag != Drag::None) layoutToolbar();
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
        if (drag == Drag::Create) {
            m_selection = normalizedScreenshotRect(m_dragStart, pos, rect());
            // Click-without-drag in Region mode snaps to auto-detected hovered window/element!
            if (!validSelection() && !m_autoHover.rect.isEmpty()) {
                m_selection = m_autoHover.rect.translated(-m_desktop.geometry.topLeft()).intersected(rect());
                m_capturedSourceApp = m_autoHover.sourceApp;
                m_capturedWindowTitle = m_autoHover.title;
            } else if (validSelection()) {
                resolveMetadataForSelection(m_selection);
            }
        }
        m_state = validSelection() ? State::Adjust : State::Idle;
        if (m_state == State::Idle) m_selection = {};
        layoutToolbar();
        updateHoverCursor(pos);
        refresh();
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (m_mode == ScreenshotMode::Region && m_state == State::Adjust
            && event->button() == Qt::LeftButton
            && m_selection.contains(event->position().toPoint()) && validSelection()) {
            acceptSelection(ScreenshotAction::Annotate);
        }
    }

    void paintEvent(QPaintEvent* event) override {
        Q_UNUSED(event);
        if (!m_firstPainted) {
            m_firstPainted = true;
            emit firstFramePainted();
        }

        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        for (const ScreenshotFrame& frame : m_desktop.frames) {
            if (frame.image.isNull()) continue;
            painter.drawImage(QRect(frame.geometry.topLeft() - m_desktop.geometry.topLeft(),
                                    frame.geometry.size()),
                              frame.image);
        }

        const QRect selected = activeHighlightRect();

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
            const bool isAutoPreview = (m_mode == ScreenshotMode::Region && m_state == State::Idle);
            const int w = (m_mode == ScreenshotMode::Window || isAutoPreview) ? 3 : 2;
            const Qt::PenStyle penStyle = isAutoPreview ? Qt::DashLine : Qt::SolidLine;
            painter.setPen(QPen(m_accent, w, penStyle, Qt::SquareCap, Qt::MiterJoin));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(QRectF(selected).adjusted(-w / 2.0, -w / 2.0, w / 2.0, w / 2.0));
            if (m_mode == ScreenshotMode::Window)
                paintWindowChip(painter, selected, m_window);
            else if (isAutoPreview)
                paintWindowChip(painter, selected, m_autoHover);
            else
                paintSizeChip(painter, selected);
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
    static constexpr int kMagW = 166;
    static constexpr int kMagH = 120;
    static constexpr int kMagFoot = 24;

    bool validSelection() const {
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

    void updateWindowTarget() {
        const QPoint globalPt = m_cursor + m_desktop.geometry.topLeft();
        if (m_preferSubElement) {
            m_window = queryUiElementAtGlobalPoint(globalPt);
        } else {
            m_window = hitSnapshotAtGlobal(globalPt);
            if (m_window.rect.isEmpty())
                m_window = nativeWindowAtCursor();
        }
        m_window.rect = m_window.rect.intersected(m_desktop.geometry);
    }

    void updateAutoHoverTarget() {
        if (!m_cursorInside) {
            m_autoHover = {};
            return;
        }
        const QPoint globalPt = m_cursor + m_desktop.geometry.topLeft();
        if (m_preferSubElement) {
            m_autoHover = queryUiElementAtGlobalPoint(globalPt);
        } else {
            m_autoHover = hitSnapshotAtGlobal(globalPt);
        }
        m_autoHover.rect = m_autoHover.rect.intersected(m_desktop.geometry);
    }

    void resolveMetadataForSelection(const QRect& localSel) {
        const QPoint globalCenter = localSel.center() + m_desktop.geometry.topLeft();
        const WindowHit hit = hitSnapshotAtGlobal(globalCenter);
        m_capturedSourceApp = hit.sourceApp;
        m_capturedWindowTitle = hit.title;
    }

    void acceptSelection(ScreenshotAction action) {
        resolveMetadataForSelection(m_selection);
        acceptAndClose(m_selection.translated(m_desktop.geometry.topLeft()),
                       action, 0, false, m_capturedSourceApp, m_capturedWindowTitle);
    }

    void acceptAndClose(QRect logicalRect,
                        ScreenshotAction action,
                        quint64 nativeWindowId,
                        bool includeShadow,
                        const QString& sourceApp,
                        const QString& windowTitle) {
        if (m_resolved) return;
        m_resolved = true;
        emit accepted(logicalRect.normalized().intersected(m_desktop.geometry),
                      action, nativeWindowId, includeShadow, sourceApp, windowTitle);
        close();
    }

    void rejectAndClose() {
        if (m_resolved) return;
        m_resolved = true;
        emit rejected();
        close();
    }

    QRect activeHighlightRect() const {
        if (m_mode == ScreenshotMode::Window)
            return m_window.rect.translated(-m_desktop.geometry.topLeft());
        if (m_state == State::Idle && !m_autoHover.rect.isEmpty())
            return m_autoHover.rect.translated(-m_desktop.geometry.topLeft());
        return m_selection;
    }

    void refresh() {
        const QRect sel = activeHighlightRect();
        const QRegion overlays = overlayRegion();
        QRegion dirty;
        if (overlays != m_lastOverlays) dirty = overlays.united(m_lastOverlays);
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
        if (!selected.isEmpty()) region += chipRect(selected).adjusted(-2, -2, 2, 2);
        if (m_state == State::Adjust) region += m_toolbar.adjusted(-2, -2, 2, 2);
        if (magnifierVisible()) region += magnifierRect().adjusted(-2, -2, 2, 2);
        region += hintRect().adjusted(-2, -2, 2, 2);
        return region;
    }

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
        const bool showWinTitle = (m_mode == ScreenshotMode::Window)
            || (m_mode == ScreenshotMode::Region && m_state == State::Idle && !m_autoHover.rect.isEmpty());
        if (showWinTitle) {
            const WindowHit& target = (m_mode == ScreenshotMode::Window) ? m_window : m_autoHover;
            const QFontMetrics title(m_uiBold);
            const QFontMetrics mono(m_mono);
            const int w = 24 + title.horizontalAdvance(elidedTitle(target)) + 8
                          + mono.horizontalAdvance(windowSizeText(target));
            return QRect(selected.left() + 12, selected.top() + 12, w, 26);
        }
        const QFontMetrics mono(m_mono);
        const int w = mono.horizontalAdvance(sizeText(selected)) + 16;
        const QRect screen = screenRectAt(selected.topLeft());
        int y = selected.top() - 30;
        if (y < screen.top() + 4) y = selected.top() + 6;
        return QRect(selected.left(), y, w, 24);
    }

    static QString windowSizeText(const WindowHit& w) {
        return QStringLiteral("%1 × %2").arg(w.physical.width()).arg(w.physical.height());
    }

    QString elidedTitle(const WindowHit& w) const {
        const QString raw = !w.title.isEmpty() ? w.title : w.sourceApp;
        return QFontMetrics(m_uiBold).elidedText(raw, Qt::ElideRight, 420);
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

    QString formattedMagnifierColor() const {
        if (m_showRgbDecimal) {
            return QStringLiteral("%1,%2,%3")
                .arg(m_magColor.red())
                .arg(m_magColor.green())
                .arg(m_magColor.blue());
        }
        return m_magColor.name(QColor::HexRgb).toUpper();
    }

    void sampleMagnifier() {
        m_magnified = {};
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
        if (m_mode == ScreenshotMode::Window) {
            return {{{}, qtTrId("单击捕获窗口")},
                    {QStringLiteral("S"), m_windowShadow ? qtTrId("圆角阴影:开") : qtTrId("圆角阴影:关")},
                    {qtTrId("滚轮"), qtTrId("控件/窗口")},
                    {QStringLiteral("Esc"), qtTrId("取消")}};
        }
        if (m_state == State::Adjust) {
            return {{{}, qtTrId("拖动手柄或方向键微调")},
                    {QStringLiteral("Enter"), qtTrId("完成")},
                    {QStringLiteral("Ctrl+C"), qtTrId("复制")},
                    {QStringLiteral("Esc"), qtTrId("取消")}};
        }
        return {{{}, qtTrId("拖动框选或单击吸附窗口")},
                {QStringLiteral("C"), qtTrId("复制色值")},
                {QStringLiteral("Shift"), qtTrId("HEX/RGB")},
                {QStringLiteral("Esc"), qtTrId("取消")}};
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

    void paintWindowChip(QPainter& p, const QRect& selected, const WindowHit& w) const {
        if (w.title.isEmpty() && w.sourceApp.isEmpty() && w.physical.isEmpty()) return;
        const QRect r = chipRect(selected);
        paintChipBackground(p, r, 6, 230);
        p.setFont(m_uiBold);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        const QString title = elidedTitle(w);
        const int tw = QFontMetrics(m_uiBold).horizontalAdvance(title);
        p.drawText(QRect(r.left() + 10, r.top(), tw, r.height()), Qt::AlignVCenter, title);
        p.setFont(m_mono);
        p.setPen(QColor(0xA9, 0xAC, 0xB5));
        p.drawText(QRect(r.left() + 10 + tw + 8, r.top(), r.width(), r.height()),
                   Qt::AlignVCenter, windowSizeText(w));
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
        const qreal cellW = qreal(kMagW) / 17.0;
        const qreal cellH = qreal(kMagH) / 12.0;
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

        const QRect foot(r.left() + 7, zoom.bottom() + 1, kMagW - 14, kMagFoot);
        p.setFont(m_monoSmall);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        if (!m_copiedColorToast.isEmpty()) {
            p.setPen(m_accent);
            p.drawText(foot, Qt::AlignCenter, qtTrId("已复制 %1").arg(m_copiedColorToast));
        } else {
            p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1,%2").arg(m_magPhys.x()).arg(m_magPhys.y()));
            const QString colorText = formattedMagnifierColor();
            const int cw = QFontMetrics(m_monoSmall).horizontalAdvance(colorText);
            p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, colorText);
            const QRect swatch(foot.right() - cw - 4 - 9, foot.center().y() - 4, 9, 9);
            p.fillRect(swatch, m_magColor);
            p.setPen(QPen(QColor(0xA9, 0xAC, 0xB5), 1));
            p.drawRect(swatch.adjusted(0, 0, -1, -1));
        }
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
    bool m_windowShadow = true;
    std::vector<WindowHit> m_windowSnapshot;
    State m_state = State::Idle;
    Drag m_drag = Drag::None;
    QPoint m_dragStart;
    QPoint m_moveOffset;
    QRect m_selection;
    QRect m_origin;
    int m_handle = -1;
    WindowHit m_window;
    WindowHit m_autoHover;
    bool m_preferSubElement = false;
    QString m_capturedSourceApp;
    QString m_capturedWindowTitle;
    QList<ToolButton> m_buttons;
    QRect m_toolbar;
    int m_hoverButton = -1;
    int m_pressedButton = -1;
    QPoint m_cursor;
    bool m_cursorInside = false;
    QImage m_magnified;
    QPoint m_magPhys;
    QColor m_magColor;
    bool m_showRgbDecimal = false;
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
    ++m_generation;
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

    m_latencyTimer.restart();
    m_ownerWasVisible = m_options.hideOwnerWindow && m_owner && m_owner->isVisible();
    if (m_ownerWasVisible)
        m_owner->hide();

    // Hotkey / background / non-hiding captures wait 0 ms (immediate next-tick acquire);
    // owner-hide captures wait only 25 ms (down from 120 ms) so window unmapping completes
    // without blocking or breaking async session cancellation semantics.
    const int delayMs = m_captureDelayOverridden
        ? m_captureDelayMs
        : (m_ownerWasVisible ? m_captureDelayMs : 0);
    QTimer::singleShot(delayMs, this, [this, generation] { acquire(generation); });
}

void ScreenshotCapture::acquire(quint64 generation) {
    if (!m_active || generation != m_generation) return;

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
        finishCapture(m_desktop.geometry, ScreenshotAction::Annotate);
        return;
    }

    auto* overlay = new ScreenshotOverlay(
        m_desktop, m_mode, m_options.windowIncludeShadow, std::move(windowSnapshot));
    m_overlay = overlay;
    connect(overlay, &ScreenshotOverlay::firstFramePainted, this, [this] {
        m_firstPaintLatencyMs = std::max<qint64>(1, m_latencyTimer.elapsed());
        janus::base::perfCounter("screenshot.hotkey_to_first_frame_ms", m_firstPaintLatencyMs);
    });
    connect(overlay, &ScreenshotOverlay::accepted, this,
            [this](const QRect& rect,
                   ScreenshotAction action,
                   quint64 nativeWindowId,
                   bool includeShadow,
                   const QString& sourceApp,
                   const QString& windowTitle) {
                finishCapture(rect, action, nativeWindowId, includeShadow, sourceApp, windowTitle);
            });
    connect(overlay, &ScreenshotOverlay::rejected, this,
            &ScreenshotCapture::finishCancelled);
    connect(overlay, &QObject::destroyed, this, [this, overlay] {
        if (m_overlay == overlay) m_overlay = nullptr;
        if (m_active) finishCancelled();
    });
    overlay->show();
}

void ScreenshotCapture::finishCapture(const QRect& logicalRect,
                                      ScreenshotAction action,
                                      quint64 targetNativeWindowId,
                                      bool includeWindowShadow,
                                      const QString& sourceApp,
                                      const QString& windowTitle) {
    if (!m_active) return;

    QImage image;
    if (targetNativeWindowId != 0) {
        if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
            const janus::spi::PixelBuffer winBuf = backend->captureWindow(
                targetNativeWindowId, includeWindowShadow, m_options.windowRoundedCorners);
            if (!winBuf.empty())
                image = imageFromPixelBuffer(winBuf);
        }
    }
    if (image.isNull())
        image = m_desktop.crop(logicalRect);
    if (image.isNull()) {
        finishFailed(qtTrId("无法捕获所选区域"));
        return;
    }

    m_lastOutcome.image            = image;
    m_lastOutcome.action           = action;
    m_lastOutcome.sourceApp        = sourceApp;
    m_lastOutcome.windowTitle      = windowTitle;
    m_lastOutcome.hasAlpha         = janus::core::JxlLosslessCodec::detectEffectiveAlpha(image);
    m_lastOutcome.captureLatencyMs = m_firstPaintLatencyMs > 0
        ? m_firstPaintLatencyMs
        : std::max<qint64>(1, m_latencyTimer.elapsed());

    m_active = false;
    ++m_generation;
    m_desktop = {};
    if (m_overlay) {
        m_overlay->disconnect(this);
        m_overlay->close();
    }
    restoreOwner();
    emit captureCompleted(m_lastOutcome);
    if (action == ScreenshotAction::Annotate) emit captured(image);
    else emit captureRequested(image, action);
}

void ScreenshotCapture::finishCancelled() {
    if (!m_active) return;
    m_active = false;
    ++m_generation;
    m_desktop = {};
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
    emit cancelled();
}

void ScreenshotCapture::finishFailed(const QString& message) {
    if (!m_active) return;
    m_active = false;
    ++m_generation;
    m_desktop = {};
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
        m_owner->raise();
        m_owner->activateWindow();
    }
    m_ownerWasVisible = false;
}

}  // namespace janus::uikit

#include "ScreenshotCapture.moc"
