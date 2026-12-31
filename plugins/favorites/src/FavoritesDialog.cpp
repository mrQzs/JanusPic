#include <QCoreApplication>
#include "FavoritesDialog.h"
#include "FavoritesStore.h"
#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IconRepository.h"
#include <QDesktopServices>
#include <QEvent>
#include <QFileDialog>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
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

// A8:后台解码缩略(限宽解码;B5-09 格子缩略高 92,宽按比例,最宽 132;失败返回空图)。
// 原文件不在了就只报 missing,不再尝试解码。
FavoriteThumb decodeFavoriteThumb(const QString& path) {
    if (!QFileInfo::exists(path)) return {{}, true};
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QSize sz = reader.size();
    if (sz.isValid()) {
        sz.scale(132, 92, Qt::KeepAspectRatio);
        reader.setScaledSize(sz);
    }
    return {reader.read(), false};
}

QPushButton* toolButton(const QString& text, const QString& icon, QWidget* parent) {
    auto* b = new QPushButton(text, parent);
    b->setIcon(janus::uikit::IconRepository::icon(icon, parent->palette().color(QPalette::ButtonText), 14));
    b->setAutoDefault(false);
    b->setDefault(false);
    return b;
}

}  // namespace

FavoritesDialog::FavoritesDialog(FavoritesStore* store, janus::core::ICoreContext* ctx,
                                 QWidget* parent)
    : QDialog(parent), m_store(store), m_ctx(ctx) {
    setObjectName(QStringLiteral("favoritesDialog"));
    setWindowTitle(qtTrId("收藏夹"));
    setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
    setSizeGripEnabled(true);
    resize(960, 660);   // B5-09

    // A8 后台缩略图:受限池不抢全局并发;结果按行序渐进回填。
    m_thumbPool.setMaxThreadCount(qMin(4, QThread::idealThreadCount()));
    m_thumbWatcher = new QFutureWatcher<FavoriteThumb>(this);
    connect(m_thumbWatcher, &QFutureWatcher<FavoriteThumb>::resultReadyAt, this,
            [this](int row) {
        ++m_thumbsDone;
        if (m_loading && m_list) {
            const int total = m_list->count();
            m_loading->setText(qtTrId("正在加载缩略图 %1 / %2").arg(m_thumbsDone).arg(total));
            m_loading->setVisible(m_thumbsDone < total);
        }
        if (!m_list || row < 0 || row >= m_list->count()) return;
        const FavoriteThumb thumb = m_thumbWatcher->resultAt(row);
        QListWidgetItem* item = m_list->item(row);
        if (thumb.missing) {
            // B5-09 失效条目:名字后缀、警示图标、提示,并计入横幅。
            const QString path = item->data(Qt::UserRole).toString();
            item->setText(qtTrId("%1 · 已移走").arg(QFileInfo(path).fileName()));
            item->setToolTip(qtTrId("找不到原文件：%1").arg(QDir::toNativeSeparators(path)));
            item->setIcon(janus::uikit::IconRepository::icon(QStringLiteral("image-off"),
                                                          QColor(0xC9, 0x7A, 0x12), 48));
            m_missing << path;
            updateBrokenBanner();
        } else if (!thumb.image.isNull()) {
            item->setIcon(QIcon(QPixmap::fromImage(thumb.image)));
        }
    });
    connect(m_thumbWatcher, &QFutureWatcher<FavoriteThumb>::finished, this, [this] {
        if (m_loading) m_loading->hide();
    });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // P02 收藏集 tabs:「全部」+ 各收藏集,名字后带条数;右侧「+ 新建收藏集…」文字钮。
    auto* tabRow = new QWidget(this);
    auto* tabLayout = new QHBoxLayout(tabRow);
    tabLayout->setContentsMargins(14, 8, 14, 0);
    m_tabs = new QTabBar(tabRow);
    m_tabs->setObjectName(QStringLiteral("favTabs"));
    m_tabs->setExpanding(false);
    m_tabs->setDrawBase(false);
    tabLayout->addWidget(m_tabs);
    auto* newColBtn = new QPushButton(qtTrId("+ 新建收藏集…"), tabRow);
    newColBtn->setObjectName(QStringLiteral("favNewCollection"));
    newColBtn->setFlat(true);
    newColBtn->setCursor(Qt::PointingHandCursor);
    newColBtn->setStyleSheet(QStringLiteral(
        "QPushButton#favNewCollection{border:0;background:transparent;color:palette(link);font-weight:600;}"));
    tabLayout->addWidget(newColBtn);
    tabLayout->addStretch(1);
    layout->addWidget(tabRow);
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int) { reload(); });

    // 工具条:放映 / 导出 / 移除 / 移入,右侧计数。
    auto* toolRow = new QWidget(this);
    auto* buttons = new QHBoxLayout(toolRow);
    buttons->setContentsMargins(14, 8, 14, 8);
    buttons->setSpacing(6);
    auto* slideshowBtn  = toolButton(qtTrId("放映收藏"), QStringLiteral("play"), toolRow);
    slideshowBtn->setObjectName(QStringLiteral("favSlideshow"));
    auto* exportM3uBtn  = toolButton(qtTrId("导出 M3U…"), QStringLiteral("export"), toolRow);
    auto* exportJsonBtn = toolButton(qtTrId("导出 JSON…"), QStringLiteral("save"), toolRow);
    m_removeBtn         = toolButton(qtTrId("移除选中"), QStringLiteral("trash"), toolRow);
    auto* assignBtn     = toolButton(qtTrId("移入收藏集"), QStringLiteral("collection"), toolRow);
    assignBtn->setObjectName(QStringLiteral("favAssign"));
    newColBtn->setAutoDefault(false);
    exportM3uBtn->setObjectName(QStringLiteral("favoritesExportM3u"));
    exportJsonBtn->setObjectName(QStringLiteral("favoritesExportJson"));
    m_removeBtn->setObjectName(QStringLiteral("favoritesRemoveSelected"));
    buttons->addWidget(slideshowBtn);
    buttons->addWidget(exportM3uBtn);
    buttons->addWidget(exportJsonBtn);
    buttons->addWidget(m_removeBtn);
    buttons->addWidget(assignBtn);
    buttons->addStretch();
    m_count = new QLabel(toolRow);
    m_count->setObjectName(QStringLiteral("favCount"));
    m_count->setProperty("janusRole", QStringLiteral("rowDesc"));
    buttons->addWidget(m_count);
    layout->addWidget(toolRow);

    // B5-09 失效条目横幅(警示色):N 项找不到原文件 · 重新定位… · 移除这 N 项。
    m_broken = new QFrame(this);
    m_broken->setObjectName(QStringLiteral("favBroken"));
    m_broken->setProperty("janusNoteWarn", true);
    m_broken->setAccessibleName(qtTrId("失效条目"));
    auto* bl = new QHBoxLayout(m_broken);
    bl->setContentsMargins(12, 8, 12, 8);
    auto* warnIcon = new QLabel(m_broken);
    warnIcon->setPixmap(janus::uikit::IconRepository::pixmap(QStringLiteral("alert"),
                                                          QColor(0xC9, 0x7A, 0x12), 16));
    bl->addWidget(warnIcon);
    m_brokenText = new QLabel(m_broken);
    m_brokenText->setObjectName(QStringLiteral("favBrokenText"));
    QFont bold = m_brokenText->font();
    bold.setWeight(QFont::DemiBold);
    m_brokenText->setFont(bold);
    bl->addWidget(m_brokenText, 1);
    auto* relocateBtn = new QPushButton(qtTrId("重新定位…"), m_broken);
    relocateBtn->setObjectName(QStringLiteral("favRelocate"));
    relocateBtn->setAutoDefault(false);
    auto* dropBrokenBtn = new QPushButton(m_broken);
    dropBrokenBtn->setObjectName(QStringLiteral("favRemoveBroken"));
    dropBrokenBtn->setAutoDefault(false);
    bl->addWidget(relocateBtn);
    bl->addWidget(dropBrokenBtn);
    m_broken->hide();
    auto* brokenWrap = new QHBoxLayout;
    brokenWrap->setContentsMargins(14, 0, 14, 8);
    brokenWrap->addWidget(m_broken);
    layout->addLayout(brokenWrap);
    connect(relocateBtn, &QPushButton::clicked, this, &FavoritesDialog::relocateMissing);
    connect(dropBrokenBtn, &QPushButton::clicked, this, [this] {
        if (!m_store) return;
        for (const QString& p : std::as_const(m_missing)) m_store->remove(p);
        reload();
    });

    m_body = new QStackedWidget(this);
    m_list = new QListWidget(m_body);
    m_list->setObjectName(QStringLiteral("favoritesList"));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // B5-09 缩略图网格:132 × 92 缩略 + 等宽文件名,格宽 148。
    m_list->setViewMode(QListView::IconMode);
    m_list->setIconSize(QSize(132, 92));
    m_list->setGridSize(QSize(148, 128));
    m_list->setResizeMode(QListView::Adjust);
    m_list->setMovement(QListView::Static);
    m_list->setUniformItemSizes(true);
    m_list->setWordWrap(false);
    m_list->setTextElideMode(Qt::ElideMiddle);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setFont(janus::plugin::monoFont(m_list->font(), 10));
    m_body->addWidget(m_list);
    m_empty = new QLabel(m_body);
    m_empty->setObjectName(QStringLiteral("favEmpty"));
    m_empty->setAlignment(Qt::AlignCenter);
    QFont big = m_empty->font();
    big.setPixelSize(16);
    big.setWeight(QFont::DemiBold);
    m_empty->setFont(big);
    m_body->addWidget(m_empty);
    auto* bodyWrap = new QHBoxLayout;
    bodyWrap->setContentsMargins(14, 0, 14, 0);
    bodyWrap->addWidget(m_body);
    layout->addLayout(bodyWrap, 1);
    connect(m_list, &QListWidget::itemSelectionChanged, this, &FavoritesDialog::updateCounts);

    // 底部:缩略图加载进度 + 导出成功提示(打开文件夹)。
    auto* footRow = new QWidget(this);
    auto* foot = new QHBoxLayout(footRow);
    foot->setContentsMargins(14, 6, 14, 10);
    m_loading = new QLabel(footRow);
    m_loading->setObjectName(QStringLiteral("favLoading"));
    m_loading->setProperty("janusRole", QStringLiteral("rowDesc"));
    m_loading->hide();
    foot->addWidget(m_loading);
    foot->addStretch(1);
    m_notice = new QFrame(footRow);
    m_notice->setObjectName(QStringLiteral("favNotice"));
    m_notice->setProperty("janusChip", true);
    auto* nl = new QHBoxLayout(m_notice);
    nl->setContentsMargins(10, 5, 6, 5);
    m_noticeText = new QLabel(m_notice);
    nl->addWidget(m_noticeText);
    auto* openFolder = new QPushButton(qtTrId("打开文件夹"), m_notice);
    openFolder->setObjectName(QStringLiteral("favOpenExportFolder"));
    openFolder->setFlat(true);
    openFolder->setAutoDefault(false);
    openFolder->setStyleSheet(QStringLiteral(
        "QPushButton#favOpenExportFolder{border:0;background:transparent;color:palette(link);font-weight:600;}"));
    nl->addWidget(openFolder);
    m_notice->hide();
    foot->addWidget(m_notice);
    layout->addWidget(footRow);
    connect(openFolder, &QPushButton::clicked, this, [this] {
        if (!m_noticeFolder.isEmpty())
            QDesktopServices::openUrl(QUrl::fromLocalFile(m_noticeFolder));
    });

    // B2 放映收藏:当前收藏集(或全部)经事件总线交 MainWindow 全屏放映。
    connect(slideshowBtn, &QPushButton::clicked, this, [this] {
        if (!m_ctx || !m_ctx->eventBus() || !m_store) return;
        const QStringList paths = m_store->pathsInCollection(activeCollection());
        if (paths.isEmpty()) return;
        m_ctx->eventBus()->publish(
            QString::fromUtf8(janus::core::topics::kSlideshowRequested),
            {{QStringLiteral("paths"), paths}});
    });

    // 双击或回车（itemActivated）打开对应图片（目录导航也切过去），
    // 面板保持打开便于连续浏览收藏。
    connect(m_list, &QListWidget::itemDoubleClicked, this, &FavoritesDialog::openItem);
    connect(m_list, &QListWidget::itemActivated, this, &FavoritesDialog::openItem);
    m_list->installEventFilter(this);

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
        if (out.isEmpty()) return;
        // B5-09:M3U 跟随当前收藏集;JSON 是整库备份。
        if (m_store->exportM3u(out, activeCollection()))
            showNotice(qtTrId("已导出 %1 项到").arg(m_list->count()), out);
    });
    connect(exportJsonBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const QString out = QFileDialog::getSaveFileName(
            this, qtTrId("导出收藏为 JSON"), QStringLiteral("favorites.json"),
            qtTrId("JSON 备份 (*.json)"));
        if (out.isEmpty()) return;
        if (m_store->exportJson(out))
            showNotice(qtTrId("已导出 %1 项到").arg(m_store->allPaths().size()), out);
    });
    connect(m_removeBtn, &QPushButton::clicked, this, [this]() {
        if (!m_store) return;
        const auto selected = m_list->selectedItems();
        for (QListWidgetItem* item : selected)
            m_store->remove(item->data(Qt::UserRole).toString());
        reload();
    });
    reload();
}

