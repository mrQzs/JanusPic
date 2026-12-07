#include "LibraryLocationsPanel.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr int kRoleRootId = Qt::UserRole;
constexpr int kRolePath   = Qt::UserRole + 1;
constexpr int kRoleOnline = Qt::UserRole + 2;
}  // namespace

LibraryLocationsPanel::LibraryLocationsPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fbLibPanel"));

    auto* rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 4, 0, 4);
    rootLay->setSpacing(2);

    // ---- Compact header row ----
    auto* headRow = new QHBoxLayout;
    headRow->setContentsMargins(8, 2, 6, 2);
    headRow->setSpacing(4);

    m_title = new QLabel(qtTrId("图库位置"), this);
    m_title->setObjectName(QStringLiteral("fbLibTitle"));
    m_title->setProperty("janusRole", QStringLiteral("treeCap"));
    headRow->addWidget(m_title);
    headRow->addStretch(1);

    m_pauseBtn = new QToolButton(this);
    m_pauseBtn->setObjectName(QStringLiteral("fbLibPause"));
    m_pauseBtn->setAutoRaise(true);
    m_pauseBtn->setText(qtTrId("暂停"));
    m_pauseBtn->setToolTip(qtTrId("暂停或继续图库扫描"));
    m_pauseBtn->setAccessibleName(qtTrId("暂停或继续图库扫描"));
    m_pauseBtn->hide();
    connect(m_pauseBtn, &QToolButton::clicked, this,
            &LibraryLocationsPanel::pauseResumeRequested);
    headRow->addWidget(m_pauseBtn);

    m_rebuildBtn = new QToolButton(this);
    m_rebuildBtn->setObjectName(QStringLiteral("fbLibRebuild"));
    m_rebuildBtn->setAutoRaise(true);
    m_rebuildBtn->setText(qtTrId("重建"));
    m_rebuildBtn->setToolTip(qtTrId("重建图库索引"));
    m_rebuildBtn->setAccessibleName(qtTrId("重建图库索引"));
    m_rebuildBtn->hide();
    connect(m_rebuildBtn, &QToolButton::clicked, this,
            &LibraryLocationsPanel::rebuildRequested);
    headRow->addWidget(m_rebuildBtn);

    m_addBtn = new QToolButton(this);
    m_addBtn->setObjectName(QStringLiteral("fbLibAdd"));
    m_addBtn->setAutoRaise(true);
    m_addBtn->setText(QStringLiteral("+"));
    m_addBtn->setToolTip(qtTrId("添加图库位置…"));
    m_addBtn->setAccessibleName(qtTrId("添加图库位置"));
    connect(m_addBtn, &QToolButton::clicked, this,
            &LibraryLocationsPanel::addRootRequested);
    headRow->addWidget(m_addBtn);

    rootLay->addLayout(headRow);

    // ---- Corrupt DB banner (hidden unless index corruption detected) ----
    m_corruptBar = new QWidget(this);
    m_corruptBar->setObjectName(QStringLiteral("fbLibCorruptBar"));
    auto* corruptLay = new QHBoxLayout(m_corruptBar);
    corruptLay->setContentsMargins(8, 2, 8, 4);
    corruptLay->setSpacing(6);
    m_corruptLabel = new QLabel(qtTrId("索引已损坏"), m_corruptBar);
    m_corruptLabel->setObjectName(QStringLiteral("fbLibCorruptLabel"));
    m_corruptLabel->setWordWrap(true);
    corruptLay->addWidget(m_corruptLabel, 1);
    m_corruptRebuildBtn = new QPushButton(qtTrId("重建索引"), m_corruptBar);
    m_corruptRebuildBtn->setObjectName(QStringLiteral("fbLibCorruptRebuild"));
    m_corruptRebuildBtn->setAutoDefault(false);
    connect(m_corruptRebuildBtn, &QPushButton::clicked, this,
            &LibraryLocationsPanel::rebuildRequested);
    corruptLay->addWidget(m_corruptRebuildBtn);
    m_corruptBar->hide();
    rootLay->addWidget(m_corruptBar);

    // ---- Registered roots list ----
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("fbLibList"));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setAccessibleName(qtTrId("图库位置列表"));
    m_list->hide();
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        updateActionVisibility();
        if (item->data(kRoleOnline).toBool()) {
            emit navigateRequested(item->data(kRolePath).toString());
        } else {
            m_statusLabel->setText(qtTrId("该图库位置已离线，可点击「重新定位」关联新路径。"));
            m_statusLabel->show();
        }
    });
    connect(m_list, &QListWidget::itemActivated, this, &LibraryLocationsPanel::activateRootItem);
    m_list->installEventFilter(this);
    connect(m_list, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem*, QListWidgetItem*) { updateActionVisibility(); });
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QListWidgetItem* item = m_list->itemAt(pos);
        if (!item) return;
        const qint64 rootId = item->data(kRoleRootId).toLongLong();
        const bool online = item->data(kRoleOnline).toBool();

        QMenu menu(this);
        QAction* scanAct = menu.addAction(qtTrId("立即扫描"));
        scanAct->setEnabled(online);
        connect(scanAct, &QAction::triggered, this, [this, rootId] {
            emit scanRootRequested(rootId);
        });
        QAction* relocateAct = menu.addAction(qtTrId("重新定位…"));
        connect(relocateAct, &QAction::triggered, this, [this, rootId] {
            emit relocateRootRequested(rootId);
        });
        menu.addSeparator();
        QAction* removeAct = menu.addAction(qtTrId("移出图库"));
        connect(removeAct, &QAction::triggered, this, [this, rootId] {
            emit removeRootRequested(rootId);
        });
        menu.exec(m_list->viewport()->mapToGlobal(pos));
    });
    rootLay->addWidget(m_list);

    // ---- Offline quick-action strip ----
    m_offlineBar = new QWidget(this);
    m_offlineBar->setObjectName(QStringLiteral("fbLibOfflineBar"));
    auto* offLay = new QHBoxLayout(m_offlineBar);
    offLay->setContentsMargins(8, 2, 8, 2);
    offLay->setSpacing(6);
    m_relocateBtn = new QPushButton(qtTrId("重新定位…"), m_offlineBar);
    m_relocateBtn->setObjectName(QStringLiteral("fbLibRelocate"));
    m_relocateBtn->setAutoDefault(false);
    connect(m_relocateBtn, &QPushButton::clicked, this, [this] {
        const qint64 id = selectedRootId();
        if (id > 0) emit relocateRootRequested(id);
    });
    offLay->addWidget(m_relocateBtn);
    offLay->addStretch(1);
    m_offlineBar->hide();
    rootLay->addWidget(m_offlineBar);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setObjectName(QStringLiteral("fbLibStatus"));
    m_statusLabel->setProperty("janusRole", QStringLiteral("treeCap"));
    m_statusLabel->setContentsMargins(8, 0, 8, 2);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->hide();
    rootLay->addWidget(m_statusLabel);
}

