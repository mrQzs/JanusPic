#include <QCoreApplication>
#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "ThumbnailLoader.h"
#include "UiPerf.h"
#include "VideoThumbQueue.h"   // F27 片5:视频行缩略经进程级 Shell 队列
#include "janus/plugin/IThemeService.h"
#include "janus/uikit/IconRepository.h"
#include <QAbstractItemView>
#include <QEvent>
#include <QIcon>
#include <QHeaderView>
#include <QHideEvent>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLocale>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>
#include <QtMath>

namespace janus::ui {
using namespace janus::uikit;

namespace {
// 列索引：保证表头顺序与每条目 cells 构建顺序不会悄悄错位。
// 片4:新增缩略列(设计 .det-th 44×32),名称列右移。
enum Col { Thumb = 0, Name, Type, Mtime, Size, Dim, ColCount };
constexpr int kFolderRole = Qt::UserRole + 1;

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
    headers[Col::Name]  = qtTrId("名称");
    headers[Col::Type]  = qtTrId("类型");
    headers[Col::Mtime] = qtTrId("修改日期");
    headers[Col::Size]  = qtTrId("大小");
    headers[Col::Dim]   = qtTrId("尺寸");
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

            // B5-02:类型写成「HEIC 图像」「MP4 视频」「CBZ 压缩包」。
            const QString type = e.isFolder ? qtTrId("文件夹")
                : e.kind == BrowseModel::Kind::Video ? qtTrId("%1 视频").arg(e.ext)
                : e.kind == BrowseModel::Kind::Archive ? qtTrId("%1 压缩包").arg(e.ext)
                : qtTrId("%1 图像").arg(e.ext);
            const QString mtime = e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
            const QString size = e.isFolder ? qtTrId("%1 项").arg(e.childCount)
                                            : locale.formattedDataSize(e.bytes);
            // F27 片4:视频行「尺寸」列改陈时长(扫描期不读像素,设计 T4;
            // 旁表异步回补,entryMetaUpdated 局部刷新)。
            QString dim = QStringLiteral("—");
            if (e.kind == BrowseModel::Kind::Video) {
                const auto vm = model->videoMetaFor(e.path);
                if (vm.valid && vm.durationMs >= 0)
                    dim = janus::core::VideoThumbnailer::formatDuration(
                        vm.durationMs);
            } else if (!e.isFolder && e.pixelSize.isValid()) {
                dim = QStringLiteral("%1×%2")
                          .arg(e.pixelSize.width())
                          .arg(e.pixelSize.height());
            }

            // 片4 缩略列:文件夹立即给青色 folder 图(palette Highlight
            // =主题强调,与网格剪影同径);图片行留空由可视区请求异步填。
            auto* thumbItem = new QStandardItem();
            thumbItem->setData(e.isFolder, kFolderRole);
            // 复核中:行高不能靠 uniformRowHeights 猜(首行=分组头无图,
            // 统一高度会裁切缩略)——每条目行显式给缩略档位 sizeHint。
            thumbItem->setSizeHint(QSize(tree->iconSize().width(),
                                         tree->iconSize().height() + 8));
            // 图标缓存键:路径+mtime(文件改动自然失效),挂缩略项自身。
            thumbItem->setData(e.path + QLatin1Char('\n')
                                   + e.mtime.toString(Qt::ISODateWithMs),
                               Qt::UserRole);
            if (e.isFolder) {
                // 复核中:folder 源图与图片缩略同高,行内尺寸不再不一致。
                thumbItem->setIcon(QIcon(IconRepository::pixmap(
                    QStringLiteral("folder"),
                    tree->palette().color(QPalette::Link),   // accent.ink
                    tree->iconSize().height())));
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
            cells[Col::Dim]->setFont(janus::plugin::monoFont(tree->font()));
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
    // 复核中:uniformRowHeights 以首行(分组头,无图)定高全体 → 缩略行
    // 被裁切;详情行数有限,非 uniform 代价可接受。行高由缩略项 sizeHint 撑。
    m_tree->setUniformRowHeights(false);
    m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setModel(new QStandardItemModel(m_tree));
    m_tree->viewport()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree->viewport(), &QWidget::customContextMenuRequested, this,
            [this](const QPoint& pos) {
        const QString path = pathFromIndex(m_tree->indexAt(pos));
        if (!path.isEmpty() && !selectedPaths().contains(path))
            selectPaths({path}, path);
        emit contextMenuRequested(m_tree->viewport()->mapToGlobal(pos), path);
    });
    // 片4:缩略列 44×32 档(字高派生);表头随 QSS 段(rebuildStyleSheet)。
    const int fh = fontMetrics().height();
    m_tree->setIconSize(QSize(qRound(fh * 2.75), fh * 2));
    layout->addWidget(m_tree);

