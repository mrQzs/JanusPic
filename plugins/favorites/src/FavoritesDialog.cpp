#include <QCoreApplication>
#include "FavoritesDialog.h"
#include "FavoritesStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IDocumentChangeUiService.h"
#include <QFileDialog>
#include <QImageReader>
#include <QInputDialog>
#include <QTabBar>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QPointer>
#include <QThread>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentMap>

namespace {

// A8:后台解码 96×72 内缩略(限宽解码,与旧同步路径同参;失败返回空图)。
QImage decodeFavoriteThumb(const QString& path) {
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QSize sz = reader.size();
    if (sz.isValid()) {
        sz.scale(96, 72, Qt::KeepAspectRatio);
        reader.setScaledSize(sz);
    }
    return reader.read();
}

}  // namespace

FavoritesDialog::FavoritesDialog(FavoritesStore* store, janus::core::ICoreContext* ctx,
                                 QWidget* parent)
    : QDialog(parent), m_store(store), m_ctx(ctx) {
    setObjectName(QStringLiteral("favoritesDialog"));
    resize(560, 420);

    // A8 后台缩略图:受限池不抢全局并发;结果按行序渐进回填。
    m_thumbPool.setMaxThreadCount(qMin(4, QThread::idealThreadCount()));
    m_thumbWatcher = new QFutureWatcher<QImage>(this);
    connect(m_thumbWatcher, &QFutureWatcher<QImage>::resultReadyAt, this,
            [this](int row) {
        if (!m_list || row < 0 || row >= m_list->count()) return;
        const QImage thumb = m_thumbWatcher->resultAt(row);
        if (!thumb.isNull())
            m_list->item(row)->setIcon(QIcon(QPixmap::fromImage(thumb)));
    });

    auto* layout = new QVBoxLayout(this);

    // P02 收藏集 tabs:「全部」+ 各收藏集(设计 fav-tabs)。
    m_tabs = new QTabBar(this);
    m_tabs->setObjectName(QStringLiteral("favTabs"));
    m_tabs->setExpanding(false);
    layout->addWidget(m_tabs);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int) { reload(); });

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("favoritesList"));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // 设计缩略图网格视图。
    m_list->setViewMode(QListView::IconMode);
    m_list->setIconSize(QSize(96, 72));
    m_list->setResizeMode(QListView::Adjust);
    m_list->setUniformItemSizes(true);
    m_list->setWordWrap(true);
    layout->addWidget(m_list);

    auto* buttons = new QHBoxLayout;
    auto* slideshowBtn  = new QPushButton(qtTrId("放映收藏"), this);
    slideshowBtn->setObjectName(QStringLiteral("favSlideshow"));
    auto* exportM3uBtn  = new QPushButton(qtTrId("导出 M3U..."), this);
    auto* exportJsonBtn = new QPushButton(qtTrId("导出 JSON..."), this);
    auto* removeBtn     = new QPushButton(qtTrId("移除选中"), this);
    auto* newColBtn     = new QPushButton(qtTrId("新建收藏集…"), this);
    newColBtn->setObjectName(QStringLiteral("favNewCollection"));
    auto* assignBtn     = new QPushButton(qtTrId("移入收藏集"), this);
    assignBtn->setObjectName(QStringLiteral("favAssign"));
    auto* closeBtn      = new QPushButton(qtTrId("关闭"), this);
    exportM3uBtn->setObjectName(QStringLiteral("favoritesExportM3u"));
    exportJsonBtn->setObjectName(QStringLiteral("favoritesExportJson"));
    removeBtn->setObjectName(QStringLiteral("favoritesRemoveSelected"));
    // 列表内回车 = 打开图片；不能让 autoDefault 按钮抢走 Enter 误触导出。
    for (QPushButton* btn : {slideshowBtn, exportM3uBtn, exportJsonBtn, removeBtn,
                             newColBtn, assignBtn, closeBtn}) {
        btn->setAutoDefault(false);
        btn->setDefault(false);
    }
    buttons->addWidget(slideshowBtn);
    buttons->addWidget(exportM3uBtn);
    buttons->addWidget(exportJsonBtn);
    buttons->addWidget(removeBtn);
    buttons->addWidget(newColBtn);
    buttons->addWidget(assignBtn);
    buttons->addStretch();
    buttons->addWidget(closeBtn);
    layout->addLayout(buttons);

    // B2 放映收藏:当前收藏集(或全部)经事件总线交 MainWindow 全屏放映。
    connect(slideshowBtn, &QPushButton::clicked, this, [this] {
        if (!m_ctx || !m_ctx->eventBus() || !m_store) return;
        const QString activeCol = (m_tabs && m_tabs->currentIndex() > 0)
            ? m_tabs->tabText(m_tabs->currentIndex()) : QString();
        const QStringList paths = m_store->pathsInCollection(activeCol);
        if (paths.isEmpty()) return;
        m_ctx->eventBus()->publish(
            QString::fromUtf8(janus::core::topics::kSlideshowRequested),
            {{QStringLiteral("paths"), paths}});
    });

    // 双击或回车（itemActivated）打开对应图片（目录导航也切过去），
    // 面板保持打开便于连续浏览收藏。
    const auto openItem = [this](QListWidgetItem* item) {
        const QString path = item ? item->data(Qt::UserRole).toString() : QString{};
        if (path.isEmpty() || !m_ctx) return;
        auto* doc = m_ctx->document();
        const quint64 revision = doc ? doc->stateRevision() : 0;
        QPointer<FavoritesDialog> alive(this);
        if (auto* guard = m_ctx->services()
                ? m_ctx->services()->get<janus::ui::IDocumentChangeUiService>() : nullptr;
            guard && !guard->confirmDocumentChange()) return;
        if (!alive || (doc && doc->stateRevision() != revision)) return;
        if (auto* nav = m_ctx->navigator()) nav->setCurrent(path);
        if (doc) doc->open(path);
    };
    connect(m_list, &QListWidget::itemDoubleClicked, this, openItem);
    connect(m_list, &QListWidget::itemActivated, this, openItem);

    // P02 收藏集:新建(空集经指派产生)与移入。
    connect(newColBtn, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, qtTrId("新建收藏集"), qtTrId("收藏集名称:"),
            QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        // 无选中时仅提示语义:收藏集在移入首张时生效。
        const auto selected = m_list->selectedItems();
        for (QListWidgetItem* item : selected)
            m_store->setCollection(item->data(Qt::UserRole).toString(), name);
        reload();
    });
    connect(assignBtn, &QPushButton::clicked, this, [this] {
        const QStringList cols = m_store ? m_store->collections() : QStringList{};
        if (cols.isEmpty()) return;
        bool ok = false;
        const QString name = QInputDialog::getItem(
            this, qtTrId("移入收藏集"), qtTrId("选择收藏集:"),
            cols, 0, false, &ok);
        if (!ok || name.isEmpty()) return;
        const auto selected = m_list->selectedItems();
        for (QListWidgetItem* item : selected)
            m_store->setCollection(item->data(Qt::UserRole).toString(), name);
        reload();
    });

    connect(exportM3uBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString out = QFileDialog::getSaveFileName(
            this, qtTrId("导出收藏为 M3U"), QStringLiteral("favorites.m3u"),
            qtTrId("M3U 列表 (*.m3u)"));
        if (!out.isEmpty()) m_store->exportM3u(out);
    });
    connect(exportJsonBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString out = QFileDialog::getSaveFileName(
            this, qtTrId("导出收藏为 JSON"), QStringLiteral("favorites.json"),
            qtTrId("JSON 备份 (*.json)"));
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
    // tabs 与库同步(全部 + 各收藏集;保持当前选中)。
    if (m_tabs) {
        const QString keep = m_tabs->currentIndex() > 0
            ? m_tabs->tabText(m_tabs->currentIndex()) : QString();
        const QSignalBlocker b(m_tabs);
        while (m_tabs->count() > 0) m_tabs->removeTab(0);
        m_tabs->addTab(qtTrId("全部"));
        int restore = 0, idx = 1;
        const QStringList cols = m_store ? m_store->collections() : QStringList{};
        for (const QString& c : cols) {
            m_tabs->addTab(c);
            if (c == keep) restore = idx;
            ++idx;
        }
        m_tabs->setCurrentIndex(restore);
    }
    const QString activeCol = (m_tabs && m_tabs->currentIndex() > 0)
        ? m_tabs->tabText(m_tabs->currentIndex()) : QString();
    m_list->clear();
    const QStringList paths = m_store ? m_store->pathsInCollection(activeCol)
                                      : QStringList{};
    // A8:文字行同步就位,缩略图交后台池渐进回填(无张数上限,大收藏
    // 集打开不卡 UI)。mapped 结果序 == 此处行序;setFuture 换新批后
    // 旧批结果不再派发,行序校验因此始终对当前列表有效。
    for (const QString& path : paths) {
        const QFileInfo info(path);
        auto* item = new QListWidgetItem(info.fileName());
        item->setData(Qt::UserRole, path);
        item->setToolTip(QDir::toNativeSeparators(path));
        m_list->addItem(item);
    }
    // 换批前显式取消旧批:setFuture 只断开旧 watcher 输出,不取消旧任务,
    // 频繁 reload(切 tab/连续 toggle)会积压占池(Codex 审核中级项)。
    m_thumbWatcher->cancel();
    m_thumbWatcher->setFuture(
        QtConcurrent::mapped(&m_thumbPool, paths, decodeFavoriteThumb));
    setWindowTitle(qtTrId("收藏夹 (%1)").arg(paths.size()));
}

FavoritesDialog::~FavoritesDialog() {
    // 先停后台批再走基类析构:池成员先于 QObject children 析构,
    // 不给回投留悬空窗口。
    m_thumbWatcher->cancel();
    m_thumbPool.clear();
    m_thumbPool.waitForDone();
}
