# JanusPic 命令面板（Command Palette）设计 — v1

> 设计来源：`design_handoff_januspic/JanusPic 命令面板.html` + `palette.css` / `palette.js`（视觉/交互参考，纯原生 Qt Widgets 实现，不做 QWebEngine 集成）。

## 目标

提供一个全局命令检索浮层（`Ctrl+K` 唤出）：搜索框 + 分组列表 + 键盘导航 + 「最近执行」。一处即可发现并执行内核内置动作与全部插件命令，缓解菜单膨胀。这是 **v1**：命令源取自**当前菜单栏的真实 QAction**（单一事实源），不重复维护静态命令清单。

## 范围

### v1 包含
- `Ctrl+K` 唤出 / `Esc`·点击遮罩·失焦·执行后关闭。
- 命令源 = **实时遍历 `menuBar()` 的 QAction 树**（内置 + 插件命令统一覆盖，自带启用态 / 快捷键 / 图标）。
- **混合分类**：以 `id 前缀 → 设计分类` 映射表把插件命令归入设计稿精细分组；未命中者回退到其所在顶层菜单。
- 模糊搜索（标题子串 / 子序列打分 + 命中高亮）。
- 「最近执行」分组：MRU 持久化于 config，无输入时置顶。
- 键盘导航（↑↓ / PageUp·Dn / Enter / Esc），鼠标 hover 选中、点击执行。
- 随当前主题（浅/深）取色，唤出即合主题。

### v1 明确 deferred（后续另起）
- **拼音搜索**（设计稿硬编的拼音关键词；真实 QAction 文本无拼音，需拼音表/库，后续增强）。
- 命令面板自身快捷键可重绑（P08 keybindings 集成）。
- 命令图标全套描边 SVG sprite（先用 QAction 既有 icon，无 icon 用占位图标块）。
- 执行 toast（真实动作自带反馈/对话框）。
- 面板开启期间主题热重绘（瞬时浮层，唤出取一次即可）。
- 插件徽标 "P13" 样式标签（设计稿装饰；真实命令无稳定 P 号映射）——v1 不显示，留作后续。

## 架构

- **`CommandPalette`**（`ui/src/CommandPalette.{h,cpp}`，**内部非导出类**，仅 `MainWindow` 使用——与 `SettingsDialog` 同档次；测试通过把 `.cpp` 直接编入 `tCommandPalette` 驱动，配 `...ForTest()` 钩子）：`QWidget` 子类，作为 **`MainWindow` 本体的子控件**（非 central widget 子级），几何覆盖整窗（含菜单栏），`raise()` 置顶。
  - **为什么用窗口内子控件浮层而非 QDialog**：设计稿 scrim 需压暗整个看图器（含菜单栏）并随主窗 resize；QDialog 无法压暗父窗。子控件 + `raise()` 可覆盖菜单栏；主窗 resize 时经 `MainWindow` 事件过滤器同步几何。
  - 常驻复用（隐藏而非销毁），由 `MainWindow` 持有 `CommandPalette* m_palette`（惰性创建）。
- **`CommandPaletteModel`**（`ui/src/CommandPaletteModel.{h,cpp}`）：**纯逻辑**自由函数，无可变 static（规避跨模块 static 重复坑），编入测试目标直接单测：
  - `struct PaletteCommand { QString id, title, category, shortcut; bool enabled; QAction* action; };`
  - `int fuzzyScore(const QString& query, const QString& title)` — 移植 `palette.js::score`。
  - `QList<PaletteCommand> rankCommands(const QString& query, const QList<PaletteCommand>&)` — 过滤 + 降序排序。
  - `QString mapCategory(const QString& id, const QString& fallbackMenuTitle)` — id 前缀映射表 + 兜底。
  - `QStringList pushRecent(QStringList mru, const QString& id, int cap)` — 去重置顶截断。
- 渲染：`QListWidget` + 自定义 `QStyledItemDelegate`，画「图标块 / 标题（命中 `<mark>` 高亮）/ 快捷键 kbd / 选中态左侧 accent 条」；分组头为不可选 item（`Qt::NoItemFlags`）。

## 命令目录构建（在 MainWindow）

`MainWindow::buildPaletteCommands()` 在每次唤出时实时产出 `QList<PaletteCommand>`：

