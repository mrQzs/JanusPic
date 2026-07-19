#include "ThumbnailModel.h"
#include "ThumbnailLoader.h"

#include <QFileInfo>
#include <QImage>
#include <QTimer>

namespace janus::ui {

ThumbnailModel::ThumbnailModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QAbstractListModel(parent),
      m_loader(new ThumbnailLoader(registry, this)),
      m_cache(512) {
    connect(m_loader, &ThumbnailLoader::ready, this, &ThumbnailModel::onReady);
    connect(m_loader, &ThumbnailLoader::failed, this, &ThumbnailModel::onFailed);
}

void ThumbnailModel::setEdge(int edge) {
    edge = qBound(8, edge, 512);
    if (m_edge == edge) return;
    m_edge = edge;
    m_cache.clear();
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
    m_requested.clear();
    ++m_retryEpoch;   // 作废已排定的失败重试(驻留期不得后台回填)
    if (m_loader) m_loader->clearPending();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {Qt::DecorationRole});
}

void ThumbnailModel::setPaths(const QStringList& paths) {
    if (paths == m_paths) return;
    beginResetModel();
    m_paths = paths;
    m_requested.clear();
    m_failCount.clear();   // 新目录:失败预算重置
    ++m_retryEpoch;
    if (m_loader) m_loader->clearPending();
    endResetModel();
}

QString ThumbnailModel::pathAt(int row) const {
    return (row >= 0 && row < m_paths.size()) ? m_paths.at(row) : QString();
}

// 片9 缓存用量条:近似内存 = 条目数 × 解码边长² × 4B(ARGB32 上界口径)。
// 复核修正(中):不得逐条 object() 取值——QCache 命中即回链 MRU,设置窗
// 1s 轮询会按哈希序改写真实近期序,导致后续淘汰误逐可见缩略图。
qint64 ThumbnailModel::approxMemoryBytes() const {
    return qint64(m_cache.count()) * m_edge * m_edge * 4;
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
        if (QPixmap* pm = m_cache.object(path)) return *pm;
        requestThumb(path);
        return {};   // 占位（空白格）
    case Qt::ToolTipRole:
        return QFileInfo(path).fileName();
    default:
        return {};
    }
}

void ThumbnailModel::onReady(const QString& path, const QImage& thumb) {
    // 陈旧边长的回投已由 setEdge → clearPending 的代际守卫在 loader 侧
    // 丢弃(复核修正三轮:此前按交付尺寸推断代际,会误杀极端宽高比图——
    // 10000×50 在 edge=96 下合法产物就不是 96 见方)。
    m_requested.remove(path);                  // 交付后移除；将来若被 LRU 淘汰可重新请求
    if (thumb.isNull()) return;
    m_failCount.remove(path);                  // 成功一次:清零失败预算(将来重解重新计)
    m_cache.insert(path, new QPixmap(QPixmap::fromImage(thumb)));
    const int row = int(m_paths.indexOf(path));
    if (row >= 0) {
        const QModelIndex idx = index(row);
        emit dataChanged(idx, idx, {Qt::DecorationRole});
    }
}

void ThumbnailModel::requestThumb(const QString& path) const {
    // 已缓存/已在飞/已达失败上限都不再发起(止损)。
    if (m_cache.contains(path) || m_requested.contains(path)
        || m_failCount.value(path) >= kMaxThumbRetries)
        return;
    m_requested.insert(path);
    m_loader->request(path, m_edge);
}

void ThumbnailModel::onFailed(const QString& path) {
    // 解码瞬时失败(文件被锁/网络抖动/OOM 等):清在飞登记并累计失败次数,
    // 达 kMaxThumbRetries 即止损(旧行为是首次失败即永久空白、本会话不再解)。
    if (!m_requested.remove(path)) return;   // 非当前在飞的(陈旧)失败:忽略
    if (++m_failCount[path] >= kMaxThumbRetries) return;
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
