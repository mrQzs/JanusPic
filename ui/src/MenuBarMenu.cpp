#include "MenuBarMenu.h"

#include <QStyle>

namespace janus::ui {

MenuBarMenu::MenuBarMenu(const QString& title, QWidget* parent) : QMenu(title, parent) {}

QMenu* MenuBarMenu::addSubmenu(const QString& title) {
    auto* menu = new MenuBarMenu(title, this);
    addMenu(menu);
    return menu;
}

void MenuBarMenu::initStyleOption(QStyleOptionMenuItem* option, const QAction* action) const {
    QMenu::initStyleOption(option, action);
    option->icon = QIcon();
    // 每个菜单同宽的左列(勾选 ✓ 落在这里),不随本菜单有无图标 / 勾选项变化。
    option->maxIconWidth = style()->pixelMetric(QStyle::PM_SmallIconSize, option, this) + 6;
}

}  // namespace janus::ui
