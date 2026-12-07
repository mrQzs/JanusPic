#include <QCoreApplication>
#include "FolderTreePanel.h"
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileSystemModel>
#include <QKeyEvent>
#include <QListWidget>
#include <QPointer>
#include <QStandardPaths>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QPainter>
#include <QThreadPool>
#include <QTreeView>
#include <QLabel>
#include <QProgressBar>
#include <QStorageInfo>
#include <QVBoxLayout>

namespace janus::ui {

namespace {

// 确认轮中1:查盘独立小池(并发 2)——目录扫描走全局池,多个离线
// 网络盘的阻塞探测若同入全局池会占满工作线程饿死扫描。有意泄漏:
// QThreadPool 析构会 waitForDone,进程退出不得等挂死的网络盘探测。
QThreadPool& storageProbePool() {
    static QThreadPool* pool = [] {
        auto* p = new QThreadPool;
        p->setMaxThreadCount(2);
        return p;
    }();
    return *pool;
}

// S-BROWSE 片5(设计 .drive):驱动器节点行内嵌用量条+标签——顶级行
// (「此电脑」直下即各盘)加高一倍,默认绘制后追加 5px 药丸条
// (accent 填充,>90% 琥珀 warn)与「X% 已用 · 剩余 Y GB」小字。
// 终轮复核高2:paint 禁同步查盘(离线映射盘/慢 NAS 首绘会冻结 UI)——
// QStorageInfo 全部走后台线程,paint 只读缓存,回投后局部刷新;
// 中1:缓存 30s TTL 后台重查(容量变化/U 盘重插/网络盘恢复可见),
// 刷新期间沿用旧值显示。缓存仅 GUI 线程读写(回投经队列)。
class DriveUsageDelegate final : public QStyledItemDelegate {
public:
    explicit DriveUsageDelegate(QFileSystemModel* model, QTreeView* view)
        : QStyledItemDelegate(view), m_model(model), m_view(view) {}

    QSize sizeHint(const QStyleOptionViewItem& opt,
                   const QModelIndex& index) const override {
        QSize s = QStyledItemDelegate::sizeHint(opt, index);
        if (isDrive(index))
            s.setHeight(s.height() + opt.fontMetrics.height() + 8);
        return s;
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt,
               const QModelIndex& index) const override {
        if (!isDrive(index)) {
            QStyledItemDelegate::paint(p, opt, index);
            return;
        }
        // 终轮复核低1:先以整行矩形铺状态底(QSS ::item hover/选中
        // 药丸盖住用量区),再在标题区跑默认绘制——其同色底完全落在
        // 整行底之内,无缝无断裂。
        QStyleOptionViewItem bg(opt);
        initStyleOption(&bg, index);
        bg.rect = opt.rect;
        bg.text.clear();
        bg.icon = QIcon();
        const QWidget* w = opt.widget;
        QStyle* st = w ? w->style() : QApplication::style();
        st->drawPrimitive(QStyle::PE_PanelItemViewItem, &bg, p, w);

        const int extra = opt.fontMetrics.height() + 8;
        QStyleOptionViewItem top(opt);
        top.rect.setHeight(opt.rect.height() - extra);
        // 确认轮低1:标题区只画内容不重复状态底——暗色 accent-soft 为
        // 半透明(α0.16),整行底+标题底叠加会在行内形成上下色差。
        top.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver
                       | QStyle::State_HasFocus);
        QStyledItemDelegate::paint(p, top, index);

        const Usage u = usageFor(m_model->filePath(index));
        if (!u.valid) return;   // 查询在途/不可用:先只画标题行
        const QRect zone(opt.rect.left() + 4,
                         opt.rect.bottom() - extra + 2,
                         opt.rect.width() - 8, extra - 4);
        const int barH = qMax(3, opt.fontMetrics.height() / 4);
        const QRect track(zone.left(), zone.top(), zone.width(), barH);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        p->setPen(Qt::NoPen);
        p->setBrush(opt.palette.color(QPalette::Midlight));
        p->drawRoundedRect(track, barH / 2.0, barH / 2.0);
        // 终轮复核低4:0% 近空卷不画填充段(原 qMax 强制最小宽误示已用)。
        if (u.usedPct > 0) {
            // >90% 琥珀警示(设计 .warn;painter 硬编码同网格徽标先例)。
            p->setBrush(u.usedPct > 90 ? QColor(0xf0, 0xa5, 0x2f)
                                       : opt.palette.color(QPalette::Highlight));
            QRect fill = track;
            fill.setWidth(qMax(barH, track.width() * u.usedPct / 100));
            p->drawRoundedRect(fill, barH / 2.0, barH / 2.0);
        }
        p->setPen(opt.palette.color(QPalette::PlaceholderText));
        QFont small = opt.font;
        small.setPixelSize(qMax(8, qRound(opt.fontMetrics.height() * 0.58)));
        p->setFont(small);
        p->drawText(QRect(track.left(), track.bottom() + 1, track.width(),
                          zone.bottom() - track.bottom()),
                    Qt::AlignLeft | Qt::AlignVCenter,
                    qtTrId("%1% 已用 · 剩余 %2 GB")
                        .arg(u.usedPct)
                        .arg(u.freeGb));
        p->restore();
    }

private:
    struct Usage {
        bool valid = false;
        int usedPct = 0;
        qlonglong freeGb = 0;
        qint64 at = 0;         // 上次成功回投毫秒时戳(0=从未)
        bool pending = false;  // 后台查询在途,不重复发
    };

