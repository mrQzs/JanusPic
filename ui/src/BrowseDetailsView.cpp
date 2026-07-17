#include "BrowseDetailsView.h"

#include "BrowseModel.h"
#include "ThumbnailLoader.h"
#include "janus/ui/IconRepository.h"

#include <QAbstractItemView>
#include <QIcon>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLocale>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTreeView>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
// 列索引：保证表头顺序与每条目 cells 构建顺序不会悄悄错位。
// 片4:新增缩略列(设计 .det-th 44×32),名称列右移。
enum Col { Thumb = 0, Name, Type, Mtime, Size, Dim, ColCount };

// 名称列上携带条目路径的角色：分组标题行不设置，故据此区分分组/条目。
QString pathFromIndex(const QModelIndex& index) {
    if (!index.isValid()) return {};
    return index.siblingAtColumn(Col::Name).data(Qt::UserRole).toString();
}

// 从 BrowseModel 全量重建 QStandardItemModel：分组为顶层行，条目为 5 列子行。
void rebuildInto(QTreeView* tree, BrowseModel* model,
                 const QSet<QString>& starred) {
    auto* sm = qobject_cast<QStandardItemModel*>(tree->model());
    if (!sm) return;
    sm->clear();
    QStringList headers(Col::ColCount);
    headers[Col::Thumb] = QString();   // 缩略列无表头文案(设计)
    headers[Col::Name]  = QStringLiteral("名称");
    headers[Col::Type]  = QStringLiteral("类型");
    headers[Col::Mtime] = QStringLiteral("修改日期");
    headers[Col::Size]  = QStringLiteral("大小");
    headers[Col::Dim]   = QStringLiteral("尺寸");
    sm->setHorizontalHeaderLabels(headers);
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
            // 片4:收藏条目名称旁星(设计 .det-name .star 14px;
            // 色沿用网格星角标琥珀,产品内三处一致优先于稿面 accent-2)。
            if (!e.isFolder && starred.contains(e.path)) {
                const int px = tree->fontMetrics().height() + 1;
                nameItem->setIcon(QIcon(IconRepository::pixmap(
                    QStringLiteral("favorite-on"), QColor(0xf6, 0xb7, 0x3c), px)));
            }

            const QString type = e.isFolder ? QStringLiteral("文件夹") : e.ext;
            const QString mtime = e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
            const QString size = e.isFolder ? QStringLiteral("%1 项").arg(e.childCount)
                                            : locale.formattedDataSize(e.bytes);
            const QString dim = (!e.isFolder && e.pixelSize.isValid())
                                    ? QStringLiteral("%1×%2")
                                          .arg(e.pixelSize.width())
                                          .arg(e.pixelSize.height())
                                    : QStringLiteral("—");

            // 片4 缩略列:文件夹立即给青色 folder 图(palette Highlight
    // =主题强调,与网格剪影同径);图片行留空由 loader ready 异步填。
            auto* thumbItem = new QStandardItem();
            if (e.isFolder) {
                const int fpx = tree->fontMetrics().height() + 4;
                thumbItem->setIcon(QIcon(IconRepository::pixmap(
                    QStringLiteral("folder"),
                    tree->palette().color(QPalette::Highlight), fpx)));
            }

            QList<QStandardItem*> cells(Col::ColCount);
            cells[Col::Thumb] = thumbItem;
            cells[Col::Name]  = nameItem;
            cells[Col::Type]  = new QStandardItem(type);
            cells[Col::Mtime] = new QStandardItem(mtime);
            cells[Col::Size]  = new QStandardItem(size);
            cells[Col::Dim]   = new QStandardItem(dim);
            // 片4:数值列右对齐 + 尺寸列 mono(设计 .col-size/.col-dim)。
            cells[Col::Size]->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            cells[Col::Dim]->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            QFont mono = tree->font();
            mono.setFamilies({QStringLiteral("JetBrains Mono"),
                              QStringLiteral("Consolas")});
            cells[Col::Dim]->setFont(mono);
            for (auto* cell : cells) cell->setEditable(false);
            groupItem->appendRow(cells);
        }
    }
    tree->expandAll();
    // 片4:分组标题行跨全列(否则被窄缩略列截断)。
    for (int g = 0; g < sm->rowCount(); ++g)
        tree->setFirstColumnSpanned(g, QModelIndex(), true);
}
}  // namespace

