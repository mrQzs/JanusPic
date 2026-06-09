#pragma once

#include "janus/core/RecentFiles.h"

#include <QDialog>
#include <QList>
#include <QString>

class QTreeWidget;
class QTreeWidgetItem;

namespace janus::ui {

// P09 最近浏览历史：把 RecentFiles::entries() 按时间分组（今天/昨天/过去 7 天/
// 过去 30 天/更早）展示。双击或"打开"选中条目 -> accept() 并经 selectedPath() 取回；
// "清除历史"经 clearRequested() 通知宿主清空。
class RecentHistoryDialog : public QDialog {
    Q_OBJECT
public:
    explicit RecentHistoryDialog(const QList<janus::core::RecentEntry>& entries,
                                 QWidget* parent = nullptr);

    QString selectedPath() const { return m_selectedPath; }

signals:
    void clearRequested();

private:
    void buildTree(const QList<janus::core::RecentEntry>& entries);
    void chooseCurrent();                      // "打开"按钮：取当前选中项
    void chooseItem(QTreeWidgetItem* item);    // 选用某条目（仅文件项有路径）-> accept()

    QTreeWidget* m_tree = nullptr;
    QString      m_selectedPath;
};

}  // namespace janus::ui
