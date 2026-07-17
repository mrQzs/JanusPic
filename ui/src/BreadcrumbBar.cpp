#include "BreadcrumbBar.h"

#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

#include <algorithm>

namespace janus::ui {

BreadcrumbBar::BreadcrumbBar(QWidget* parent) : QWidget(parent) {
    // S-BROWSE 片2(设计 .crumb):整条=凹陷槽(sunken 底+hairline 边+
    // 圆角,QSS 段经 #fbCrumbs 命中),段为内嵌轻药丸;高 32px 档按字高派生。
    setObjectName(QStringLiteral("fbCrumbs"));
    m_layout = new QHBoxLayout(this);
    m_layout->setSpacing(1);
    applyMetrics();
}

// 复核修正(中):字号缩放(FontChange)后重算槽高与内距,存活窗口不裁切。
void BreadcrumbBar::applyMetrics() {
    const int fh = fontMetrics().height();
    setFixedHeight(std::max(28, fh * 2));
    m_layout->setContentsMargins(std::max(6, qRound(fh * 0.5)), 0,
                                 std::max(6, qRound(fh * 0.5)), 0);
}

void BreadcrumbBar::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange) applyMetrics();
}

void BreadcrumbBar::setPath(const QString& dir) {
    m_path = QDir(dir).absolutePath();   // 统一为 '/' 分隔

    while (QLayoutItem* it = m_layout->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }
        delete it;
    }

    const bool unc = m_path.startsWith(QStringLiteral("//"));
    const QStringList parts = m_path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString cum;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0)
            cum = unc ? QStringLiteral("//") + parts[0]                       // UNC: //server
                      : parts[0].endsWith(QLatin1Char(':')) ? parts[0] + QLatin1Char('/')  // 盘符 D: → D:/
                                                            : QLatin1Char('/') + parts[0];  // POSIX 根
        else
            cum += (cum.endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + parts[i];

        auto* btn = new QToolButton(this);
        btn->setText(parts[i]);
        btn->setAutoRaise(true);
        btn->setCursor(Qt::PointingHandCursor);
        // 段药丸(设计 .crumb-seg):hover 轻底;当前段(末段)加粗无底
        // ——样式经全局属性段(rebuildStyleSheet)命中。
        btn->setProperty("janusCrumbSeg", true);
        if (i == parts.size() - 1) btn->setProperty("janusCrumbCur", true);
        const QString target = cum;
        connect(btn, &QToolButton::clicked, this, [this, target] { emit navigate(target); });
        m_layout->addWidget(btn);

        if (i < parts.size() - 1) {
            auto* sep = new QLabel(QStringLiteral("›"), this);
            sep->setProperty("janusCrumbSep", true);   // 设计 .crumb-sep:faint
            m_layout->addWidget(sep);
        }
    }
    m_layout->addStretch(1);
}

}  // namespace janus::ui
