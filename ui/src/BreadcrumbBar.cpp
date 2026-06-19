#include "BreadcrumbBar.h"

#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace janus::ui {

BreadcrumbBar::BreadcrumbBar(QWidget* parent) : QWidget(parent) {
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(1);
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
        const QString target = cum;
        connect(btn, &QToolButton::clicked, this, [this, target] { emit navigate(target); });
        m_layout->addWidget(btn);

        if (i < parts.size() - 1)
            m_layout->addWidget(new QLabel(QStringLiteral("›"), this));
    }
    m_layout->addStretch(1);
}

}  // namespace janus::ui