    bool isDrive(const QModelIndex& index) const {
        // QFileSystemModel setRootPath(""):盘符行的 parent 即隐形根。
        return m_model && index.isValid()
               && index.parent() == m_model->index(m_model->rootPath());
    }

    Usage usageFor(const QString& rootPath) const {
        Usage& u = m_cache[rootPath];   // 未命中即默认占位
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!u.pending && (u.at == 0 || now - u.at > 30000)) {
            u.pending = true;
            fetchAsync(rootPath);
        }
        return u;
    }

    // 后台查盘:QStorageInfo 构造可能阻塞(网络盘),放线程池;结果经
    // 队列回投 GUI 线程写缓存并局部刷新。QPointer 只在 GUI 线程解引用。
    void fetchAsync(const QString& rootPath) const {
        QPointer<const DriveUsageDelegate> guard(this);
        storageProbePool().start([guard, rootPath] {
            Usage u;
            const QStorageInfo si(rootPath);
            if (si.isValid() && si.isReady() && si.bytesTotal() > 0) {
                u.valid = true;
                u.usedPct = int((si.bytesTotal() - si.bytesAvailable()) * 100
                                / si.bytesTotal());
                u.freeGb = si.bytesAvailable() / (1024 * 1024 * 1024);
            }
            QMetaObject::invokeMethod(
                QCoreApplication::instance(),
                [guard, rootPath, u] {
                    if (!guard) return;
                    Usage& slot = guard->m_cache[rootPath];
                    const bool changed = u.valid != slot.valid
                                         || u.usedPct != slot.usedPct
                                         || u.freeGb != slot.freeGb;
                    slot = u;
                    slot.at = QDateTime::currentMSecsSinceEpoch();
                    slot.pending = false;
                    if (changed && guard->m_view)
                        guard->m_view->viewport()->update();
                },
                Qt::QueuedConnection);
        });
    }

    QFileSystemModel* m_model = nullptr;
    QPointer<QTreeView> m_view;
    mutable QHash<QString, Usage> m_cache;   // 仅 GUI 线程读写
};

}  // namespace

