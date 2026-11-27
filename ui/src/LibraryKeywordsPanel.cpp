#include "LibraryKeywordsPanel.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr int kRoleKwId = Qt::UserRole;
}  // namespace

LibraryKeywordsPanel::LibraryKeywordsPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fbKwPanel"));

    auto* rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 4, 0, 4);
    rootLay->setSpacing(2);

    auto* headRow = new QHBoxLayout;
    headRow->setContentsMargins(8, 2, 6, 2);
    headRow->setSpacing(4);

    m_title = new QLabel(qtTrId("关键词"), this);
    m_title->setObjectName(QStringLiteral("fbKwTitle"));
    m_title->setProperty("janusRole", QStringLiteral("treeCap"));
    headRow->addWidget(m_title);
    headRow->addStretch(1);

    m_addBtn = new QToolButton(this);
    m_addBtn->setObjectName(QStringLiteral("fbKwAdd"));
    m_addBtn->setAutoRaise(true);
    m_addBtn->setText(QStringLiteral("+"));
    m_addBtn->setToolTip(qtTrId("新建关键词…"));
    m_addBtn->setAccessibleName(qtTrId("新建关键词"));
    connect(m_addBtn, &QToolButton::clicked, this, [this] {
        emit createKeywordRequested(0);
    });
    headRow->addWidget(m_addBtn);
    rootLay->addLayout(headRow);

    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("fbKwTree"));
    m_tree->setHeaderHidden(true);
    m_tree->setFrameShape(QFrame::NoFrame);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setAccessibleName(qtTrId("层级关键词树"));
    m_tree->hide();

    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!item) return;
        const qint64 id = item->data(0, kRoleKwId).toLongLong();
        if (id == m_activeFilterId)
            emit filterByKeywordRequested(0);
        else
            emit filterByKeywordRequested(id);
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* item = m_tree->itemAt(pos);
        QMenu menu(this);
        if (!item) {
            QAction* addRoot = menu.addAction(qtTrId("新建顶级关键词…"));
            connect(addRoot, &QAction::triggered, this, [this] { emit createKeywordRequested(0); });
            menu.exec(m_tree->viewport()->mapToGlobal(pos));
            return;
        }
        const qint64 id = item->data(0, kRoleKwId).toLongLong();
        QAction* addChild = menu.addAction(qtTrId("新建子关键词…"));
        connect(addChild, &QAction::triggered, this, [this, id] { emit createKeywordRequested(id); });

        QAction* tagSel = menu.addAction(qtTrId("为所选项目打标"));
        tagSel->setEnabled(m_hasSelection);
        connect(tagSel, &QAction::triggered, this, [this, id] { emit tagSelectionRequested(id); });

        QAction* untagSel = menu.addAction(qtTrId("从所选项目移除标签"));
        untagSel->setEnabled(m_hasSelection);
        connect(untagSel, &QAction::triggered, this, [this, id] { emit untagSelectionRequested(id); });

        menu.addSeparator();
        QAction* renameAct = menu.addAction(qtTrId("重命名…"));
        connect(renameAct, &QAction::triggered, this, [this, id] { emit renameKeywordRequested(id); });

        QAction* mergeAct = menu.addAction(qtTrId("合并到…"));
        mergeAct->setEnabled(m_nodes.size() > 1);
        connect(mergeAct, &QAction::triggered, this, [this, id] { emit mergeKeywordRequested(id); });

        menu.addSeparator();
        QAction* delAct = menu.addAction(qtTrId("删除关键词"));
        connect(delAct, &QAction::triggered, this, [this, id] { emit deleteKeywordRequested(id); });

        menu.exec(m_tree->viewport()->mapToGlobal(pos));
    });
    rootLay->addWidget(m_tree);
}

void LibraryKeywordsPanel::setKeywords(const QVector<janus::core::KeywordNode>& nodes) {
    m_nodes = nodes;
    rebuildTree();
}

void LibraryKeywordsPanel::setActiveFilterKeywordId(qint64 keywordId) {
    m_activeFilterId = keywordId;
    if (!m_tree) return;
    const QSignalBlocker blocker(m_tree);
    if (keywordId <= 0) {
        m_tree->setCurrentItem(nullptr);
        return;
    }
    QTreeWidgetItemIterator it(m_tree);
    while (*it) {
        if ((*it)->data(0, kRoleKwId).toLongLong() == keywordId) {
            m_tree->setCurrentItem(*it);
            break;
        }
        ++it;
    }
}

void LibraryKeywordsPanel::setHasSelection(bool hasSelection) {
    m_hasSelection = hasSelection;
}

qint64 LibraryKeywordsPanel::selectedKeywordId() const {
    if (!m_tree || !m_tree->currentItem()) return 0;
    return m_tree->currentItem()->data(0, kRoleKwId).toLongLong();
}

void LibraryKeywordsPanel::rebuildTree() {
    if (!m_tree) return;
    const QSignalBlocker blocker(m_tree);
    m_tree->clear();

    QHash<qint64, QTreeWidgetItem*> items;
    // Two-pass build guarantees children attach even if parent appeared later.
    for (const auto& n : m_nodes) {
        const QString text = n.directFileCount > 0
            ? QStringLiteral("%1 (%2)").arg(n.name).arg(n.directFileCount)
            : n.name;
        auto* item = new QTreeWidgetItem(QStringList{text});
        item->setData(0, kRoleKwId, n.id);
        item->setToolTip(0, n.fullPath);
        items.insert(n.id, item);
    }
    for (const auto& n : m_nodes) {
        QTreeWidgetItem* item = items.value(n.id, nullptr);
        if (!item) continue;
        if (n.parentId > 0 && items.contains(n.parentId)) {
            items.value(n.parentId)->addChild(item);
        } else {
            m_tree->addTopLevelItem(item);
        }
        if (n.id == m_activeFilterId) m_tree->setCurrentItem(item);
    }
    m_tree->expandAll();
    const bool has = !m_nodes.isEmpty();
    m_tree->setVisible(has);
    if (has) m_tree->setMaximumHeight(168);
}

}  // namespace janus::ui
