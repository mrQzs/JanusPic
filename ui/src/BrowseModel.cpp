#include "BrowseModel.h"

#include "janus/core/IImageSource.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QImageReader>
#include <QSet>
#include <QtConcurrent>
#include <algorithm>

namespace janus::ui {

namespace {
const BrowseModel::Entry kEmptyEntry{};

BrowseModel::Kind kindForExt(const QString& extUpper) {
    static const QStringList raw = {"ARW","CR2","CR3","NEF","DNG","RAF","ORF","RW2","PEF","SRW"};
    if (extUpper == "GIF") return BrowseModel::Kind::Gif;
    if (raw.contains(extUpper)) return BrowseModel::Kind::Raw;
    return BrowseModel::Kind::Image;
}

bool passesSearch(const BrowseModel::Entry& e, const QString& q) {
    return q.isEmpty() || e.name.contains(q, Qt::CaseInsensitive);
}

QString dateBucket(const QDateTime& mtime, const QDateTime& now) {
    const QDate t = now.date();
    const QDate d = mtime.date();
    if (d == t) return QStringLiteral("今天");
    if (d == t.addDays(-1)) return QStringLiteral("昨天");
    if (d > t.addDays(-7)) return QStringLiteral("本周");
    return QStringLiteral("更早");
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
    m_dir = dir;
    const quint64 gen = ++m_generation;   // 作废上一次扫描
    setState(State::Loading, {});
    m_folders.clear(); m_images.clear(); m_groups.clear();
    emit reset();
    // 扩展名快照在 GUI 线程取:worker 若持 registry 裸指针,退出期(浏览器
    // 先毁 → CoreContext 毁 → 全局线程池才排空排队任务)会解引用悬空指针。
    // 快照后 lambda 全按值捕获,任务与宿主对象生命周期彻底解耦。
    QSet<QString> imgExt;
    if (m_registry)
        for (const QString& e : m_registry->supportedExtensions())
            imgExt.insert(e.toUpper());
    m_watcher->setFuture(QtConcurrent::run(
        [imgExt, dir, gen] { return scan(imgExt, dir, gen); }));
}

BrowseModel::ScanResult BrowseModel::scan(const QSet<QString>& imgExt,
                                          const QString& dir, quint64 generation) {
    ScanResult r; r.dir = dir; r.generation = generation;
    QDir d(dir);
    if (!d.exists()) { r.ok = false; r.error = QStringLiteral("目录不存在或无法访问"); return r; }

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
    const ScanResult r = m_watcher->result();
    if (r.generation != m_generation) return;   // 过期结果丢弃（F8）
    if (!r.ok) { setState(State::Error, r.error); m_folders.clear(); m_images.clear(); m_groups.clear(); emit reset(); return; }
    m_folders = r.folders;
    m_images  = r.images;
    rebuildGroups();
    setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
    emit reset();
}

int    BrowseModel::totalImages()  const { return m_images.size(); }
int    BrowseModel::totalFolders() const { return m_folders.size(); }
qint64 BrowseModel::totalBytes()   const {
    qint64 t = 0; for (const Entry& e : m_images) t += e.bytes; return t;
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
    QCollator coll;
    coll.setNumericMode(true);
    coll.setCaseSensitivity(Qt::CaseInsensitive);
    auto byName = [&coll](const Entry& a, const Entry& b) {
        return coll.compare(a.name, b.name) < 0;
    };

    // 文件夹组：恒按名称升序（与图片排序方向无关）+ 搜索过滤。
    QVector<Entry> folders;
    for (const Entry& e : m_folders) if (passesSearch(e, m_search)) folders.push_back(e);
    std::sort(folders.begin(), folders.end(), byName);
    if (!folders.isEmpty()) m_groups.push_back({QStringLiteral("文件夹"), folders});

    // 图片：搜索过滤后按 SortMode 排序。方向用「方向感知比较器」处理，
    // 保证升/降序在相等键上的并列次序一致稳定（不用 reverse）。
    QVector<Entry> imgs;
    for (const Entry& e : m_images) if (passesSearch(e, m_search)) imgs.push_back(e);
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
        const QStringList order = {QStringLiteral("今天"), QStringLiteral("昨天"),
                                   QStringLiteral("本周"), QStringLiteral("更早")};
        QHash<QString, QVector<Entry>> buckets;
        for (const Entry& e : imgs) buckets[dateBucket(e.mtime, now)].push_back(e);
        for (const QString& b : order) {
            auto it = buckets.find(b);
            if (it != buckets.end()) m_groups.push_back({b, it.value()});
        }
    } else {
        if (!imgs.isEmpty()) m_groups.push_back({QStringLiteral("图像"), imgs});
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

}  // namespace janus::ui
