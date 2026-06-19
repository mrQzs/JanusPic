# JanusPic 设置（偏好）对话框设计 — v1 薄壳

> 设计来源:`design_handoff_januspic/JanusPic 设置.html`(视觉/结构参考,纯原生 Qt 实现,不做 QWebEngine 集成)。

## 目标

把当前散落在「设置」菜单(内存优化设置、安全另存策略、外观)及各处的**已有持久化配置**收敛进一个统一的偏好对话框 `SettingsDialog`,采用设计稿的「左导航 + 右侧分页」结构,**即时生效**。这是 v1 **薄壳**:只暴露已有后端的配置,不为设计稿里尚无后端的项新增功能。

## 范围

### 收纳(v1,均已验证有后端 + 持久化键)
- **外观与主题**:主题浅/深(`theme/mode`,经 `IThemeService`)、缩略图大小(`kThumbSizeKey`,32–256)、缩略图条默认可见(`ui/thumbStripVisible`)、HUD 默认显示(`kHudEnabledKey`)。
- **性能与缓存**:内存预设 + 缓存预算 MB + 单帧上限 MP(`memory/preset` ∈ {low,balanced,performance,custom}、`memory/cacheBudgetMB`、`memory/maxFrameMP`)——吸收并取代 `MemorySettingsDialog`。
- **常规 / 文件操作**:安全另存策略(`ui/safeSaveStrategy` ∈ {all, keepShooting})。
  - 注:快速另存目录(`ui/quickSaveDirMode`/`ui/quickSaveDirPath`)**不进 Settings**——它不在设计稿的 Settings 内,且已有 File ▸ 快速另存为 ▸ 输出目录 子菜单作为单一入口;在 Settings 内重复会导致菜单勾选态不同步(Codex P3)。保留于 File 菜单。
- **快捷键**:按钮「打开快捷键管理器…」→ `ctx->commands()->trigger("com.janus.keybindings.manager")`;该命令未注册(P08 插件未加载)时隐藏此导航项。

### 明确 deferred(v1 不做;无后端或需新建后端,后续另起 plan)
文件关联(Windows 默认程序注册)、界面语言/i18n、界面密度、界面字号缩放、GPU 加速开关、解码线程数、RAW 解码方式切换、跟随系统主题(auto)、单实例运行、启动检查更新、缓存位置/清除/用量可视化、缩略图栏位置切换、滚轮行为切换、循环浏览开关、相邻预读张数可调、幻灯片间隔、设置内搜索(Ctrl K)。

## 架构

- **`SettingsDialog`**:内部 ui 类(`ui/src/SettingsDialog.{h,cpp}`,**非导出**,仅 `MainWindow` 使用——与 `MemorySettingsDialog` 同档次)。`QDialog` 子类,pimpl 可选(规模适中,直接成员亦可)。
- 结构:顶部标题;主体为 `QListWidget`(左导航)+ `QStackedWidget`(右侧分页),导航项与页一一对应;底部「恢复默认」+「关闭」(**无确定/取消**,即时生效)。
- 构造签名:`explicit SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);`
- 模态:由 `MainWindow` 以 `SettingsDialog dlg(m_ctx, this); dlg.exec();` 打开(父为 MainWindow)。即时生效,exec 期间改动已落地;exec 返回即结束,无需保留实例。

## 分页与控件(4 区)

每页是 `QStackedWidget` 的一个 `QWidget`,内部用「分组标题 + 行(标签 + 控件)」布局还原设计稿的 `sgroup/srow` 结构。控件类型:开关→`QCheckBox`(或样式化)、分段→`QButtonGroup`/`QRadioButton`、下拉→`QComboBox`、滑块→`QSlider`+数值标签、数值→`QSpinBox`。

1. **外观与主题**
   - 主题:浅色/深色(二选一,`QButtonGroup`)。
   - 缩略图大小:`QSlider` 32–256(步进 16,贴合既有 `setThumbnailSize`)。
   - 缩略图条默认可见:开关。
   - HUD 默认显示:开关。
