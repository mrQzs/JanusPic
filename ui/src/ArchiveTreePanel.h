#pragma once

// F21 浏览器片2:归档虚拟目录树面板(设计 §3.3/左栏「虚拟目录」)。
// FolderTreePanel 是 QFileSystemModel 磁盘树,虚拟层级塞不进——归档模式左栏
// 以 QStackedWidget 切到本面板(片4)。QTreeWidget 静态填充(条目 ≤2 万,
// 目录数远小);两列:名(图标+文本)/ 直属图片数徽标(faint 右对齐)。

#include "ArchiveTreeNode.h"

#include <QString>
#include <QWidget>

class QTreeWidget;
class QTreeWidgetItem;

namespace janus::ui {

class ArchiveTreePanel : public QWidget {
    Q_OBJECT
public:
    explicit ArchiveTreePanel(QWidget* parent = nullptr);

    // 重建整树:根项=压缩包名(archive 图标,relPath="");子项递归虚拟目录。
    void setTree(const ArchiveTreeNode& root, const QString& archiveName);
    void setCurrentDir(const QString& rel);   // 同步高亮(不发 navigate)
    void clear();

    int itemCountForTest() const;

signals:
    void navigate(const QString& rel);        // 点击目录("" = 归档根)

protected:
    void changeEvent(QEvent* e) override;     // FontChange/Palette 重打图标
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuildIcons();
    QTreeWidgetItem* itemForRel(const QString& rel) const;

    QTreeWidget* m_tree = nullptr;
};

}  // namespace janus::ui