QString FavoritesDialog::activeCollection() const {
    return (m_tabs && m_tabs->currentIndex() > 0)
        ? m_tabs->tabData(m_tabs->currentIndex()).toString() : QString();
}

void FavoritesDialog::updateCounts() {
    if (!m_list || !m_count) return;
    const int total = m_list->count();
    const int selected = int(m_list->selectedItems().size());
    m_count->setText(selected > 0 ? qtTrId("%1 项 · 已选 %2").arg(total).arg(selected)
                                  : qtTrId("%1 项").arg(total));
    if (m_removeBtn) {
        m_removeBtn->setEnabled(selected > 0);
        m_removeBtn->setText(selected > 0 ? qtTrId("移除选中（%1）").arg(selected) : qtTrId("移除选中"));
    }
}

void FavoritesDialog::updateBrokenBanner() {
    m_broken->setVisible(!m_missing.isEmpty());
    if (m_missing.isEmpty()) return;
    m_brokenText->setText(qtTrId("%1 项找不到原文件").arg(m_missing.size()));
    if (auto* drop = m_broken->findChild<QPushButton*>(QStringLiteral("favRemoveBroken")))
        drop->setText(qtTrId("移除这 %1 项").arg(m_missing.size()));
}

void FavoritesDialog::relocateMissing() {
    if (!m_store || m_missing.isEmpty()) return;
    const QString dir = QFileDialog::getExistingDirectory(this, qtTrId("重新定位"));
    if (dir.isEmpty()) return;
    // 同名文件在新文件夹里:add() 按内容 sha1 把旧记录迁到新路径(收藏集一起留着)。
    for (const QString& old : std::as_const(m_missing)) {
        const QString candidate = QDir(dir).absoluteFilePath(QFileInfo(old).fileName());
        if (QFileInfo::exists(candidate)) m_store->add(candidate);
    }
    reload();
}

