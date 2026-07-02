#pragma once

#include <QString>
#include <QWidget>

class QListWidget;
class QLabel;
class QProgressBar;
class QTreeView;
class QFileSystemModel;

namespace janus::ui {

// 左侧文件夹面板：快速访问(QStandardPaths) + 文件系统目录树(QFileSystemModel)。
// 选中快速访问项或树节点 → navigate(目录)。
class FolderTreePanel : public QWidget {
    Q_OBJECT
public:
    explicit FolderTreePanel(QWidget* parent = nullptr);

    void setCurrentDir(const QString& dir);   // 同步树高亮（不发 navigate）

signals:
    void navigate(const QString& dir);

private:
    QListWidget*      m_quick = nullptr;
    QTreeView*        m_tree  = nullptr;
    QLabel*           m_disk  = nullptr;   // 磁盘用量条(X% 已用 · 剩余 Y GB)
    QProgressBar*     m_diskBar = nullptr;
    QFileSystemModel* m_model = nullptr;
};

}  // namespace janus::ui
