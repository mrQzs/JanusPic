#include "ThumbnailModel.h"
#include "ThumbnailLoader.h"
#include "UiPerf.h"
#include "janus/base/PathSemantics.h"

#include <QFileInfo>
#include <QDateTime>
#include <QDir>
#include <QImage>
#include <QTimer>

namespace janus::ui {
namespace {
QString singleDirectoryIdentity(const QStringList& paths) {
    QString directory;
    for (const auto& path : paths) {
        if (path.isEmpty()) return {};
        // Lexical parent normalization only: do not stat every directory entry.
        QString parent = QDir::cleanPath(QFileInfo(path).absolutePath());
        if (!janus::base::PathSemantics::isCaseSensitiveAt(parent)) {
            parent = parent.toCaseFolded();
        }
        if (directory.isEmpty()) directory = parent;
        else if (directory != parent) return {};
    }
    return directory;
}

ThumbnailPixmapCache::SourceVersion sourceVersion(const QString& path) {
    const QFileInfo file(path);
    const bool exists = file.exists();
    return {exists ? file.size() : -1,
            exists ? file.lastModified().toMSecsSinceEpoch() : -1, exists};
}
} // namespace

ThumbnailModel::ThumbnailModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QAbstractListModel(parent),
      m_loader(new ThumbnailLoader(registry, this)),
      m_cache(ThumbnailPixmapCache::kDefaultBudgetBytes, 512) {
    connect(m_loader, &ThumbnailLoader::ready, this, &ThumbnailModel::onReady);
    connect(m_loader, &ThumbnailLoader::failed, this, &ThumbnailModel::onFailed);
    connect(m_loader, &ThumbnailLoader::drained, this, &ThumbnailModel::drained);
    recordCacheForDiagnostics();
}

ThumbnailModel::~ThumbnailModel() {
    shutdown();
}

void ThumbnailModel::recordCacheForDiagnostics() {
    perf::counter(this, "perfCachePixelBytes", "ui.filmstrip.cache_pixel_bytes_estimate", m_cache.pixelBytes());
    perf::counter(this, "perfCacheCount", "ui.filmstrip.cache_count", m_cache.size());
    perf::counter(this, "perfCacheBudgetBytes", "ui.filmstrip.cache_budget_bytes", m_cache.budgetBytes());
}

bool ThumbnailModel::busy() const {
    return m_loader && m_loader->busy();
}

void ThumbnailModel::setDispatchGate(std::function<bool()> canDispatch) {
    if (m_loader) m_loader->setDispatchGate(std::move(canDispatch));
}

void ThumbnailModel::deferDispatch(int settleMs) {
    if (m_loader) m_loader->deferDispatch(settleMs);
}

void ThumbnailModel::retainPathWindow(int centerRow, int radiusRows) {
    if (!m_loader || m_paths.isEmpty() || centerRow < 0 || radiusRows < 0) return;
    const int lo = qMax(0, centerRow - radiusRows);
    const int hi = qMin(int(m_paths.size()) - 1, centerRow + radiusRows);
    QSet<QString> wanted;
    wanted.reserve(hi - lo + 1);
    for (int i = lo; i <= hi; ++i) wanted.insert(m_paths.at(i));
    for (auto it = m_requested.begin(); it != m_requested.end();) {
        if (wanted.contains(it.key())) ++it;
        else it = m_requested.erase(it);
    }
    m_loader->retainRequests(wanted);
}

void ThumbnailModel::shutdown() {
    if (m_shutdown) return;
    m_shutdown = true;
    m_cache.clear();
    m_requested.clear();
    ++m_retryEpoch;
    recordCacheForDiagnostics();
    if (m_loader) m_loader->shutdown();
}

void ThumbnailModel::setEdge(int edge) {
    edge = qBound(8, edge, 512);
    if (m_edge == edge) return;
    m_edge = edge;
    m_cache.clear();
    recordCacheForDiagnostics();
    m_requested.clear();   // 允许以新尺寸重新解码
    ++m_retryEpoch;
    m_failCount.clear();   // 新边长:失败预算重置(旧边长失败的图可能新边长可解)
    // 复核修正二轮:作废在飞旧边长任务(loader 代际守卫 T4.4 丢其回投,
    // in-flight 登记同步清空 → 重绘的新边长请求不再被去重挡下)。
    if (m_loader) m_loader->clearPending();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {Qt::DecorationRole});
}

// F14 片6:驻留收敛——像素缓存可再生,清之;条目/失败计数保留(呼出后
// 可见项经 data() 懒加载回填)。clearPending 作废在飞任务(loader 代际守卫
// 丢回投),m_requested 同步清空使回填请求不被去重挡下(setEdge 同教训)。
void ThumbnailModel::clearPixmapCache() {
    m_cache.clear();
    recordCacheForDiagnostics();
    m_requested.clear();
    ++m_retryEpoch;   // 作废已排定的失败重试(驻留期不得后台回填)
    if (m_loader) m_loader->clearPending();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {Qt::DecorationRole});
}

