#pragma once

#include "janus/uikit/InlineAnnotationBar.h"
#include "janus/uikit/VectorAnnotationDoc.h"
#include "janus/uikit/janus_uikit_export.h"

#include <QImage>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QVector>
#include <QWidget>

class QCloseEvent;
class QContextMenuEvent;
class QHideEvent;
class QKeyEvent;
class QLineEdit;
class QMouseEvent;
class QMoveEvent;
class QPaintEvent;
class QResizeEvent;
class QShowEvent;
class QWheelEvent;

namespace janus::base {
class IConfigStore;
}

namespace janus::uikit {

// Independent 24x24 DIP non-click-through companion micro-window (F-C6 / FM-07)
// anchored to the top-right corner of a click-through PinWindow so users can always
// click to unlock mouse penetration even when the main HWND has WS_EX_TRANSPARENT.
class JANUS_UI_KIT_API PinUnlockPillWindow final : public QWidget {
    Q_OBJECT
public:
    explicit PinUnlockPillWindow(QWidget* parent = nullptr);
    ~PinUnlockPillWindow() override;

signals:
    void unlockClicked();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    bool m_hovered = false;
};

// Snipaste-grade frameless topmost pinned screenshot window:
// - Cursor-anchored smooth wheel zoom (10%..800%; >400% switches to crisp pixel grid)
// - Ctrl+Wheel opacity (15%..100%)
// - Double-click 100% <-> compact thumbnail toggle
// - Shadow/border toggle & WDA_EXCLUDEFROMCAPTURE anti-recursive capture protection
// - Built-in non-destructive secondary VectorAnnotationDoc editing + Undo/Redo
// - F-C6 companion PinUnlockPillWindow safety closed loop for click-through mode
class JANUS_UI_KIT_API PinWindow final : public QWidget {
    Q_OBJECT
public:
    static constexpr qreal kMinZoomScale = 0.10;
    static constexpr qreal kMaxZoomScale = 8.00;
    static constexpr qreal kMinOpacity   = 0.15;
    static constexpr qreal kMaxOpacity   = 1.00;

    explicit PinWindow(const QImage& rawBaseImage,
                       const VectorAnnotationDoc& initialAnnotations = {},
                       janus::base::IConfigStore* config = nullptr,
                       QWidget* parent = nullptr);
    ~PinWindow() override;

    const QImage&              rawBaseImage() const noexcept { return m_rawBase; }
    QImage                     compositedImage() const;
    VectorAnnotationDoc&       annotationDoc() noexcept { return m_annotationDoc; }
    const VectorAnnotationDoc& annotationDoc() const noexcept { return m_annotationDoc; }
    void                       setAnnotationDoc(const VectorAnnotationDoc& doc);

    qreal zoomScale() const noexcept { return m_scale; }
    void  setZoomScale(qreal scale);
    void  zoomAtGlobalPos(qreal newScale, const QPointF& globalAnchor);
    bool  isPixelGridSamplingActive() const noexcept { return m_scale > 4.0; }

    qreal pinOpacity() const noexcept { return m_opacity; }
    void  setPinOpacity(qreal opacity);

    bool isCompactMode() const noexcept { return m_compactMode; }
    void toggleCompactOrActualSize();

    bool shadowEnabled() const noexcept { return m_shadowEnabled; }
    void setShadowEnabled(bool enabled);

    bool isExcludedFromCapture() const noexcept { return m_excludedFromCapture; }
    void setExcludedFromCapture(bool excluded);

    bool isClickThrough() const noexcept { return m_clickThrough; }
    void setClickThrough(bool enabled);
    PinUnlockPillWindow* unlockPillWindow() const noexcept { return m_unlockPill.data(); }

    bool isAnnotating() const noexcept { return m_annotating; }
    void setAnnotating(bool enabled);
    InlineAnnotationBar* annotationBar() const noexcept { return m_annotationBar.data(); }

