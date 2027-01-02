#include "janus/uikit/PinWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/ScreenshotLibraryStore.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include "janus/uikit/PinWindowManager.h"
#include "janus/uikit/PngClipboardExporter.h"
#include "janus/uikit/ScreenshotPostPipeline.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/uikit/UiKitPlatformRegistry.h"

#include <QAbstractButton>
#include <QAction>
#include <QBuffer>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QImageWriter>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScreen>
#include <QShowEvent>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <limits>

namespace janus::uikit {

namespace {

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

QRect screenBoundsForGlobalPoint(const QPoint& pt) {
    if (QScreen* scr = QGuiApplication::screenAt(pt))
        return scr->availableGeometry();
    if (QScreen* pri = QGuiApplication::primaryScreen())
        return pri->availableGeometry();
    return QRect(0, 0, 3840, 2160);
}

void bindTopLevelWidgetToScreenForRect(QWidget* widget, const QRect& targetGlobalRect) {
    if (!widget)
        return;
    QScreen* scr = QGuiApplication::screenAt(targetGlobalRect.center());
    if (!scr)
        scr = QGuiApplication::screenAt(targetGlobalRect.topLeft());
    if (!scr) {
        qint64 bestOverlap = -1;
        qint64 bestDistSq = std::numeric_limits<qint64>::max();
        const QPoint center = targetGlobalRect.center();
        for (QScreen* candidate : QGuiApplication::screens()) {
            if (!candidate || candidate->geometry().isEmpty())
                continue;
            const QRect cg = candidate->geometry();
            const QRect inter = cg.intersected(targetGlobalRect);
            const qint64 area = inter.isEmpty() ? 0 : qint64(inter.width()) * inter.height();
            const int dx = (center.x() < cg.left()) ? (cg.left() - center.x())
                         : (center.x() > cg.right() ? (center.x() - cg.right()) : 0);
            const int dy = (center.y() < cg.top())  ? (cg.top() - center.y())
                         : (center.y() > cg.bottom() ? (center.y() - cg.bottom()) : 0);
            const qint64 d2 = qint64(dx) * dx + qint64(dy) * dy;
            if (area > bestOverlap || (area == bestOverlap && d2 < bestDistSq)) {
                bestOverlap = area;
                bestDistSq = d2;
                scr = candidate;
            }
        }
    }
    if (!scr)
        return;
    widget->winId();
    if (QWindow* wh = widget->windowHandle()) {
        if (wh->screen() != scr)
            wh->setScreen(scr);
    }
}

void bindTopLevelWidgetToScreenAt(QWidget* widget, const QPoint& globalPt) {
    bindTopLevelWidgetToScreenForRect(widget, QRect(globalPt, QSize(1, 1)));
}

}  // namespace

// ---- PinUnlockPillWindow ----

PinUnlockPillWindow::PinUnlockPillWindow(QWidget* parent)
    : QWidget(parent,
              Qt::Tool | Qt::FramelessWindowHint
                  | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
    setObjectName(QStringLiteral("pinUnlockPillWindow"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_QuitOnClose, false);
    setProperty("janusSurvivesTrayResidency", true);
    setFixedSize(24, 24);
    setCursor(Qt::PointingHandCursor);
    setToolTip(qtTrId("解除贴图鼠标穿透"));
    setAccessibleName(qtTrId("解除贴图鼠标穿透"));
}

PinUnlockPillWindow::~PinUnlockPillWindow() = default;

void PinUnlockPillWindow::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        event->accept();
        emit unlockClicked();
        return;
    }
    QWidget::mousePressEvent(event);
}

void PinUnlockPillWindow::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QWidget::enterEvent(event);
}

void PinUnlockPillWindow::leaveEvent(QEvent* event) {
    m_hovered = false;
    update();
    QWidget::leaveEvent(event);
}

void PinUnlockPillWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const auto mode = janus::plugin::themeMode();
    const QColor accent = chromeColor(ChromeToken::OverlayAccent, mode);

    p.setPen(QPen(accent, m_hovered ? 1.8 : 1.2));
    p.setBrush(m_hovered ? QColor(24, 30, 38, 245) : QColor(18, 20, 24, 224));
    p.drawRoundedRect(QRectF(1.0, 1.0, width() - 2.0, height() - 2.0), 7.0, 7.0);

    const QPixmap icon = IconRepository::pixmap(QStringLiteral("unlock"), accent, 14);
    if (!icon.isNull()) {
        p.drawPixmap(QRect(5, 5, 14, 14), icon);
    }
}

// ---- PinWindow ----

PinWindow::PinWindow(const QImage& rawBaseImage,
                     const VectorAnnotationDoc& initialAnnotations,
                     janus::base::IConfigStore* config,
                     QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      m_rawBase(janus::core::JxlLosslessCodec::normalizeToStraightRgba(rawBaseImage)),
      m_annotationDoc(initialAnnotations),
      m_config(config) {
    setObjectName(QStringLiteral("pinWindow"));
    setWindowTitle(qtTrId("置顶贴图"));
    setAccessibleName(qtTrId("置顶贴图"));
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_DeleteOnClose, true);
    setAttribute(Qt::WA_QuitOnClose, false);
    setProperty("janusSurvivesTrayResidency", true);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);

    if (!m_rawBase.isNull()
        && std::isfinite(m_rawBase.devicePixelRatio())
        && m_rawBase.devicePixelRatio() > 0.0) {
        m_baseDpr = m_rawBase.devicePixelRatio();
    } else {
        m_baseDpr = 1.0;
    }
    m_hasBaseAlpha = janus::core::JxlLosslessCodec::detectEffectiveAlpha(m_rawBase);

    const int m = shadowMargin();
    resize(scaledContentSize(m_scale) + QSize(2 * m, 2 * m));
}

PinWindow::~PinWindow() {
    if (m_inlineTextEdit) {
        m_inlineTextEdit->disconnect(this);
        delete m_inlineTextEdit.data();
    }
    if (m_unlockPill) {
        auto* pill = m_unlockPill.data();
        m_unlockPill = nullptr;
        pill->disconnect(this);
        pill->hide();
        delete pill;
    }
    if (m_annotationBarHost) {
        auto* host = m_annotationBarHost.data();
        m_annotationBarHost = nullptr;
        m_annotationBar = nullptr;
        host->disconnect(this);
        host->hide();
        delete host;
    }
}