void LibraryLocationsPanel::setRoots(const QVector<janus::core::LibraryRoot>& roots) {
    m_roots = roots;
    rebuildList();
    updateActionVisibility();
}

void LibraryLocationsPanel::setCurrentDir(const QString& dir) {
    m_currentDir = janus::core::LibraryIndexStore::normalizeDirPath(dir);
    if (!m_list) return;
    const QSignalBlocker blocker(m_list);
    for (int i = 0; i < m_list->count(); ++i) {
        const QString p = m_list->item(i)->data(kRolePath).toString();
        if (!m_currentDir.isEmpty()
            && QString::compare(p, m_currentDir, Qt::CaseInsensitive) == 0) {
            m_list->setCurrentRow(i);
            break;
        }
    }
    updateActionVisibility();
}

void LibraryLocationsPanel::setScanState(qint64 activeRootId, bool scanning,
                                         bool paused, int scannedCount) {
    m_activeRootId = activeRootId;
    m_scanning = scanning;
    m_paused = paused;
    m_scannedCount = scannedCount;
    rebuildList();
    updateActionVisibility();
}

void LibraryLocationsPanel::setCorruptState(bool corrupt, const QString& detail) {
    m_corrupt = corrupt;
    if (m_corruptBar) m_corruptBar->setVisible(corrupt);
    if (m_corruptLabel) {
        m_corruptLabel->setText(detail.isEmpty() ? qtTrId("图库索引已损坏") : detail);
    }
    updateActionVisibility();
}

