#pragma once

#include "janus/uikit/janus_uikit_export.h"

#include <QColor>
#include <QImage>
#include <QList>
#include <QPainterPath>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

#include <memory>

class QPainter;
class QUndoStack;

namespace janus::base {
class IConfigStore;
}

namespace janus::uikit {

enum class VectorAnnotationType {
    Rect,
    Ellipse,
    Arrow,
    Line,
    Freehand,
    Highlight,
    Text,
    StepNumber,
    Mosaic,
    GaussianBlur,
    Callout,
};

enum class VectorArrowCap {
    Single,
    Both,
    None,
};

enum class VectorFillMode {
    None,
    Translucent,
    Solid,
};

enum class VectorBlurMode {
    Gaussian,
    Mosaic,
    Cover,
};

struct JANUS_UI_KIT_API VectorToolStyle {
    QColor         color = QColor(0xE8, 0x48, 0x3C);
    int            lineWidth = 3;
    double         opacity = 1.0;
    VectorFillMode fillMode = VectorFillMode::None;
    VectorArrowCap arrowCap = VectorArrowCap::Single;
    int            fontPointSize = 18;
    bool           textBackplate = true;
    int            blurStrength = 12;

    static VectorToolStyle defaultForTool(VectorAnnotationType type) noexcept;
    static VectorToolStyle loadForTool(const janus::base::IConfigStore* config,
                                       VectorAnnotationType type);
    static void            saveForTool(janus::base::IConfigStore* config,
                                       VectorAnnotationType type,
                                       const VectorToolStyle& style);
};

struct JANUS_UI_KIT_API VectorAnnotationItem {
    VectorAnnotationType type = VectorAnnotationType::Rect;
    QVector<QPoint>      points;
    QColor               color = QColor(0xE8, 0x48, 0x3C);
    int                  lineWidth = 3;
    double               opacity = 1.0;
    VectorFillMode       fillMode = VectorFillMode::None;
    VectorArrowCap       arrowCap = VectorArrowCap::Single;
    QString              text;
    QString              text2;
    int                  fontPointSize = 18;
    bool                 textBackplate = true;
    int                  number = 1;
    VectorBlurMode       blurMode = VectorBlurMode::Gaussian;
    int                  blurStrength = 12;
    bool                 smooth = true;
    bool                 highlightStroke = false;
    bool                 visible = true;

    bool operator==(const VectorAnnotationItem& other) const noexcept;
    bool operator!=(const VectorAnnotationItem& other) const noexcept { return !(*this == other); }
};

// Shared non-destructive vector annotation document for CaptureOverlay, PinWindow,
// Screenshots Library multi-exit compositor, and Annotation workbench re-editing.
class JANUS_UI_KIT_API VectorAnnotationDoc final {
public:
    static constexpr int kSchemaVersion = 1;

    VectorAnnotationDoc();
    ~VectorAnnotationDoc();
    VectorAnnotationDoc(const VectorAnnotationDoc& other);
    VectorAnnotationDoc& operator=(const VectorAnnotationDoc& other);
    VectorAnnotationDoc(VectorAnnotationDoc&& other) noexcept;
    VectorAnnotationDoc& operator=(VectorAnnotationDoc&& other) noexcept;

    // QUndoStack-backed mutation API
    int  addItem(const VectorAnnotationItem& item);
    bool removeItem(int id);
    bool moveItem(int id, const QPoint& delta, int mergeGroupId = -1);
    bool updateItem(int id, const VectorAnnotationItem& updated);
    bool setItemVisible(int id, bool visible);
    bool raiseItemToTop(int id);
    void clearAll();

    void        undo();
    void        redo();
    bool        canUndo() const noexcept;
    bool        canRedo() const noexcept;
    void        clearUndoStack();
    QUndoStack* undoStack() noexcept;

    // Queries
    int                         count() const noexcept;
    bool                        isEmpty() const noexcept;
    bool                        hasVisibleItems() const noexcept;
    const VectorAnnotationItem* item(int id) const noexcept;
    QList<int>                  idsByZ() const;
    int                         maxStepNumber() const noexcept;
    int                         nextStepNumber() const noexcept { return maxStepNumber() + 1; }
    QRect                       itemBoundingRect(int id) const;
    int                         hitTest(const QPoint& imagePos) const;

    // Renders all visible items onto a straight RGBA8888 (8-bit) or RGBA64 (16-bit) copy of base,
    // preserving QColorSpace, devicePixelRatio, and untouched A==0 pixels.
    QImage flatten(const QImage& base, bool antialias = true) const;

    // Draws selection indicator around selectedId in image pixel coordinates.
    void paintSelectionFrame(QPainter& painter, int selectedId, qreal invViewScale = 1.0) const;

    // JSON serialization (schemaVersion: 1) with strict boundary validation.
    QString toJson(bool compact = true) const;
    bool    fromJson(const QString& jsonText, QString* errorOut = nullptr);

    static QPainterPath buildCatmullRomPath(const QVector<QPoint>& points);
    static QString      typeToKey(VectorAnnotationType type);
    static bool         keyToType(const QString& key, VectorAnnotationType& outType);

    // Compositor entry matching PngClipboardExporter::AnnotationCompositorFn signature.
    static QImage compositeBaseWithJson(const QImage& rawBaseRgba, const QString& annotationJson);

private:
    struct Entry {
        int                  id = 0;
        VectorAnnotationItem item;
    };

    friend class AddVectorItemCmd;
    friend class RemoveVectorItemCmd;
    friend class MoveVectorItemCmd;
    friend class UpdateVectorItemCmd;
    friend class RaiseVectorItemCmd;
    friend class ClearVectorItemsCmd;

    int  indexOfId(int id) const noexcept;
    void insertEntryRaw(int index, const Entry& entry);
    bool removeEntryRaw(int id, int* removedIndexOut = nullptr, Entry* removedEntryOut = nullptr);
    bool translateEntryRaw(int id, const QPoint& delta);
    bool replaceEntryItemRaw(int id, const VectorAnnotationItem& item);
    bool moveEntryIndexRaw(int fromIndex, int toIndex);

    QList<Entry>                m_entries;
    int                         m_nextId = 1;
    std::unique_ptr<QUndoStack> m_undoStack;
};

}  // namespace janus::uikit