BrowseDetailsView::BrowseDetailsView(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_tree = new QTreeView(this);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setModel(new QStandardItemModel(m_tree));
    // 片4:缩略列 44×32 档(字高派生);表头随 QSS 段(rebuildStyleSheet)。
    const int fh = fontMetrics().height();
    m_tree->setIconSize(QSize(qRound(fh * 2.75), fh * 2));
    layout->addWidget(m_tree);

    // 由当前行变化驱动焦点:同时覆盖鼠标选择与键盘方向键(clicked 仅覆盖鼠标)。
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current, const QModelIndex&) {
                const QString path = pathFromIndex(current);
                if (path.isEmpty() || path == m_lastFocusPath) return;
                m_lastFocusPath = path;
                emit focusEntryChanged(path);
            });
    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex& index) {
        const QString path = pathFromIndex(index);
        if (!path.isEmpty()) emit activated(path);
    });
}

// 片4:独立缩略 loader 注入(ThumbnailLoader 需 registry,视图拿不到,
// 由宿主/测试供给);ready 广播按路径回填缩略列。
void BrowseDetailsView::setThumbnailLoader(ThumbnailLoader* loader) {
    if (m_loader == loader) return;
    if (m_loader) m_loader->disconnect(this);
    m_loader = loader;
    if (!m_loader) return;
    m_loader->setParent(this);
    connect(m_loader, &ThumbnailLoader::ready, this,
            [this](const QString& path, const QImage& img) {
                auto* sm = qobject_cast<QStandardItemModel*>(m_tree->model());
                if (!sm || img.isNull()) return;
                for (int g = 0; g < sm->rowCount(); ++g) {
                    QStandardItem* group = sm->item(g, 0);
                    if (!group) continue;
                    for (int r = 0; r < group->rowCount(); ++r) {
                        QStandardItem* nameItem = group->child(r, Col::Name);
                        if (!nameItem
                            || nameItem->data(Qt::UserRole).toString() != path)
                            continue;
                        if (QStandardItem* th = group->child(r, Col::Thumb))
                            th->setIcon(QIcon(QPixmap::fromImage(img)));
                        return;
                    }
                }
            });
    if (m_model) rebuild();   // 注入晚于建模:补发既有行的缩略请求
}

void BrowseDetailsView::setModel(BrowseModel* model) {
    if (m_model == model) return;
    if (m_model) m_model->disconnect(this);
    m_model = model;
    if (m_model) {
        connect(m_model, &BrowseModel::reset, this, [this] {
            // 复位焦点去重态:树重建后即便重选同一路径，也应再次发出焦点
            //（与 ThumbnailGridView::rebuildFromModel 清焦点保持一致）。
            m_lastFocusPath.clear();
            rebuild();
        });
    }
    rebuild();
}

void BrowseDetailsView::setStarredPaths(const QSet<QString>& paths) {
    if (m_starred == paths) return;
    m_starred = paths;
    // 只更新既有行的 DecorationRole,不 clear/重建——大目录保住当前行与
    // 滚动位置(Codex 片4中级项)。首建仍走 rebuild(setModel/reset 路径)。
    auto* sm = qobject_cast<QStandardItemModel*>(m_tree->model());
    if (!sm || sm->rowCount() == 0) { rebuild(); return; }
    const int starPx = m_tree->fontMetrics().height() + 1;
    for (int g = 0; g < sm->rowCount(); ++g) {
        QStandardItem* group = sm->item(g, 0);
        if (!group) continue;
        for (int r = 0; r < group->rowCount(); ++r) {
            QStandardItem* nameItem = group->child(r, Col::Name);
            if (!nameItem) continue;
            const QString path = nameItem->data(Qt::UserRole).toString();
            if (path.isEmpty()) continue;
            const bool want = m_starred.contains(path);
            const bool has = !nameItem->icon().isNull();
            if (want == has) continue;
            nameItem->setIcon(want ? QIcon(IconRepository::pixmap(
                                         QStringLiteral("favorite-on"),
                                         QColor(0xf6, 0xb7, 0x3c), starPx))
                                   : QIcon());
        }
    }
}

void BrowseDetailsView::rebuild() {
    if (m_loader) m_loader->clearPending();   // 换目录:旧请求代际作废
    rebuildInto(m_tree, m_model, m_starred);
    // 片4:图片行发缩略请求(160px 档,解码级降采样;loader 在飞去重)。
    if (m_loader && m_model) {
        for (int g = 0; g < m_model->groupCount(); ++g)
            for (int r = 0; r < m_model->itemCount(g); ++r) {
                const BrowseModel::Entry& e = m_model->entryAt(g, r);
                if (!e.isFolder) m_loader->request(e.path, 160);
            }
    }
    // 列宽策略:名称拉伸,缩略窄固定,其余按内容。
    if (auto* hdr = m_tree->header()) {
        hdr->setSectionResizeMode(Col::Name, QHeaderView::Stretch);
        hdr->setSectionResizeMode(Col::Type, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(Col::Mtime, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(Col::Size, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(Col::Dim, QHeaderView::ResizeToContents);
        m_tree->setColumnWidth(Col::Thumb, qRound(fontMetrics().height() * 3.2));
    }
}

}  // namespace janus::ui
