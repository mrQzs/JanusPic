#include <QCoreApplication>
#include "CanvasBanner.h"
#include "janus/uikit/IconRepository.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace janus::ui {
using namespace janus::uikit;

CanvasBanner::CanvasBanner(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("canvasBanner"));
    setAccessibleName(qtTrId("提示"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(14, 12, 14, 12);
    row->setSpacing(12);
    m_icon = new QLabel(this);
    m_icon->setObjectName(QStringLiteral("canvasBannerIcon"));
    row->addWidget(m_icon, 0, Qt::AlignVCenter);
    auto* column = new QVBoxLayout;
    column->setSpacing(2);
    m_text = new QLabel(this);
    m_text->setObjectName(QStringLiteral("canvasBannerText"));
    m_path = new QLabel(this);
    m_path->setObjectName(QStringLiteral("canvasBannerPath"));
    m_path->setMinimumWidth(80);
    column->addWidget(m_text);
    column->addWidget(m_path);
    row->addLayout(column, 1);
    m_secondary = new QPushButton(qtTrId("复制图像"), this);
    m_secondary->setObjectName(QStringLiteral("canvasBannerSecondary"));
    m_secondary->setAutoDefault(false);
    m_primary = new QPushButton(qtTrId("安全另存为…"), this);
    m_primary->setObjectName(QStringLiteral("canvasBannerPrimary"));
    m_primary->setDefault(true);   // 全局 QSS 的 :default 即主按钮样式
    row->addWidget(m_secondary);
    row->addWidget(m_primary);
    connect(m_secondary, &QPushButton::clicked, this, &CanvasBanner::secondaryTriggered);
    connect(m_primary, &QPushButton::clicked, this, &CanvasBanner::primaryTriggered);
    if (parent) parent->installEventFilter(this);
    m_iconColor = palette().color(QPalette::WindowText);
    hide();
}

void CanvasBanner::present(const QString& text, const QString& path) {
    m_text->setText(text);
    setAccessibleDescription(text);
    m_path->setToolTip(path);
    m_path->setProperty("fullPath", path);
    setIconColor(m_iconColor);
    place();
    show();
    raise();
}

void CanvasBanner::dismiss() { hide(); }

void CanvasBanner::setIconColor(const QColor& color) {
    m_iconColor = color;
    const int side = std::max(14, fontMetrics().height());
    m_icon->setPixmap(IconRepository::pixmap(QStringLiteral("alert"), color, side));
}

void CanvasBanner::setTopInset(int inset) {
    if (inset == m_topInset) return;
    m_topInset = inset;
    if (isVisible()) place();
}

void CanvasBanner::place() {
    QWidget* p = parentWidget();
    if (!p) return;
    // 设计稿 700 宽、离顶 16;窄画布按可用宽度收,路径中段省略。
    const int width = std::min(700, p->width() - 32);
    const QString path = m_path->property("fullPath").toString();
    setFixedWidth(std::max(240, width));
    adjustSize();
    const int pathWidth = std::max(80, m_path->width());
    m_path->setText(m_path->fontMetrics().elidedText(path, Qt::ElideMiddle, pathWidth));
    move((p->width() - this->width()) / 2, 16 + m_topInset);
}

bool CanvasBanner::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) place();
    return QFrame::eventFilter(watched, event);
}

}  // namespace janus::ui
