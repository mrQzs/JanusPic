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

// 片9 缓存用量条:缓存像素图近似内存(宽×高×位深/8)。QCache 计数上限
// 有限,keys 拷贝遍历开销可忽略;主线程只读。
qint64 ThumbnailModel::approxMemoryBytes() const {
    qint64 total = 0;
    const QList<QString> keys = m_cache.keys();
    for (const QString& k : keys)
        if (const QPixmap* p = m_cache.object(k))
            total += qint64(p->width()) * p->height() * qMax(1, p->depth()) / 8;
    return total;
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
