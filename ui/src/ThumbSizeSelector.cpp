#include "ThumbSizeSelector.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

#include <algorithm>

namespace janus::ui {

ThumbSizeSelector::ThumbSizeSelector(int minPx, int maxPx, int stepPx, QWidget* parent)
    : QWidget(parent),
      m_min(minPx), m_max(maxPx), m_step(std::max(1, stepPx)), m_size(minPx) {
    setObjectName(QStringLiteral("thumbSizeSelector"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(4);

    m_dec = new QPushButton(QStringLiteral("−"), this);
    m_dec->setObjectName(QStringLiteral("thumbSizeDec"));
    m_dec->setProperty("janusQuickBtn", true);   // 紧凑图标按钮风格(全局 QSS)
    m_dec->setCursor(Qt::PointingHandCursor);
    m_label = new QLabel(this);
    m_label->setObjectName(QStringLiteral("thumbSizeLabel"));
    m_label->setAlignment(Qt::AlignCenter);
    // 等宽字体栈含 CJK 回退(与全局字体修复一致);宽度按内容自适应。
    QFont f = m_label->font();
    f.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("Consolas"),
                   QStringLiteral("Microsoft YaHei")});
    m_label->setFont(f);
    m_inc = new QPushButton(QStringLiteral("+"), this);
    m_inc->setObjectName(QStringLiteral("thumbSizeInc"));
    m_inc->setProperty("janusQuickBtn", true);   // 紧凑图标按钮风格(全局 QSS)
    m_inc->setCursor(Qt::PointingHandCursor);

    row->addWidget(m_dec);
    row->addWidget(m_label);
    row->addWidget(m_inc);

    connect(m_dec, &QPushButton::clicked, this, [this] { applySize(m_size - m_step, true); });
    connect(m_inc, &QPushButton::clicked, this, [this] { applySize(m_size + m_step, true); });

    applySize(m_size, false);
}

void ThumbSizeSelector::applySize(int px, bool emitSignal) {
    px = std::clamp(px, m_min, m_max);
    const bool changed = (px != m_size);
    m_size = px;
    m_label->setText(QStringLiteral("%1 px").arg(px));
    m_dec->setEnabled(px > m_min);
    m_inc->setEnabled(px < m_max);
    if (emitSignal && changed) emit sizeChanged(px);
}

void ThumbSizeSelector::setSize(int px) { applySize(px, false); }

QString ThumbSizeSelector::sizeText() const { return m_label ? m_label->text() : QString(); }

}  // namespace janus::ui