qint64 LibraryLocationsPanel::selectedRootId() const {
    if (!m_list) return 0;
    const QListWidgetItem* item = m_list->currentItem();
    return item ? item->data(kRoleRootId).toLongLong() : 0;
}

int LibraryLocationsPanel::rootCount() const {
    return m_roots.size();
}

void LibraryLocationsPanel::rebuildList() {
    if (!m_list) return;
    const qint64 prevSelected = selectedRootId();
    const QSignalBlocker blocker(m_list);
    m_list->clear();

    for (const auto& r : m_roots) {
        QString text;
        if (!r.online) {
            text = qtTrId("%1 · 离线（%2 张）").arg(r.label).arg(r.fileCount);
        } else if (m_scanning && r.id == m_activeRootId) {
            text = m_paused
                ? qtTrId("%1 · 已暂停（%2）").arg(r.label).arg(m_scannedCount)
                : qtTrId("%1 · 扫描中（%2）").arg(r.label).arg(m_scannedCount);
        } else {
            text = qtTrId("%1 · %2 张").arg(r.label).arg(r.fileCount);
        }
        auto* item = new QListWidgetItem(text, m_list);
        item->setData(kRoleRootId, r.id);
        item->setData(kRolePath, r.path);
        item->setData(kRoleOnline, r.online);
        item->setToolTip(r.online
            ? QDir::toNativeSeparators(r.path)
            : qtTrId("%1（离线）").arg(QDir::toNativeSeparators(r.path)));
        if (r.id == prevSelected) m_list->setCurrentItem(item);
    }

    const bool hasRoots = !m_roots.isEmpty();
    m_list->setVisible(hasRoots);
    if (hasRoots) {
        const int rowH = qMax(1, m_list->sizeHintForRow(0));
        const int rows = qMin(m_list->count(), 5);
        m_list->setMaximumHeight(rowH * rows + 2 * m_list->frameWidth() + 4);
    }
}

void LibraryLocationsPanel::updateActionVisibility() {
    if (m_pauseBtn) {
        m_pauseBtn->setVisible(m_scanning);
        m_pauseBtn->setText(m_paused ? qtTrId("继续") : qtTrId("暂停"));
    }
    if (m_rebuildBtn) {
        m_rebuildBtn->setVisible(!m_roots.isEmpty() || m_corrupt);
    }
    bool selectedOffline = false;
    if (m_list && m_list->currentItem())
        selectedOffline = !m_list->currentItem()->data(kRoleOnline).toBool();
    if (m_offlineBar) m_offlineBar->setVisible(selectedOffline);

    if (m_statusLabel) {
        if (m_scanning) {
            m_statusLabel->setText(m_paused
                ? qtTrId("索引已暂停（已扫描 %1 张）").arg(m_scannedCount)
                : qtTrId("正在后台扫描索引（%1 张）…").arg(m_scannedCount));
            m_statusLabel->show();
        } else if (!selectedOffline) {
            m_statusLabel->hide();
        }
    }
}

void LibraryLocationsPanel::activateRootItem(QListWidgetItem* item) {
    if (!item) return;
    if (item->data(kRoleOnline).toBool()) {
        emit navigateRequested(item->data(kRolePath).toString());
    } else {
        emit relocateRootRequested(item->data(kRoleRootId).toLongLong());
    }
}

bool LibraryLocationsPanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_list && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (mods == Qt::NoModifier
            && (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
            if (QListWidgetItem* item = m_list->currentItem()) {
                activateRootItem(item);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace janus::ui