void ThumbnailModel::setPaths(const QStringList& paths) {
    // Even an unchanged list may be a directory refresh after a file rewrite.
    // Revalidate only consumed cache entries, once per list generation.
    ++m_cacheValidationGeneration;
    if (paths == m_paths) return;
    const QString directory = singleDirectoryIdentity(paths);
    const bool retainPixels = !directory.isEmpty() && directory == m_directoryIdentity;
    beginResetModel();
    m_paths = paths;
    m_directoryIdentity = directory;
    // Navigator temporarily publishes a singleton seed before the full list.
    // Keep the same directory's bounded pixels through that transition; still
    // cancel every old request below. Empty/mixed/new directories release them.
    if (!retainPixels) m_cache.clear();
    recordCacheForDiagnostics();
    m_requested.clear();
    m_failCount.clear();   // 新目录:失败预算重置
    ++m_retryEpoch;
    if (m_loader) m_loader->clearPending();
    endResetModel();
}

const QPixmap* ThumbnailModel::cachedPixmap(const QString& path) const {
    const auto validation = m_cache.validation(path);
    if (!validation) return nullptr;
    if (validation->generation != m_cacheValidationGeneration) {
        if (!(validation->source == sourceVersion(path))) {
            m_cache.remove(path);
            const_cast<ThumbnailModel*>(this)->recordCacheForDiagnostics();
            return nullptr;
        }
        m_cache.markValidated(path, m_cacheValidationGeneration);
    }
    return m_cache.find(path);
}

QString ThumbnailModel::pathAt(int row) const {
    return (row >= 0 && row < m_paths.size()) ? m_paths.at(row) : QString();
}

// O(1) physical pixel estimate; inventory must not promote LRU entries.
qint64 ThumbnailModel::approxMemoryBytes() const {
    return m_cache.pixelBytes();
}

int ThumbnailModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : int(m_paths.size());
}

QVariant ThumbnailModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_paths.size())
        return {};
    const QString& path = m_paths.at(index.row());

    switch (role) {
    case Qt::DisplayRole:
        return QFileInfo(path).fileName();
    case Qt::DecorationRole:
        if (const QPixmap* pm = cachedPixmap(path)) return *pm;
        requestThumb(path);
        return {};   // 占位（空白格）
    case Qt::ToolTipRole:
        return QFileInfo(path).fileName();
    case FailedRole:
        return m_failCount.value(path) >= kMaxThumbRetries;
    default:
        return {};
    }
}

void ThumbnailModel::onReady(const QString& path, const QImage& thumb) {
    // 陈旧边长的回投已由 setEdge → clearPending 的代际守卫在 loader 侧
    // 丢弃(复核修正三轮:此前按交付尺寸推断代际,会误杀极端宽高比图——
    // 10000×50 在 edge=96 下合法产物就不是 96 见方)。
    const auto requested = m_requested.constFind(path);
    if (m_shutdown || requested == m_requested.cend()) return;
    const auto version = requested.value();
    m_requested.remove(path);
    if (!(version == sourceVersion(path))) {
        // A changed file must not install pixels decoded from its old version.
        // A visible view will request the new version after this notification.
        const int row = int(m_paths.indexOf(path));
        if (row >= 0) emit dataChanged(index(row), index(row), {Qt::DecorationRole});
        return;
    }
    if (thumb.isNull()) return;
    m_failCount.remove(path);                  // 成功一次:清零失败预算(将来重解重新计)
    m_cache.insert(path, QPixmap::fromImage(thumb),
                   ThumbnailPixmapCache::Validation{version, m_cacheValidationGeneration});
    recordCacheForDiagnostics();
    const int row = int(m_paths.indexOf(path));
    if (row >= 0) {
        const QModelIndex idx = index(row);
        emit dataChanged(idx, idx, {Qt::DecorationRole});
    }
}

void ThumbnailModel::requestThumb(const QString& path) const {
    // 已缓存/已在飞/已达失败上限都不再发起(止损)。
    if (m_shutdown || m_cache.contains(path) || m_requested.contains(path)
        || m_failCount.value(path) >= kMaxThumbRetries)
        return;
    m_requested.insert(path, sourceVersion(path));
    m_loader->request(path, m_edge);
}

void ThumbnailModel::onFailed(const QString& path) {
    // 解码瞬时失败(文件被锁/网络抖动/OOM 等):清在飞登记并累计失败次数,
    // 达 kMaxThumbRetries 即止损(旧行为是首次失败即永久空白、本会话不再解)。
    if (!m_requested.remove(path)) return;   // 非当前在飞的(陈旧)失败:忽略
    if (++m_failCount[path] >= kMaxThumbRetries) {
        if (const int row = int(m_paths.indexOf(path)); row >= 0)
            emit dataChanged(index(row), index(row), {FailedRole});   // 格子改画「无法解码」
        return;
    }
    // 定时有限重试:延迟再请求(不紧循环,给瞬时故障恢复窗口);由定时器驱动
    // 而非视图重绘,故空闲视图上失败的格子也会自愈。context=this 保证模型
    // 销毁后自动取消,回调不悬空。
    // 片6 复核修正(低):捕获排定时代际——clearPixmapCache/换目录/换边长
    // 后代际递增,旧回调到期即弃。否则驻留清缓存后 600ms 重试会在隐藏期
    // 解码并重新灌缓存,违反驻留收敛(设计 T7)。
    const quint64 epoch = m_retryEpoch;
    QTimer::singleShot(kRetryDelayMs, this, [this, path, epoch]() {
        if (epoch != m_retryEpoch) return;   // 已清缓存/换代:重试作废
        if (m_paths.contains(path))          // 仍在当前列表才重试
            requestThumb(path);
    });
}

}  // namespace janus::ui
