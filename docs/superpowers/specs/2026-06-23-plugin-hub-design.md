# 插件中心 hub v1 — 设计 spec

## 背景与目标

设计稿 `design_handoff_januspic/pluginhub.*` 是一个**应用商店级**插件中心(已安装管理 + 插件市场)。
但真实 `IPluginManager` 仅提供 **本地扫描 + 启停**:`scan / loadAll / entries / setPluginEnabled /
isPluginEnabled`,`PluginEntry{ metadata, manifestPath, libraryPath, state, error, enabled }`。

**零后端支撑的设计稿能力**(市场浏览 / 安装下载 / 评分下载量 / 版本更新 / 卸载)一律**不做假实现**。
已落地一半的"已安装管理"在 `InfoManagerDialog` 插件页(tier 分组 + 启停)——本切片**不重复**它,
而是做一个**独立、更完整**的「插件中心」窗口,把设计稿的**已安装管理体验**忠实复刻到真实能力边界内。

(用户已拍板范围 A:独立插件中心窗 + 市场占位。)

## 范围(v1)

独立 `PluginHubWindow`(`Qt::Window`),忠实复刻设计稿**已安装管理**部分:

1. **左侧导航分视图**:全部已安装 / 已启用 / 已禁用·异常 / 插件市场。
2. **顶部搜索**:按 名称 / id / 作者 / 分类 实时过滤。
3. **主列表**:按 `tier` 分组("Tier N"),行显示 kind 色标 + 名称[id] v版本 + 状态 + 启停开关。
   - kind 色:tier 0 → 体验(青 `#1ca2c3`);tier ≥1 → 编辑(品红 `#c64b8b`)。
   - 状态:已启用 / 已禁用 / 加载失败(`state==Error`)。
4. **详情抽屉**:点行 → 右侧面板显示 简介(category)/ 权限(permissions)/ 依赖(depends_on)/
   作者 / 版本 / 库路径 / 状态错误。
5. **底栏统计**:`已扫描 N 个插件 · M 已启用`。
6. **插件市场**:导航项存在,但主区为**明确占位**「插件市场即将推出」——不模拟任何安装/评分/下载。

### 非目标(v1 不做)

- 不做市场/安装/下载/评分/更新/卸载(无后端,不假实现)。
- 不退役 `InfoManagerDialog` 插件页(它是信息对话框的快速查看页,保留)。
- 不做插件目录浏览(打开文件夹)等外壳功能。

## 架构(纯函数 model + 薄 widget)

### 新文件 `ui/src/PluginHubModel.h/.cpp`(namespace `janus::ui`,GUILESS 可测)

```cpp
enum class HubView { Installed, Enabled, Disabled, Market };
enum class PluginKind { View, Edit };                      // tier 0→View / ≥1→Edit

struct HubItem {
    QString id, name, version, author, category, libraryPath, error;
    QStringList permissions, dependsOn;
    int tier = 0;
    PluginKind kind = PluginKind::View;
    janus::plugin::PluginState state = janus::plugin::PluginState::Unloaded;
    bool enabled = false;
};
struct HubTierGroup { int tier; QString title; QVector<HubItem> rows; };
struct HubStats { int scanned = 0, enabled = 0, disabled = 0; };

PluginKind kindForTier(int tier);                          // 0→View,≥1→Edit
QString    hubStatusText(const HubItem&);                  // 已启用/已禁用/加载失败
QVector<HubItem>     toHubItems(const QList<janus::plugin::PluginEntry>&);
bool                 matchesView(const HubItem&, HubView); // Enabled: enabled&&state!=Error;
                                                           // Disabled: !enabled||state==Error
bool                 matchesQuery(const HubItem&, const QString&);  // name/id/author/category 不敏
QVector<HubItem>     filterHub(const QVector<HubItem>&, HubView, const QString& query);
QVector<HubTierGroup> groupHubByTier(const QVector<HubItem>&);      // tier 升序,组内保序
HubStats             hubStats(const QVector<HubItem>&);             // 全量(不受视图/搜索影响)
```

