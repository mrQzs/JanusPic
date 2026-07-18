#pragma once

// F21 浏览器片2:归档虚拟目录树中立 DTO(设计 §4.2/一审中7)——控件
// (ArchiveTreePanel,本片)与数据引擎(BrowseModel::buildArchiveTree,片3)
// 共用,无 Widget/Model 依赖;归本片所有,片3 依赖仅此头。

#include <QString>
#include <QVector>

namespace janus::ui {

struct ArchiveTreeNode {
    QString name;                       // 目录显示名(根节点为空,由面板显示压缩包名)
    QString relPath;                    // 压缩包内相对路径(""=根;分隔符恒 '/')
    QVector<ArchiveTreeNode> dirs;      // 子目录(名序)
    int imageCount = 0;                 // 直属图片数(不含子目录)
};

}  // namespace janus::ui
