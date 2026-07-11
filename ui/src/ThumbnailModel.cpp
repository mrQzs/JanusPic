#include "ThumbnailModel.h"
#include "ThumbnailLoader.h"

#include <QFileInfo>
#include <QImage>

namespace janus::ui {

ThumbnailModel::ThumbnailModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QAbstractListModel(parent),
      m_loader(new ThumbnailLoader(registry, this)),
      m_cache(512) {
    connect(m_loader, &ThumbnailLoader::ready, this, &ThumbnailModel::onReady);
}

void ThumbnailModel::setEdge(int edge) {
    edge = qBound(8, edge, 512);
    if (m_edge == edge) return;
    m_edge = edge;
    m_cache.clear();
    m_requested.clear();   // 允许以新尺寸重新解码
    // 复核修正二轮:作废在飞旧边长任务(loader 代际守卫 T4.4 丢其回投,
    // in-flight 登记同步清空 → 重绘的新边长请求不再被去重挡下)。
    if (m_loader) m_loader->clearPending();
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {Qt::DecorationRole});
}

void ThumbnailModel::setPaths(const QStringList& paths) {
    if (paths == m_paths) return;
    beginResetModel();
    m_paths = paths;
    m_requested.clear();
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
        if (!m_requested.contains(path)) {
            m_requested.insert(path);
            m_loader->request(path, m_edge);
        }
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
    m_cache.insert(path, new QPixmap(QPixmap::fromImage(thumb)));
    const int row = int(m_paths.indexOf(path));
    if (row >= 0) {
        const QModelIndex idx = index(row);
        emit dataChanged(idx, idx, {Qt::DecorationRole});
    }
}

}  // namespace janus::ui