    // 复核高:可视区按需请求——0ms 单发合并 reset/滚动突发。
    m_thumbTimer = new QTimer(this);
    m_thumbTimer->setSingleShot(true);
    m_thumbTimer->setInterval(0);
    connect(m_thumbTimer, &QTimer::timeout, this,
            &BrowseDetailsView::requestVisibleThumbnails);
    connect(m_tree->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this] { scheduleThumbRequests(); });
    // 终轮复核中2:折叠/展开分组改变可视行集合(滚动值可不变),
    // 新露出的行同样要补缩略请求。
    connect(m_tree, &QTreeView::expanded, this,
            [this] { scheduleThumbRequests(); });
    connect(m_tree, &QTreeView::collapsed, this,
            [this] { scheduleThumbRequests(); });

    // 由当前行变化驱动焦点:同时覆盖鼠标选择与键盘方向键(clicked 仅覆盖鼠标)。
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current, const QModelIndex&) {
                const QString path = pathFromIndex(current);
                if (path.isEmpty()) {
                    // 复核高:焦点落分组行/失效行时清空并广播——否则宿主
                    // 仍持旧文件,删除/「在看图中打开」会误操作上一文件。
                    if (!m_lastFocusPath.isEmpty()) {
                        m_lastFocusPath.clear();
                        emit focusEntryChanged(QString());
                    }
                    return;
                }
                if (path == m_lastFocusPath) return;
                m_lastFocusPath = path;
                emit focusEntryChanged(path);
            });
    connect(m_tree->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, [this] { emit selectionChanged(selectedPaths()); });
    connect(m_tree, &QTreeView::activated, this, [this](const QModelIndex& index) {
        const QString path = pathFromIndex(index);
        if (!path.isEmpty()) emit activated(path);
    });
    m_tree->installEventFilter(this);

    // F27 片5:视频行缩略走进程级 Shell 队列(WIC loader 解不了视频);
    // 迟到回投经 m_thumbByPath 天然丢弃,帧入图标缓存(排序/搜索重建不
    // 重烧 COM——队列成功侧无缓存,全靠视图侧)。暂态失败到期重扫补发。
    auto* vq = VideoThumbQueue::instance();
    connect(vq, &VideoThumbQueue::thumbReady, this,
            [this](const QString& path, const QImage& frame) {
                if (!isVisible() || !m_requested.contains(path)) return;
                QStandardItem* th = m_thumbByPath.value(path, nullptr);
                if (!th || !th->icon().isNull()) return;
                const QIcon icon(QPixmap::fromImage(frame));
                installThumbnailIcon(th, icon);
                const QString key = th->data(Qt::UserRole).toString();
                if (!key.isEmpty() && !m_iconCache.contains(key)) {
                    m_iconCache.insert(key, icon);
                    m_iconCacheOrder.append(key);
                    while (m_iconCacheOrder.size() > 512)
                        m_iconCache.remove(m_iconCacheOrder.takeFirst());
                }
            });
    connect(vq, &VideoThumbQueue::retryEligible, this,
            [this](const QString& path) {
                if (!m_thumbByPath.contains(path)) return;
                m_requested.remove(path);   // 冷却已清:允许重扫再发
                scheduleThumbRequests();
            });
}

