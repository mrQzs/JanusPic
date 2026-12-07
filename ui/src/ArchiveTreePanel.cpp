#include "ArchiveTreePanel.h"

#include "janus/uikit/IconRepository.h"

#include <QEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace janus::ui {
using namespace janus::uikit;

namespace {
constexpr int kRelRole = Qt::UserRole;          // relPath
constexpr int kKindRole = Qt::UserRole + 1;     // 0=archive 根 / 1=虚拟目录
}  // namespace

ArchiveTreePanel::ArchiveTreePanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("fbArchiveTree"));
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("fbArchiveTreeView"));
    m_tree->setColumnCount(2);
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_tree->setAccessibleName(tr("压缩包虚拟目录"));
    lay->addWidget(m_tree);

    // 片2 复核中1:clicked+activated 双连(键盘 Enter/回车可达,先例
    // FolderTreePanel);activated 与 clicked 对鼠标双击可能双发,消费方
    // setArchiveInnerDir 幂等(同 rel no-op)天然吸收。
    const auto fire = [this](QTreeWidgetItem* item, int) {
        if (item) emit navigate(item->data(0, kRelRole).toString());
    };
    connect(m_tree, &QTreeWidget::itemClicked, this, fire);
    connect(m_tree, &QTreeWidget::itemActivated, this, fire);
    m_tree->installEventFilter(this);
}

void ArchiveTreePanel::clear() { m_tree->clear(); }

void ArchiveTreePanel::setTree(const ArchiveTreeNode& root,
                               const QString& archiveName) {
    m_tree->clear();

    auto* rootItem = new QTreeWidgetItem(m_tree);
    rootItem->setText(0, archiveName);
    rootItem->setData(0, kRelRole, QString());
    rootItem->setData(0, kKindRole, 0);
    if (root.imageCount > 0)
        rootItem->setText(1, QString::number(root.imageCount));
    rootItem->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);

    std::function<void(QTreeWidgetItem*, const ArchiveTreeNode&)> addDirs =
        [&](QTreeWidgetItem* parentItem, const ArchiveTreeNode& node) {
            for (const ArchiveTreeNode& dir : node.dirs) {
                auto* it = new QTreeWidgetItem(parentItem);
                it->setText(0, dir.name);
                it->setData(0, kRelRole, dir.relPath);
                it->setData(0, kKindRole, 1);
                if (dir.imageCount > 0)
                    it->setText(1, QString::number(dir.imageCount));
                it->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
                addDirs(it, dir);
            }
        };
    addDirs(rootItem, root);

    rebuildIcons();
    m_tree->expandAll();
    m_tree->setCurrentItem(rootItem);
}

void ArchiveTreePanel::rebuildIcons() {
    const int side = std::max(14, fontMetrics().height() - 2);
    const QColor muted = palette().color(QPalette::WindowText);
    const QIcon arc = IconRepository::icon(QStringLiteral("archive"), muted, side);
    const QIcon dir = IconRepository::icon(QStringLiteral("folder"), muted, side);
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        it->setIcon(0, it->data(0, kKindRole).toInt() == 0 ? arc : dir);
        for (int i = 0; i < it->childCount(); ++i) walk(it->child(i));
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        walk(m_tree->topLevelItem(i));
}

QTreeWidgetItem* ArchiveTreePanel::itemForRel(const QString& rel) const {
    QTreeWidgetItem* hit = nullptr;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        if (hit) return;
        if (it->data(0, kRelRole).toString() == rel) { hit = it; return; }
        for (int i = 0; i < it->childCount(); ++i) walk(it->child(i));
    };
    for (int i = 0; i < m_tree->topLevelItemCount() && !hit; ++i)
        walk(m_tree->topLevelItem(i));
    return hit;
}

void ArchiveTreePanel::setCurrentDir(const QString& rel) {
    if (QTreeWidgetItem* it = itemForRel(rel)) {
        const QSignalBlocker block(m_tree);   // 同步高亮不发 navigate
        m_tree->setCurrentItem(it);
    }
}

int ArchiveTreePanel::itemCountForTest() const {
    int n = 0;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        ++n;
        for (int i = 0; i < it->childCount(); ++i) walk(it->child(i));
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        walk(m_tree->topLevelItem(i));
    return n;
}

void ArchiveTreePanel::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::FontChange || e->type() == QEvent::PaletteChange)
        rebuildIcons();
}

bool ArchiveTreePanel::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_tree && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (mods == Qt::NoModifier
            && (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
            if (QTreeWidgetItem* item = m_tree->currentItem()) {
                emit navigate(item->data(0, kRelRole).toString());
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace janus::ui