2. **性能与缓存**
   - 内存预设:low/balanced/performance/custom(`QButtonGroup`)。
   - 缓存预算 MB:`QSpinBox`(custom 时可编辑,预设时只读跟随)。
   - 单帧上限 MP:`QSpinBox`。
   - (沿用 `MemorySettingsDialog` 的预设↔数值联动:选预设填入对应数值并禁用 spin;选 custom 解锁。)
3. **常规 / 文件操作**
   - 安全另存策略:全擦除 / 保留拍摄信息(`QButtonGroup` → all / keepShooting)。
   - 快速另存目录:原目录 / 桌面 / 自定义(`QButtonGroup` → same/desktop/custom)+ 自定义时显示路径字段 + 「浏览…」(`QFileDialog::getExistingDirectory` → `ui/quickSaveDirPath`)。
4. **快捷键**(条件出现)
   - 仅当 `ctx->commands()->all()` 含 id `"com.janus.keybindings.manager"` 时显示:一个按钮「打开快捷键管理器…」→ `trigger(id)`。

## 数据流 / 即时生效接线

构造时从 `ctx->config()` 与 `IThemeService` 读当前值填充控件;之后控件变更**立即生效**,按下述三类处理(避免重复持久化与所有权混乱):

| 类别 | 设置项 | 应用方式 |
|---|---|---|
| **服务直应用**(对话框完成写 config + 调服务) | 主题 | `ctx->services()->get<IThemeService>()->setMode(mode)`(ThemeService 自身持久化 `theme/mode` + 发 `theme.changed`)。null 守卫。 |
| | 缓存预算/预设/MP | 写 `memory/preset`、`memory/cacheBudgetMB`、`memory/maxFrameMP`;并 `ctx->document()->setCacheBudget(qint64(mb)*1048576, qint64(mp)*4000000)`(沿用 MainWindow 公式)。 |
| **看图窗视图态**(对话框发信号,MainWindow 连其既有 apply,**对话框不重复写这些 config 键**) | 缩略图大小 | `emit thumbnailSizeChanged(int px)` → MainWindow `setThumbnailSize(px)`(其本就写 `kThumbSizeKey` + 应用)。 |
| | HUD 默认显示 | `emit hudDefaultChanged(bool)` → MainWindow 应用 + 写 `kHudEnabledKey`。 |
| | 缩略图条默认可见 | `emit thumbStripVisibleChanged(bool)` → MainWindow 切 dock 可见 + 写 `ui/thumbStripVisible`。 |
| **纯配置**(只写 config,下次使用读取,无即时副作用) | 安全另存策略 | 写 `ui/safeSaveStrategy`。 |
| | 快速另存目录 mode/path | 写 `ui/quickSaveDirMode` / `ui/quickSaveDirPath`。 |

> 信号契约:对话框暴露 `signals: void thumbnailSizeChanged(int); void hudDefaultChanged(bool); void thumbStripVisibleChanged(bool);`。MainWindow 在打开对话框前把这三个信号连到对应 apply 路径(或在构造 dlg 后、exec 前 connect)。读取初值时,对话框直接从 config 读这三项的当前值,无需 MainWindow 提供 getter。

## 入口与生命周期

- `MainWindow::buildMenus()` 的「设置」菜单:移除「内存优化设置...」「安全另存策略」子菜单、「外观」子菜单三处散入口,替换为单一 **「设置...」`QAction`(快捷键 `Ctrl+,`)**。
- 触发 → 新增私有槽 `MainWindow::onSettings()`:构造 `SettingsDialog`,connect 三个视图态信号到现有 apply 路径,`exec()`。
- 主题切换原先在「外观」子菜单(经 IThemeService)——迁入对话框后,该子菜单删除;`ThemeToggleE2ETest` 依赖「深色」菜单项,需相应调整(见测试)。

## 移除 MemorySettingsDialog