void FavoritesDialog::showNotice(const QString& text, const QString& file) {
    m_noticeFolder = QFileInfo(file).absolutePath();
    m_noticeText->setText(QStringLiteral("%1 <span style=\"font-family:'JetBrains Mono',Consolas;\">%2</span>")
                              .arg(text.toHtmlEscaped(), QDir::toNativeSeparators(file).toHtmlEscaped()));
    m_notice->show();
    QTimer::singleShot(8000, m_notice, &QWidget::hide);
}

void FavoritesDialog::reload() {
    if (!m_list) return;
    // tabs 与库同步(全部 + 各收藏集;保持当前选中)。
    if (m_tabs) {
        const QString keep = activeCollection();
        const QSignalBlocker b(m_tabs);
        while (m_tabs->count() > 0) m_tabs->removeTab(0);
        // B5-09:标签名后带条数(收藏集名放 tabData,文字只是显示)。
        const int all = m_store ? int(m_store->allPaths().size()) : 0;
        m_tabs->setTabData(m_tabs->addTab(QStringLiteral("%1  %2").arg(qtTrId("全部")).arg(all)), QString());
        int restore = 0, idx = 1;
        const QStringList cols = m_store ? m_store->collections() : QStringList{};
        for (const QString& c : cols) {
            const int n = int(m_store->pathsInCollection(c).size());
            m_tabs->setTabData(m_tabs->addTab(QStringLiteral("%1  %2").arg(c).arg(n)), c);
            if (c == keep) restore = idx;
            ++idx;
        }
        m_tabs->setCurrentIndex(restore);
    }
    const QString activeCol = activeCollection();
    m_list->clear();
    m_missing.clear();
    const QStringList paths = m_store ? m_store->pathsInCollection(activeCol)
                                      : QStringList{};
    // A8:文字行同步就位,缩略图交后台池渐进回填(无张数上限,大收藏
    // 集打开不卡 UI)。mapped 结果序 == 此处行序;setFuture 换新批后
    // 旧批结果不再派发,行序校验因此始终对当前列表有效。
    // 行先就位(不在界面线程 stat 文件);存在性与缩略图由后台批逐格回报。
    for (const QString& path : paths) {
        auto* item = new QListWidgetItem(QFileInfo(path).fileName());
        item->setData(Qt::UserRole, path);
        item->setToolTip(QDir::toNativeSeparators(path));
        m_list->addItem(item);
    }
    updateBrokenBanner();
    if (paths.isEmpty()) {
        m_empty->setText(activeCol.isEmpty() ? qtTrId("还没有收藏")
                                             : qtTrId("「%1」还是空的").arg(activeCol));
        m_body->setCurrentWidget(m_empty);
    } else {
        m_body->setCurrentWidget(m_list);
    }
    m_thumbsDone = 0;
    m_loading->setText(qtTrId("正在加载缩略图 %1 / %2").arg(0).arg(paths.size()));
    m_loading->setVisible(!paths.isEmpty());
    updateCounts();
    // 换批前显式取消旧批:setFuture 只断开旧 watcher 输出,不取消旧任务,
    // 频繁 reload(切 tab/连续 toggle)会积压占池(Codex 审核中级项)。
    m_thumbWatcher->cancel();
    m_thumbWatcher->setFuture(
        QtConcurrent::mapped(&m_thumbPool, paths, decodeFavoriteThumb));
}

FavoritesDialog::~FavoritesDialog() {
    // 先停后台批再走基类析构:池成员先于 QObject children 析构,
    // 不给回投留悬空窗口。
    m_thumbWatcher->cancel();
    m_thumbPool.clear();
    m_thumbPool.waitForDone();
}

void FavoritesDialog::openItem(QListWidgetItem* item) {
    const QString path = item ? item->data(Qt::UserRole).toString() : QString{};
    if (path.isEmpty() || !m_ctx) return;
    auto* doc = m_ctx->document();
    const quint64 revision = doc ? doc->stateRevision() : 0;
    QPointer<FavoritesDialog> alive(this);
    if (auto* guard = m_ctx->services()
            ? m_ctx->services()->get<janus::uikit::IDocumentChangeUiService>() : nullptr;
        guard && !guard->confirmDocumentChange()) return;
    if (!alive || (doc && doc->stateRevision() != revision)) return;
    if (auto* nav = m_ctx->navigator()) nav->setCurrent(path);
    if (doc) doc->open(path);
}

bool FavoritesDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_list && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (mods == Qt::NoModifier
            && (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
            if (QListWidgetItem* item = m_list->currentItem()) {
                openItem(item);
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}
