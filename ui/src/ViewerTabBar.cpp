#include "ViewerTabBar.h"
#include "janus/uikit/IconRepository.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QTabBar>
#include <QToolButton>

namespace janus::ui {
using namespace janus::uikit;

namespace {

class InteractiveTabBar final : public QTabBar {
    Q_OBJECT
public:
    explicit InteractiveTabBar(QWidget* parent = nullptr) : QTabBar(parent) {}

signals:
    void emptyAreaDoubleClicked();

protected:
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::MiddleButton) {
            const int idx = tabAt(event->position().toPoint());
            if (idx >= 0) {
                emit tabCloseRequested(idx);
                event->accept();
                return;
            }
        }
        QTabBar::mouseReleaseEvent(event);
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && tabAt(event->position().toPoint()) < 0) {
            emit emptyAreaDoubleClicked();
            event->accept();
            return;
        }
        QTabBar::mouseDoubleClickEvent(event);
    }
};

}  // namespace

ViewerTabBar::ViewerTabBar(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("viewerTabStrip"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 2, 6, 0);
    layout->setSpacing(4);

    auto* bar = new InteractiveTabBar(this);
    bar->setObjectName(QStringLiteral("viewerTabBar"));
    bar->setAccessibleName(qtTrId("标签页栏"));
#ifdef Q_OS_MACOS
    bar->setDocumentMode(false);
#else
    bar->setDocumentMode(true);
#endif
    bar->setDrawBase(false);
    bar->setExpanding(false);
    bar->setElideMode(Qt::ElideRight);
    bar->setMovable(true);
    bar->setTabsClosable(true);
    bar->setUsesScrollButtons(true);
    bar->setSelectionBehaviorOnRemove(QTabBar::SelectRightTab);
    bar->setContextMenuPolicy(Qt::CustomContextMenu);
    bar->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_tabBar = bar;

    m_addButton = new QToolButton(this);
    m_addButton->setObjectName(QStringLiteral("tabBarAddButton"));
    m_addButton->setAccessibleName(qtTrId("新建标签页"));
    m_addButton->setToolTip(qtTrId("新建标签页 (Ctrl+N)"));
    m_addButton->setAutoRaise(true);
    m_addButton->setCursor(Qt::PointingHandCursor);
    m_addButton->setFixedSize(26, 26);
    m_addButton->setIconSize(QSize(14, 14));

    layout->addWidget(m_tabBar, 0, Qt::AlignBottom);
    layout->addWidget(m_addButton, 0, Qt::AlignVCenter);
    layout->addStretch(1);

    connect(m_tabBar, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) emit tabSelected(index);
    });
    connect(m_tabBar, &QTabBar::tabCloseRequested, this, &ViewerTabBar::tabCloseRequested);
    connect(m_tabBar, &QTabBar::tabMoved, this, &ViewerTabBar::tabMoved);
    connect(m_tabBar, &QWidget::customContextMenuRequested,
            this, &ViewerTabBar::showTabContextMenu);
    connect(bar, &InteractiveTabBar::emptyAreaDoubleClicked,
            this, &ViewerTabBar::newTabRequested);
    connect(m_addButton, &QToolButton::clicked, this, &ViewerTabBar::newTabRequested);
}

ViewerTabBar::~ViewerTabBar() {
    if (m_tabBar) m_tabBar->disconnect(this);
    if (m_addButton) m_addButton->disconnect(this);
}

void ViewerTabBar::syncTabs(const QStringList& titles, const QStringList& tooltips,
                            const QStringList& filePaths, int activeIndex) {
    if (!m_tabBar) return;
    m_filePaths = filePaths;
    const QSignalBlocker blocker(m_tabBar);
    const int targetCount = static_cast<int>(titles.size());
    while (m_tabBar->count() > targetCount)
        m_tabBar->removeTab(m_tabBar->count() - 1);
    for (int i = 0; i < targetCount; ++i) {
        if (i >= m_tabBar->count()) m_tabBar->addTab(titles.at(i));
        else if (m_tabBar->tabText(i) != titles.at(i)) m_tabBar->setTabText(i, titles.at(i));
        const QString tip = i < tooltips.size() ? tooltips.at(i) : QString();
        if (m_tabBar->tabToolTip(i) != tip) m_tabBar->setTabToolTip(i, tip);
    }
    if (activeIndex >= 0 && activeIndex < m_tabBar->count()
        && m_tabBar->currentIndex() != activeIndex) {
        m_tabBar->setCurrentIndex(activeIndex);
    }
    m_tabBar->updateGeometry();
}

void ViewerTabBar::retintIcons(const QColor& foreground, qreal dpr) {
    if (!m_addButton) return;
    m_addButton->setIcon(IconRepository::icon(QStringLiteral("plus"), foreground, 14, dpr));
}

int ViewerTabBar::tabCount() const {
    return m_tabBar ? m_tabBar->count() : 0;
}

int ViewerTabBar::currentIndex() const {
    return m_tabBar ? m_tabBar->currentIndex() : -1;
}

void ViewerTabBar::showTabContextMenu(const QPoint& localPos) {
    if (!m_tabBar) return;
    const int idx = m_tabBar->tabAt(localPos);
    if (idx < 0) return;

    QMenu menu(this);
    menu.setObjectName(QStringLiteral("viewerTabContextMenu"));

    QAction* newAct = menu.addAction(qtTrId("新建标签页"));
    connect(newAct, &QAction::triggered, this, &ViewerTabBar::newTabRequested);

    menu.addSeparator();
    QAction* closeAct = menu.addAction(qtTrId("关闭标签页"));
    connect(closeAct, &QAction::triggered, this, [this, idx] { emit tabCloseRequested(idx); });

    QAction* closeOthersAct = menu.addAction(qtTrId("关闭其他标签页"));
    closeOthersAct->setEnabled(m_tabBar->count() > 1);
    connect(closeOthersAct, &QAction::triggered,
            this, [this, idx] { emit closeOtherTabsRequested(idx); });

    QAction* closeRightAct = menu.addAction(qtTrId("关闭右侧标签页"));
    closeRightAct->setEnabled(idx + 1 < m_tabBar->count());
    connect(closeRightAct, &QAction::triggered,
            this, [this, idx] { emit closeTabsToRightRequested(idx); });

    if (idx < m_filePaths.size() && !m_filePaths.at(idx).isEmpty()) {
        menu.addSeparator();
        QAction* copyPathAct = menu.addAction(qtTrId("复制文件路径"));
        connect(copyPathAct, &QAction::triggered,
                this, [this, idx] { emit copyTabPathRequested(idx); });
    }

    menu.exec(m_tabBar->mapToGlobal(localPos));
}

}  // namespace janus::ui

#include "ViewerTabBar.moc"
