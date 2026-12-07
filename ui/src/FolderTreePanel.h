#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

class QListWidget;
class QLabel;
class QProgressBar;
class QTreeView;
class QStyledItemDelegate;
class QFileSystemModel;

namespace janus::ui {

// 左侧文件夹面板：快速访问(QStandardPaths) + 收藏夹分区 + 文件系统目录树。
// 选中快速访问项/收藏目录/树节点 → navigate(目录)。
class FolderTreePanel : public QWidget {
    Q_OBJECT
public:
    explicit FolderTreePanel(QWidget* parent = nullptr);

    void setCurrentDir(const QString& dir);   // 同步树高亮（不发 navigate）

    // 片8:收藏夹分区(设计树内收藏入口)。服务无命名集合概念,以
    // 收藏图片的去重父目录呈现;空集整区隐藏。窗口层随 favorites 变化重注。
    void setFavoriteDirs(const QStringList& dirs);
    int favoriteDirCountForTest() const;

signals:
    void navigate(const QString& dir);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QListWidget*      m_quick = nullptr;
    QLabel*           m_favTitle = nullptr;   // 片8:「收藏夹」分区标题
    QListWidget*      m_favDirs  = nullptr;   // 片8:收藏父目录列表
    QTreeView*        m_tree  = nullptr;
    QLabel*           m_disk  = nullptr;   // 磁盘用量条(X% 已用 · 剩余 Y GB)
    QProgressBar*     m_diskBar = nullptr;
    QFileSystemModel* m_model = nullptr;
};

}  // namespace janus::ui