QSizeF PinWindow::baseLogicalSize() const noexcept {
    if (m_rawBase.isNull())
        return QSizeF(64.0, 48.0);
    return QSizeF(std::max<qreal>(1.0, m_rawBase.width() / m_baseDpr),
                  std::max<qreal>(1.0, m_rawBase.height() / m_baseDpr));
}

QSize PinWindow::scaledContentSize(qreal scale) const noexcept {
    const QSizeF base = baseLogicalSize();
    return QSize(std::max(4, qRound(base.width() * scale)),
                 std::max(4, qRound(base.height() * scale)));
}

qreal PinWindow::clampScale(qreal requested) const noexcept {
    if (!std::isfinite(requested))
        return 1.0;
    qreal s = std::clamp(requested, kMinZoomScale, kMaxZoomScale);
    const QSizeF base = baseLogicalSize();
    const qreal maxEdge = std::max(base.width(), base.height());
    if (maxEdge * s > 16384.0)
        s = std::max(kMinZoomScale, 16384.0 / maxEdge);
    return s;
}

int PinWindow::shadowMargin() const noexcept {
    return m_shadowEnabled ? 10 : 1;
}

QRect PinWindow::contentRect() const noexcept {
    const int m = shadowMargin();
    return QRect(QPoint(m, m), scaledContentSize(m_scale));
}

QPoint PinWindow::widgetToImagePos(const QPoint& localPos) const noexcept {
    if (m_rawBase.isNull())
        return {};
    const QRect cr = contentRect();
    if (cr.width() <= 0 || cr.height() <= 0)
        return {};
    const qreal rx = qreal(localPos.x() - cr.left()) / qreal(cr.width());
    const qreal ry = qreal(localPos.y() - cr.top()) / qreal(cr.height());
    const int ix = std::clamp(static_cast<int>(std::lround(rx * (m_rawBase.width() - 1))),
                              0, std::max(0, m_rawBase.width() - 1));
    const int iy = std::clamp(static_cast<int>(std::lround(ry * (m_rawBase.height() - 1))),
                              0, std::max(0, m_rawBase.height() - 1));
    return QPoint(ix, iy);
}

void PinWindow::invalidateCompositedCache() {
    m_cacheDirty = true;
}

void PinWindow::ensureCompositedCache() const {
    if (!m_cacheDirty && !m_compositedCache.isNull())
        return;
    m_compositedCache = m_annotationDoc.flatten(m_rawBase);
    m_cacheDirty = false;
}

QImage PinWindow::compositedImage() const {
    ensureCompositedCache();
    return m_compositedCache;
}

void PinWindow::setAnnotationDoc(const VectorAnnotationDoc& doc) {
    m_annotationDoc = doc;
    m_selectedItemId = -1;
    invalidateCompositedCache();
    if (m_annotationBar) {
        m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
        m_annotationBar->syncStyleFromSelectedItem(nullptr);
    }
    update();
    emit annotationsModified();
}

void PinWindow::moveContentTopLeftToGlobal(const QPoint& globalContentTopLeft) {
    const int m = shadowMargin();
    const QSize contentSz = scaledContentSize(m_scale);
    bindTopLevelWidgetToScreenForRect(this, QRect(globalContentTopLeft, contentSz));
    const QSize targetSize = contentSz + QSize(2 * m, 2 * m);
    setGeometry(QRect(globalContentTopLeft - QPoint(m, m), targetSize));
    syncCompanionWindowsGeometry();
}

void PinWindow::setZoomScale(qreal scale) {
    const QRect cr = contentRect();
    const QPointF globalCenter = mapToGlobal(cr.center());
    zoomAtGlobalPos(scale, globalCenter);
}

void PinWindow::zoomAtGlobalPos(qreal newScale, const QPointF& globalAnchor) {
    const qreal clamped = clampScale(newScale);
    const int m = shadowMargin();
    const QPointF oldContentTopLeft = QPointF(pos()) + QPointF(m, m);
    const QPointF imageLogicalPt = (globalAnchor - oldContentTopLeft) / m_scale;

    m_scale = clamped;
    m_compactMode = false;

    const QPointF newContentTopLeft = globalAnchor - imageLogicalPt * m_scale;
    const QSize newSize = scaledContentSize(m_scale) + QSize(2 * m, 2 * m);
    setGeometry(QRect(QPoint(qRound(newContentTopLeft.x()) - m,
                             qRound(newContentTopLeft.y()) - m),
                      newSize));
    syncCompanionWindowsGeometry();
    update();
    emit zoomScaleChanged(m_scale);
}

void PinWindow::setPinOpacity(qreal opacity) {
    if (!std::isfinite(opacity))
        return;
    const qreal clamped = std::clamp(opacity, kMinOpacity, kMaxOpacity);
    if (qFuzzyCompare(m_opacity, clamped))
        return;
    m_opacity = clamped;
    update();
    emit pinOpacityChanged(m_opacity);
}

void PinWindow::toggleCompactOrActualSize() {
    const QPointF centerAnchor = mapToGlobal(contentRect().center());
    if (m_compactMode) {
        m_compactMode = false;
        zoomAtGlobalPos(1.0, centerAnchor);
        return;
    }
    if (std::abs(m_scale - 1.0) > 0.01) {
        zoomAtGlobalPos(1.0, centerAnchor);
        return;
    }

    const QSizeF base = baseLogicalSize();
    const qreal maxDim = std::max<qreal>(1.0, std::max(base.width(), base.height()));
    const qreal compactTarget = std::clamp(std::min<qreal>(0.45, 130.0 / maxDim), 0.15, 0.60);
    zoomAtGlobalPos(compactTarget, centerAnchor);
    m_compactMode = true;
}