- `hubStatusText`:`state==Error` → 「加载失败」;否则 `enabled` ? 「已启用」: 「已禁用」。
- 状态文本与 `InfoManagerModel::pluginStateText`(纯 `PluginState→中文`)**语义不同**(hub 是
  enabled+state 组合视角),故自带,不复用。

### 薄 widget `ui/src/PluginHubWindow.h/.cpp`(`Qt::Window`)

- ctor `(janus::plugin::IPluginManager* plugins, QWidget* parent=nullptr)`。
- 左 `QListWidget`「hubNav」(4 项)+ 顶 `QLineEdit`「hubSearch」+ 主 `QTreeWidget`「hubList」
  (tier 父节点 + 插件子行,第三列启停 `QCheckBox`)+ 右 `QWidget`「hubDrawer」详情 +
  底 `QLabel`「hubFoot」。
- 市场视图:`hubList` 隐藏,显示 `QLabel`「hubMarketStub」占位。
- 启停:`QCheckBox::toggled` → `plugins->setPluginEnabled(id, on)` → 重建列表 + 刷新统计/状态。
  (先 setChecked 再 connect,避免构造期误触发——沿用 InfoManagerDialog 既有教训。)
- 可测种子:`setView(HubView)` / `setSearch(QString)` public;`visibleRowCount()` 返回主列表
  当前可见插件行数;`statsText()` 返回底栏文本;`selectRow(id)` 触发详情。

### `MainWindow` 入口

- `插件(&P)` 菜单新增「插件中心...」action → 懒建 `PluginHubWindow`(`WA_DeleteOnClose` + 成员置空),
  传现有 `m_pluginManager`。保留「插件管理...」(→ InfoManager 第 3 页)不动。

## kind / 状态 / 视图判定(可测核心)

| 规则 | 定义 |
|---|---|
| kind | `tier==0` → View(青);`tier>=1` → Edit(品红) |
| 已启用视图 | `state == Active`（**运行态**，非 enabled 期望） |
| 已禁用·异常视图 | `state != Active`（未加载 / 加载失败） |
| 状态文本 | `Error`→加载失败;`Active`→已启用;else→已禁用 |
| 搜索命中 | `name/id/author/category` 任一含 query(大小写不敏) |
| 统计 | scanned=总数;enabled=`state==Active` 数;disabled=其余 |

**启停语义(关键)**：`setPluginEnabled` 只持久化「下次启动是否加载」的期望(`enabled` flag)，
**不卸载本会话已加载插件**。故 hub 的状态/视图/统计一律按**运行态 `state`** 呈现，checkbox 反映
**期望 `enabled`**，toggle 改期望、不改运行态，且窗口常驻提示「切换启停将在下次启动生效」。
这避免把仍在运行(`Active`)的插件在 toggle 后误标「已禁用」/移出「已启用」视图。

## 测试策略(TDD)

- **新 `tPluginHubModel`(GUILESS)**:kindForTier、hubStatusText(三态)、toHubItems 投影、
  matchesView(四视图边界:启用/禁用/错误归类)、matchesQuery(命中/不敏/不命中)、filterHub
  (视图∩搜索)、groupHubByTier(升序+保序)、hubStats(错误项不计 enabled)。
- **新 `tPluginHubWindow`(offscreen)**:用测试内 `FakePluginManager` 注入 entries;
  冒烟构造、默认视图全部、搜索过滤行数、视图切换行数、启停触发 setPluginEnabled、
  市场视图显占位、详情抽屉填充、底栏统计文本。

## 影响面

- 新增:`ui/src/PluginHubModel.{h,cpp}`、`ui/src/PluginHubWindow.{h,cpp}`、
  `tests/PluginHubModelTest.cpp`、`tests/PluginHubWindowTest.cpp`。
- 改动:`ui/CMakeLists.txt`、`tests/CMakeLists.txt`、`MainWindow.cpp`(菜单入口 + 懒建窗口)、
  `MainWindow.h`(窗口成员)。
- 不动 PRD §7.2(UI 功能区,非新插件能力行)。