- 删除 `ui/src/MemorySettingsDialog.{h,cpp}`,从 `ui/CMakeLists.txt` `_sources` 移除。
- `MainWindow`:移除 `#include "MemorySettingsDialog.h"`、`onMemorySettings()` 槽与菜单接线;内存配置改由 `SettingsDialog` 的「性能与缓存」区承载。
- 若存在 `MemorySettingsDialog` 的测试,移除其 `add_executable`/`add_test`。

## 测试(离屏 QPA;公共 API 驱动,不合成视口鼠标点击)

`SettingsDialog` 编入测试 exe(同 `ThumbnailGridView`/`BrowseModel` 范式:编 `SettingsDialog.cpp` + 依赖源,链 `janus-core`/`janus-base`,offscreen),构 `CoreContext` + 注册 `ThemeService`:

1. **打开反映当前 config**:预置 `memory/cacheBudgetMB=4096`、`theme/mode=Dark` 等 → 控件初值匹配(spin 值、主题选中、滑块值)。
2. **改控件即写 config + 应用**:
   - 切主题(`QAbstractButton::click()` 或程序化设置 + 触发槽)→ `IThemeService::mode()` 变 + `theme/mode` 配置更新。
   - 改缓存预算 `QSpinBox::setValue` → `memory/cacheBudgetMB` 更新(并可断言 `document()->...` 已应用,或退而验证 config)。
   - 改安全另存策略分段 → `ui/safeSaveStrategy` 更新。
3. **视图态信号**:改缩略图大小滑块 → `QSignalSpy(thumbnailSizeChanged)` count==1 且参数正确;HUD/缩略图条开关同理。
4. **恢复默认**:点「恢复默认」→ v1 这些键复位到默认值(主题 Light、缓存 balanced 预设默认、缩略图默认大小、HUD 默认关、缩略图条默认可见、安全另存 all、快速另存 same)。
5. **快捷键区条件出现**:未注册命令时该导航项/页缺席;注册一个 id 为 `"com.janus.keybindings.manager"` 的桩命令后该项出现,点击按钮 → 桩命令的 `trigger` 被调用(用计数器/标志验证)。

> 驱动方式:`QAbstractButton::click()`、`QSpinBox::setValue()`、`QSlider::setValue()`、`QComboBox::setCurrentIndex()` 等均为公共 API 调用(非合成视口鼠标事件),可在 offscreen 稳定运行。

## 文件清单

**新增**
- `ui/src/SettingsDialog.h` / `.cpp` — 偏好对话框(左导航 + 分页 + 即时生效)。
- `tests/SettingsDialogTest.cpp`。

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `SettingsDialog.{cpp,h}`、删 `MemorySettingsDialog.{cpp,h}`。
- `ui/src/MainWindow.cpp` / `ui/include/janus/ui/MainWindow.h` — 「设置」菜单收敛为「设置...」(Ctrl+,);`onSettings()` 槽;移除 MemorySettingsDialog 与「外观」子菜单接线;接 `SettingsDialog` 视图态信号。
- `tests/CMakeLists.txt` — 注册 `tSettingsDialog`;移除 MemorySettingsDialog 测试(若有);按需调整 `ThemeToggleE2E`(主题入口从「外观」子菜单迁至设置对话框)。

**删除**
- `ui/src/MemorySettingsDialog.h` / `.cpp`。

## 构建/测试基线

- 构建:`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tX]`
- 测试:`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R Rx] --output-on-failure`(良性 `'pwsh.exe' is not recognized` 非致命)。

## 自审(设计作者)

- **占位扫描**:无 TBD;每区设置项与持久化键、应用方式均具体。
- **一致性**:即时生效三分类与「无确定/取消」一致;移除 MemorySettingsDialog 与「吸收其内容到性能与缓存区」一致;主题入口迁移与 ThemeToggleE2E 调整呼应。
- **范围**:聚焦薄壳(仅暴露已有后端),deferred 清单明确,适合单个实现计划。
- **歧义**:即时生效的三类归属已逐项指定(服务直应用 / 视图态信号 / 纯配置),避免重复持久化;快捷键区以命令 id 契约松耦合 P08。