void PinWindow::setShadowEnabled(bool enabled) {
    if (m_shadowEnabled == enabled)
        return;
    const QPoint globalContentTl = mapToGlobal(contentRect().topLeft());
    m_shadowEnabled = enabled;
    const int m = shadowMargin();
    setGeometry(QRect(globalContentTl - QPoint(m, m),
                      scaledContentSize(m_scale) + QSize(2 * m, 2 * m)));
    syncCompanionWindowsGeometry();
    update();
}

void PinWindow::applyNativeCaptureExclusion(QWidget* target, bool excluded) {
    if (!target)
        return;
    const auto backend = UiKitPlatformRegistry::screenCaptureBackend();
    if (!backend)
        return;
    const auto handle = makeWidgetNativeHandle(target);
    if (handle.kind != janus::spi::NativeWindowHandle::Kind::None && handle.handle != 0) {
        backend->setWindowExcludedFromCapture(handle, excluded);
        // Pins / companion tool windows must survive app deactivation and tray
        // residency (macOS NSPanel hidesOnDeactivate=YES would auto-hide them).
        backend->configurePersistentFloatingWindow(handle);
    }
}

void PinWindow::setExcludedFromCapture(bool excluded) {
    m_excludedFromCapture = excluded;
    if (isVisible()) {
        applyNativeCaptureExclusion(this, m_excludedFromCapture);
        if (m_unlockPill && m_unlockPill->isVisible())
            applyNativeCaptureExclusion(m_unlockPill.data(), m_excludedFromCapture);
    }
}

void PinWindow::applyNativeClickThrough(bool clickThrough) {
    setAttribute(Qt::WA_TransparentForMouseEvents, clickThrough);
    bool appliedNative = false;
    if (const auto backend = UiKitPlatformRegistry::screenCaptureBackend()) {
        const auto handle = makeWidgetNativeHandle(this);
        if (handle.kind != janus::spi::NativeWindowHandle::Kind::None && handle.handle != 0) {
            appliedNative = backend->setWindowClickThrough(handle, clickThrough);
        }
    }
    if (!appliedNative) {
        if (QWindow* wh = windowHandle()) {
            wh->setFlag(Qt::WindowTransparentForInput, clickThrough);
        }
    }
}

void PinWindow::setClickThrough(bool enabled) {
    if (m_clickThrough == enabled)
        return;
    if (enabled && m_annotating)
        setAnnotating(false);

    m_clickThrough = enabled;
    applyNativeClickThrough(m_clickThrough);

    if (m_clickThrough) {
        if (!m_unlockPill) {
            m_unlockPill = new PinUnlockPillWindow(nullptr);
            connect(m_unlockPill.data(), &PinUnlockPillWindow::unlockClicked, this, [this] {
                setClickThrough(false);
            });
        }
        syncCompanionWindowsGeometry();
        if (isVisible()) {
            m_unlockPill->show();
            m_unlockPill->raise();
            applyNativeCaptureExclusion(m_unlockPill.data(), m_excludedFromCapture);
        }
    } else if (m_unlockPill) {
        m_unlockPill->hide();
    }

    update();
    emit clickThroughChanged(m_clickThrough);
}

void PinWindow::restoreCanvasFocus() {
    if (!isVisible() || m_clickThrough)
        return;
    activateWindow();
    if (m_inlineTextEdit && m_inlineTextEdit->isVisible()) {
        m_inlineTextEdit->setFocus(Qt::OtherFocusReason);
        return;
    }
    setFocus(Qt::OtherFocusReason);
}

