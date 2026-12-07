#pragma once

#include <QHash>
#include <QIcon>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

class QResizeEvent;
class QHideEvent;
class QShowEvent;
class QStandardItem;
class QTimer;
class QTreeView;

namespace janus::ui {

class BrowseModel;
class ThumbnailLoader;

// 详情/列表视图：分组为顶层节点，条目为子行(缩略|名称|类型|修改日期|
// 大小|尺寸,S-BROWSE 片4 对齐设计 .det-row)。缩略用**独立** loader
// (与网格共享实例会互清 pending:两视图 rebuild 都 clearPending)。
// 缩略请求只覆盖可视区+一屏预取(隐藏态不解码),排序/搜索重建走图标
// 缓存不重解码,ready 回填走路径索引 O(1)(片3+4 复核高级项)。
class BrowseDetailsView : public QWidget {
    Q_OBJECT
public:
    explicit BrowseDetailsView(QWidget* parent = nullptr);
    void setModel(BrowseModel* model);
    // 片4:注入独立缩略 loader(需 registry,由宿主/测试供给;本视图
    // reparent 接管生命周期)。与网格共享实例会互清 pending,勿共用。
    void setThumbnailLoader(ThumbnailLoader* loader);

    // 片4:收藏路径集(设计 .det-name .star 名称旁星)。窗口层与网格同源注入。
    void setStarredPaths(const QSet<QString>& paths);
    QStringList selectedPaths() const;
    void selectPaths(const QStringList& paths,
                     const QString& focusPath = QString());
    void scrollToPath(const QString& path);   // S16:滚到该行(居中)

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);
    void selectionChanged(const QStringList& paths);
    void contextMenuRequested(const QPoint& globalPos, const QString& path);

protected:
    void showEvent(QShowEvent* e) override;      // 显示时才补发缩略请求
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;  // 视口变大:补可视区请求
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuild();
    void installThumbnailIcon(QStandardItem* item, const QIcon& icon);
    void scheduleThumbRequests();       // 0ms 合并突发(reset/滚动)
    void requestVisibleThumbnails();    // 仅可视区+一屏预取发请求
    void releaseThumbnails();
    int  thumbRequestPx() const;        // iconSize×DPR×2 过采样,上限 256

    BrowseModel*  m_model = nullptr;
    QTreeView*    m_tree  = nullptr;
    ThumbnailLoader* m_loader = nullptr;   // 片4:独立缩略解码器
    QTimer*       m_thumbTimer = nullptr;
    QString       m_lastFocusPath;
    QSet<QString> m_starred;   // 片4:名称旁星数据源

    // 复核高:ready 回填 O(N²)→O(1) 的路径→缩略项索引(项归模型所有,
    // 每次 rebuild 全量重建,与模型行严格同生命期)。
    QHash<QString, QStandardItem*> m_thumbByPath;
    // 复核高:排序/分组/搜索重建不再全目录重解码——图标缓存
    // (键=路径+mtime,文件改动自然失效;FIFO 容量上限防无界增长)。
    QHash<QString, QIcon> m_iconCache;
    QStringList           m_iconCacheOrder;
    // 非拥有索引：仅记录实际安装缩略图的条目，释放时避免扫描全量模型。
    // item 由当前 QStandardItemModel 所有；rebuild/释放前必须清空。
    QSet<QStandardItem*> m_realizedThumbItems;
    QSet<QString> m_requested;   // 本目录已发请求(滚动重扫不重复发)
    QSet<QString> m_retried;     // 复核中:瞬时失败单次重试登记
};

}  // namespace janus::ui
