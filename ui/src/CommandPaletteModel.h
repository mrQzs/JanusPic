#pragma once

#include <QAction>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

class QMenu;
class QMenuBar;

namespace janus::ui {

// 命令面板的一条命令（来自菜单栏 QAction 投影）。
struct PaletteCommand {
    QString  id;                 // 插件 id 或稳定 builtin/<key>；未登记动作以菜单/标题兜底
    QString  title;              // 清洗后的可读标题
    QString  category;           // 设计分类（经 mapCategory）
    QString  shortcut;           // QKeySequence::NativeText
    QString  keywords;           // 检索关键词（拼音/英文别名，palette.js kw 转录）
    QString  pluginCode;         // 插件码徽标（如 "P13"，可搜可显示）
    bool     enabled = true;     // 对应 QAction::isEnabled()
    QPointer<QAction> action;     // 复用原动作；插件卸载时自动清空
    bool followsActionState = false; // 收集的 QAction 在显示/执行时刷新状态
    QList<QPointer<QMenu>> enabledMenus; // 保留菜单祖先的禁用约束
    QList<QPointer<QAction>> enabledActions; // host availability guards; execution still uses action
    // B10-01:宿主能说清的不可用原因(插件已禁用 / 需重启…)与下一步。fixLabel 非空时
    // action 就是那个下一步(如打开插件管理),行照常可执行。
    QString  unavailableReason;
    QString  fixLabel;
};

// 菜单之外的工具栏/右键动作也可加入统一检索；不创建代理 QAction。
// 稳定 id 不依赖翻译后的标题，keywords 可同时提供中文、英文及拼音。
struct PaletteAction {
    QString id;
    QAction* action = nullptr;
    QString category;
    QString keywords;
};

// 供 QList::indexOf 用（按 id + action 唯一标识一条命令）。
inline bool operator==(const PaletteCommand& a, const PaletteCommand& b) {
    return a.id == b.id && a.action == b.action;
}

// 移植 palette.js::score：前缀(1000) > 子串(800-idx) > 子序列(200) > 不匹配(-1)。
// 空查询返回 0；大小写无关。
int fuzzyScore(const QString& query, const QString& title);
// palette.js 同式：haystack = title + ' ' + keywords（拼音/英文/插件码可搜）。
int fuzzyScore(const QString& query, const QString& title,
               const QString& keywords);

// 设计稿命令关键词表（palette.js CMDS 转录）：按清洗标题查 kw 与插件码。
// 未收录的命令返回空（仍可按标题搜索）。
void designMetaFor(const QString& cleanTitle, QString* keywords,
                   QString* pluginCode);

// 过滤 score<0，按 score 降序（stable）。
QList<int> rankCommandIndices(const QString& query, const QList<PaletteCommand>& all);
QList<PaletteCommand> rankCommands(const QString& query, const QList<PaletteCommand>& all);

// id 前缀 → 设计分类；未命中回退到 fallbackMenuTitle。
QString mapCategory(const QString& id, const QString& fallbackMenuTitle);

// MRU：去重 + 置顶 + 截断到 cap。返回新表。
QStringList pushRecent(QStringList mru, const QString& id, int cap);

// 去 & 助记符、去尾部 "..."/"…" 与首尾空白。
QString cleanCommandTitle(const QString& raw);

// 片4(设计 kbd):快捷键 NativeText 按 '+' 拆逐键(「Ctrl+Shift+O」→
// {Ctrl,Shift,O});「++」为字面加号键(「Ctrl++」→{Ctrl,+});裸「+」原样。
QStringList splitShortcutKeys(const QString& nativeText);

// 遍历菜单栏 QAction 树，投影为命令列表。
//   idByAction   : 插件命令 QAction*→id 反向表（内置动作不在表内）
//   excludeMenus : 不递归进入的子菜单（最近文件、快速另存输出目录…）
//   excludeActions : 跳过的叶子动作（命令面板自身）
// 规则：跳过分隔符；遇子菜单递归（excludeMenus 除外）；叶子动作产出一条命令；
//       category = mapCategory(id, 顶层菜单清洗标题)。
QList<PaletteCommand> collectCommandsFromMenuBar(
    QMenuBar* bar,
    const QHash<QAction*, QString>& idByAction,
    const QSet<QMenu*>& excludeMenus,
    const QSet<QAction*>& excludeActions);

// 按原 QAction 合并，避免菜单与工具栏重复；已收集动作保留祖先禁用约束。
void appendPaletteActions(QList<PaletteCommand>& commands,
                          const QList<PaletteAction>& actions);

// 更新标题、快捷键和可用状态；销毁或禁用的原动作不能执行。
void refreshCommandActionState(PaletteCommand& command);

// B10-01:不可用的原因。命令自带的原因优先;否则取第一个停用的可用性守卫上宿主写的
// "janusUnavailableReason" 属性。说不出原因就返回空(行照常置灰,不编原因)。
QString unavailableReasonFor(const PaletteCommand& command);

// B10-01:搜不到时的「相近的功能」。中文按共有的字(至少一半),英文按单词的编辑
// 距离(≤1,6 个字母以上 ≤2);只给可用的命令,命中多的在前。
QList<int> nearCommandIndices(const QString& query, const QList<PaletteCommand>& all,
                              int limit);
QList<PaletteCommand> nearCommands(const QString& query, const QList<PaletteCommand>& all,
                                   int limit);

}  // namespace janus::ui
