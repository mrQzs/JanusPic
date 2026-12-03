#include <QCoreApplication>
#include "ImageCompareRenderer.h"

#include "CompareController.h"
#include "PyramidRenderer.h"
#include "janus/core/ExactImagePyramid.h"
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/ThemeTokens.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPolygon>
#include <QVariant>
#include <QWidget>

#include <algorithm>

namespace janus::ui {

void ImageCompareRenderer::init(QObject* rendererParent, QWidget* viewport) {
    m_renderer = new PyramidRenderer(rendererParent);
    m_renderer->setConcurrencyLimit(1);
    m_renderer->setObjectName(QStringLiteral("comparePyramidRenderer"));
    QObject::connect(m_renderer, &PyramidRenderer::updated, viewport, qOverload<>(&QWidget::update));
}

void ImageCompareRenderer::shutdown() {
    delete m_renderer;
    m_renderer = nullptr;
}

bool ImageCompareRenderer::isActive(const QSize& imageSize) const noexcept {
    return m_enabled
        && (!m_beforeDisplay.isNull() || (m_renderer && !m_renderer->sourceSize().isEmpty()))
        && !imageSize.isEmpty();
}

void ImageCompareRenderer::setPerfContextForDiagnostics(const base::PerfContext& context) {
    if (m_renderer) m_renderer->setPerfContextForDiagnostics(context);
}

void ImageCompareRenderer::setDisplayColor(const janus::core::DisplayProfileInfo& profile,
                                           const janus::core::DisplayColorSettings& settings) {
    if (m_renderer) m_renderer->setDisplayColor(profile, settings);
}

void ImageCompareRenderer::rebuildBefore(const janus::core::DisplayProfileInfo& profile,
                                         const janus::core::DisplayColorSettings& settings,
                                         const janus::core::FloatPreviewOptions& floatPreview,
                                         const std::function<QImage(const QImage&)>& orientFn) {
    if (m_beforeSource.isNull()) {
        m_beforeDisplay = QImage();
        if (m_renderer) m_renderer->clear();
        return;
    }
    if (qint64(m_beforeSource.width()) * m_beforeSource.height() >= 16ll * 1024 * 1024) {
        if (m_renderer && (m_renderer->sourceSize().isEmpty()
            || m_renderer->property("sourceKey").toLongLong() != m_beforeSource.cacheKey())) {
            m_renderer->setSource(janus::core::makeMemoryPyramid(m_beforeSource),
                m_beforeSource.scaled(1024, 1024, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            m_renderer->setProperty("sourceKey", m_beforeSource.cacheKey());
        }
        m_beforeDisplay = {};
        return;
    }
    if (m_renderer) {
        m_renderer->clear();
        m_renderer->setProperty("sourceKey", QVariant());
    }
    const QImage base8 = janus::core::convertImageForDisplay(
        m_beforeSource, profile, settings, floatPreview);
    m_beforeDisplay = orientFn(base8);
}

void ImageCompareRenderer::setBeforeSource(const QImage& beforeSource,
                                           const janus::core::DisplayProfileInfo& profile,
                                           const janus::core::DisplayColorSettings& settings,
                                           const janus::core::FloatPreviewOptions& floatPreview,
                                           const std::function<QImage(const QImage&)>& orientFn) {
    m_beforeSource = beforeSource;
    rebuildBefore(profile, settings, floatPreview, orientFn);
}

bool ImageCompareRenderer::setEnabled(bool on, QWidget* viewport,
                                      const janus::core::DisplayProfileInfo& profile,
                                      const janus::core::DisplayColorSettings& settings,
                                      const janus::core::FloatPreviewOptions& floatPreview,
                                      const std::function<QImage(const QImage&)>& orientFn) {
    if (m_enabled == on) return false;
    m_enabled = on;
    if (m_renderer) m_renderer->setCacheBudget(48ll * 1024 * 1024);
    if (!on) {
        if (m_renderer) {
            m_renderer->clear();
            m_renderer->setProperty("sourceKey", QVariant());
        }
        m_dragging = false;
        if (viewport) viewport->unsetCursor();
    } else {
        rebuildBefore(profile, settings, floatPreview, orientFn);
    }
    return true;
}

bool ImageCompareRenderer::setSplit(int percent) {
    const int p = std::clamp(percent, 0, 100);
    if (p == m_split) return false;
    m_split = p;
    return true;
}

bool ImageCompareRenderer::setStyle(Style s, QWidget* viewport) {
    if (m_style == s) return false;
    m_style = s;
    if (s != Style::Split) {
        m_dragging = false;
        if (viewport) viewport->unsetCursor();
    }
    return true;
}

bool ImageCompareRenderer::setAxis(Axis a, QWidget* viewport) {
    if (m_axis == a) return false;
    m_axis = a;
    if (m_dragging && viewport)
        viewport->setCursor(a == Axis::Vertical ? Qt::SplitHCursor : Qt::SplitVCursor);
    return true;
}

bool ImageCompareRenderer::setFade(int percent) {
    const int p = std::clamp(percent, 0, 100);
    if (p == m_fade) return false;
    m_fade = p;
    return true;
}

bool ImageCompareRenderer::clearForDocumentReset(QWidget* viewport) {
    if (m_renderer) {
        m_renderer->clear();
        m_renderer->setProperty("sourceKey", QVariant());
    }
    const bool wasEnabled = m_enabled;
    m_enabled = false;
    if (m_dragging && viewport) viewport->unsetCursor();
    m_dragging = false;
    m_beforeSource = QImage();
    m_beforeDisplay = QImage();
    return wasEnabled;
}

int ImageCompareRenderer::seam(const QRect& viewportRect) const {
    return m_axis == Axis::Vertical
        ? splitXForCanvas(viewportRect, m_split)
        : splitYForCanvas(viewportRect, m_split);
}

int ImageCompareRenderer::pointerPos(const QPoint& p) const {
    return m_axis == Axis::Vertical ? p.x() : p.y();
}

bool ImageCompareRenderer::handleMousePress(const QPoint& pos, const QRect& viewportRect,
                                            int grabPx, QWidget* viewport) {
    if (m_style != Style::Split) return false;
    if (qAbs(pointerPos(pos) - seam(viewportRect)) > grabPx) return false;
    m_dragging = true;
    setSplit(m_axis == Axis::Vertical
                 ? splitPercentForX(viewportRect, pos.x())
                 : splitPercentForY(viewportRect, pos.y()));
    if (viewport)
        viewport->setCursor(m_axis == Axis::Vertical ? Qt::SplitHCursor : Qt::SplitVCursor);
    return true;
}

bool ImageCompareRenderer::handleMouseMove(const QPoint& pos, const QRect& viewportRect) {
    if (!m_dragging) return false;
    setSplit(m_axis == Axis::Vertical
                 ? splitPercentForX(viewportRect, pos.x())
                 : splitPercentForY(viewportRect, pos.y()));
    return true;
}

bool ImageCompareRenderer::handleMouseRelease(QWidget* viewport) {
    if (!m_dragging) return false;
    m_dragging = false;
    if (viewport) viewport->unsetCursor();
    return true;
}

void ImageCompareRenderer::paintForeground(
    QPainter* p, const QRectF& rect, const QRect& vp,
    const QFontMetrics& fm, janus::plugin::IThemeService* theme,
    const std::function<QPointF(const QPoint&)>& mapToSceneFn,
    const std::function<void(QPainter*, PyramidRenderer*, const QRectF&)>& paintPyramidFn) const {
    if (vp.width() <= 0 || vp.height() <= 0) return;
    const bool vertical = (m_axis == Axis::Vertical);
    const bool hasPyramid = m_renderer && !m_renderer->sourceSize().isEmpty();

    p->save();
    if (m_style == Style::Fade) {
        p->setOpacity(m_fade / 100.0);
        p->setRenderHint(QPainter::SmoothPixmapTransform, true);
        if (hasPyramid) paintPyramidFn(p, m_renderer, rect);
        else p->drawImage(QPointF(0.0, 0.0), m_beforeDisplay);
    } else {
        const int seamPos = seam(vp);
        QRectF clip = rect;
        if (vertical) clip.setRight(mapToSceneFn(QPoint(seamPos, 0)).x());
        else          clip.setBottom(mapToSceneFn(QPoint(0, seamPos)).y());
        if (clip.width() > 0.0 && clip.height() > 0.0) {
            p->setClipRect(clip, Qt::IntersectClip);
            p->setRenderHint(QPainter::SmoothPixmapTransform, true);
            if (hasPyramid) paintPyramidFn(p, m_renderer, clip);
            else p->drawImage(QPointF(0.0, 0.0), m_beforeDisplay);
        }
    }
    p->restore();

    p->save();
    p->setWorldMatrixEnabled(false);
    p->setRenderHint(QPainter::Antialiasing, true);
    QColor accent(0x52, 0xe4, 0xfc);
    if (theme)
        accent = janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent, theme->mode());
    const int r = qMax(11, qRound(fm.height() * 0.9));
    const int pad = qMax(6, r / 2);

    auto chip = [&](const QString& s, QPoint topLeft) {
        const QRect tb = fm.boundingRect(s);
        const int h = tb.height() + pad;
        QRect box(topLeft, QSize(tb.width() + 2 * pad + pad / 2, h));
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(0x12, 0x14, 0x17, 204));
        p->drawRoundedRect(box, h / 2.0, h / 2.0);
        p->setPen(QColor(0xF2, 0xF2, 0xF4));
        p->drawText(box, Qt::AlignCenter, s);
    };
    const int inset = qMax(12, qRound(fm.height() * 0.95));

    if (m_style != Style::Fade) {
        const int seamPos = seam(vp);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(QColor(0, 0, 0, 89), 4));
        if (vertical) p->drawLine(seamPos, vp.top(), seamPos, vp.bottom());
        else          p->drawLine(vp.left(), seamPos, vp.right(), seamPos);
        p->setPen(QPen(Qt::white, 2));
        QPoint hc;
        if (vertical) { p->drawLine(seamPos, vp.top(), seamPos, vp.bottom()); hc = {seamPos, vp.center().y()}; }
        else          { p->drawLine(vp.left(), seamPos, vp.right(), seamPos); hc = {vp.center().x(), seamPos}; }
        const int hr = qMax(14, qRound(fm.height() * 1.0));
        p->setPen(QPen(accent, 2));
        p->setBrush(Qt::white);
        p->drawEllipse(hc, hr, hr);
        p->setPen(QPen(QColor(0x12, 0x17, 0x22), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        const int a = hr / 2;
        const int w = qMax(3, hr / 4);
        if (vertical) {
            p->drawPolyline(QPolygon({QPoint(hc.x() - a + w, hc.y() - w), QPoint(hc.x() - a, hc.y()),
                                      QPoint(hc.x() - a + w, hc.y() + w)}));
            p->drawPolyline(QPolygon({QPoint(hc.x() + a - w, hc.y() - w), QPoint(hc.x() + a, hc.y()),
                                      QPoint(hc.x() + a - w, hc.y() + w)}));
        } else {
            p->drawPolyline(QPolygon({QPoint(hc.x() - w, hc.y() - a + w), QPoint(hc.x(), hc.y() - a),
                                      QPoint(hc.x() + w, hc.y() - a + w)}));
            p->drawPolyline(QPolygon({QPoint(hc.x() - w, hc.y() + a - w), QPoint(hc.x(), hc.y() + a),
                                      QPoint(hc.x() + w, hc.y() + a - w)}));
        }
        const QString before = qtTrId("原图");
        const QString after = qtTrId("编辑后");
        const int chipW = fm.horizontalAdvance(after) + 3 * pad;
        if (vertical) {
            if (seamPos > vp.left() + inset + chipW) chip(before, QPoint(vp.left() + inset, vp.top() + inset));
            if (seamPos + inset + chipW < vp.right()) chip(after, QPoint(seamPos + inset, vp.top() + inset));
        } else {
            if (seamPos > vp.top() + 3 * inset) chip(before, QPoint(vp.left() + inset, vp.top() + inset));
            if (seamPos + 3 * inset < vp.bottom()) chip(after, QPoint(vp.left() + inset, seamPos + inset));
        }
    }
    p->restore();
}

}  // namespace janus::ui
