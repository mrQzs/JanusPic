#pragma once

#include "janus/base/PerfTrace.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/ExrDisplay.h"

#include <QImage>
#include <QPoint>
#include <QRect>
#include <QRectF>
#include <QSize>

#include <functional>

class QFontMetrics;
class QObject;
class QPainter;
class QWidget;

namespace janus::plugin { class IThemeService; }

namespace janus::ui {

class PyramidRenderer;

class ImageCompareRenderer {
public:
    enum class Style { Split, Fade };
    enum class Axis { Vertical, Horizontal };

    void init(QObject* rendererParent, QWidget* viewport);
    void shutdown();

    PyramidRenderer* pyramidRenderer() const noexcept { return m_renderer; }
    const QImage& beforeSource() const noexcept { return m_beforeSource; }
    const QImage& beforeDisplay() const noexcept { return m_beforeDisplay; }

    bool enabled() const noexcept { return m_enabled; }
    int split() const noexcept { return m_split; }
    bool isDragging() const noexcept { return m_dragging; }
    Style style() const noexcept { return m_style; }
    Axis axis() const noexcept { return m_axis; }
    int fade() const noexcept { return m_fade; }

    bool isActive(const QSize& imageSize) const noexcept;

    void setPerfContextForDiagnostics(const base::PerfContext& context);
    void setDisplayColor(const janus::core::DisplayProfileInfo& profile,
                         const janus::core::DisplayColorSettings& settings);
    void rebuildBefore(const janus::core::DisplayProfileInfo& profile,
                       const janus::core::DisplayColorSettings& settings,
                       const janus::core::FloatPreviewOptions& floatPreview,
                       const std::function<QImage(const QImage&)>& orientFn);

    void setBeforeSource(const QImage& beforeSource,
                         const janus::core::DisplayProfileInfo& profile,
                         const janus::core::DisplayColorSettings& settings,
                         const janus::core::FloatPreviewOptions& floatPreview,
                         const std::function<QImage(const QImage&)>& orientFn);

    bool setEnabled(bool on, QWidget* viewport,
                    const janus::core::DisplayProfileInfo& profile,
                    const janus::core::DisplayColorSettings& settings,
                    const janus::core::FloatPreviewOptions& floatPreview,
                    const std::function<QImage(const QImage&)>& orientFn);
    bool setSplit(int percent);
    bool setStyle(Style s, QWidget* viewport);
    bool setAxis(Axis a, QWidget* viewport);
    bool setFade(int percent);

    bool clearForDocumentReset(QWidget* viewport);

    int seam(const QRect& viewportRect) const;
    int pointerPos(const QPoint& p) const;

    bool handleMousePress(const QPoint& pos, const QRect& viewportRect,
                          int grabPx, QWidget* viewport);
    bool handleMouseMove(const QPoint& pos, const QRect& viewportRect);
    bool handleMouseRelease(QWidget* viewport);

    void paintForeground(
        QPainter* p, const QRectF& rect, const QRect& vp,
        const QFontMetrics& fm, janus::plugin::IThemeService* theme,
        const std::function<QPointF(const QPoint&)>& mapToSceneFn,
        const std::function<void(QPainter*, PyramidRenderer*, const QRectF&)>& paintPyramidFn) const;

private:
    PyramidRenderer* m_renderer = nullptr;
    QImage m_beforeSource;
    QImage m_beforeDisplay;
    bool m_enabled = false;
    int m_split = 50;
    bool m_dragging = false;
    Style m_style = Style::Split;
    Axis m_axis = Axis::Vertical;
    int m_fade = 50;
};

}  // namespace janus::ui
