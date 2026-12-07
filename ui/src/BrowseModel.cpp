#include <QCoreApplication>
#include "BrowseModel.h"
#include "UiPerf.h"
#include "janus/core/IImageSource.h"
#include "janus/core/ImageAttributes.h"
#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QImageReader>
#include <QLocale>
#include <QSet>
#include <QtConcurrent>
#include <algorithm>
#include <functional>

namespace janus::ui {

namespace {
const BrowseModel::Entry kEmptyEntry{};

BrowseModel::Kind kindForExt(const QString& extUpper) {
    if (extUpper == QLatin1String("GIF")) return BrowseModel::Kind::Gif;
    if (janus::core::isRawExtension(extUpper)) return BrowseModel::Kind::Raw;
    return BrowseModel::Kind::Image;
}

bool passesSearch(const BrowseModel::Entry& e, const QString& q) {
    return q.isEmpty() || e.name.contains(q, Qt::CaseInsensitive);
}

QString dateBucket(const QDateTime& mtime, const QDateTime& now) {
    const QDate t = now.date();
    const QDate d = mtime.date();
    if (d == t) return qtTrId("今天");
    if (d == t.addDays(-1)) return qtTrId("昨天");
    if (d > t.addDays(-7)) return qtTrId("本周");
    return qtTrId("更早");
}

QCollator makeNaturalCollator() {
    // On minimal Linux locales (C / C.UTF-8), QCollator() disables numericMode;
    // fall back to ICU-backed en-US collation so natural filename ordering works.
    const QLocale loc;
    QCollator collator(loc.language() == QLocale::C
                           ? QLocale(QLocale::English, QLocale::UnitedStates)
                           : loc);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    return collator;
}
}  // namespace

BrowseModel::BrowseModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_registry(registry),
      m_watcher(new QFutureWatcher<ScanResult>(this)) {
    connect(m_watcher, &QFutureWatcherBase::finished, this, &BrowseModel::onScanFinished);
}

BrowseModel::~BrowseModel() = default;

void BrowseModel::setState(State s, const QString& detail) {
    if (s == m_state && detail.isEmpty()) return;
    m_state = s;
    emit stateChanged(m_state, detail);
}

void BrowseModel::setDirectory(const QString& dir) {
    const auto trace = base::perfNewContext();
    perf::setContext(this, trace);
    base::perfInstant("ui.browse.scan_submit", trace);
    if (perf::observing()) setProperty("perfScanReady", false);
    bumpSourceEpoch();                    // 片3:任一源切换入口统一推进
                                          // (F27:旁表清+sourceChanged 同点)
    if (m_mode == SourceMode::Archive) exitArchiveToDisk();   // 隐式退出归档
    m_filteredMode = false;
    m_filterLabel.clear();
    m_dir = dir;
    const quint64 gen = ++m_generation;   // 作废上一次扫描
    setState(State::Loading, {});
    m_folders.clear(); m_images.clear(); m_groups.clear();
    emit reset();
    // 扩展名快照在 GUI 线程取:worker 若持 registry 裸指针,退出时(浏览器
    // 先毁 → CoreContext 毁 → 全局线程池才排空排队任务)会解引用悬空指针。
    // 快照后 lambda 全按值捕获,任务与宿主对象生命周期彻底解耦。
    QSet<QString> imgExt;
    if (m_registry)
        for (const QString& e : m_registry->supportedExtensions())
            imgExt.insert(e.toUpper());
    QSet<QString> arcExt;   // 片3:归档扩展并入(独立于图片扩展,勿混)
    for (const QString& e : janus::core::ArchiveBrowseSession::archiveExtensions())
        arcExt.insert(e.toUpper());
    // F27 片2:视频扩展快照(静态目录,快照习惯保持——worker 零宿主指针)。
    const QSet<QString> vidExt = janus::core::VideoThumbnailer::videoExtensionsUpper();
    m_watcher->setFuture(QtConcurrent::run(
        [imgExt, arcExt, vidExt, dir, gen, trace] {
            base::perfInstant("ui.browse.scan_worker_start", trace, qint64(gen));
            base::PerfScope scope("ui.browse.scan", trace);
            return scan(imgExt, arcExt, vidExt, dir, gen);
        }));
}

BrowseModel::ScanResult BrowseModel::scan(const QSet<QString>& imgExt,
                                          const QSet<QString>& arcExt,
                                          const QSet<QString>& vidExt,
                                          const QString& dir, quint64 generation) {
    ScanResult r; r.dir = dir; r.generation = generation;
    QDir d(dir);
    if (!d.exists()) { r.ok = false; r.error = qtTrId("目录不存在或无法访问"); return r; }

    const auto items = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                       QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& fi : items) {
        Entry e;
        e.path  = fi.absoluteFilePath();
        e.name  = fi.fileName();
        e.mtime = fi.lastModified();
        if (fi.isDir()) {
            e.isFolder = true;
            e.kind = Kind::Folder;
            e.childCount = QDir(e.path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size();
            r.folders.push_back(e);
        } else {
            e.ext = fi.suffix().toUpper();
            if (arcExt.contains(e.ext)) {
                // 片3(Kind 矩阵):压缩包=可进入不可解码的容器,入 folders
                // 通道与文件夹并排;childCount 不解压不可知,恒 0 不显示。
                e.isFolder = true;
                e.kind = Kind::Archive;
                e.bytes = fi.size();
                r.folders.push_back(e);
                continue;
            }
            if (vidExt.contains(e.ext)) {
                // F27 片2:视频=扩展名认领零解码(时长/分辨率延迟到缩略图
                // 行程经旁表回补,设计 T4);pixelSize 留 invalid。
                e.kind  = Kind::Video;
                e.bytes = fi.size();
                r.images.push_back(e);   // 文件条目集合(命名沿用,含视频)
                continue;
            }
            if (!imgExt.contains(e.ext)) continue;   // 非受支持图片：跳过
            e.kind  = kindForExt(e.ext);
            e.bytes = fi.size();
            e.pixelSize = QImageReader(e.path).size();   // 读头不整解
            r.images.push_back(e);
        }
    }
    r.ok = true;
    return r;
}

void BrowseModel::onScanFinished() {
    base::PerfScope scope("ui.browse.scan_gui_delivery", perf::context(this));
    if (m_mode != SourceMode::Archive) {
        const ScanResult r = m_watcher->result();
        if (r.generation != m_generation) return;   // 过期结果丢弃（F8）
        if (!r.ok) { setState(State::Error, r.error); m_folders.clear(); m_images.clear(); m_groups.clear(); emit reset(); return; }
        m_folders = r.folders;
        m_images  = r.images;
        perf::counter(this, "perfScanEntries", "ui.browse.scan_entries", r.folders.size() + r.images.size());
        if (perf::observing()) setProperty("perfScanReady", true);
        rebuildGroups();
        setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
        emit reset();
    }
    // 片3:归档模式下旧磁盘扫描回投一律丢弃(mode 已切,generation 亦已推进
    // ——双闸;watcher result 仍须取走防悬挂?QFutureWatcher 无须显式取)。
}

int    BrowseModel::totalImages()  const {
    // F27 计数口径(二审 M5):视频并入 m_images 集合后不再 size()——
    // 仅计图片类 kind。
    int n = 0;
    for (const Entry& e : m_images) if (e.kind != Kind::Video) ++n;
    return n;
}
int    BrowseModel::totalVideos()  const {
    int n = 0;
    for (const Entry& e : m_images) if (e.kind == Kind::Video) ++n;
    return n;
}
int    BrowseModel::totalFolders() const {
    // 片3(Kind 矩阵):按 kind 计数——磁盘=Folder,归档模式=ArchiveDir;
    // 压缩包条目不算文件夹(独立 totalArchives)。
    int n = 0;
    for (const Entry& e : m_folders)
        if (e.kind == Kind::Folder || e.kind == Kind::ArchiveDir) ++n;
    return n;
}
int    BrowseModel::totalArchives() const {
    int n = 0;
    for (const Entry& e : m_folders) if (e.kind == Kind::Archive) ++n;
    return n;
}
qint64 BrowseModel::totalBytes()   const {
    // 口径不变:仅图片字节(二审 M5)。
    qint64 t = 0;
    for (const Entry& e : m_images)
        if (e.kind != Kind::Video) t += e.bytes;
    return t;
}

// ---- F27 片2:视图过滤双态 / 元数据旁表 / 源切换单点 ----

BrowseModel::KindFilter BrowseModel::effectiveKindFilter() const {
    // 归档恒 All(归档条目全是图片,Videos 过滤不空视图,二审 M5)。
    return m_mode == SourceMode::Archive ? KindFilter::All : m_requestedFilter;
}

void BrowseModel::setKindFilter(KindFilter filter) {
    if (filter == m_requestedFilter) return;
    m_requestedFilter = filter;   // 请求态恒存(Loading 完成后按新档重建)
    // 片2-4复核中2:与 setSort/setSearch 同守卫——Loading/Error 下不得
    // 重建+置 Empty/Ready(会掩盖错误文案/加载态闪成空态)。
    if (m_state == State::Ready || m_state == State::Empty) {
        rebuildGroups();
        setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
        emit reset();
    }
}

void BrowseModel::bumpSourceEpoch() {
    ++m_sourceEpoch;
    m_videoMeta.clear();     // 旁表只随源切换清(二审高1:reset 不是边界)
    emit sourceChanged();
}

void BrowseModel::applyVideoMeta(const QString& path,
                                 const janus::core::VideoMeta& meta) {
    // 回投校验:path 须为当前源在册的视频条目(异源/换目录后的迟到回投
    // 丢弃,设计 T4)。
    bool known = false;
    for (const Entry& e : m_images)
        if (e.kind == Kind::Video && e.path == path) { known = true; break; }
    if (!known) return;
    m_videoMeta.insert(path, meta);
    emit entryMetaUpdated(path);
}

janus::core::VideoMeta BrowseModel::videoMetaFor(const QString& path) const {
    return m_videoMeta.value(path);   // 缺省构造 = 全哨兵(未知)
}

BrowseModel::Kind BrowseModel::entryKindForPath(const QString& path) const {
    for (const Entry& e : m_images)
        if (e.path == path) return e.kind;
    for (const Entry& e : m_folders)
        if (e.path == path) return e.kind;
    return Kind::Image;   // 不在册:按图走原管线(片4 分流只认 Video)
}

QString BrowseModel::groupTitle(int group) const {
    return (group >= 0 && group < m_groups.size()) ? m_groups[group].title : QString();
}
int BrowseModel::itemCount(int group) const {
    return (group >= 0 && group < m_groups.size()) ? m_groups[group].rows.size() : 0;
}
const BrowseModel::Entry& BrowseModel::entryAt(int group, int row) const {
    if (group < 0 || group >= m_groups.size()) return kEmptyEntry;
    const auto& rows = m_groups[group].rows;
    return (row >= 0 && row < rows.size()) ? rows[row] : kEmptyEntry;
}

void BrowseModel::rebuildGroups() {
    m_groups.clear();

    // 文件名比较用数字感知排序（img2 在 img10 之前），与 DirectoryNavigator 行为一致。
    const QCollator coll = makeNaturalCollator();
    auto byName = [&coll](const Entry& a, const Entry& b) {
        return coll.compare(a.name, b.name) < 0;
    };

    // 文件夹组：恒按名称升序（与图片排序方向无关）+ 搜索过滤。
    QVector<Entry> folders;
    for (const Entry& e : m_folders) if (passesSearch(e, m_search)) folders.push_back(e);
    std::sort(folders.begin(), folders.end(), byName);
    if (!folders.isEmpty()) m_groups.push_back({qtTrId("文件夹"), folders});

    // 图片：搜索过滤后按 SortMode 排序。方向用「方向感知比较器」处理，
    // 保证升/降序在相等键上的并列次序一致稳定（不用 reverse）。
    QVector<Entry> imgs;
    const KindFilter kf = effectiveKindFilter();   // F27:视图级过滤(T6)
    for (const Entry& e : m_images) {
        if (kf == KindFilter::Images && e.kind == Kind::Video) continue;
        if (kf == KindFilter::Videos && e.kind != Kind::Video) continue;
        if (passesSearch(e, m_search)) imgs.push_back(e);
    }
    auto lessImg = [&](const Entry& a, const Entry& b) {
        switch (m_sortMode) {
            case SortMode::Date: return a.mtime < b.mtime;
            case SortMode::Size: return a.bytes < b.bytes;
            case SortMode::Type: {
                const int t = a.ext.compare(b.ext, Qt::CaseInsensitive);
                return (t != 0) ? (t < 0) : byName(a, b);
            }
            case SortMode::Name:
            default: return byName(a, b);
        }
    };
    std::stable_sort(imgs.begin(), imgs.end(),
        [&](const Entry& a, const Entry& b) {
            return m_descending ? lessImg(b, a) : lessImg(a, b);
        });

    if (m_groupMode == GroupMode::Date) {
        const QDateTime now = QDateTime::currentDateTime();
        const QStringList order = {qtTrId("今天"), qtTrId("昨天"),
                                   qtTrId("本周"), qtTrId("更早")};
        QHash<QString, QVector<Entry>> buckets;
        for (const Entry& e : imgs) buckets[dateBucket(e.mtime, now)].push_back(e);
        for (const QString& b : order) {
            auto it = buckets.find(b);
            if (it != buckets.end()) m_groups.push_back({b, it.value()});
        }
    } else {
        if (!imgs.isEmpty()) m_groups.push_back({qtTrId("图像"), imgs});
    }
}

void BrowseModel::setGroupMode(GroupMode mode) {
    if (mode == m_groupMode) return;
    m_groupMode = mode;
    if (m_state == State::Ready || m_state == State::Empty) {
        rebuildGroups();
        setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
        emit reset();
    }
}
void BrowseModel::setSort(SortMode mode, bool descending) {
    if (mode == m_sortMode && descending == m_descending) return;
    m_sortMode = mode; m_descending = descending;
    if (m_state == State::Ready || m_state == State::Empty) {
        rebuildGroups();
        setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
        emit reset();
    }
}
void BrowseModel::setSearch(const QString& text) {
    if (text == m_search) return;
    m_search = text;
    if (m_state == State::Ready || m_state == State::Empty) {
        rebuildGroups();
        setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
        emit reset();
    }
}

// ---- F21 片3 · 归档模式(设计 §4.2 双源状态机) ----

QString BrowseModel::archivePath() const {
    return m_session ? m_session->archivePath() : QString();
}
QString BrowseModel::archiveDisplayName() const {
    return m_session ? QFileInfo(m_session->archivePath()).fileName() : QString();
}
quint64 BrowseModel::archiveTotalBytes() const {
    quint64 t = 0;
    for (const auto& e : m_archiveEntries) t += e.bytes;
    return t;
}
quint64 BrowseModel::archiveFileBytes() const {
    return m_session ? m_session->archiveFileBytes() : 0;
}

QString BrowseModel::archiveErrorText(janus::core::ArchiveBrowseStatus st) {
    using S = janus::core::ArchiveBrowseStatus;
    switch (st) {
        case S::Encrypted:      return qtTrId("此压缩包已加密——密码支持在路上");
        case S::Corrupt:        return qtTrId("无法读取:文件损坏或格式不支持");
        case S::Empty:
        case S::NoImages:       return qtTrId("压缩包内没有可显示的图片");
        case S::BudgetExceeded: return qtTrId("压缩包过大,超出安全预算");
        case S::DiskFull:       return qtTrId("磁盘空间不足,无法读取压缩包");
        case S::NotAnArchive:
        case S::IoError:
        default:                return qtTrId("无法读取此压缩包");
    }
}

void BrowseModel::setFilteredEntries(
    const QString& label,
    const QVector<janus::core::IndexedFileRecord>& records) {
    bumpSourceEpoch();
    ++m_generation;   // invalidate any in-flight disk scan
    if (m_mode == SourceMode::Archive) exitArchiveToDisk();
    m_filteredMode = true;
    m_filterLabel = label;
    m_folders.clear();
    m_images.clear();
    m_images.reserve(records.size());
    for (const auto& rec : records) {
        Entry e;
        e.path = rec.absPath;
        e.name = rec.fileName;
        e.isFolder = false;
        e.ext = rec.ext.toUpper();
        e.kind = kindForExt(e.ext);
        e.bytes = rec.fileSize;
        if (rec.mtimeMs > 0) e.mtime = QDateTime::fromMSecsSinceEpoch(rec.mtimeMs);
        m_images.push_back(e);
    }
    rebuildGroups();
    setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
    emit reset();
}

void BrowseModel::clearFilteredEntries() {
    if (!m_filteredMode) return;
    m_filteredMode = false;
    m_filterLabel.clear();
    if (!m_dir.isEmpty()) setDirectory(m_dir);
    else {
        m_folders.clear();
        m_images.clear();
        m_groups.clear();
        setState(State::Empty, {});
        emit reset();
    }
}

void BrowseModel::enterArchive(const QString& archivePath) {
    bumpSourceEpoch();
    ++m_generation;                        // 作废在途磁盘扫描(旧回投双闸)
    m_filteredMode = false;
    m_filterLabel.clear();
    if (m_mode == SourceMode::Disk) {
        // 二审中2:Disk→Archive 才快照;Archive→Archive 换档保留原磁盘快照。
        // F27(二审 M5):kindFilter 随快照——requested 保留,归档期 effective
        // 恒 All(effectiveKindFilter),退出如实恢复。
        m_diskSnapshot = ViewSnapshot{m_sortMode, m_descending, m_groupMode,
                                      m_search, m_requestedFilter};
    }
    m_mode = SourceMode::Archive;
    m_archiveInner.clear();
    m_archiveEntries.clear();
    m_archiveTree = ArchiveTreeNode{};
    // 归档默认视图:Name 升序 · Name 分组 · 搜索清空(=自然序,与 viewer 一致)。
    m_sortMode = SortMode::Name;
    m_descending = false;
    m_groupMode = GroupMode::Name;
    m_search.clear();

    // 每次进入建新会话:旧会话析构即取消在飞+断连,回调隔离天然成立。
    QStringList exts;
    if (m_registry)
        for (const QString& e : m_registry->supportedExtensions())
            exts << e.toLower();
    m_session = std::make_unique<janus::core::ArchiveBrowseSession>(exts);
    connect(m_session.get(), &janus::core::ArchiveBrowseSession::progress,
            this, [this](int n) {
                if (m_mode == SourceMode::Archive) emit archiveLoadProgress(n);
            });
    connect(m_session.get(), &janus::core::ArchiveBrowseSession::finished,
            this, &BrowseModel::onArchiveFinished);

    m_folders.clear(); m_images.clear(); m_groups.clear();
    setState(State::Loading, {});
    emit reset();
    m_session->open(archivePath);
}

void BrowseModel::onArchiveFinished() {
    // 三元核验:mode+发信者身份(epoch 语义由「每次进入新建会话+断连」承载,
    // 此处再验 sender 防御 queued 残留)。
    if (m_mode != SourceMode::Archive || sender() != m_session.get()) return;
    const auto st = m_session->status();
    if (st != janus::core::ArchiveBrowseStatus::Ok) {
        m_archiveEntries.clear();
        m_archiveTree = ArchiveTreeNode{};
        m_folders.clear(); m_images.clear(); m_groups.clear();
        setState(State::Error, archiveErrorText(st));
        emit reset();
        return;
    }
    m_archiveEntries = m_session->entries();
    m_archiveTree = buildArchiveTree(m_archiveEntries);
    applyArchiveView();
}

void BrowseModel::exitArchiveToDisk() {
    m_session.reset();                     // 取消在飞+释放会话(目录随 worker 退)
    m_mode = SourceMode::Disk;
    m_archiveInner.clear();
    m_archiveEntries.clear();
    m_archiveTree = ArchiveTreeNode{};
    if (m_diskSnapshot) {                  // 二审中2:Archive→Disk 一律恢复
        m_sortMode   = m_diskSnapshot->sort;
        m_descending = m_diskSnapshot->descending;
        m_groupMode  = m_diskSnapshot->group;
        m_search     = m_diskSnapshot->search;
        m_requestedFilter = m_diskSnapshot->kindFilter;   // F27
        m_diskSnapshot.reset();
    }
}

void BrowseModel::leaveArchive() {
    if (m_mode != SourceMode::Archive) return;
    bumpSourceEpoch();
    exitArchiveToDisk();
    setDirectory(m_dir);                   // 回进归档前的磁盘目录重扫
}

void BrowseModel::setArchiveInnerDir(const QString& rel) {
    // Loading/Error 期 no-op(设计 §4.2:仅 Ready/Empty 生效)。
    if (m_mode != SourceMode::Archive) return;
    if (m_state != State::Ready && m_state != State::Empty) return;
    if (rel == m_archiveInner) return;
    m_archiveInner = rel;
    applyArchiveView();
}

// 由全包条目 + 当前虚拟目录重建 folders/images 集合,复用分组/排序/搜索管线。
void BrowseModel::applyArchiveView() {
    m_folders.clear();
    m_images.clear();

    // 定位当前虚拟目录节点(找不到=已失效,回根)。
    const ArchiveTreeNode* cur = &m_archiveTree;
    if (!m_archiveInner.isEmpty()) {
        const QStringList parts = m_archiveInner.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        for (const QString& part : parts) {
            const ArchiveTreeNode* next = nullptr;
            for (const ArchiveTreeNode& d : cur->dirs)
                if (d.name == part) { next = &d; break; }
            if (!next) { m_archiveInner.clear(); cur = &m_archiveTree; break; }
            cur = next;
        }
    }

    for (const ArchiveTreeNode& d : cur->dirs) {
        Entry e;
        e.path = d.relPath;                // 虚拟目录以 relPath 为身份(激活分流)
        e.name = d.name;
        e.isFolder = true;
        e.kind = Kind::ArchiveDir;
        e.childCount = d.imageCount + int(d.dirs.size());   // 直接条目数口径
        m_folders.push_back(e);
    }
    const QString prefix =
        m_archiveInner.isEmpty() ? QString() : m_archiveInner + QLatin1Char('/');
    for (const auto& a : m_archiveEntries) {
        // 直属图片:displayPath 去掉前缀后不再含 '/'。
        if (!a.displayPath.startsWith(prefix)) continue;
        const QString rest = a.displayPath.mid(prefix.size());
        if (rest.isEmpty() || rest.contains(QLatin1Char('/'))) continue;
        Entry e;
        e.path = a.tempFilePath;           // 真实临时文件:缩略图/详情直接可加载
        e.name = rest;                     // 显示原条目名(非带索引前缀的临时名)
        e.ext = a.suffix.toUpper();
        e.kind = kindForExt(e.ext);
        e.bytes = qint64(a.bytes);
        if (a.mtimeSecs > 0)
            e.mtime = QDateTime::fromSecsSinceEpoch(a.mtimeSecs);
        e.naturalId = a.id;
        m_images.push_back(e);
    }
    rebuildGroups();
    setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
    emit reset();
}

ArchiveTreeNode BrowseModel::buildArchiveTree(
    const QVector<janus::core::ArchiveBrowseEntry>& entries) {
    ArchiveTreeNode root;
    // 两遍:先按路径建目录骨架+计直属图片数,再全树子目录名序排序。
    for (const auto& e : entries) {
        const QStringList parts =
            e.displayPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        ArchiveTreeNode* cur = &root;
        for (int i = 0; i + 1 < parts.size(); ++i) {   // 末段=文件名,不建目录
            ArchiveTreeNode* next = nullptr;
            for (ArchiveTreeNode& d : cur->dirs)
                if (d.name == parts[i]) { next = &d; break; }
            if (!next) {
                ArchiveTreeNode fresh;
                fresh.name = parts[i];
                fresh.relPath = cur->relPath.isEmpty()
                    ? parts[i] : cur->relPath + QLatin1Char('/') + parts[i];
                cur->dirs.append(fresh);
                next = &cur->dirs.last();
            }
            cur = next;
        }
        if (!parts.isEmpty()) ++cur->imageCount;       // 末段落在其父目录
    }
    const QCollator coll = makeNaturalCollator();
    std::function<void(ArchiveTreeNode&)> sortDirs = [&](ArchiveTreeNode& n) {
        std::sort(n.dirs.begin(), n.dirs.end(),
                  [&coll](const ArchiveTreeNode& a, const ArchiveTreeNode& b) {
                      return coll.compare(a.name, b.name) < 0;
                  });
        for (ArchiveTreeNode& d : n.dirs) sortDirs(d);
    };
    sortDirs(root);
    return root;
}

}  // namespace janus::ui