    void   setLibraryBinding(qint64 recordId,
                             const QString& archivedOrigPath,
                             const QString& databasePath = {},
                             const QString& libraryRootDir = {});
    qint64  libraryRecordId() const noexcept { return m_libraryRecordId; }
    QString archivedOrigPath() const noexcept { return m_archivedOrigPath; }

    QRect  contentRect() const noexcept;
    int    shadowMargin() const noexcept;
    QPoint widgetToImagePos(const QPoint& localPos) const noexcept;

    bool copyPngToClipboard() const;
    bool exportToFile(const QString& targetPath, QString* errorOut = nullptr) const;
    bool persistAnnotationsToLibrary(QString* errorOut = nullptr);
    void requestOpenInViewer();
    void requestLocateInLibrary();

    // Places the pin window so that its image content top-left aligns with globalContentTopLeft.
    void moveContentTopLeftToGlobal(const QPoint& globalContentTopLeft);

signals:
    void zoomScaleChanged(qreal scale);
    void pinOpacityChanged(qreal opacity);
    void clickThroughChanged(bool clickThrough);
    void annotationsModified();
    void openInViewerRequested(const QString& archivedOrigPath, const QImage& compositedImage);
    void locateInLibraryRequested(qint64 recordId, const QString& archivedOrigPath);
    void pinClosing(janus::uikit::PinWindow* self);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    QSizeF baseLogicalSize() const noexcept;
    QSize  scaledContentSize(qreal scale) const noexcept;
    qreal  clampScale(qreal requested) const noexcept;
    void   invalidateCompositedCache();
    void   ensureCompositedCache() const;
    void   applyNativeCaptureExclusion(QWidget* target, bool excluded);
    void   applyNativeClickThrough(bool clickThrough);
    void   syncCompanionWindowsGeometry();
    void   ensureAnnotationBar();
    void   restoreCanvasFocus();
    void   beginInlineTextInput(const QPoint& imagePos,
                                int editItemId = -1,
                                const QString& initialText = {});
    void   commitInlineTextInput();
    void   cancelInlineTextInput();
    VectorAnnotationItem buildDraftItem(const QVector<QPoint>& pts) const;
    void   promptSaveAs();

    QImage                     m_rawBase;
    qreal                      m_baseDpr = 1.0;
    bool                       m_hasBaseAlpha = false;
    VectorAnnotationDoc        m_annotationDoc;
    mutable QImage             m_compositedCache;
    mutable bool               m_cacheDirty = true;
    janus::base::IConfigStore* m_config = nullptr;

    qreal m_scale = 1.0;
    qreal m_opacity = 1.0;
    bool  m_compactMode = false;
    bool  m_shadowEnabled = true;
    bool  m_excludedFromCapture = true;
    bool  m_clickThrough = false;
    bool  m_annotating = false;

    // Window drag state
    bool   m_draggingWindow = false;
    QPoint m_windowDragOffset;

    // Inline vector annotation interaction state
    bool            m_drawingItem = false;
    bool            m_movingItem = false;
    int             m_selectedItemId = -1;
    int             m_moveMergeCounter = 1;
    int             m_activeMoveMergeId = -1;
    QPoint          m_drawStartImg;
    QPoint          m_drawCurImg;
    QPoint          m_moveLastImg;
    QVector<QPoint> m_drawPathImg;
    QPointer<QLineEdit> m_inlineTextEdit;
    QPoint              m_pendingTextImgPos;
    int                 m_editingTextItemId = -1;

    QPointer<PinUnlockPillWindow> m_unlockPill;
    QPointer<QWidget>             m_annotationBarHost;
    QPointer<InlineAnnotationBar> m_annotationBar;

    qint64  m_libraryRecordId = 0;
    QString m_archivedOrigPath;
    QString m_libraryDbPath;
    QString m_libraryRootDir;
};

}  // namespace janus::uikit
