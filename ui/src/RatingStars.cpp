#include "RatingStars.h"

#include "janus/uikit/IconRepository.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

namespace {
constexpr int kStar = 15;      // 设计 15px
constexpr int kGap = 1;
constexpr int kPadX = 6;
}  // namespace

RatingStars::RatingStars(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("ratingStars"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setStyleSheet(QStringLiteral("background: transparent;"));   // 落在工具栏底色上
    syncAccessibleName();
}

QSize RatingStars::sizeHint() const {
    return QSize(kPadX * 2 + kStar * 5 + kGap * 4, std::max(kStar + 12, 28));
}

QRect RatingStars::starRect(int star) const {
    const int top = (height() - kStar) / 2;
    return QRect(kPadX + (star - 1) * (kStar + kGap), top, kStar, kStar);
}

void RatingStars::setRating(int rating) {
    rating = std::clamp(rating, 0, 5);
    if (rating == m_rating) return;
    m_rating = rating;
    syncAccessibleName();
    update();
}

void RatingStars::setColors(const QColor& filled, const QColor& empty) {
    m_filled = filled;
    m_empty = empty;
    update();
}

int RatingStars::starAt(const QPoint& pos) const {
    for (int star = 1; star <= 5; ++star)
        if (starRect(star).adjusted(0, -6, kGap, 6).contains(pos)) return star;
    return 0;
}

void RatingStars::request(int rating) {
    if (!isEnabled() || !m_onRate) return;
    m_onRate(std::clamp(rating, 0, 5));
}

void RatingStars::syncAccessibleName() {
    setAccessibleName(m_rating > 0 ? qtTrId("评分 %1 星").arg(m_rating) : qtTrId("未评分"));
}

void RatingStars::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (!isEnabled()) p.setOpacity(0.45);
    const int shown = (isEnabled() && m_hover > 0) ? m_hover : m_rating;   // 悬停预览
    for (int star = 1; star <= 5; ++star) {
        const bool filled = star <= shown;
        const QPixmap glyph = IconRepository::pixmap(
            filled ? QStringLiteral("favorite-on") : QStringLiteral("favorite"),
            filled ? m_filled : m_empty, kStar);
        p.drawPixmap(starRect(star), glyph);
    }
    if (hasFocus()) {
        p.setOpacity(1.0);
        p.setPen(QPen(m_filled, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
    }
}

void RatingStars::mouseMoveEvent(QMouseEvent* event) {
    const int star = starAt(event->position().toPoint());
    if (star != m_hover) {
        m_hover = star;
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void RatingStars::leaveEvent(QEvent* event) {
    m_hover = 0;
    update();
    QWidget::leaveEvent(event);
}

void RatingStars::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
    const int star = starAt(event->position().toPoint());
    if (star == 0) return;
    request(star == m_rating ? 0 : star);
    event->accept();
}

void RatingStars::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Down:
        request(m_rating - 1);
        return;
    case Qt::Key_Right:
    case Qt::Key_Up:
        request(m_rating + 1);
        return;
    default:
        QWidget::keyPressEvent(event);
    }
}

}  // namespace janus::ui
