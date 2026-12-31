#pragma once

#include "janus/uikit/VectorAnnotationDoc.h"
#include "janus/uikit/janus_uikit_export.h"

#include <QColor>
#include <QRect>
#include <QVector>
#include <QWidget>

#include <optional>

class QEvent;
class QPushButton;
class QToolButton;

namespace janus::base {
class IConfigStore;
}

namespace janus::uikit {

enum class InlineBarAction {
    WindowShadow,
    ScrollCapture,
    RecognizeOcrQr,
    Pin,
    Save,
    OpenViewer,
    Cancel,
    CopyDone,
};

// Floating inline vector annotation toolbar + contextual style sub-bar shared by
// CaptureOverlay, PinWindow secondary annotation, and quick library re-editing.
class JANUS_UI_KIT_API InlineAnnotationBar final : public QWidget {
    Q_OBJECT
public:
    explicit InlineAnnotationBar(QWidget* parent = nullptr,
                                 janus::base::IConfigStore* config = nullptr);
    ~InlineAnnotationBar() override;

    void setConfigStore(janus::base::IConfigStore* config);

    std::optional<VectorAnnotationType> activeTool() const noexcept { return m_activeTool; }
    void setActiveTool(std::optional<VectorAnnotationType> tool);

    const VectorToolStyle& currentStyle() const noexcept { return m_style; }
    void syncStyleFromSelectedItem(const VectorAnnotationItem* item);

    void setUndoRedoEnabled(bool canUndo, bool canRedo);
    void setActionVisible(InlineBarAction action, bool visible);
    void setWindowShadowChecked(bool checked);
    bool isWindowShadowChecked() const noexcept;
    void setRecognizeOcrChecked(bool checked);
    bool isRecognizeOcrChecked() const noexcept;

    // Positions the bar cleanly below, above, or inside targetRect within screenBounds.
    void placeAroundRect(const QRect& targetRect, const QRect& screenBounds);

signals:
    void activeToolChanged(std::optional<janus::uikit::VectorAnnotationType> tool);
    void styleChanged(const janus::uikit::VectorToolStyle& style);
    void undoRequested();
    void redoRequested();
    void actionTriggered(janus::uikit::InlineBarAction action);

protected:
    void changeEvent(QEvent* event) override;

private:
    struct ToolEntry {
        VectorAnnotationType type;
        QToolButton*         button = nullptr;
        QString              iconId;
    };

    void applyTheme();
    void refreshStyleControls();
    VectorAnnotationType effectiveStyleType() const noexcept;
    void persistAndEmitStyle();

    janus::base::IConfigStore*          m_config = nullptr;
    std::optional<VectorAnnotationType> m_activeTool;
    std::optional<VectorAnnotationType> m_selectedItemType;
    VectorToolStyle                     m_style;

    QWidget*               m_mainCard = nullptr;
    QWidget*               m_styleCard = nullptr;
    QVector<ToolEntry>     m_toolEntries;
    QToolButton*           m_undoBtn = nullptr;
    QToolButton*           m_redoBtn = nullptr;
    QToolButton*           m_windowShadowBtn = nullptr;
    QToolButton*           m_scrollBtn = nullptr;
    QToolButton*           m_ocrBtn = nullptr;
    QToolButton*           m_pinBtn = nullptr;
    QToolButton*           m_saveBtn = nullptr;
    QToolButton*           m_viewerBtn = nullptr;
    QToolButton*           m_cancelBtn = nullptr;
    QToolButton*           m_copyBtn = nullptr;

    QVector<QToolButton*>  m_sizeButtons;
    QPushButton*           m_optionBtn = nullptr;
    QVector<QPushButton*>  m_swatchButtons;
    QVector<QColor>        m_swatchColors;

    bool m_applyingTheme = false;
};

}  // namespace janus::uikit
