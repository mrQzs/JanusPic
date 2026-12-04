#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QMenu>
#include <QStyleOptionMenuItem>

namespace janus::ui {

// 菜单栏的菜单(设计稿 B2-04):不画图标,左侧统一留勾选列。图标是工具栏按钮与
// 菜单栏共用 QAction 带来的;「更多」与画布右键仍要图标,所以不能在动作上关
// (setIconVisibleInMenu 是动作级的),只在这里的样式选项里清掉。
// 菜单栏下的子菜单(含插件锚点建的)一律经 addSubmenu 建,同样不画图标。
class JANUS_UI_API MenuBarMenu final : public QMenu {
    Q_OBJECT
public:
    explicit MenuBarMenu(const QString& title, QWidget* parent = nullptr);

    QMenu* addSubmenu(const QString& title);
    // 测试用:该动作行实际交给样式绘制的选项。
    QStyleOptionMenuItem itemOption(const QAction* action) const {
        QStyleOptionMenuItem option;
        initStyleOption(&option, action);
        return option;
    }

protected:
    void initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const override;
};

}  // namespace janus::ui
