# 插件中心 hub v1 — 实现 plan(TDD)

Spec: `docs/superpowers/specs/2026-06-23-plugin-hub-design.md`

范围(已拍板 A):独立 `PluginHubWindow` 复刻已安装管理体验,市场占位,只实现真实能力。
分层:纯函数 `PluginHubModel` + 薄 `PluginHubWindow` + MainWindow 入口。

---

## 任务 1 — `PluginHubModel` 纯函数(红→绿)

**红**:建 `ui/src/PluginHubModel.h`(声明)+ `.cpp`(空桩);新 `tests/PluginHubModelTest.cpp` +
注册 `tPluginHubModel`(GUILESS,链 janus-plugin-sdk + Qt6::Test;编入 PluginHubModel.cpp)。

用例(裸构造 `PluginEntry`/`HubItem`,无 I/O):
1. `kindForTier_byTier` — 0→View;1/2→Edit。
2. `hubStatusText_threeStates` — Error→加载失败;enabled→已启用;!enabled→已禁用。
3. `toHubItems_projects` — PluginEntry→HubItem 字段映射(id/name/ver/author/category/tier/perm/
   dependsOn/state/enabled/libraryPath/error;kind 由 tier)。
4. `matchesView_enabled` — enabled&&!Error 命中 Enabled;Error 项不命中 Enabled。
5. `matchesView_disabled` — !enabled 或 Error 命中 Disabled。
6. `matchesView_installedAll` — 任意项命中 Installed。
7. `matchesQuery_caseInsensitive` — 命中 name/id/author/category;大小写不敏;不相关 query 不命中。
8. `filterHub_viewAndSearch` — 视图∩搜索复合过滤。
9. `groupHubByTier_sortedStable` — tier 升序;同 tier 内保持输入序;标题 "Tier N"。
10. `hubStats_counts` — scanned=总数;enabled 不含 Error 项;disabled=其余。

**绿**:实现全部纯函数。

**验证**:`ctest -R PluginHubModel`(确定性,无 ConfigStore;单跑即可,稳健起见仍跑两次)。

---

## 任务 2 — `PluginHubWindow` 薄 widget(红→绿)

**红**:建 `PluginHubWindow.h/.cpp`(桩);新 `tests/PluginHubWindowTest.cpp` + 注册
`tPluginHubWindow`(offscreen,编入 PluginHubWindow.cpp + PluginHubModel.cpp;链 janus-ui/core/
base/plugin-sdk + Qt6::Widgets)。测试内置 `FakePluginManager`(实现 IPluginManager,持 entries +
记录 setPluginEnabled 调用)。

用例:
11. `constructsWithDefaults` — 默认 Installed 视图,visibleRowCount==注入插件数;hubNav/hubSearch/
    hubList/hubFoot 子控件存在。
12. `searchFiltersRows` — `setSearch("调色")` → visibleRowCount 收敛到命中数。
13. `viewSwitchFiltersRows` — `setView(Enabled)` → 行数==启用非错数;`Disabled` → 其余数。
14. `toggleCallsSetEnabled` — 勾选某行开关 → FakePluginManager 记录 `setPluginEnabled(id,false/true)`。
15. `marketShowsStub` — `setView(Market)` → hubList 隐藏,hubMarketStub 可见。
16. `drawerFillsOnSelect` — `selectRow(id)` → 详情抽屉含该插件 category/权限文本。
17. `footStatsText` — `statsText()` 含「已扫描 N」与「M 已启用」。

**绿**:实现 widget(导航/搜索/tree 分组+kind 色/启停/详情抽屉/底栏/市场占位)+ 可测种子。

**验证**:`ctest -R PluginHubWindow` 跑两次(无 ConfigStore,但 offscreen 稳健起见双跑)。

---

## 任务 3 — MainWindow 入口 + 全量绿 + codex

- `MainWindow.h`:加 `PluginHubWindow* m_pluginHub=nullptr;` 前置声明。
- `MainWindow.cpp`:`插件(&P)` 菜单加「插件中心...」→ 懒建窗口(`WA_DeleteOnClose`,destroyed 置空),
  传 `m_pluginManager`(沿用 onPluginManager 拿到的同一 IPluginManager*)。保留「插件管理...」。
- 全量构建 + `ctest`(期望 82/82:80 现有 + PluginHubModel + PluginHubWindow)。
- codex `review --wait --base <plan-commit-sha> --scope branch`,处理裁决 → 复审 clean → 提交 master。

## 风险

- **FakePluginManager 漂移**:IPluginManager 接口若变,测试桩需跟。当前 6 方法,稳定。
- **kind 推断**:tier 推断是设计稿数据驱动的近似(Tier 0 体验=view / Tier 1 编辑=edit),
  真实插件 tier 若不遵此约定,色标仅视觉提示、不影响功能。spec 已注明。
- **QTreeWidget 分组与启停 widget**:沿用 InfoManagerDialog 既有范式(setItemWidget + 先 setChecked
  后 connect),offscreen 可测。
