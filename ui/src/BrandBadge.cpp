#include "BrandBadge.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>

#include <algorithm>

namespace janus::ui {

BrandBadge::BrandBadge(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("brandBadge"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 0, 8, 0);
    row->setSpacing(7);

    m_logo = new QLabel(this);
    m_logo->setObjectName(QStringLiteral("brandLogo"));
    // 固定品牌色:青→品红斜向渐变(“一体两面”),不随主题。
    m_logo->setStyleSheet(QStringLiteral(
        "background:qlineargradient(x1:0,y1:0,x2:1,y2:1,"
        "stop:0 #22d3ee, stop:1 #e879f9); border-radius:5px;"));

    m_janus = new QLabel(QStringLiteral("Janus"), this);
    m_janus->setObjectName(QStringLiteral("brandJanus"));
    m_janus->setStyleSheet(QStringLiteral("font-weight:500;"));
    m_pic = new QLabel(QStringLiteral("Pic"), this);
    m_pic->setObjectName(QStringLiteral("brandPic"));
    m_pic->setStyleSheet(QStringLiteral("font-weight:800;"));

    row->addWidget(m_logo);
    row->addWidget(m_janus);
    row->addWidget(m_pic);

    relayoutLogo();
}

void BrandBadge::relayoutLogo() {
    if (!m_logo) return;
    const int s = std::max(12, fontMetrics().height() + 2);   // 由字高派生,随 DPI/字号缩放
    m_logo->setFixedSize(s, s);
}

QString BrandBadge::wordmark() const {
    return (m_janus ? m_janus->text() : QString())
         + (m_pic ? m_pic->text() : QString());
}

int BrandBadge::logoSide() const { return m_logo ? m_logo->width() : 0; }

void BrandBadge::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) relayoutLogo();
}

}  // namespace janus::ui