FolderTreePanel::FolderTreePanel(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // ---- 快速访问 ----
    m_quick = new QListWidget(this);
    m_quick->setFrameShape(QFrame::NoFrame);
    struct QA { QStandardPaths::StandardLocation loc; QString label; };
    const QA quicks[] = {
        {QStandardPaths::HomeLocation,     qtTrId("主文件夹")},
        {QStandardPaths::DesktopLocation,  qtTrId("桌面")},
        {QStandardPaths::DownloadLocation, qtTrId("下载")},
        {QStandardPaths::PicturesLocation, qtTrId("图片")},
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
    m_quick->installEventFilter(this);
    lay->addWidget(m_quick);

    // ---- 片8:收藏夹分区(收藏图片的去重父目录;空集整区隐藏) ----
    m_favTitle = new QLabel(qtTrId("收藏夹"), this);
    m_favTitle->setObjectName(QStringLiteral("favDirsTitle"));
    m_favTitle->setProperty("janusRole", "treeCap");   // S-BROWSE 片1(设计 .tree-cap=faint 小字)
    m_favTitle->setContentsMargins(8, 6, 8, 2);
    m_favTitle->hide();
    lay->addWidget(m_favTitle);
    m_favDirs = new QListWidget(this);
    m_favDirs->setObjectName(QStringLiteral("favDirsList"));
    m_favDirs->setFrameShape(QFrame::NoFrame);
    m_favDirs->hide();
    auto emitFav = [this](QListWidgetItem* it) {
        if (it) emit navigate(it->data(Qt::UserRole).toString());
    };
    connect(m_favDirs, &QListWidget::itemClicked, this, emitFav);
    connect(m_favDirs, &QListWidget::itemActivated, this, emitFav);
    m_favDirs->installEventFilter(this);
    lay->addWidget(m_favDirs);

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
    m_tree->installEventFilter(this);
    // 片5:驱动器行内嵌用量条(设计 .drive)。
    m_tree->setItemDelegate(new DriveUsageDelegate(m_model, m_tree));
    m_tree->setUniformRowHeights(false);   // 驱动器行加高
    lay->addWidget(m_tree, 1);

    // ---- 磁盘用量条(设计:X% 已用 · 剩余 Y GB,随当前目录联动) ----
    m_diskBar = new QProgressBar(this);
    m_diskBar->setObjectName(QStringLiteral("treeDiskBar"));
    m_diskBar->setRange(0, 100);
    m_diskBar->setTextVisible(false);
    // 设计 5px @100%:按字高派生(≈h/3)保持高 DPI 等比,不固定像素
    // (项目自适应铁律优先于设计像素值)。
    m_diskBar->setFixedHeight(qMax(4, fontMetrics().height() / 3));
    lay->addWidget(m_diskBar);
    m_disk = new QLabel(this);
    m_disk->setObjectName(QStringLiteral("treeDiskLabel"));
    lay->addWidget(m_disk);
    m_diskBar->hide();
    m_disk->hide();
}

void FolderTreePanel::setFavoriteDirs(const QStringList& dirs) {
    if (!m_favDirs || !m_favTitle) return;
    m_favDirs->clear();
    // 跨盘/网络路径同名目录不可区分:重复展示名改显完整路径(Codex 低级项)。
    QHash<QString, int> nameCount;
    for (const QString& dir : dirs) ++nameCount[QDir(dir).dirName()];
    for (const QString& dir : dirs) {
        const QString name = QDir(dir).dirName();
        const bool ambiguous = name.isEmpty() || nameCount.value(name) > 1;
        auto* it = new QListWidgetItem(ambiguous ? dir : name, m_favDirs);
        it->setData(Qt::UserRole, dir);
        it->setToolTip(dir);
    }
    const bool has = !dirs.isEmpty();
    m_favTitle->setVisible(has);
    m_favDirs->setVisible(has);
    if (has) {
        // 高度上限 8 可视行,超出列表内滚动——大收藏集不挤压文件系统树
        // (Codex 中级项)。
        const int rowH = qMax(1, m_favDirs->sizeHintForRow(0));
        const int rows = qMin(m_favDirs->count(), 8);
        m_favDirs->setMaximumHeight(
            rowH * rows + 2 * m_favDirs->frameWidth() + 4);
    }
}

int FolderTreePanel::favoriteDirCountForTest() const {
    return m_favDirs ? m_favDirs->count() : 0;
}

void FolderTreePanel::setCurrentDir(const QString& dir) {
    if (dir.isEmpty()) return;

    // 磁盘用量条随目录所在卷刷新。
    if (m_diskBar && m_disk) {
        const QStorageInfo st(dir);
        if (st.isValid() && st.bytesTotal() > 0) {
            const qint64 used = st.bytesTotal() - st.bytesAvailable();
            const int pct = int(100.0 * double(used) / double(st.bytesTotal()));
            const double freeGb = double(st.bytesAvailable())
                                  / (1024.0 * 1024 * 1024);
            m_diskBar->setValue(pct);
            m_disk->setText(qtTrId("%1% 已用 · 剩余 %2 GB")
                                .arg(pct)
                                .arg(freeGb, 0, 'f', 0));
            m_diskBar->show();
            m_disk->show();
        } else {
            m_diskBar->hide();
            m_disk->hide();
        }
    }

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

bool FolderTreePanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress
        && (watched == m_quick || watched == m_favDirs || watched == m_tree)) {
        const auto* keyEvent = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers mods = keyEvent->modifiers() & ~Qt::KeypadModifier;
        if (mods == Qt::NoModifier
            && (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
            if (watched == m_quick || watched == m_favDirs) {
                if (QListWidgetItem* item = static_cast<QListWidget*>(watched)->currentItem()) {
                    emit navigate(item->data(Qt::UserRole).toString());
                    return true;
                }
            } else if (watched == m_tree && m_model) {
                const QModelIndex idx = m_tree->currentIndex();
                if (idx.isValid()) {
                    emit navigate(m_model->filePath(idx));
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace janus::ui
