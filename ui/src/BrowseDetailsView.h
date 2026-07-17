#pragma once

#include <QSet>
#include <QString>
#include <QWidget>

class QTreeView;

namespace janus::ui {

class BrowseModel;
class ThumbnailLoader;

// 详情/列表视图：分组为顶层节点，条目为子行(缩略|名称|类型|修改日期|
// 大小|尺寸,S-BROWSE 片4 对齐设计 .det-row)。缩略用**独立** loader
// (与网格共享实例会互清 pending:两视图 rebuild 都 clearPending)。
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

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);

private:
    void rebuild();

    BrowseModel*  m_model = nullptr;
    QTreeView*    m_tree  = nullptr;
    ThumbnailLoader* m_loader = nullptr;   // 片4:独立缩略解码器
    QString       m_lastFocusPath;
    QSet<QString> m_starred;   // 片4:名称旁星数据源
};

}  // namespace janus::ui
