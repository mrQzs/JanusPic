#include "FavoritesDialog.h"

#include "FavoritesStore.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

FavoritesDialog::FavoritesDialog(FavoritesStore* store, janus::core::ICoreContext* ctx,
                                 QWidget* parent)
    : QDialog(parent), m_store(store), m_ctx(ctx) {
    setObjectName(QStringLiteral("favoritesDialog"));
    resize(560, 420);

    auto* layout = new QVBoxLayout(this);

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("favoritesList"));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(m_list);

    auto* buttons = new QHBoxLayout;
    auto* exportM3uBtn  = new QPushButton(QStringLiteral("导出 M3U..."), this);
    auto* exportJsonBtn = new QPushButton(QStringLiteral("导出 JSON..."), this);
    auto* removeBtn     = new QPushButton(QStringLiteral("移除选中"), this);
    auto* closeBtn      = new QPushButton(QStringLiteral("关闭"), this);
    exportM3uBtn->setObjectName(QStringLiteral("favoritesExportM3u"));
    exportJsonBtn->setObjectName(QStringLiteral("favoritesExportJson"));
    removeBtn->setObjectName(QStringLiteral("favoritesRemoveSelected"));
    // 列表内回车 = 打开图片；不能让 autoDefault 按钮抢走 Enter 误触导出。
    for (QPushButton* btn : {exportM3uBtn, exportJsonBtn, removeBtn, closeBtn}) {
        btn->setAutoDefault(false);
        btn->setDefault(false);
    }
    buttons->addWidget(exportM3uBtn);
    buttons->addWidget(exportJsonBtn);
    buttons->addWidget(removeBtn);
    buttons->addStretch();
    buttons->addWidget(closeBtn);
    layout->addLayout(buttons);

    // 双击或回车（itemActivated）打开对应图片（目录导航也切过去），
    // 面板保持打开便于连续浏览收藏。
    const auto openItem = [this](QListWidgetItem* item) {
        const QString path = item ? item->data(Qt::UserRole).toString() : QString{};
        if (path.isEmpty() || !m_ctx) return;
        if (auto* nav = m_ctx->navigator()) nav->setCurrent(path);
        if (auto* doc = m_ctx->document()) doc->open(path);
    };
    connect(m_list, &QListWidget::itemDoubleClicked, this, openItem);
    connect(m_list, &QListWidget::itemActivated, this, openItem);

    connect(exportM3uBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString out = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出收藏为 M3U"), QStringLiteral("favorites.m3u"),
            QStringLiteral("M3U 列表 (*.m3u)"));
        if (!out.isEmpty()) m_store->exportM3u(out);
    });
    connect(exportJsonBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString out = QFileDialog::getSaveFileName(
            this, QStringLiteral("导出收藏为 JSON"), QStringLiteral("favorites.json"),
            QStringLiteral("JSON 备份 (*.json)"));
        if (!out.isEmpty()) m_store->exportJson(out);
    });
    connect(removeBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const auto selected = m_list->selectedItems();
        for (QListWidgetItem* item : selected)
            m_store->remove(item->data(Qt::UserRole).toString());
        reload();
    });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

    reload();
}

void FavoritesDialog::reload() {
    if (!m_list) return;
    m_list->clear();
    const QStringList paths = m_store ? m_store->allPaths() : QStringList{};
    for (const QString& path : paths) {
        const QFileInfo info(path);
        auto* item = new QListWidgetItem(
            QStringLiteral("%1 — %2").arg(info.fileName(),
                                          QDir::toNativeSeparators(info.absolutePath())));
        item->setData(Qt::UserRole, path);
        item->setToolTip(path);
        m_list->addItem(item);
    }
    setWindowTitle(QStringLiteral("收藏夹 (%1)").arg(paths.size()));
}