1. 反查 `m_commandActions`（已有 `QHash<QString, QAction*>`）构造 `QAction* → id` 反向表（插件命令 id 还原）。
2. 遍历 `menuBar()->actions()` 顶层菜单 → 递归各 `QMenu::actions()` 取叶子 `QAction`：
   - **排除**：分隔符（`isSeparator()`）、纯子菜单父项（`menu()!=nullptr`）、最近文件路径项（`m_recentMenu` 子项）、快速另存「输出目录」单选项、命令面板自身动作。
   - `title` = 清洗 `action->text()`（去 `&` 助记符、去尾部 `...`/`…`）。
   - `id` = 反向表命中则用插件命令 id；否则内置动作合成稳定 key `"builtin/<顶层菜单标题>/<title>"`。
   - `category` = `mapCategory(id, 顶层菜单标题)`。
   - `shortcut` = `action->shortcut().toString(QKeySequence::NativeText)`；`enabled` = `action->isEnabled()`；`action` 留指针供执行。
3. **禁用命令**仍列出但置灰、键盘导航跳过、Enter/点击空操作（保留可发现性）。

### 分类映射表（`mapCategory`，id 前缀 → 设计分类，低维护）

| 前缀（真实 id 字面量） | 设计分类 |
|---|---|
| `com.janus.geometry` | 几何变换 |
| `com.janus.color-adjust` / `com.janus.resize` / `com.janus.filters` / `com.janus.auto-enhance` | 调整 |
| `com.janus.mosaic` / `com.janus.watermark` / `com.janus.frame` / `com.janus.annotation` / `com.janus.redeye` | 标注 · 修饰 |
| `com.janus.favorites` / `com.janus.keybindings` / `com.janus.magnifier` / `com.janus.sorting` | 工具 |
| 其他 / 内置 | 回退到所在顶层菜单（文件 / 视图 / 插件 / 设置 / 帮助） |

> 前缀匹配对单插件多命令（geometry/annotation/mosaic）天然成立；新插件未列入时自动落到「插件」兜底，不阻塞。分组显示顺序：最近执行 → 文件 → 视图 → 几何变换 → 调整 → 标注·修饰 → 工具 → 设置 → 插件 → 帮助（固定序，缺组跳过）。

## 数据流 / 交互

- **唤出**（`MainWindow::onCommandPalette()`，`Ctrl+K`）：`buildPaletteCommands()` → 回读 MRU（`ui/palette/recentIds`，`QStringList`）→ `m_palette->setCommands(list)` + `setRecentIds(mru)` → `applyTheme()` → 居中显示 → 聚焦搜索框、清空查询。
- **渲染**（`CommandPalette::rebuild()`）：
  - 空查询：「最近执行」组（按 id 在 commands 中解析，过滤失效项）→ 其余按分类固定序分组列全部。
  - 非空：`rankCommands(query, commands)`，单组「命令结果」，命中高亮；空结果显示「没有匹配『…』的命令」。
  - 选中态默认落在首个可执行行；底栏「N 条命令」计数。
- **键盘**：搜索框装事件过滤器，截 `↑↓/PageUp·Dn` 移动选中（跳过分组头与禁用项并滚动入视）、`Enter` 执行、`Esc` 关闭；其余按键正常输入触发过滤。
- **执行**（`CommandPalette::executeCurrent()`）：取当前行 `PaletteCommand`，若 `enabled`：`emit commandExecuted(id)` → `MainWindow` 写 MRU（`pushRecent(mru, id, 8)` → config）→ `action->trigger()` → 关闭面板。禁用项空操作。

## 主题与样式（自带，不改 core 全局 QSS）

- `CommandPalette::applyTheme()` 在每次显示时从 `ctx->services()->get<IThemeService>()` 取 `color(token)`（`SurfaceRaised`/`Surface`/`Hairline`/`Text`/`TextMuted`/`TextFaint`/`AccentCyan`/`AccentCyanSoft`/`TextOnAccent` 等），生成 panel/search/list/foot 的局部 QSS 并缓存色给 delegate（选中 accent 条 / 图标块 / 命中高亮自绘）。null 守卫：无 IThemeService 时退化为 QPalette 默认色，不崩。
- 降级（与评估 §5.4 一致）：`backdrop blur`→半透实底 scrim；`box-shadow`→panel 上 `QGraphicsDropShadowEffect`；动效 v1 暂缓。

## 入口与生命周期