void PinWindow::ensureAnnotationBar() {
    if (m_annotationBarHost && m_annotationBar)
        return;

    auto* host = new QWidget(nullptr,
                             Qt::Tool | Qt::FramelessWindowHint
                                 | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    host->setObjectName(QStringLiteral("pinAnnotationBarHost"));
    host->setAttribute(Qt::WA_TranslucentBackground, true);
    host->setAttribute(Qt::WA_ShowWithoutActivating, true);
    host->setAttribute(Qt::WA_QuitOnClose, false);
    host->setProperty("janusSurvivesTrayResidency", true);
    host->setFocusPolicy(Qt::NoFocus);
    auto* lay = new QVBoxLayout(host);
    lay->setContentsMargins(0, 0, 0, 0);

    auto* bar = new InlineAnnotationBar(host, m_config);
    bar->setActionVisible(InlineBarAction::Pin, false);
    bar->setActionVisible(InlineBarAction::OpenViewer, false);
    bar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
    lay->addWidget(bar);

    host->installEventFilter(this);
    for (QWidget* child : host->findChildren<QWidget*>()) {
        child->setFocusPolicy(Qt::NoFocus);
        child->installEventFilter(this);
    }

    connect(bar, &InlineAnnotationBar::activeToolChanged, this,
            [this](std::optional<VectorAnnotationType> tool) {
                commitInlineTextInput();
                if (tool.has_value())
                    m_selectedItemId = -1;
                syncCompanionWindowsGeometry();
                restoreCanvasFocus();
                update();
            });
    connect(bar, &InlineAnnotationBar::styleChanged, this,
            [this](const VectorToolStyle& style) {
                if (m_selectedItemId >= 0) {
                    if (const VectorAnnotationItem* cur = m_annotationDoc.item(m_selectedItemId)) {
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
                        if (m_annotationDoc.updateItem(m_selectedItemId, next)) {
                            invalidateCompositedCache();
                            m_annotationBar->setUndoRedoEnabled(
                                m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                            update();
                            emit annotationsModified();
                        }
                    }
                }
                if (m_inlineTextEdit && m_inlineTextEdit->isVisible()) {
                    const int fontPx = std::clamp(
                        qRound(style.fontPointSize * m_scale / m_baseDpr), 11, 48);
                    m_inlineTextEdit->setStyleSheet(QStringLiteral(
                        "QLineEdit { background:rgba(18,22,30,224); color:%1; border:1px solid %1;"
                        " border-radius:4px; padding:2px 6px; font-size:%2px; }")
                        .arg(style.color.name())
                        .arg(fontPx));
                    const QRect cr = contentRect();
                    const int boxH = std::max(28, fontPx + 10);
                    QRect geo = m_inlineTextEdit->geometry();
                    geo.setHeight(boxH);
                    geo.moveTop(std::clamp(geo.top(), cr.top(), std::max(cr.top(), cr.bottom() - boxH)));
                    m_inlineTextEdit->setGeometry(geo);
                }
                syncCompanionWindowsGeometry();
                restoreCanvasFocus();
            });
    connect(bar, &InlineAnnotationBar::undoRequested, this, [this] {
        commitInlineTextInput();
        m_annotationDoc.undo();
        if (m_selectedItemId >= 0 && !m_annotationDoc.item(m_selectedItemId))
            m_selectedItemId = -1;
        invalidateCompositedCache();
        if (m_annotationBar) {
            m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            m_annotationBar->syncStyleFromSelectedItem(m_annotationDoc.item(m_selectedItemId));
        }
        restoreCanvasFocus();
        update();
        emit annotationsModified();
    });
    connect(bar, &InlineAnnotationBar::redoRequested, this, [this] {
        commitInlineTextInput();
        m_annotationDoc.redo();
        invalidateCompositedCache();
        if (m_annotationBar) {
            m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
        }
        restoreCanvasFocus();
        update();
        emit annotationsModified();
    });
    connect(bar, &InlineAnnotationBar::actionTriggered, this, [this](InlineBarAction action) {
        commitInlineTextInput();
        switch (action) {
        case InlineBarAction::Save:
            promptSaveAs();
            break;
        case InlineBarAction::Cancel:
            setAnnotating(false);
            break;
        case InlineBarAction::CopyDone:
            copyPngToClipboard();
            persistAnnotationsToLibrary();
            setAnnotating(false);
            break;
        case InlineBarAction::ScrollCapture:
        case InlineBarAction::RecognizeOcrQr:
        case InlineBarAction::Pin:
        case InlineBarAction::OpenViewer:
            break;
        }
    });

    m_annotationBarHost = host;
    m_annotationBar = bar;
}

void PinWindow::setAnnotating(bool enabled) {
    if (m_annotating == enabled)
        return;
    if (enabled && m_clickThrough)
        setClickThrough(false);

    commitInlineTextInput();
    m_annotating = enabled;
    m_drawingItem = false;
    m_movingItem = false;

    if (m_annotating) {
        ensureAnnotationBar();
        if (!m_annotationBar->activeTool().has_value())
            m_annotationBar->setActiveTool(VectorAnnotationType::Rect);
        syncCompanionWindowsGeometry();
        if (isVisible()) {
            m_annotationBarHost->show();
            m_annotationBarHost->raise();
            applyNativeCaptureExclusion(m_annotationBarHost.data(), m_excludedFromCapture);
            restoreCanvasFocus();
        }
    } else {
        m_selectedItemId = -1;
        if (m_annotationBarHost)
            m_annotationBarHost->hide();
        restoreCanvasFocus();
    }
    update();
}

void PinWindow::syncCompanionWindowsGeometry() {
    const QRect cr = contentRect();
    const QRect globalContent(mapToGlobal(cr.topLeft()), cr.size());
    const QRect screenBounds = screenBoundsForGlobalPoint(globalContent.center());

    if (m_unlockPill) {
        bindTopLevelWidgetToScreenAt(m_unlockPill.data(), globalContent.center());
        int px = globalContent.right() - m_unlockPill->width() - 3;
        int py = globalContent.top() + 4;
        px = std::clamp(px, screenBounds.left() + 2,
                        std::max(screenBounds.left() + 2, screenBounds.right() - m_unlockPill->width() - 2));
        py = std::clamp(py, screenBounds.top() + 2,
                        std::max(screenBounds.top() + 2, screenBounds.bottom() - m_unlockPill->height() - 2));
        m_unlockPill->move(px, py);
    }

    if (m_annotationBarHost && m_annotationBar && m_annotating) {
        bindTopLevelWidgetToScreenAt(m_annotationBarHost.data(), globalContent.center());
        m_annotationBar->adjustSize();
        m_annotationBarHost->adjustSize();
        const QSize sz = m_annotationBar->sizeHint().expandedTo(m_annotationBar->minimumSizeHint());
        m_annotationBarHost->resize(sz);

        int bx = globalContent.right() - sz.width() + 1;
        bx = std::clamp(bx, screenBounds.left() + 4,
                        std::max(screenBounds.left() + 4, screenBounds.right() - sz.width() - 4));
        int by = globalContent.bottom() + 8;
        if (by + sz.height() > screenBounds.bottom() - 4) {
            const int above = globalContent.top() - 8 - sz.height();
            by = (above >= screenBounds.top() + 4)
                ? above
                : std::max(screenBounds.top() + 4, globalContent.bottom() - sz.height() - 8);
        }
        m_annotationBarHost->move(bx, by);
    }
}

void PinWindow::setLibraryBinding(qint64 recordId,
                                  const QString& archivedOrigPath,
                                  const QString& databasePath,
                                  const QString& libraryRootDir) {
    m_libraryRecordId  = recordId;
    m_archivedOrigPath = archivedOrigPath;
    m_libraryDbPath    = databasePath;
    m_libraryRootDir   = libraryRootDir;
}

bool PinWindow::copyPngToClipboard() const {
    return PngClipboardExporter::copyRgbaImageToClipboard(compositedImage());
}

bool PinWindow::exportToFile(const QString& targetPath, QString* errorOut) const {
    const QImage img = compositedImage();
    if (img.isNull() || targetPath.trimmed().isEmpty()) {
        if (errorOut) *errorOut = QStringLiteral("Empty image or target export path.");
        return false;
    }

    const QString ext = QFileInfo(targetPath).suffix().toLower();
    QByteArray encoded;
    if (ext == QStringLiteral("jpg") || ext == QStringLiteral("jpeg")
        || ext == QStringLiteral("webp")) {
        QBuffer buf(&encoded);
        if (!buf.open(QIODevice::WriteOnly)) {
            if (errorOut) *errorOut = QStringLiteral("Failed to open export buffer.");
            return false;
        }
        QImageWriter writer(&buf, ext == QStringLiteral("webp") ? QByteArrayLiteral("webp") : QByteArrayLiteral("jpg"));
        writer.setQuality(92);
        if (!writer.write(img)) {
            if (errorOut) *errorOut = writer.errorString();
            return false;
        }
    } else {
        if (janus::core::JxlLosslessCodec::encodeLosslessPng(img, encoded, 60, errorOut)
            != janus::core::JxlCodecStatus::Ok) {
            return false;
        }
    }

    QSaveFile save(targetPath);
    if (!save.open(QIODevice::WriteOnly)
        || save.write(encoded) != encoded.size()
        || !save.commit()) {
        save.cancelWriting();
        if (errorOut) *errorOut = save.errorString();
        return false;
    }
    return true;
}

bool PinWindow::persistAnnotationsToLibrary(QString* errorOut) {
    if (m_libraryRecordId <= 0 || m_libraryDbPath.trimmed().isEmpty())
        return false;

    janus::core::ScreenshotLibraryStore store(m_libraryDbPath);
    if (!store.open(errorOut))
        return false;

    const QString newJson = m_annotationDoc.hasVisibleItems() || !m_annotationDoc.isEmpty()
        ? m_annotationDoc.toJson()
        : QString{};
    QString newThumbPath;
    if (!m_libraryRootDir.trimmed().isEmpty() && !m_archivedOrigPath.trimmed().isEmpty()) {
        const QString stem = QFileInfo(m_archivedOrigPath).completeBaseName();
        newThumbPath = ScreenshotPostPipeline::generateThumbnailFile(
            compositedImage(), m_libraryRootDir, stem);
    }
    return store.updateAnnotation(m_libraryRecordId, newJson, newThumbPath, errorOut);
}

void PinWindow::requestOpenInViewer() {
    persistAnnotationsToLibrary();
    emit openInViewerRequested(m_archivedOrigPath, compositedImage());
}

void PinWindow::requestLocateInLibrary() {
    persistAnnotationsToLibrary();
    emit locateInLibraryRequested(m_libraryRecordId, m_archivedOrigPath);
}

void PinWindow::promptSaveAs() {
    const QString target = QFileDialog::getSaveFileName(
        this, qtTrId("保存贴图"),
        QStringLiteral("pinned_screenshot.png"),
        qtTrId("PNG 无损图片 (*.png);;JPEG 图片 (*.jpg *.jpeg);;WebP 图片 (*.webp)"));
    if (!target.isEmpty())
        exportToFile(target);
    restoreCanvasFocus();
}

VectorAnnotationItem PinWindow::buildDraftItem(const QVector<QPoint>& pts) const {
    VectorAnnotationItem it;
    const VectorAnnotationType t = (m_annotationBar && m_annotationBar->activeTool().has_value())
        ? *m_annotationBar->activeTool()
        : VectorAnnotationType::Rect;
    const VectorToolStyle st = m_annotationBar
        ? m_annotationBar->currentStyle()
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

void PinWindow::beginInlineTextInput(const QPoint& imagePos,
                                     int editItemId,
                                     const QString& initialText) {
    commitInlineTextInput();
    m_pendingTextImgPos = imagePos;
    m_editingTextItemId = editItemId;

    if (!m_inlineTextEdit) {
        m_inlineTextEdit = new QLineEdit(this);
        m_inlineTextEdit->setObjectName(QStringLiteral("pinInlineTextEdit"));
        m_inlineTextEdit->installEventFilter(this);
        connect(m_inlineTextEdit.data(), &QLineEdit::returnPressed,
                this, &PinWindow::commitInlineTextInput);
    }

    VectorToolStyle st = m_annotationBar
        ? m_annotationBar->currentStyle()
        : VectorToolStyle::defaultForTool(VectorAnnotationType::Text);
    if (const auto* existing = m_annotationDoc.item(editItemId)) {
        st.color = existing->color;
        st.fontPointSize = existing->fontPointSize;
    }
    const QRect cr = contentRect();
    const int lx = cr.left() + qRound(double(imagePos.x()) / std::max(1, m_rawBase.width()) * cr.width());
    const int ly = cr.top() + qRound(double(imagePos.y()) / std::max(1, m_rawBase.height()) * cr.height());

    const int fontPx = std::clamp(qRound(st.fontPointSize * m_scale / m_baseDpr), 11, 48);
    const int boxH = std::max(28, fontPx + 10);
    m_inlineTextEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background:rgba(18,22,30,224); color:%1; border:1px solid %1;"
        " border-radius:4px; padding:2px 6px; font-size:%2px; }")
        .arg(st.color.name())
        .arg(fontPx));
    const int boxW = std::clamp(cr.right() - lx - 4, 96, 260);
    m_inlineTextEdit->setGeometry(std::max(cr.left(), std::min(lx, cr.right() - boxW)),
                                  std::clamp(ly - boxH / 2, cr.top(), std::max(cr.top(), cr.bottom() - boxH)),
                                  boxW, boxH);
    m_inlineTextEdit->setText(initialText);
    if (!initialText.isEmpty())
        m_inlineTextEdit->selectAll();
    m_inlineTextEdit->show();
    m_inlineTextEdit->raise();
    m_inlineTextEdit->setFocus();
}

void PinWindow::commitInlineTextInput() {
    if (!m_inlineTextEdit || !m_inlineTextEdit->isVisible())
        return;
    const int editingId = std::exchange(m_editingTextItemId, -1);
    const QString text = m_inlineTextEdit->text().trimmed();
    m_inlineTextEdit->hide();
    if (isVisible() && !m_clickThrough)
        setFocus(Qt::OtherFocusReason);
    if (editingId >= 0) {
        if (const auto* cur = m_annotationDoc.item(editingId)) {
            bool mutated = false;
            if (text.isEmpty()) {
                mutated = m_annotationDoc.removeItem(editingId);
                if (m_selectedItemId == editingId)
                    m_selectedItemId = -1;
            } else {
                VectorAnnotationItem next = *cur;
                next.text = text;
                mutated = m_annotationDoc.updateItem(editingId, next);
                m_selectedItemId = editingId;
            }
            if (mutated) {
                invalidateCompositedCache();
                if (m_annotationBar)
                    m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                update();
                emit annotationsModified();
            }
        }
        return;
    }
    if (text.isEmpty())
        return;

    VectorAnnotationItem it = buildDraftItem({m_pendingTextImgPos});
    it.type = VectorAnnotationType::Text;
    it.text = text;
    m_selectedItemId = m_annotationDoc.addItem(it);
    invalidateCompositedCache();
    if (m_annotationBar)
        m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
    update();
    emit annotationsModified();
}

void PinWindow::cancelInlineTextInput() {
    if (!m_inlineTextEdit || !m_inlineTextEdit->isVisible())
        return;
    m_editingTextItemId = -1;
    m_inlineTextEdit->clear();
    m_inlineTextEdit->hide();
    if (isVisible() && !m_clickThrough)
        setFocus(Qt::OtherFocusReason);
    update();
}

bool PinWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_inlineTextEdit && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            commitInlineTextInput();
            ke->accept();
            return true;
        }
        if (ke->key() == Qt::Key_Escape) {
            cancelInlineTextInput();
            ke->accept();
            return true;
        }
    }
    if (m_annotationBarHost
        && (watched == m_annotationBarHost
            || m_annotationBarHost->isAncestorOf(qobject_cast<QWidget*>(watched)))) {
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
            QCoreApplication::sendEvent(this, event);
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease) {
            const auto* btn = qobject_cast<QAbstractButton*>(watched);
            if (!btn || !btn->isEnabled())
                restoreCanvasFocus();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PinWindow::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    applyNativeCaptureExclusion(this, m_excludedFromCapture);
    if (m_clickThrough) {
        applyNativeClickThrough(true);
        if (m_unlockPill) {
            syncCompanionWindowsGeometry();
            m_unlockPill->show();
            m_unlockPill->raise();
            applyNativeCaptureExclusion(m_unlockPill.data(), m_excludedFromCapture);
        }
    }
    if (m_annotating && m_annotationBarHost) {
        syncCompanionWindowsGeometry();
        m_annotationBarHost->show();
        m_annotationBarHost->raise();
        applyNativeCaptureExclusion(m_annotationBarHost.data(), m_excludedFromCapture);
        restoreCanvasFocus();
    }
}