// 片4:独立缩略 loader 注入(ThumbnailLoader 需 registry,视图拿不到,
// 由宿主/测试供给);ready 按路径索引 O(1) 回填缩略列(复核高:原线性
// 扫全模型为 O(N²));旧目录迟到结果因索引无此路径而天然丢弃。
void BrowseDetailsView::setThumbnailLoader(ThumbnailLoader* loader) {
    if (m_loader == loader) return;
    if (m_loader) m_loader->disconnect(this);
    m_loader = loader;
    if (!m_loader) return;
    m_loader->setParent(this);
    connect(m_loader, &ThumbnailLoader::ready, this,
            [this](const QString& path, const QImage& img) {
                if (img.isNull() || !isVisible() || !m_requested.contains(path)) return;
                QStandardItem* th = m_thumbByPath.value(path, nullptr);
                if (!th) return;   // 旧目录迟到回投:当前索引无此路径,丢弃
                const QIcon icon(QPixmap::fromImage(img));
                installThumbnailIcon(th, icon);
                // 复核高:同目录排序/搜索重建可直取,不再重解码。
                const QString key = th->data(Qt::UserRole).toString();
                if (!key.isEmpty() && !m_iconCache.contains(key)) {
                    m_iconCache.insert(key, icon);
                    m_iconCacheOrder.append(key);
                    while (m_iconCacheOrder.size() > 512)
                        m_iconCache.remove(m_iconCacheOrder.takeFirst());
                }
            });
    // 复核中:瞬时失败(文件锁/抖动)单次重试;二次失败保持空白。
    connect(m_loader, &ThumbnailLoader::failed, this,
            [this](const QString& path) {
                if (!m_requested.contains(path) || m_retried.contains(path)
                    || !m_thumbByPath.contains(path))
                    return;
                m_retried.insert(path);
                m_loader->request(path, thumbRequestPx());
            });
    if (m_model) rebuild();   // 注入晚于建模:补建索引并按可视区发请求
}

void BrowseDetailsView::setModel(BrowseModel* model) {
    if (m_model == model) return;
    if (m_model) m_model->disconnect(this);
    m_model = model;
    if (m_model) {
        connect(m_model, &BrowseModel::sourceChanged, this, &BrowseDetailsView::releaseThumbnails);
        connect(m_model, &BrowseModel::reset, this, [this] {
            // 复位焦点去重态:树重建后即便重选同一路径，也应再次发出焦点
            //（与 ThumbnailGridView::rebuildFromModel 清焦点保持一致）。
            // 终轮复核高1:清空须**广播**——静默清空会吞掉空焦点信号,
            // 宿主继续持旧目录文件,「删除」可误删上一目录的文件。
            if (!m_lastFocusPath.isEmpty()) {
                m_lastFocusPath.clear();
                emit focusEntryChanged(QString());
            }
            rebuild();
        });
        // F27 片4:旁表回补 → 局部刷新该行时长单元格(不重建,保滚动位)。
        // 片2-4复核低3:降级(时长回补后又变未知)同样要刷成「—」——
        // 只增不清会与旁表单一真源漂移。
        connect(m_model, &BrowseModel::entryMetaUpdated, this,
                [this](const QString& path) {
                    QStandardItem* th = m_thumbByPath.value(path, nullptr);
                    if (!th || !th->parent()) return;
                    QStandardItem* dimItem =
                        th->parent()->child(th->row(), Col::Dim);
                    if (!dimItem) return;
                    const auto vm = m_model->videoMetaFor(path);
                    dimItem->setText(
                        (vm.valid && vm.durationMs >= 0)
                            ? janus::core::VideoThumbnailer::formatDuration(
                                  vm.durationMs)
                            : QStringLiteral("—"));
                });
    }
    rebuild();
}

QStringList BrowseDetailsView::selectedPaths() const {
    QStringList paths;
    if (!m_tree || !m_tree->model() || !m_tree->selectionModel()) return paths;
    auto* model = m_tree->model();
    auto* selection = m_tree->selectionModel();
    for (int g = 0; g < model->rowCount(); ++g) {
        const QModelIndex group = model->index(g, 0);
        for (int row = 0; row < model->rowCount(group); ++row) {
            const QModelIndex index = model->index(row, 0, group);
            if (!selection->isRowSelected(row, group)) continue;
            const QString path = pathFromIndex(index);
            if (!path.isEmpty()) paths.push_back(path);
        }
    }
    return paths;
}