- `MainWindow::buildMenus()` 在「视图」菜单新增 `QAction「命令面板...」`，快捷键 `Ctrl+K`，`addAction(act)`（保证菜单未弹也生效，遵循 historyAct/插件命令先例），连 `onCommandPalette()`。该动作在 `buildPaletteCommands()` 中被排除（不列自身）。
- `onCommandPalette()`：惰性 `new CommandPalette(m_ctx, this)`，首次连 `commandExecuted` 信号到 MRU 写入；填充数据 → 显示。
- `MainWindow` 事件过滤器（已有 `eventFilter`）追加：自身 `Resize` 时若 `m_palette` 可见则同步其几何为整窗 rect。

## 测试（离屏 QPA；纯逻辑单测 + 公共 API 驱动）

新增 `tests/CommandPaletteTest.cpp`，编入 `tCommandPalette`（编 `CommandPaletteModel.cpp` + 按需 `CommandPalette.cpp`，链 `janus-core`/`janus-base`，offscreen）：

**A. 纯逻辑（`CommandPaletteModel`，直接单测）**
1. `fuzzyScore`：前缀命中 > 子串命中 > 子序列命中 > 不匹配（-1）；空查询返回 0；大小写无关。
2. `rankCommands`：过滤掉 -1，按分降序；命中标题排在仅子序列命中之前。
3. `mapCategory`：`com.janus.geometry.rotate180`→几何变换；`com.janus.coloradjust`→调整；未知 id + fallback「视图」→视图。
4. `pushRecent`：新 id 置顶；重复 id 去重置顶；超 cap 截断；保序。

**B. 面板视图（`CommandPalette`，公共 API 驱动）**
5. `setCommands` + 空查询 → 列表含分组头与命令行，计数正确；「最近执行」按 `setRecentIds` 置顶且解析失效 id 被滤除。
6. 设置查询文本（`searchEditForTest()->setText("调")` 或 `setQueryForTest`）→ 仅匹配项可见、命中高亮、计数更新；无匹配 → 空态。
7. 选中首个可执行行，禁用命令被键盘导航跳过（构造一条 `enabled=false` 项验证）。
8. 触发执行（`activateCurrentForTest()` 或对 windowHandle 走 QPA 回车）→ `QSignalSpy(commandExecuted)` count==1、参数为该 id、底层 `QAction::trigger` 被调用（桩 action 计数）。

> 驱动方式：用 `...ForTest()` 钩子与公共 setter（非合成视口鼠标点击）；如测快捷键唤出，`QTest::keyClick(window.windowHandle(), Qt::Key_K, Qt::ControlModifier)` 走 QPA（遵守 offscreen gotcha）。MainWindow 级冒烟测可选。

## 文件清单

**新增**
- `ui/src/CommandPalette.h` / `.cpp` — 浮层视图 + delegate（导出，含 ForTest 钩子）。
- `ui/src/CommandPaletteModel.h` / `.cpp` — 纯逻辑（打分 / 排序 / 分类 / MRU）。
- `tests/CommandPaletteTest.cpp`。

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `CommandPalette.{cpp,h}`、`CommandPaletteModel.{cpp,h}`。
- `ui/src/MainWindow.cpp` / `ui/include/janus/ui/MainWindow.h` — `Ctrl+K` 动作 + 「命令面板...」菜单项；`onCommandPalette()` 槽；`buildPaletteCommands()`；MRU 读写；成员 `m_palette`；`eventFilter` 同步几何。
- `tests/CMakeLists.txt` — 注册 `tCommandPalette`（offscreen）。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tCommandPalette]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R CommandPalette] --output-on-failure`（良性 `'pwsh.exe' is not recognized` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；命令源、分类映射、打分、MRU、主题取色、测试均具体到函数/键名。
- **一致性**：混合命令源（实时 QAction + 分类映射）贯穿「目录构建」与「测试 A3」；MRU 持久化键 `ui/palette/recentIds` 在数据流与测试一致；自带主题（不改 core QSS）与「瞬时浮层无需热重绘」呼应。
- **范围**：聚焦 v1 检索 + 执行 + 最近；拼音/重绑/SVG sprite/徽标明确 deferred，适合单个实现计划。
- **歧义**：内置动作无注册表 id → 合成 `builtin/...` 稳定 key（用于 MRU 与兜底分类）已明确；禁用命令「列出但置灰跳过」语义已定；面板自身从目录排除避免自列。
