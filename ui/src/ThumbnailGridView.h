#pragma once

#include "BrowseModel.h"
#include "ThumbnailPixmapCache.h"

#include <QAbstractScrollArea>
#include <QHash>
#include <QFont>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

namespace janus::ui {

class ThumbnailLoader;

// 虚拟化分组缩略图网格：从 BrowseModel 计算几何，仅绘制可视行，仅为可视单元请求缩略图。
class ThumbnailGridView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit ThumbnailGridView(QWidget* parent = nullptr);
    ~ThumbnailGridView() override;

    void setModel(BrowseModel* model);
    void setLoader(ThumbnailLoader* loader);
    void setCellSize(int px);            // 120..260（自动 clamp,设计滑杆上限）
    void clearPixmapCache();
    // The browser calls this when it invalidates the shared video queue. A
    // mere grid/details switch must retain failures while that queue still
    // suppresses permanently failed requests.
    void resetVideoFailures();

    int  contentHeight() const { return m_contentH; }
    int  columnsForTest() const { return m_cols; }
    int  cellSizeForTest() const { return m_cellSize; }
    int  cachedThumbnailCountForTest() const { return m_cache.size(); }
    qint64 cachedThumbnailBytesForTest() const { return m_cache.pixelBytes(); }
    qint64 thumbnailBudgetBytesForTest() const { return m_cache.budgetBytes(); }

    QString focusPath() const { return m_focusPath; }
    QStringList selectedPaths() const;

    QString entryPathAt(const QPoint& viewportPos) const;   // 命中测试；无命中返回 {}
    QString hoverPathForTest() const { return m_hoverPath; }   // 片3:hover 态回读
    void    selectByPath(const QString& path);              // 程序化选中 + 发 focusEntryChanged
    void    selectPaths(const QStringList& paths,
                        const QString& focusPath = QString());
    void    scrollToPath(const QString& path);              // S16:不在视口内时滚到居中(entryPathAt 的逆)
    void    activateFocused();                              // 发 activated(focusPath)

    // B1:收藏路径集(星角标数据源)。窗口层从 IFavoritesService 建集注入,
    // favorites.changed 时重注;插件缺席传空集 = 无星。
    void setStarredPaths(const QSet<QString>& paths);
    bool isStarredForTest(const QString& path) const { return m_starred.contains(path); }

    // F27 片3:视频失败占位查询(绘制态;随 sourceChanged 清)。
    bool isVideoFailedForTest(const QString& path) const {
        return m_videoFailed.contains(path);
    }

    // 片4:评分表(设计 .rating 左下 5 点)。窗口层从 CullStore 建表注入,
    // model reset 时重注;无评分条目不必入表。
    void setRatings(const QHash<QString, int>& ratings);
    // 单点增量(面板点星联动):避免大目录 O(N) 重建表(Codex 片4高级项)。
    void setRating(const QString& path, int rating);
    int ratingForTest(const QString& path) const { return m_ratings.value(path, 0); }

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);
    void selectionChanged(const QStringList& paths);
    void contextMenuRequested(const QPoint& globalPos, const QString& path);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;   // S-BROWSE 片3:hover 追踪
    void leaveEvent(QEvent* e) override;
    bool viewportEvent(QEvent* e) override;   // 复核中:移上滚动条=离开视口,清 hover
    void keyPressEvent(QKeyEvent* e) override;

private:
    struct GridPaintPalette;
    struct GridPaintContext;

    void paintGroupHeader(GridPaintContext& ctx, int group, int y) const;
    void paintCell(GridPaintContext& ctx, const BrowseModel::Entry& entry,
                   const QRect& thumbRect, const QRect& cellFull);
    void paintCellFrame(QPainter& p, const GridPaintPalette& pal,
                        const QRect& cellFull, bool selected,
                        bool hovered) const;
    void paintFolderThumbnail(QPainter& p, const GridPaintPalette& pal,
                              const QRect& thumbRect, int childCount) const;
    void paintMediaThumbnail(GridPaintContext& ctx,
                             const BrowseModel::Entry& entry,
                             const QRect& thumbRect, bool visibleImage);
    void paintCellOverlays(GridPaintContext& ctx,
                           const BrowseModel::Entry& entry,
                           const QRect& thumbRect, bool selected);
    void paintCellCaption(GridPaintContext& ctx,
                          const BrowseModel::Entry& entry,
                          int x, int thumbBottom) const;

    void relayout();
    void synchronizeVisibleDemand();
    void updateDeliveredCell(const QString& path);
    void rebuildFromModel();
    // 复核中:hover 单一入口——旧/新两格局部失效(非整视口重绘)。
    void setHoverPath(const QString& hp);
    // 复核中:滚动/重排/重建后指针未动也要重命中,hover 不随旧路径漂移。
    void updateHoverFromCursor();
    // 垂直行步进(单一来源):缩略图高 + 名称区高 + 间距。定义于 .cpp(依赖匿名命名空间常量)。
    int rowPitch() const;
    QStringList orderedEntryPaths() const;
    void applySelection(const QSet<QString>& paths, const QString& focus,
                        bool updateAnchor);
    void selectWithModifiers(const QString& path,
                             Qt::KeyboardModifiers modifiers);

    BrowseModel*     m_model = nullptr;
    QPointer<ThumbnailLoader> m_loader;
    int   m_cellSize = 168;
    int   m_cols = 1;
    int   m_contentH = 0;
    QString m_focusPath;
    QString m_anchorPath;
    QSet<QString> m_selectedPaths;
    QString m_hoverPath;   // S-BROWSE 片3:hover 单元(描边 accent-line)

    ThumbnailPixmapCache m_cache;
    QSet<QString> m_requested;
    QSet<QString> m_visibleImagePaths;
    QSet<QString> m_videoPaths;
    bool m_suspended = false;
    void recordCacheForDiagnostics();
    // 终轮复核中5:paint 每帧重建的可视单元矩形表——hover 局部失效
    // O(1) 查表,不再对模型做 O(N) 路径扫描。
    QHash<QString, QRect> m_visibleCellRect;
    // F27 片3:视频格绘制(播放圆/时长角/分辨率徽查模型旁表;占位=暗底
    // 视频剪影)。
    void drawVideoAdornments(QPainter& p, const QRect& thumbRect,
                             const QString& path);
    void drawVideoPlaceholder(QPainter& p, const QRect& thumbRect);
    QSet<QString> m_videoFailed;   // 失败占位集(绘制态,源切换清)

    QSet<QString> m_starred;      // B1:收藏路径集(星角标)
    QPixmap       m_starBadge;    // 按 cellSize 缓存的 favorite-on 渲染
    QFont         m_nameFont;     // B5-01 等宽名称 / 次行 / 徽标 / 组标题字体(构造时建好)
    QFont         m_metaFont;
    QFont         m_badgeFont;
    QFont         m_headerFont;
    QHash<QString, int> m_ratings;   // 片4:路径 → 评分(1..5;缺省无点)
};

}  // namespace janus::ui
