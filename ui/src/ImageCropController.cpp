#include <QCoreApplication>
#include "ImageCropController.h"

#include "janus/plugin/IThemeService.h"
#include "janus/uikit/ThemeTokens.h"

#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>

namespace janus::ui {

class CropOverlay final : public QWidget {
public:
    explicit CropOverlay(QWidget* parent) : QWidget(parent) {
        setObjectName(QStringLiteral("cropOverlay"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

    void setHint(const QString& action, const QString& hint, const QPixmap& icon, int style) {
        m_action = action;
        m_hint = hint;
        m_icon = icon;
        m_style = style;
        setAccessibleName(hint.isEmpty() ? action : action + QStringLiteral(" · ") + hint);
        update();
    }

    void setBand(const QRect& band, const QString& badge) {
        m_band = band;
        m_badge = badge;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto mode = janus::plugin::themeMode();
        const QColor accent = janus::uikit::chromeColor(janus::uikit::ChromeToken::OverlayAccent, mode);
        const QColor line = m_style == 0 ? QColor(Qt::white)
                          : m_style == 2 ? QColor(0xE8483C) : accent;
        const QColor chip(18, 20, 23, 230);
        const QFont mono = janus::plugin::monoFont(font(), 11);

        if (m_band.width() > 1 && m_band.height() > 1) {
            if (m_style == 0) {
                QPainterPath outside;
                outside.addRect(QRectF(rect()));
                QPainterPath inner;
                inner.addRect(QRectF(m_band));
                p.fillPath(outside.subtracted(inner), QColor(0, 0, 0, 140));
            }
            p.setPen(QPen(line, 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(m_band).adjusted(0.5, 0.5, -0.5, -0.5));
            const QRect b = m_band;
            const QPoint c = b.center();
            p.setPen(QPen(line, 1.5));
            p.setBrush(Qt::white);
            for (const QPoint& h : {b.topLeft(), QPoint(c.x(), b.top()), b.topRight(),
                                    QPoint(b.left(), c.y()), QPoint(b.right(), c.y()),
                                    b.bottomLeft(), QPoint(c.x(), b.bottom()), b.bottomRight()})
                p.drawRect(QRectF(h.x() - 5, h.y() - 5, 10, 10));
            if (!m_badge.isEmpty()) {
                p.setFont(mono);
                const QFontMetrics fm(mono);
                const QSize bs(fm.horizontalAdvance(m_badge) + 16, fm.height() + 6);
                const bool above = b.top() - bs.height() - 8 >= 0;
                const QRect r(QPoint(b.left(), above ? b.top() - bs.height() - 8 : b.bottom() + 8), bs);
                p.setPen(Qt::NoPen);
                p.setBrush(chip);
                p.drawRoundedRect(r, 6, 6);
                p.setPen(QColor(0xF2F2F4));
                p.drawText(r, Qt::AlignCenter, m_badge);
            }
        }

        if (m_action.isEmpty()) return;
        QFont bold = font();
        bold.setPixelSize(12);
        bold.setWeight(QFont::DemiBold);
        QFont normal = bold;
        normal.setWeight(QFont::Normal);
        const QString cancel = qtTrId("取消");
        const QString key = QStringLiteral("Esc");
        const QFontMetrics fb(bold), fn(normal), fm(mono);
        const int keyW = fm.horizontalAdvance(key) + 10;
        const int w = 16 + 15 + 10 + fb.horizontalAdvance(m_action)
            + (m_hint.isEmpty() ? 0 : 10 + fn.horizontalAdvance(m_hint))
            + 10 + keyW + 6 + fn.horizontalAdvance(cancel) + 16;
        const int h = 34;
        QRect pill((width() - w) / 2, 14, w, h);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 20, 23, 230));
        p.drawRoundedRect(pill, h / 2.0, h / 2.0);
        int x = pill.left() + 16;
        const int cy = pill.center().y();
        if (!m_icon.isNull()) p.drawPixmap(QPointF(x, cy - 7.5), m_icon);
        x += 15 + 10;
        p.setFont(bold);
        p.setPen(QColor(0xF2F2F4));
        p.drawText(QRect(x, pill.top(), fb.horizontalAdvance(m_action) + 2, h), Qt::AlignVCenter, m_action);
        x += fb.horizontalAdvance(m_action) + 10;
        p.setFont(normal);
        p.setPen(QColor(0xA9ACB5));
        if (!m_hint.isEmpty()) {
            p.drawText(QRect(x, pill.top(), fn.horizontalAdvance(m_hint) + 2, h), Qt::AlignVCenter, m_hint);
            x += fn.horizontalAdvance(m_hint) + 10;
        }
        const QRect keyRect(x, cy - 9, keyW, 18);
        p.setPen(QPen(QColor(242, 242, 244, 90), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(keyRect).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        p.setFont(mono);
        p.setPen(QColor(0xF2F2F4));
        p.drawText(keyRect, Qt::AlignCenter, key);
        x += keyW + 6;
        p.setFont(normal);
        p.setPen(QColor(0xA9ACB5));
        p.drawText(QRect(x, pill.top(), fn.horizontalAdvance(cancel) + 2, h), Qt::AlignVCenter, cancel);
    }

private:
    QString m_action, m_hint, m_badge;
    QPixmap m_icon;
    int m_style = 0;
    QRect m_band;
};

void ImageCropController::setHint(const QString& action, const QString& hint,
                                  const QPixmap& icon, int style) {
    m_hint = {action, hint, icon, style};
}

void ImageCropController::begin(QWidget* viewport, QGraphicsView::DragMode currentDragMode,
                                  double aspectRatio) {
    m_active = true;
    m_dragging = false;
    m_aspect = aspectRatio > 0.0 ? aspectRatio : 0.0;
    m_dragModeBackup = currentDragMode;
    viewport->setCursor(Qt::CrossCursor);
    if (!m_overlay) m_overlay = new CropOverlay(viewport);
    m_overlay->setGeometry(viewport->rect());
    if (m_hint.action.isEmpty())
        m_overlay->setHint(qtTrId("框选区域"), qtTrId("拖出选框，松开即确定"), QPixmap(),
                           m_aspect > 0.0 ? 0 : 1);
    else
        m_overlay->setHint(m_hint.action, m_hint.hint, m_hint.icon, m_hint.style);
    m_overlay->setBand({}, {});
    m_overlay->show();
    m_overlay->raise();
}

void ImageCropController::finish(QWidget* viewport) {
    m_active = false;
    m_dragging = false;
    if (m_overlay) m_overlay->hide();
    m_hint = {};
    if (viewport) viewport->unsetCursor();
}

void ImageCropController::beginDrag(QWidget* viewport, const QPoint& pos) {
    m_dragging = true;
    m_origin = pos;
    if (m_overlay) {
        if (viewport) m_overlay->setGeometry(viewport->rect());
        m_overlay->setBand({}, {});
    }
}

void ImageCropController::updateDrag(const QPoint& pos,
                                       const std::function<QSize(const QRect&)>& bandToSourceSize) {
    if (!m_overlay) return;
    const QRect band = currentBand(pos);
    const QSize px = bandToSourceSize(band);
    m_overlay->setBand(band, px.isEmpty() ? QString()
                                          : QStringLiteral("%1 × %2").arg(px.width()).arg(px.height()));
}

QRect ImageCropController::currentBand(const QPoint& pos) const {
    int dx = pos.x() - m_origin.x();
    int dy = pos.y() - m_origin.y();
    if (m_aspect > 0.0) {
        if (qAbs(dx) >= qAbs(dy) * m_aspect) {
            const int mag = qRound(qAbs(dx) / m_aspect);
            dy = (dy >= 0) ? mag : -mag;
        } else {
            const int mag = qRound(qAbs(dy) * m_aspect);
            dx = (dx >= 0) ? mag : -mag;
        }
    }
    const QPoint p2 = m_origin + QPoint(dx, dy);
    return QRect(QPoint(qMin(m_origin.x(), p2.x()), qMin(m_origin.y(), p2.y())),
                 QPoint(qMax(m_origin.x(), p2.x()), qMax(m_origin.y(), p2.y())));
}

QRect ImageCropController::bandToSourceRect(const QRect& band, const QSize& displaySize,
                                            const QSize& sourceSize,
                                            const std::function<QPointF(const QPoint&)>& mapToSceneFn,
                                            const std::function<QPoint(const QPoint&)>& displayToSourceFn) {
    if (displaySize.isEmpty()) return {};
    {
        const QPointF s1 = mapToSceneFn(band.topLeft());
        const QPointF s2 = mapToSceneFn(band.bottomRight());
        const QRectF sceneBand(QPointF(qMin(s1.x(), s2.x()), qMin(s1.y(), s2.y())),
                               QPointF(qMax(s1.x(), s2.x()), qMax(s1.y(), s2.y())));
        if (!sceneBand.intersects(QRectF(QPointF(0, 0), QSizeF(displaySize)))) return {};
    }
    const auto clampDisp = [&displaySize](const QPointF& p) {
        return QPoint(qBound(0, qRound(p.x()), displaySize.width() - 1),
                      qBound(0, qRound(p.y()), displaySize.height() - 1));
    };
    const QPoint a = displayToSourceFn(clampDisp(mapToSceneFn(band.topLeft())));
    const QPoint b = displayToSourceFn(clampDisp(mapToSceneFn(band.bottomRight())));
    const QRect r(QPoint(qMin(a.x(), b.x()), qMin(a.y(), b.y())),
                  QPoint(qMax(a.x(), b.x()), qMax(a.y(), b.y())));
    return r.intersected(QRect(QPoint(), sourceSize));
}

}  // namespace janus::ui
