#pragma once

#include <QSet>
#include <QString>
#include <QWidget>

class QTreeView;

namespace janus::ui {

class BrowseModel;

// 详情/列表视图：分组为顶层节点，条目为子行（名称/类型/修改日期/大小/尺寸）。
class BrowseDetailsView : public QWidget {
    Q_OBJECT
public:
    explicit BrowseDetailsView(QWidget* parent = nullptr);
    void setModel(BrowseModel* model);

    // 片4:收藏路径集(设计 .det-name .star 名称旁星)。窗口层与网格同源注入。
    void setStarredPaths(const QSet<QString>& paths);

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);

private:
    void rebuild();

    BrowseModel*  m_model = nullptr;
    QTreeView*    m_tree  = nullptr;
    QString       m_lastFocusPath;
    QSet<QString> m_starred;   // 片4:名称旁星数据源
};

}  // namespace janus::ui
