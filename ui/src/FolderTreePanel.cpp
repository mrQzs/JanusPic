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
    if (!m_model || dir.isEmpty()) return;
    const QModelIndex idx = m_model->index(dir);
    if (idx.isValid()) {
        m_tree->setCurrentIndex(idx);
        m_tree->scrollTo(idx);
    }
}

}  // namespace janus::ui