void PinWindow::hideEvent(QHideEvent* event) {
    if (m_unlockPill)
        m_unlockPill->hide();
    if (m_annotationBarHost)
        m_annotationBarHost->hide();
    QWidget::hideEvent(event);
}

void PinWindow::closeEvent(QCloseEvent* event) {
    commitInlineTextInput();
    persistAnnotationsToLibrary();
    if (m_unlockPill)
        m_unlockPill->hide();
    if (m_annotationBarHost)
        m_annotationBarHost->hide();
    emit pinClosing(this);
    QWidget::closeEvent(event);
}

void PinWindow::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    syncCompanionWindowsGeometry();
}

void PinWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    syncCompanionWindowsGeometry();
}

void PinWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setOpacity(m_opacity);

    const QRect cr = contentRect();

    // Soft drop shadow rings for opaque rectangular screenshots; skip when m_rawBase already
    // carries RGBA transparency (e.g., independent window capture with rounded corners & drop
    // shadow, or transparent clipboard stickers) and clip out cr so rings never tint inside cr.
    if (m_shadowEnabled && !m_hasBaseAlpha) {
        p.save();
        QPainterPath ringClip;
        ringClip.addRect(rect());
        QPainterPath hole;
        hole.addRect(cr);
        p.setClipPath(ringClip.subtracted(hole));
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        constexpr int kAlphas[5] = {10, 18, 28, 42, 60};
        for (int i = 0; i < 5; ++i) {
            const int spread = 9 - i * 2;
            p.setBrush(QColor(0, 0, 0, kAlphas[i]));
            p.drawRoundedRect(QRectF(cr).adjusted(-spread, -spread + 2, spread, spread + 2),
                              4.0 + spread * 0.4, 4.0 + spread * 0.4);
        }
        p.restore();
    }

    QImage toDraw = compositedImage();
    if (m_drawingItem && !m_drawPathImg.isEmpty()) {
        VectorAnnotationDoc previewDoc = m_annotationDoc;
        previewDoc.addItem(buildDraftItem(m_drawPathImg));
        toDraw = previewDoc.flatten(m_rawBase);
    }

    if (!toDraw.isNull()) {
        p.save();
        const bool pixelCrisp = isPixelGridSamplingActive();
        p.setRenderHint(QPainter::SmoothPixmapTransform, !pixelCrisp);
        p.drawImage(cr, toDraw);

        if (pixelCrisp && m_scale >= 5.5 && m_rawBase.width() > 0 && m_rawBase.height() > 0) {
            const qreal stepX = qreal(cr.width()) / qreal(m_rawBase.width());
            const qreal stepY = qreal(cr.height()) / qreal(m_rawBase.height());
            if (stepX >= 5.0 && stepY >= 5.0) {
                p.setPen(QPen(QColor(128, 128, 128, 52), 1.0));
                for (int ix = 1; ix < m_rawBase.width(); ++ix) {
                    const qreal x = cr.left() + ix * stepX;
                    p.drawLine(QPointF(x, cr.top()), QPointF(x, cr.bottom()));
                }
                for (int iy = 1; iy < m_rawBase.height(); ++iy) {
                    const qreal y = cr.top() + iy * stepY;
                    p.drawLine(QPointF(cr.left(), y), QPointF(cr.right(), y));
                }
            }
        }

        if (m_annotating && m_selectedItemId >= 0) {
            p.save();
            p.translate(cr.topLeft());
            const qreal sx = qreal(cr.width()) / std::max(1, m_rawBase.width());
            const qreal sy = qreal(cr.height()) / std::max(1, m_rawBase.height());
            p.scale(sx, sy);
            m_annotationDoc.paintSelectionFrame(p, m_selectedItemId, 1.0 / std::max<qreal>(0.1, sx));
            p.restore();
        }
        p.restore();
    }

    // Crisp hairline / status border (suppress idle rectangular outline around RGBA captures
    // that already carry transparent rounded corners / drop shadow, while preserving active
    // annotation and click-through status indicators).
    if (m_annotating || m_clickThrough || !m_hasBaseAlpha) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        const auto mode = janus::plugin::themeMode();
        const QColor borderCol = m_annotating
            ? chromeColor(ChromeToken::OverlayAccent, mode)
            : (m_clickThrough ? QColor(0x2E, 0xA8, 0xD8, 160) : QColor(255, 255, 255, 68));
        p.setPen(QPen(borderCol, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(cr.adjusted(0, 0, -1, -1));
        p.restore();
    }
}

