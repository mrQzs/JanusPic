#include "BrowseDetailsView.h"

#include "BrowseModel.h"

#include <QLocale>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTreeView>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
// 名称列上携带条目路径的角色：分组标题行不设置，故据此区分分组/条目。
QString pathFromIndex(const QModelIndex& index) {
    if (!index.isValid()) return {};
    return index.siblingAtColumn(0).data(Qt::UserRole).toString();
}

// 从 BrowseModel 全量重建 QStandardItemModel：分组为顶层行，条目为 5 列子行。
void rebuildInto(QTreeView* tree, BrowseModel* model) {
    auto* sm = qobject_cast<QStandardItemModel*>(tree->model());
    if (!sm) return;
    sm->clear();
    sm->setHorizontalHeaderLabels(
        {QStringLiteral("名称"), QStringLiteral("类型"), QStringLiteral("修改日期"),
         QStringLiteral("大小"), QStringLiteral("尺寸")});
    if (!model) return;

    const QLocale locale;
    for (int g = 0; g < model->groupCount(); ++g) {
        auto* groupItem = new QStandardItem(model->groupTitle(g));
        groupItem->setEditable(false);
        sm->appendRow(groupItem);

        for (int row = 0; row < model->itemCount(g); ++row) {
            const BrowseModel::Entry& e = model->entryAt(g, row);

            auto* nameItem = new QStandardItem(e.name);
            nameItem->setData(e.path, Qt::UserRole);

            const QString type = e.isFolder ? QStringLiteral("文件夹") : e.ext;
            const QString mtime = e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
            const QString size = e.isFolder ? QStringLiteral("%1 项").arg(e.childCount)
                                            : locale.formattedDataSize(e.bytes);
            const QString dim = (!e.isFolder && e.pixelSize.isValid())
                                    ? QStringLiteral("%1×%2")
                                          .arg(e.pixelSize.width())
                                          .arg(e.pixelSize.height())
                                    : QStringLiteral("—");

            QList<QStandardItem*> cells{nameItem, new QStandardItem(type),
                                        new QStandardItem(mtime), new QStandardItem(size),
                                        new QStandardItem(dim)};
            for (auto* cell : cells) cell->setEditable(false);
            groupItem->appendRow(cells);
        }
    }
    tree->expandAll();
}
}  // namespace

BrowseDetailsView::BrowseDetailsView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_tree = new QTreeView(this);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setModel(new QStandardItemModel(m_tree));
    layout->addWidget(m_tree);

    connect(m_tree, &QTreeView::clicked, this, [this](const QModelIndex& index) {
        const QString path = pathFromIndex(index);
        if (!path.isEmpty()) emit focusEntryChanged(path);
    });
    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex& index) {
        const QString path = pathFromIndex(index);
        if (!path.isEmpty()) emit activated(path);
    });
}

void BrowseDetailsView::setModel(BrowseModel* model) {
    if (m_model == model) return;
    if (m_model) m_model->disconnect(this);
    m_model = model;
    if (m_model) {
        connect(m_model, &BrowseModel::reset, this,
                [this] { rebuildInto(m_tree, m_model); });
    }
    rebuildInto(m_tree, m_model);
}

}  // namespace janus::ui
