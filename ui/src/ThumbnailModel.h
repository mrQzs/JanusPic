#pragma once

#include "ThumbnailPixmapCache.h"

#include <QAbstractListModel>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class ThumbnailLoader;

// 缩略图列表模型：懒加载，共用按像素成本计算的 LRU，并保留 512 项上限。
class ThumbnailModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit ThumbnailModel(janus::core::IImageSourceRegistry* registry,
                            QObject* parent = nullptr);
    ~ThumbnailModel() override;

    // 单个路径在当前列表/边长下的最大解码尝试次数。瞬时失败(文件被锁/网络
    // 抖动/OOM)靠定时有限重试自愈;达上限止损,防持续失败项反复占用解码
    // 线程。成功一次即清零预算;换目录/换边长重置。
    static constexpr int kMaxThumbRetries = 3;
    // B3-09:这一格已试满次数仍解不出(缩略条画「无法解码」);变成 true 时发 dataChanged。
    static constexpr int FailedRole = Qt::UserRole + 20;
    // 失败后自动重试的延迟(ms):不紧循环,并给瞬时故障恢复窗口;由定时器
    // 驱动,不依赖视图滚动(空闲视图上失败的格子同样会自愈)。
    static constexpr int kRetryDelayMs = 600;

    void    setPaths(const QStringList& paths);   // 仅当与现列表不同才 reset
    void    setEdge(int edge);   // 更新解码边长并清旧缓存；范围 [8, 512]
    void    setDispatchGate(std::function<bool()> canDispatch);
    void    deferDispatch(int settleMs);
    void    retainPathWindow(int centerRow, int radiusRows);
    QString pathAt(int row) const;
    qint64  approxMemoryBytes() const;   // 片9:缓存像素图近似内存(用量条)
    // F14 片6:驻留收敛——清像素缓存(可再生;条目列表/失败计数保留,
    // 呼出后可见项经既有懒加载回填)。在飞加载结果经代际守卫丢弃。
    void    clearPixmapCache();
    // Final close: invalidate delivery immediately; observe drained() instead
    // of blocking the GUI on running codecs. This instance cannot be restarted.
    void    shutdown();
    bool    busy() const;
    int     cachedThumbnailCountForTest() const { return m_cache.size(); }

    int      rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;

signals:
    void drained();

private slots:
    void onReady(const QString& path, const QImage& thumb);
    void onFailed(const QString& path);   // 清在飞登记 + 计数 + 定时有限重试

private:
    // 若未缓存/未在飞/未达失败上限则发起一次解码请求(data 与定时重试共用)。
    void requestThumb(const QString& path) const;
    const QPixmap* cachedPixmap(const QString& path) const;
    void recordCacheForDiagnostics();

    QStringList                       m_paths;
    QString                           m_directoryIdentity;
    quint64                           m_cacheValidationGeneration = 0;
    ThumbnailLoader*                  m_loader = nullptr;
    quint64 m_retryEpoch = 0;   // 失败重试代际:清缓存/换目录/换边长即换代,
                                // 已排定的 600ms 重试到期自弃(片6 复核修正)
    mutable ThumbnailPixmapCache     m_cache;
    mutable QHash<QString, ThumbnailPixmapCache::SourceVersion> m_requested;
    mutable QHash<QString, int>       m_failCount;    // 路径→已失败次数(达上限止损)
    int                               m_edge = 96;
    bool                              m_shutdown = false;
};

}  // namespace janus::ui