void PinWindow::wheelEvent(QWheelEvent* event) {
    if (m_clickThrough) {
        QWidget::wheelEvent(event);
        return;
    }

    qreal steps = 0.0;
    if (!event->angleDelta().isNull())
        steps = event->angleDelta().y() / 120.0;
    else if (!event->pixelDelta().isNull())
        steps = event->pixelDelta().y() / 60.0;

    if (std::abs(steps) < 1e-4) {
        QWidget::wheelEvent(event);
        return;
    }

    if (event->modifiers() & Qt::ControlModifier) {
        setPinOpacity(m_opacity + steps * 0.08);
    } else {
        const qreal factor = std::pow(1.15, steps);
        zoomAtGlobalPos(m_scale * factor, event->globalPosition());
    }
    event->accept();
}

void PinWindow::mousePressEvent(QMouseEvent* event) {
    if (m_clickThrough || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    commitInlineTextInput();
    const QPoint localPos = event->position().toPoint();
    const QRect cr = contentRect();

    if (m_annotating && cr.contains(localPos)) {
        const QPoint imgPos = widgetToImagePos(localPos);
        const auto activeTool = m_annotationBar ? m_annotationBar->activeTool() : std::nullopt;

        if (!activeTool.has_value()) {
            const int hitId = m_annotationDoc.hitTest(imgPos);
            m_selectedItemId = hitId;
            if (m_annotationBar)
                m_annotationBar->syncStyleFromSelectedItem(m_annotationDoc.item(hitId));
            if (hitId >= 0) {
                m_movingItem = true;
                m_moveLastImg = imgPos;
                m_activeMoveMergeId = m_moveMergeCounter++;
                update();
                return;
            }
            update();
        } else if (*activeTool == VectorAnnotationType::StepNumber) {
            VectorAnnotationItem it = buildDraftItem({imgPos});
            it.type = VectorAnnotationType::StepNumber;
            it.number = m_annotationDoc.nextStepNumber();
            m_selectedItemId = m_annotationDoc.addItem(it);
            invalidateCompositedCache();
            if (m_annotationBar)
                m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            update();
            emit annotationsModified();
            return;
        } else if (*activeTool == VectorAnnotationType::Text) {
            beginInlineTextInput(imgPos);
            return;
        } else {
            m_drawingItem = true;
            m_drawStartImg = imgPos;
            m_drawCurImg = imgPos;
            m_drawPathImg = {imgPos};
            update();
            return;
        }
    }

    m_draggingWindow = true;
    m_windowDragOffset = event->globalPosition().toPoint() - frameGeometry().topLeft();
    event->accept();
}

void PinWindow::mouseMoveEvent(QMouseEvent* event) {
    if (m_clickThrough)
        return;

    const QPoint localPos = event->position().toPoint();
    if (m_drawingItem) {
        const QPoint imgPos = widgetToImagePos(localPos);
        m_drawCurImg = imgPos;
        const auto activeTool = m_annotationBar ? m_annotationBar->activeTool() : std::nullopt;
        if (activeTool.has_value()
            && (*activeTool == VectorAnnotationType::Freehand
                || *activeTool == VectorAnnotationType::Highlight)) {
            if (m_drawPathImg.isEmpty() || (imgPos - m_drawPathImg.last()).manhattanLength() >= 2)
                m_drawPathImg.push_back(imgPos);
        } else {
            m_drawPathImg = {m_drawStartImg, imgPos};
        }
        update();
        return;
    }

    if (m_movingItem && m_selectedItemId >= 0) {
        const QPoint imgPos = widgetToImagePos(localPos);
        const QPoint delta = imgPos - m_moveLastImg;
        if (!delta.isNull()) {
            m_annotationDoc.moveItem(m_selectedItemId, delta, m_activeMoveMergeId);
            m_moveLastImg = imgPos;
            invalidateCompositedCache();
            if (m_annotationBar)
                m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            update();
            emit annotationsModified();
        }
        return;
    }

    if (m_draggingWindow && (event->buttons() & Qt::LeftButton)) {
        move(event->globalPosition().toPoint() - m_windowDragOffset);
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void PinWindow::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    if (m_drawingItem) {
        m_drawingItem = false;
        const QPoint imgPos = widgetToImagePos(event->position().toPoint());
        const auto activeTool = m_annotationBar ? m_annotationBar->activeTool() : std::nullopt;
        if (activeTool.has_value()
            && (*activeTool == VectorAnnotationType::Freehand
                || *activeTool == VectorAnnotationType::Highlight)) {
            if (m_drawPathImg.isEmpty() || m_drawPathImg.last() != imgPos)
                m_drawPathImg.push_back(imgPos);
        } else {
            m_drawPathImg = {m_drawStartImg, imgPos};
        }

        const bool nonTrivial = (m_drawPathImg.size() > 2)
            || (m_drawPathImg.size() == 2 && (m_drawPathImg[1] - m_drawPathImg[0]).manhattanLength() >= 2);
        if (nonTrivial) {
            m_selectedItemId = m_annotationDoc.addItem(buildDraftItem(m_drawPathImg));
            invalidateCompositedCache();
            if (m_annotationBar)
                m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            emit annotationsModified();
        }
        m_drawPathImg.clear();
        update();
        return;
    }

    m_movingItem = false;
    m_draggingWindow = false;
    QWidget::mouseReleaseEvent(event);
}

void PinWindow::mouseDoubleClickEvent(QMouseEvent* event) {
    if (!m_clickThrough && event->button() == Qt::LeftButton) {
        if (m_annotating) {
            const QPoint localPos = event->position().toPoint();
            if (contentRect().contains(localPos)
                && (!m_annotationBar || !m_annotationBar->activeTool().has_value())) {
                const QPoint imgPos = widgetToImagePos(localPos);
                const int hitId = m_annotationDoc.hitTest(imgPos);
                if (const auto* hitItem = m_annotationDoc.item(hitId);
                    hitItem && hitItem->type == VectorAnnotationType::Text) {
                    m_movingItem = false;
                    m_selectedItemId = hitId;
                    beginInlineTextInput(hitItem->points.value(0, imgPos), hitId, hitItem->text);
                    event->accept();
                    return;
                }
            }
        } else {
            toggleCompactOrActualSize();
            event->accept();
            return;
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

void PinWindow::keyPressEvent(QKeyEvent* event) {
    if (m_inlineTextEdit && m_inlineTextEdit->isVisible()) {
        if (event->key() == Qt::Key_Escape) {
            cancelInlineTextInput();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            commitInlineTextInput();
            event->accept();
            return;
        }
        QWidget::keyPressEvent(event);
        return;
    }

    if (event->key() == Qt::Key_Escape) {
        if (m_annotating) {
            setAnnotating(false);
        } else {
            close();
        }
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Copy)) {
        copyPngToClipboard();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Save)) {
        promptSaveAs();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Undo)) {
        m_annotationDoc.undo();
        if (m_selectedItemId >= 0 && !m_annotationDoc.item(m_selectedItemId))
            m_selectedItemId = -1;
        invalidateCompositedCache();
        if (m_annotationBar) {
            m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
            m_annotationBar->syncStyleFromSelectedItem(m_annotationDoc.item(m_selectedItemId));
        }
        update();
        emit annotationsModified();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Redo)) {
        m_annotationDoc.redo();
        invalidateCompositedCache();
        if (m_annotationBar)
            m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
        update();
        emit annotationsModified();
        event->accept();
        return;
    }
    if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace)
        && m_annotating && m_selectedItemId >= 0) {
        if (m_annotationDoc.removeItem(m_selectedItemId)) {
            m_selectedItemId = -1;
            invalidateCompositedCache();
            if (m_annotationBar) {
                m_annotationBar->setUndoRedoEnabled(m_annotationDoc.canUndo(), m_annotationDoc.canRedo());
                m_annotationBar->syncStyleFromSelectedItem(nullptr);
            }
            update();
            emit annotationsModified();
        }
        event->accept();
        return;
    }
    if (m_annotating && event->modifiers() == Qt::NoModifier && m_annotationBar) {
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
            m_annotationBar->setActiveTool(quickTool);
            event->accept();
            return;
        }
    }
    if (event->key() == Qt::Key_1 && event->modifiers() == Qt::NoModifier) {
        setZoomScale(1.0);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void PinWindow::contextMenuEvent(QContextMenuEvent* event) {
    if (m_clickThrough)
        return;

    QPointer<PinWindow> self(this);
    QMenu menu;
    QAction* copyAct = menu.addAction(qtTrId("复制 PNG") + QStringLiteral("\tCtrl+C"));
    connect(copyAct, &QAction::triggered, this, [self] {
        if (self) self->copyPngToClipboard();
    });

    QAction* saveAct = menu.addAction(qtTrId("另存为…") + QStringLiteral("\tCtrl+S"));
    connect(saveAct, &QAction::triggered, this, [self] {
        if (self) self->promptSaveAs();
    });

    QAction* annAct = menu.addAction(qtTrId("标注贴图"));
    annAct->setCheckable(true);
    annAct->setChecked(m_annotating);
    connect(annAct, &QAction::triggered, this, [self](bool on) {
        if (self) self->setAnnotating(on);
    });

    menu.addSeparator();

    QAction* resetZoomAct = menu.addAction(
        qtTrId("100% 原始尺寸（当前 %1%）").arg(qRound(m_scale * 100.0)));
    connect(resetZoomAct, &QAction::triggered, this, [self] {
        if (self) self->setZoomScale(1.0);
    });

    QAction* shadowAct = menu.addAction(qtTrId("阴影边框"));
    shadowAct->setCheckable(true);
    shadowAct->setChecked(m_shadowEnabled);
    connect(shadowAct, &QAction::triggered, this, [self](bool on) {
        if (self) self->setShadowEnabled(on);
    });

    QAction* clickThroughAct = menu.addAction(qtTrId("鼠标穿透（右上角解锁 / Ctrl+Alt+Shift+P）"));
    clickThroughAct->setCheckable(true);
    clickThroughAct->setChecked(m_clickThrough);
    connect(clickThroughAct, &QAction::triggered, this, [self](bool on) {
        if (self) self->setClickThrough(on);
    });

    menu.addSeparator();

    QAction* openViewerAct = menu.addAction(qtTrId("在看图器中打开"));
    connect(openViewerAct, &QAction::triggered, this, [self] {
        if (self) self->requestOpenInViewer();
    });

    QAction* locateLibAct = menu.addAction(qtTrId("在截屏专栏中定位"));
    locateLibAct->setEnabled(m_libraryRecordId > 0 || !m_archivedOrigPath.isEmpty());
    connect(locateLibAct, &QAction::triggered, this, [self] {
        if (self) self->requestLocateInLibrary();
    });

    menu.addSeparator();

    QAction* closeAct = menu.addAction(qtTrId("关闭贴图") + QStringLiteral("\tEsc"));
    connect(closeAct, &QAction::triggered, this, [self] {
        if (self)
            QMetaObject::invokeMethod(self.data(), &QWidget::close, Qt::QueuedConnection);
    });

    if (PinWindowManager::instance().pinCount() > 1) {
        QAction* closeAllAct = menu.addAction(qtTrId("关闭全部贴图"));
        connect(closeAllAct, &QAction::triggered, &PinWindowManager::instance(), [] {
            QMetaObject::invokeMethod(&PinWindowManager::instance(),
                                      &PinWindowManager::closeAllPins,
                                      Qt::QueuedConnection);
        });
    }

    menu.exec(event->globalPos());
}

}  // namespace janus::uikit
