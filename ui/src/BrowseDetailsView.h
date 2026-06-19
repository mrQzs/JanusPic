#pragma once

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

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);

private:
    BrowseModel* m_model = nullptr;
    QTreeView*   m_tree  = nullptr;
    QString      m_lastFocusPath;
};

}  // namespace janus::ui