void BrowseDetailsView::scrollToPath(const QString& path) {
    if (!m_tree || !m_tree->model() || path.isEmpty()) return;
    auto* model = m_tree->model();
    for (int g = 0; g < model->rowCount(); ++g) {
        const QModelIndex group = model->index(g, 0);
        for (int row = 0; row < model->rowCount(group); ++row) {
            const QModelIndex index = model->index(row, 0, group);
            if (pathFromIndex(index) != path) continue;
            m_tree->scrollTo(index, QAbstractItemView::PositionAtCenter);
            return;
        }
    }
}

void BrowseDetailsView::selectPaths(const QStringList& paths,
                                    const QString& focusPath) {
    if (!m_tree || !m_tree->model() || !m_tree->selectionModel()) return;
    const QSet<QString> wanted(paths.begin(), paths.end());
    auto* model = m_tree->model();
    auto* selection = m_tree->selectionModel();
    QModelIndex first;
    QModelIndex focus;
    {
        const QSignalBlocker blocker(selection);
        selection->clearSelection();
        for (int g = 0; g < model->rowCount(); ++g) {
            const QModelIndex group = model->index(g, 0);
            for (int row = 0; row < model->rowCount(group); ++row) {
                const QModelIndex index = model->index(row, 0, group);
                const QString path = pathFromIndex(index);
                if (!wanted.contains(path)) continue;
                selection->select(index, QItemSelectionModel::Select
                                           | QItemSelectionModel::Rows);
                if (!first.isValid()) first = index;
                if (path == focusPath) focus = index;
            }
        }
        if (!focus.isValid()) focus = first;
        selection->setCurrentIndex(focus, QItemSelectionModel::NoUpdate);
    }
    const QString newFocus = pathFromIndex(focus);
    if (newFocus != m_lastFocusPath) {
        m_lastFocusPath = newFocus;
        emit focusEntryChanged(newFocus);
    }
    emit selectionChanged(selectedPaths());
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

void BrowseDetailsView::installThumbnailIcon(QStandardItem* item,
                                             const QIcon& icon) {
    if (!item) return;
    item->setIcon(icon);
    if (!icon.isNull() && !item->data(kFolderRole).toBool())
        m_realizedThumbItems.insert(item);
}

void BrowseDetailsView::rebuild() {
    if (m_loader) m_loader->clearPending();   // 换目录:旧请求代际作废
    m_requested.clear();
    m_retried.clear();
    // rebuildInto() clears the model and invalidates every QStandardItem*.
    m_realizedThumbItems.clear();
    m_thumbByPath.clear();
    rebuildInto(m_tree, m_model, m_starred);
    // 复核高:重建路径→缩略项索引(回填 O(1)),图标缓存命中直填——
    // 排序/分组/搜索每次 reset 不再全目录重解码。
    if (auto* sm = qobject_cast<QStandardItemModel*>(m_tree->model())) {
        for (int g = 0; g < sm->rowCount(); ++g) {
            QStandardItem* group = sm->item(g, 0);
            if (!group) continue;
            for (int r = 0; r < group->rowCount(); ++r) {
                QStandardItem* nameItem = group->child(r, Col::Name);
                QStandardItem* th = group->child(r, Col::Thumb);
                if (!nameItem || !th) continue;
                const QString path = nameItem->data(Qt::UserRole).toString();
                if (path.isEmpty()) continue;
                m_thumbByPath.insert(path, th);
                if (th->icon().isNull()) {
                    const auto it = m_iconCache.constFind(
                        th->data(Qt::UserRole).toString());
                    if (it != m_iconCache.constEnd())
                        installThumbnailIcon(th, it.value());
                }
            }
        }
    }
    // 复核高:缩略请求只按可视区发(隐藏态/不可见行不解码,不再全目录预载)。
    scheduleThumbRequests();
    // 列宽策略:名称拉伸,缩略窄固定,其余按内容。
    if (auto* hdr = m_tree->header()) {
        hdr->setSectionResizeMode(Col::Name, QHeaderView::Stretch);
        hdr->setSectionResizeMode(Col::Type, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(Col::Mtime, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(Col::Size, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(Col::Dim, QHeaderView::ResizeToContents);
        // 复核中:缩略列宽=树缩进+图宽+余量(原 fh*3.2 扣缩进后不够容图)。
        // 终轮复核中4:条目是分组子行且开根装饰=两级缩进(展开标记级+
        // 自身层级),单倍缩进仍会裁图。
        m_tree->setColumnWidth(Col::Thumb,
                               2 * m_tree->indentation()
                                   + m_tree->iconSize().width() + 16);
    }
}

void BrowseDetailsView::scheduleThumbRequests() {
    if (m_loader && m_thumbTimer) m_thumbTimer->start();
}

// 复核高:只为可视区+向下一屏预取的图片行发解码请求。隐藏态(如详情
// 视图在堆叠页后)完全不解码,showEvent 时补发;滚动/重建由调度器合并。
void BrowseDetailsView::requestVisibleThumbnails() {
    if (!m_loader || !isVisible()) return;
    const int vh = m_tree->viewport()->height();
    if (vh <= 0) return;
    const int limitY = vh * 2;   // 预取一屏:滚动到位即有图
    const int px = thumbRequestPx();
    QModelIndex idx = m_tree->indexAt(QPoint(0, 0));
    while (idx.isValid()) {
        if (m_tree->visualRect(idx).top() > limitY) break;
        const QString path = pathFromIndex(idx);
        if (!path.isEmpty() && !m_requested.contains(path)) {
            QStandardItem* th = m_thumbByPath.value(path, nullptr);
            // F27 片4/5:视频行不喂 WIC 图片解码器(必失败+空烧单次重试)
            // ——改走进程级 Shell 队列;m_requested 同样登记,滚动重扫不
            // 重复调用(队列在飞去重/负缓存是第二道闸)。
            const bool video = m_model
                && m_model->entryKindForPath(path) == BrowseModel::Kind::Video;
            if (th && th->icon().isNull()) {   // 文件夹/缓存命中行已持图
                m_requested.insert(path);
                if (video)
                    VideoThumbQueue::instance()->request(path);
                else
                    m_loader->request(path, px);
            }
        }
        idx = m_tree->indexBelow(idx);
    }
}

int BrowseDetailsView::thumbRequestPx() const {
    // 复核高:原固定 160 与 iconSize/DPR 脱钩(普通 DPI 5× 过采样,超高
    // DPR 反而不足)——按显示档位×DPR×2 过采样,上限 256 禁全尺寸解码。
    const QSize is = m_tree->iconSize();
    const int edge = qCeil(qMax(is.width(), is.height()) * devicePixelRatioF());
    return qBound(48, edge * 2, 256);
}

void BrowseDetailsView::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    scheduleThumbRequests();   // 隐藏期建好的行在此补发可视区请求
}

void BrowseDetailsView::releaseThumbnails() {
    base::PerfScope releaseScope("ui.browse.details_release_thumbnails", perf::context(this));
    {
        base::PerfScope demandScope("ui.browse.details_clear_demand", perf::context(this));
        if (m_thumbTimer) m_thumbTimer->stop();
        m_requested.clear();
        m_retried.clear();
    }
    {
        base::PerfScope invalidateScope("ui.browse.details_invalidate_loader", perf::context(this));
        if (m_loader) m_loader->clearPending();
    }
    {
        base::PerfScope holdersScope("ui.browse.details_clear_holders", perf::context(this));
        // The item model also owns QIcon references. Clearing only the cache would
        // leave every visited row's raster alive in a hidden persistent browser.
        // The holder index contains only non-folder rows with an installed icon,
        // so close no longer scans every row in a sparse large directory.
        for (QStandardItem* item : m_realizedThumbItems)
            if (item) item->setIcon({});
        m_realizedThumbItems.clear();
    }
    {
        base::PerfScope cacheScope("ui.browse.details_clear_icon_cache", perf::context(this));
        m_iconCache.clear();
        m_iconCacheOrder.clear();
    }
}

void BrowseDetailsView::hideEvent(QHideEvent* e) {
    QWidget::hideEvent(e);
    releaseThumbnails();
}

void BrowseDetailsView::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    scheduleThumbRequests();   // 视口变大露出更多行
}

bool BrowseDetailsView::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_tree && event->type() == QEvent::KeyPress) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (mods == Qt::NoModifier
            && (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
            const QString path = pathFromIndex(m_tree->currentIndex());
            if (!path.isEmpty()) {
                emit activated(path);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace janus::ui
