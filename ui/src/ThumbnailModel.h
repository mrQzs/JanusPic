#pragma once

#include <QAbstractListModel>
#include <QCache>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class ThumbnailLoader;

// 缩略图列表模型：懒加载（data 触发 ThumbnailLoader），QCache LRU 限内存。
class ThumbnailModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit ThumbnailModel(janus::core::IImageSourceRegistry* registry,
                            QObject* parent = nullptr);

    void    setPaths(const QStringList& paths);   // 仅当与现列表不同才 reset
    void    setEdge(int edge);   // 更新解码边长并清旧缓存；范围 [8, 512]
    QString pathAt(int row) const;
    qint64  approxMemoryBytes() const;   // 片9:缓存像素图近似内存(用量条)

    int      rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;

private slots:
    void onReady(const QString& path, const QImage& thumb);

private:
    QStringList                       m_paths;
    ThumbnailLoader*                  m_loader = nullptr;
    mutable QCache<QString, QPixmap>  m_cache;       // LRU，计数上限
    mutable QSet<QString>             m_requested;    // 在飞（已请求未交付）
    int                               m_edge = 96;
};

}  // namespace janus::ui
