#include "AerialOverlay.h"

#include <QFontDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>

namespace janus::ui {

AerialOverlay::AerialOverlay(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
}

void AerialOverlay::setImageData(const QImage& preview, QSize imageSize) {
    m_preview   = preview;
    m_imageSize = imageSize;
    if (m_preview.isNull() || m_imageSize.isEmpty()) m_visibleInImage = QRectF();
    relayout();
    update();
}

int AerialOverlay::footerHeight() const {
    return fontMetrics().height() + 2;
}

void AerialOverlay::relayout() {
    if (m_preview.isNull() || m_imageSize.isEmpty()) {
        resize(0, 0);
        return;
    }
    resize(m_preview.width() + 2 * kPad, m_preview.height() + 2 * kPad + footerHeight());
}

void AerialOverlay::setAccent(const QColor& accent) {
    if (m_accent == accent) return;
    m_accent = accent;
    update();
}

void AerialOverlay::setZoomPercent(double pct) {
    const double tenths = std::round(pct * 10.0) / 10.0;
    const QString text = pct < 20.0 && tenths != std::round(tenths)
        ? QStringLiteral("%1%").arg(tenths, 0, 'f', 1)
        : QStringLiteral("%1%").arg(qRound(pct));
    if (text == m_zoomText) return;
    m_zoomText = text;
    update();
}

void AerialOverlay::setVisibleRectInImage(const QRectF& rectInImage) {
    if (m_visibleInImage == rectInImage) return;
    m_visibleInImage = rectInImage;
    update();
}

QPointF AerialOverlay::overlayToImage(QPoint local) const {
    if (m_preview.isNull() || m_imageSize.isEmpty() ||
        m_preview.width() <= 0 || m_preview.height() <= 0) {
        return QPointF(0.0, 0.0);
    }
    const qreal sx = qreal(m_imageSize.width())  / qreal(m_preview.width());
    const qreal sy = qreal(m_imageSize.height()) / qreal(m_preview.height());
    // 缩略图从 (kPad, kPad) 起画;点在内距 / 底行上时夹到图边。
    const qreal x = std::clamp(qreal(local.x() - kPad), 0.0, qreal(m_preview.width()));
    const qreal y = std::clamp(qreal(local.y() - kPad), 0.0, qreal(m_preview.height()));
    return QPointF(x * sx, y * sy);
}

void AerialOverlay::paintEvent(QPaintEvent*) {
    if (!hasPreview()) return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // 卡片底(overlay.canvas,不随主题)+ 圆角缩略图。
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x12, 0x14, 0x17, 204));
    p.drawRoundedRect(QRectF(rect()), 10, 10);
    const QRect r(kPad, kPad, m_preview.width(), m_preview.height());
    {
        QPainterPath clip;
        clip.addRoundedRect(QRectF(r), 4, 4);
        p.save();
        p.setClipPath(clip);
        p.drawImage(r.topLeft(), m_preview);
        p.restore();
    }
    if (!m_zoomText.isEmpty()) {
        QFont mono = font();
        mono.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas")});
        p.setFont(mono);
        p.setPen(QColor(0xF2, 0xF2, 0xF4));
        p.drawText(QRect(r.left(), r.bottom() + 1, r.width(), footerHeight() + kPad / 2),
                   Qt::AlignRight | Qt::AlignVCenter, m_zoomText);
    }

    if (!m_visibleInImage.isEmpty() && !m_imageSize.isEmpty()) {
        const qreal sx = qreal(m_preview.width())  / qreal(m_imageSize.width());
        const qreal sy = qreal(m_preview.height()) / qreal(m_imageSize.height());
        QRectF mapped(m_visibleInImage.x() * sx,
                      m_visibleInImage.y() * sy,
                      m_visibleInImage.width()  * sx,
                      m_visibleInImage.height() * sy);
        mapped.translate(r.topLeft());
        mapped = mapped.intersected(QRectF(r));
        if (!mapped.isEmpty()) {
            // 可视框:1.5px 浮层强调色 + 外圈 1px 深色,浅色图上也看得见(B3-02)。
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(0, 0, 0, 140), 1));
            p.drawRect(mapped.adjusted(-1.25, -1.25, 1.25, 1.25));
            p.setPen(QPen(m_accent, 1.5));
            p.drawRect(mapped);
        }
    }
}

void AerialOverlay::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !hasPreview()) {
        QWidget::mousePressEvent(e);
        return;
    }
    emit centerRequested(overlayToImage(e->pos()));
    e->accept();
}

void AerialOverlay::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & Qt::LeftButton) || !hasPreview()) {
        QWidget::mouseMoveEvent(e);
        return;
    }
    emit centerRequested(overlayToImage(e->pos()));
    e->accept();
}

}  // namespace janus::ui
