#include "MagnifierWidget.h"

#include <QPainter>
#include <QPaintEvent>

MagnifierWidget::MagnifierWidget(QWidget* parent)
    : QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint) {
    setObjectName(QStringLiteral("magnifierWidget"));
    setAttribute(Qt::WA_TransparentForMouseEvents, true);   // 不抢鼠标，便于继续拖动
    setAttribute(Qt::WA_TranslucentBackground, true);
    resize(160, 160);
}

void MagnifierWidget::setParams(const QImage& src, const QPoint& centerInImage,
                                double zoom, magnifier::Shape shape) {
    m_shape = shape;
    const int side = qMax(1, qMin(width(), height()));
    m_patch = magnifier::renderPatch(src, centerInImage, zoom, side, shape);
    update();
}

void MagnifierWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (!m_patch.isNull())
        p.drawImage(QPoint(0, 0), m_patch);
    // 描边随形状：圆形画椭圆边（不污染透明角），方形画矩形边。
    p.setPen(QPen(QColor(40, 40, 40, 180), 1));
    p.setBrush(Qt::NoBrush);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    if (m_shape == magnifier::Shape::Circle)
        p.drawEllipse(r);
    else
        p.drawRect(r);
}
