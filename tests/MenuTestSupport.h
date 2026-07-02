#pragma once

// 插件 UI 测试公共支撑:在「插件」菜单树中按文本片段查找命令 action。
// 插件命令按功能分类收纳进子菜单(调整增强/修饰叠加/变换尺寸/工具,见
// MainWindow::groupedPluginAnchor),查找需递归子菜单而非仅扫顶层。

#include <QAction>
#include <QMenu>
#include <QString>
#include <QWidget>

namespace janus::test {

inline QAction* findActionInMenuTree(QMenu* menu, const QString& fragment) {
    const auto actions = menu->actions();
    for (QAction* action : actions) {
        if (QMenu* sub = action->menu()) {
            if (QAction* hit = findActionInMenuTree(sub, fragment)) return hit;
            continue;   // 子菜单入口本身不作为命令
        }
        if (action->text().contains(fragment)) return action;
    }
    return nullptr;
}

inline QAction* findPluginActionByText(QWidget* root, const QString& fragment) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        if (!menu->title().contains(QStringLiteral("插件"))) continue;
        if (QAction* hit = findActionInMenuTree(menu, fragment)) return hit;
    }
    return nullptr;
}

}  // namespace janus::test
