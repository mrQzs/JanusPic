#include "FolderTreePanel.h"

#include <QDir>
#include <QFileSystemModel>
#include <QListWidget>
#include <QStandardPaths>
#include <QTreeView>
#include <QVBoxLayout>

namespace janus::ui {

FolderTreePanel::FolderTreePanel(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // ---- 快速访问 ----
    m_quick = new QListWidget(this);
    m_quick->setFrameShape(QFrame::NoFrame);
    struct QA { QStandardPaths::StandardLocation loc; QString label; };
    const QA quicks[] = {
        {QStandardPaths::HomeLocation,     QStringLiteral("主文件夹")},
        {QStandardPaths::DesktopLocation,  QStringLiteral("桌面")},
        {QStandardPaths::DownloadLocation, QStringLiteral("下载")},
        {QStandardPaths::PicturesLocation, QStringLiteral("图片")},
    };
    for (const QA& q : quicks) {
        const QString path = QStandardPaths::writableLocation(q.loc);
        if (path.isEmpty()) continue;
        auto* it = new QListWidgetItem(q.label, m_quick);
        it->setData(Qt::UserRole, path);
    }
    auto emitQuick = [this](QListWidgetItem* it) {
        if (it) emit navigate(it->data(Qt::UserRole).toString());
    };
    // 注:双击会同时触发 itemClicked+itemActivated → navigate 可能重复发一次;
    // BrowseModel::setDirectory 幂等(generation 防护),v1 可接受;去重留待历史栈引入时处理。
    connect(m_quick, &QListWidget::itemClicked, this, emitQuick);
    connect(m_quick, &QListWidget::itemActivated, this, emitQuick);
    lay->addWidget(m_quick);

    // ---- 文件系统目录树 ----
    m_model = new QFileSystemModel(this);
    m_model->setFilter(QDir::Dirs | QDir::Drives | QDir::NoDotAndDotDot);
    m_model->setRootPath(QString());
    m_tree = new QTreeView(this);
    m_tree->setModel(m_model);
    m_tree->setHeaderHidden(true);
    for (int c = 1; c < m_model->columnCount(); ++c) m_tree->hideColumn(c);
    m_tree->setFrameShape(QFrame::NoFrame);
    auto emitTree = [this](const QModelIndex& idx) {
        if (idx.isValid()) emit navigate(m_model->filePath(idx));
    };
    connect(m_tree, &QTreeView::clicked, this, emitTree);
    connect(m_tree, &QTreeView::activated, this, emitTree);
    lay->addWidget(m_tree, 1);
}

void FolderTreePanel::setCurrentDir(const QString& dir) {
    if (dir.isEmpty()) return;

    // 同步快速访问选中(匹配则选中,否则清除),避免左栏选中态陈旧。
    if (m_quick) {
        m_quick->setCurrentItem(nullptr);
        const QString norm = QDir(dir).absolutePath();
        for (int i = 0; i < m_quick->count(); ++i) {
            if (QDir(m_quick->item(i)->data(Qt::UserRole).toString()).absolutePath() == norm) {
                m_quick->setCurrentRow(i);
                break;
            }
        }
    }
    // 同步文件系统树高亮。
    if (m_model) {
        const QModelIndex idx = m_model->index(dir);
        if (idx.isValid()) { m_tree->setCurrentIndex(idx); m_tree->scrollTo(idx); }
    }
}

}  // namespace janus::ui
