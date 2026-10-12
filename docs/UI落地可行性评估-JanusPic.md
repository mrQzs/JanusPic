# JanusPic UI 落地可行性评估（design_handoff → Qt Widgets）

> **用途**：评估 `design_handoff_januspic/`（Claude Design 交付的 22 屏高保真 + oklch 令牌 + 组件 kit + 3 外壳）落到当前 Qt 6.10 Widgets 代码库的**可行性、差距、风险、工作量**。
> **结论**：**可行**，但落地的真正成本不在「逐屏抄」，而在三件地基设施：① oklch→sRGB 转换、② QSS 无变量 → 自建主题引擎、③ 插件主题传播。本评估**不含任何代码改动**。
> **基准**：代码库 `master`（内核 + 15 个插件，Qt 6.10.1 Widgets，MSVC，Windows）；handoff 截至 2026-06-19。
> **配套**：[UI 设计简报](./UI设计简报-JanusPic.md) · [PRD](./PRD-产品需求文档.md) · [技术架构](./技术架构文档.md) · handoff README（`design_handoff_januspic/README.md`）
> **历史评估说明（2026-10-11）**：本文保留原交接稿评估；其中幻灯片/插件市场仍为规划的文字不是当前状态。配乐与官方签名市场客户端已实现，当前测试和发布边界见 [分阶段记录](design/2026-10-11-image-capabilities.md)。

---

## 0. 结论速览（TL;DR）

- **总体判定：可行（绿灯），无致命阻断项**。设计意图都能在 Qt Widgets 表达，只是部分效果需自绘或降级。
- **交付 vs. 约定范围**：Design 超额交付了**整个产品蓝图（22 屏）**；简报 §7 约定的本轮范围只是**垂直切片 = 主题地基 + 主看图界面 + 高频图标**。本评估同时给出「切片」与「22 屏全集」两套工作量，供决策。
- **三条决定成败的硬约束（load-bearing）**：
  1. **oklch 不可直接用** —— 令牌全是 `oklch()`，QSS/QColor 都不认，必须先做一遍确定性的 oklch→sRGB 转换（§5.1）。
  2. **QSS 没有 CSS 变量** —— 170+ 处 `var(--token)` 与 `.ws` 作用域「青↔品红」重映射都无原生对应，须自建「令牌表 → 生成 QSS + 设 QPalette + themeChanged 信号」的**主题引擎**（§5.2）。这是整个落地的核心设施。
  3. **插件各自建对话框、无主题服务** —— 15 插件、7 个自建 QDialog、`ICoreContext` 无主题接口、多处硬编码 `QColor`。要让「22 屏一致 + 运行时切换」成立，须引入 `IThemeService` 并约束插件不再硬编码颜色（§5.3）。这是 22 屏一致性的最大风险。
- **好消息（对本轮切片极有利）**：所有**高成本自绘组件（色调曲线 / 直方图 / 裁剪手柄 / 双极滑块）全在编辑态，属切片范围之外**。主看图界面的自绘需求都是 Low（棋盘台面、放大镜、取色十字、鸟瞰重绘、HUD）。**切片的真正工作量集中在「主题引擎」这一处地基，而非界面本身**。
- **当前样式现状**：全代码库**无统一主题、无暗色、无 QPalette**，仅 ~9 处零散内联 `setStyleSheet` + 数处 paintEvent 硬编码色。即「从零搭地基」，无历史样式包袱需拆除——这反而简化落地。

---

## 1. 评估范围与方法

读取并交叉验证了两侧：

- **设计侧（source）**：`README.md`、`tokens.css`（逐行）、3 外壳 CSS（`app.css`/`plugins.css`/`edit.css`）、关键 JS（`plugins.js`/`palette.js`/`raw.js`/`crop.js`/`filters.js`）、`icons.js`。
- **代码侧（target）**：`ui/src/MainWindow.cpp`(~1603 行)、`ImageView`、`AerialOverlay`、4 个内核对话框、`plugin-sdk`/`core` 的 `CommandRegistry` / `IThumbnailStripUiService` / `IImageEditUiService` / `ICoreContext` / `ServiceLocator`，以及 `plugins/` 下代表性编辑插件对话框。
- 方法：4 路并行只读探查 + 令牌/外壳特征核对 + oklch 转换手算验证（§5.1 给出 1 个工作样例）。

---

## 2. 当前代码库现状（落地起点）

### 2.1 主窗口外壳（`MainWindow.cpp` ~1603 行）
- **5 顶层菜单**（文件/视图/插件/设置/帮助）由 `buildMenus()` 构建；锚点存于 `m_anchorMenus`，`ensureMenuForAnchor("a/b/c")` 按层级路径**自动建子菜单** → **菜单锚点体系可扩展**（IA 重构的现成抓手）。
- 中央 = `ImageView`；底部 `thumbnailDock`；`findToolBar`（默认隐藏，Ctrl+F 唤出）。**全程无常驻 QToolBar** —— 设计若引入（悬浮）工具栏即为净新增。
- 关键控件均有 `objectName`（`#hudLabel`/`#findEdit`/`#findToolBar`/`#thumbnailDock`/`#findModeCombo`…）→ **可直接作 QSS 选择器**，注入成本低。
- 插件命令→菜单：`CommandRegistry` 注册 → `wireCommandRegistry()` 监听 → `ensureMenuForAnchor` 落位；当前锚点几乎全是 `main_menu/plugins`，但机制本身支持任意层级与新锚点。

### 2.2 画布叠加层（`ImageView` / `AerialOverlay`）
| 叠加层 | 实现 | 定位 | 现状样式 |
|---|---|---|---|
| 鸟瞰图 Aerial | 子 QWidget + `paintEvent` | 右下，`raise()` | 硬编码 `QColor(0,0,0,140)` 底 / `(255,255,255,60)` 边 / `(255,200,0,230/40)` 视口框 |
| 占位文字 | 子 QLabel | 居中 | 内联 `color:#888; font-size:15px` |
| 圈选 Rubber Band | 原生 QRubberBand | 视口坐标 | 系统默认，无定制 |
| 取色 | 仅 `Qt::CrossCursor` | —— | **无绘制叠加层**；读数走状态栏 |
| 画布底 | `paintEvent` | —— | 硬编码 `QColor(32,32,32)`（当前恒为深底） |

- HUD 文字浮层是 **MainWindow 的 `m_hudLabel`**（内联 `#fff` 字 + `rgba(0,0,0,140)` 底 + `border-radius:5px`），不在 ImageView 内。
- **放大镜是 P21 插件**（跟随浮窗），不在内核。
- **z 序为 ad-hoc `raise()`，无多叠加层避让逻辑** → 设计要求严格 z 序（鸟瞰 20 / HUD 30 / 取色 40 / 圈选 50 / 放大镜 60）须补一个轻量「叠加层栈」管理。

### 2.3 内核对话框
4 个（属性 / 历史 / 内存设置 / 插件管理）均**手写** QTableWidget/QTreeWidget/QFormLayout，尺寸适中，样式仅「粗体分组头 + 个别 `#888` 提示」。→ 接入全局 QSS/QPalette 后**大体自动受益**，重绘成本低。

### 2.4 插件 UI 架构（影响 22 屏一致性，最关键）
- 三种注入：`CommandRegistry`（命令 = id+title+anchor+shortcut+trigger）、`IThumbnailStripUiService`（向缩略图栏注控件）、`IImageEditUiService`（取/换当前图、发起画布圈选）。
- **15 插件、~7 个自建 QDialog**（ColorAdjust / Resize / Watermark / Frame / Keybindings / Favorites / Filter），**各自裸搭 QDialog+布局，无共享 UI 基类**。
- `ICoreContext` 暴露 ServiceLocator/EventBus/CommandRegistry/Logger/ConfigStore —— **无任何主题/样式接口**；`main.cpp` 无 `setStyleSheet/setPalette`。
- 局部硬编码（未来主题的「钉子」）：Keybindings `#c0392b`、`HistogramWidget` `fillRect(QColor(24,24,24))`、ImageView 占位、MainWindow HUD/错误色。

---

## 3. 差距分析（handoff 要什么 ↔ 代码库有什么）

| 维度 | 设计要求 | 代码库现状 | 差距 / 动作 |
|---|---|---|---|
| 令牌体系 | 完整 oklch 令牌（浅/深 + 青/品红） | 无；零散硬编码色 | **净新增**：转换 + 主题引擎（§5.1/5.2） |
| 暗色主题 | 必备，运行时切换 | 无暗色、无切换 | 净新增（依赖主题引擎） |
| 颜色空间 | oklch | 仅 sRGB/QColor | 转换层（§5.1） |
| 主题分发 | 22 屏一致 + 插件随动 | 无主题服务，插件硬编码 | `IThemeService` + 插件约束（§5.3） |
| 工具栏 | （主界面/全屏悬浮控制） | 无常驻工具栏 | 净新增（悬浮工具条） |
| 画布叠加层 z 序 | 严格分层避让 | ad-hoc raise() | 补叠加层栈管理 |
| 取色十字叠加 | 样式化十字（`--pick-crosshair`） | 仅光标 | 小型净新增绘制 |
| 图标体系 | 描边 SVG sprite | 无统一图标资源 | QIcon 工厂（§5.4 C） |
| 字体 | Space Grotesk + Noto Sans SC + JetBrains Mono | 系统默认 | 内嵌字体或替换（待决 D6） |
| 组件 kit | slider/曲线/直方图/段选/开关… | 原生 Qt 控件 | 自绘 + QSS（多在编辑态，§5.5） |
| i18n | 规划 zh/en | 硬编码中文 | 本轮不阻塞，布局留弹性 |

---

## 4. 风险登记册（按严重度排序）

| # | 风险 | 严重度 | 说明 | 缓解 |
|---|---|---|---|---|
| R1 | **主题引擎是单点地基** | 高 | QSS 无变量；青↔品红重映射、浅↔深切换全靠它 | 优先把主题引擎做扎实（§5.2）；先行且全局复用 |
| R2 | **插件主题不一致 / 运行时不随动** | 高 | 插件自建对话框 + 硬编码色 + paintEvent 色对 QSS 不可见 | `IThemeService` + themeChanged + 约束插件读令牌而非硬编码（§5.3） |
| R3 | **oklch 转换精度 / 色域裁剪** | 中 | 个别高彩度值（品红 C=0.18）可能越 sRGB 色域 | 机器生成 sRGB 表 + gamut clip；人工抽检关键锚色（§5.1） |
| R4 | **Qt 表达力降级**：backdrop 模糊 / 复杂阴影 / 动效 | 中 | HUD/鸟瞰的毛玻璃、box-shadow、过场动画无原生 | 降级为半透实底 + QGraphicsDropShadowEffect；动效用 QPropertyAnimation 或 v1 暂缓（待决 D2） |
| R5 | **自绘组件工作量**（编辑态） | 中 | 色调曲线(高)/直方图/裁剪手柄/双极滑块 | **不在本轮切片**；随各编辑屏分批做（§5.5） |
| R6 | **像素级还原 vs Qt 默认控件** | 中 | 原生 QComboBox/QMenu 等观感与稿子有差 | 用 QSS 子控件（`::indicator`/`::handle`/`::drop-down`）逼近；必要处自绘 |
| R7 | **HiDPI / 字体度量差异** | 低 | 稿基于 13px HiDPI，中英混排 | 用 pt/逻辑像素 + 设备像素比；布局留弹性 |
| R8 | **字体内嵌许可与体积** | 低 | 三套 Google/自由字体随包 | 内嵌或替换 Segoe UI/微软雅黑（待决 D6） |

**无红灯阻断项**。R1/R2 是必须先解决的地基，R3–R8 均有成熟缓解。

---

## 5. 核心技术专题

### 5.1 oklch → sRGB（必做的第一步）

- **现实**：`tokens.css` 全部颜色为 `oklch()`；Qt 的 QSS 颜色解析与 `QColor`（6.10）均**不支持 oklch/lab/lch**（仅 named/#hex/rgb()/hsv()/hsl() + 渐变）。→ 必须离线/启动时把每个令牌转成 sRGB。
- **方法（确定性可机器化）**：`oklch → OKLab(L, a=C·cosh, b=C·sinh) → LMS′(逆 M2) → LMS(立方) → 线性 sRGB(逆 M1) → gamma 编码 → 色域裁剪`。含 alpha 的令牌（如 `/ 0.12`）转 `rgba()`。
- **工作样例（已手算验证方法可行）**：`--janus-cyan = oklch(0.66 0.115 220)` → 线性 sRGB ≈ (0.011, 0.360, 0.544) → **≈ `#1CA2C3`**（标准管线；最终全表由脚本生成以保精度）。
- **caveat**：少数高彩度值（品红 `--accent-2` C≈0.175–0.18）可能轻微越 sRGB 色域，需 gamut clip（按 OKLCH 降彩度回收）；关键锚色人工抽检。
- **决策（D5）**：① **烘焙静态 sRGB hex 表**（简单、零运行期依赖，推荐 v1）；或 ② 实现运行期 oklch→sRGB 转换器（灵活、便于将来自定义主题，但多写代码）。
- **可立即产出**：本评估通过后，可一次性生成「令牌 → sRGB(+alpha)」全表（浅/深 × 青/品红），作为主题引擎输入。

### 5.2 QSS 无变量 → 自建主题引擎（落地的核心设施）

- **现实**：QSS 既无 `var()`，也无「`.ws` 作用域把 `--accent` 整体重映射为品红」这种级联能力。3 外壳 + kit 共 **170+ 处 `var(--token)`**。
- **架构建议**：建一个轻量 **ThemeService**：
  1. 持有**当前令牌集**（一张 `name→QColor/尺寸` 表，由 §5.1 产物喂入；浅/深各一份，accent 维度可选青/品红）。
  2. **生成全局 QSS 字符串**（C++ 模板把令牌名替换为具体值）+ 设 `QApplication` 的 **QPalette**（让原生控件与未被 QSS 覆盖处也合拍）。
  3. 切换时 `qApp->setStyleSheet(newQss)`（Qt 会对所有部件**重新 polish**，含已存在的插件对话框中**受 QSS 控制的部分**）+ `emit themeChanged()`（让自绘 widget 重读令牌并 `update()`）。
  4. 「青↔品红」= 同一套生成器换一组 accent 令牌（看图态喂青、编辑态/工作台喂品红），替代 CSS 的作用域重映射。
- 这正是 README「**tokens 与组件 kit 先行且全局复用**」在 Qt 的实现形态，也是 22 屏视觉一致的根本。

### 5.3 插件主题传播（22 屏一致性的最大风险）

- **现状**：插件各自裸建 QDialog；`ICoreContext` 无主题接口；多处 paintEvent 硬编码 `QColor`；个别局部 `setStyleSheet`。
- **Qt 真实行为（精确表述，避免误判）**：
  - 设了全局 `qApp` 样式表后，**新建**的插件对话框会自动继承；运行期再次 `setStyleSheet` 会**重 polish 已存在部件**——因此「已打开的对话框切换后不更新」**只对两类成立**：① 部件**自己**调了局部 `setStyleSheet`（特异性更高，压过全局）；② **paintEvent 里读硬编码 `QColor`**（QSS 根本管不到）。
- **建议**：
  1. 经 `ICoreContext` 暴露 **`IThemeService`**（取当前令牌色、订阅 `themeChanged`）。
  2. **约束插件**：不再硬编码颜色 / 不再局部 `setStyleSheet` 主题色；自绘处从 `IThemeService` 读色并在 `themeChanged` 时重绘。
  3. 清理已知硬编码钉子：`HistogramWidget(24,24,24)`、Keybindings `#c0392b`、Aerial 三色、HUD、占位。
- **决策（D3）**：v1 是否要求**所有已开对话框实时随动**？若可接受「新开对话框即合主题、彻底一致随迭代推进」，则本轮**插件改造量可大幅压缩**，只先打通内核 + 主看图界面。

### 5.4 Qt Widgets 表达力边界（CSS 特性 → QSS 落差）

| CSS 特性 | 设计用处 | QSS 支持 | Qt 落地 |
|---|---|---|---|
| `oklch()` | 全部颜色 | ❌ | 转 sRGB（§5.1） |
| `var()` 自定义属性 | 全外壳 170+ | ❌ | 主题引擎模板生成（§5.2） |
| CSS Grid / `grid-template-areas` | `.ws` 三列布局 | ❌ | QGridLayout（直观，低风险） |
| `box-shadow`（98 处） | 卡片/浮层/内描边 | ❌(QSS) | 外阴影 QGraphicsDropShadowEffect；内描边用 border |
| `backdrop-filter: blur` | HUD/鸟瞰/全屏条 | ❌ | 降级半透实底（推荐）或抓背景模糊（重） |
| transition/animation | 开关/菜单弹出等 30+ | ❌ | QPropertyAnimation；v1 可暂缓（D2） |
| `::before/::after` | logo/十字/菜单 | ❌ | 自绘或加隐藏子部件 |
| `clip-path: inset()` | 对比分屏 | ❌ | 自绘 QPainter 裁剪（编辑态） |
| `transform` | 定位/缩放 | ⚠️部分 | move/resize 或 QTransform |
| `calc()` | 个别渐变 | ❌ | 预计算像素 |
| 渐变 linear/radial | 台面/logo/图表 40+ | ✅部分 | QSS `qlineargradient`/`qradialgradient` 或渲 QPixmap |

### 5.5 自绘组件清单（工作量驱动项）

| 组件 | 复杂度 | 备注 | 属本轮切片? |
|---|---|---|---|
| 色调曲线（可拖点 + 直方底） | **高** | 全自绘 + 交互 | 否（调色 P13） |
| 直方图（RGB/条形） | 中 | QPainter 路径 | 否（调色/格式转换） |
| 裁剪手柄（8 把手 + 网格 + 尺寸标） | 中 | 透明覆盖层 + 拖拽 | 否（裁剪 P11） |
| 双极/渐变滑块（`data-bip`/`.grad`） | 中 | QAbstractSlider 自绘 | 否（编辑态） |
| 对比分屏滑块（clip） | 中 | 竖线 + 裁剪 | 否（编辑态） |
| HSL 混色点 | 低 | 可拖小圆 | 否 |
| 九宫格 posgrid | 低 | QGridLayout + 按钮 | 否 |
| **棋盘台面 checkerboard** | 低 | 一次性 QPixmap 平铺刷 | **是** |
| **放大镜（圆形）** | 低 | setMask + 画十字 | 是（P21 插件） |
| **取色十字叠加** | 低 | 画两条线 + 读数面板 | **是** |
| **鸟瞰重绘（接令牌）** | 低 | 现成，改读令牌色 | **是** |
| **HUD（接令牌）** | 极低 | QSS/QLabel | **是** |
| 图标 SVG sprite | 低 | QSvgRenderer + `.qrc` → QIcon 工厂，按 currentColor→palette 上色 | 是（高频图标） |

→ **切片范围内的自绘全是 Low**；High/Med 项全部落在编辑态，可随后续各编辑屏分批消化。

---

## 6. 22 屏 → 代码映射与建议落地顺序

| 设计屏 | 对应代码 | 性质 |
|---|---|---|
| 主看图界面 | MainWindow + ImageView + 叠加层 | **改造**（本轮重点） |
| 设计系统/Tokens | —— | 设施（主题引擎产物可视化） |
| 设置/偏好 | （新）+ MemorySettingsDialog | 部分新增 |
| 文件浏览 | ThumbnailModel/Loader + 新视图 | 较大新增 |
| 信息与管理 | ImagePropertiesDialog/RecentHistory/PluginManager | 改造 |
| 命令面板(Ctrl+K) | CommandRegistry（数据现成） | 新增（解 §6.1 菜单膨胀） |
| 调色/滤镜/裁剪/缩放/水印/马赛克/标注/边框/批处理/格式转换/打印 | 对应 7+ 插件对话框 | 逐插件改造 + 自绘组件 |
| 对比选片/幻灯片/插件中心/空态 | 多为规划/新增 | 后续 roadmap |

**建议顺序（与 README §12 / 简报 §7 一致）**：
1. **主题地基**：oklch→sRGB 表 + ThemeService（QSS 生成 + QPalette + themeChanged）+ 浅/深 & 青/品红切换。
2. **高频图标**：QIcon 工厂。
3. **主看图界面**：菜单/状态/缩略图栏/查找 接主题；HUD/鸟瞰/取色/棋盘台面 接令牌 + z 序栈；（悬浮）工具栏与全屏沉浸态。
4. （后续轮次）`IThemeService` 入 `ICoreContext` → 内核对话框 → 逐编辑屏 + 自绘组件 → 系统屏 / 命令面板 / IA 重构。

> **黄金法则**：地基（1）先行且全局复用，逐屏才不会失控。**不要一次做完 22 屏。**

---

## 7. 工作量估算（粗略，相对量级）

> 单位：理想工时（粗估，含 review）；以「切片」为主，「全集」供参考。

**本轮垂直切片（推荐范围）**
| 工作块 | 量级 | 估时 |
|---|---|---|
| oklch→sRGB 全表生成 + 抽检 | S | 0.5–1 d |
| ThemeService（QSS 生成 + QPalette + 切换 + 持久化） | M–L | 3–5 d |
| 主看图界面接主题（chrome + 4 叠加层 + z 序栈） | M | 3–4 d |
| 高频图标 QIcon 工厂 + ~15 图标 | S–M | 1.5–2.5 d |
| 全屏沉浸态 + 悬浮工具栏 + 空闲自动隐藏 | M | 2–4 d |
| 暗色主题校准 + 双主题抽检 | S | 1–2 d |
| **切片合计** | **M–L** | **≈ 11–18.5 d** |

**22 屏全集（远期，含编辑态自绘 kit + 各插件改造 + IA 重构 + 命令面板 + 系统屏）**：在切片之上**再约 3–5 周**（与 handoff 探查估计一致）；其中色调曲线、各编辑屏自绘与插件主题化是主成本。

---

## 8. 建议与待决策点

**建议**：按「**地基先行 → 主看图界面 → 后续逐屏**」推进；本轮严格收敛在垂直切片，先把 ThemeService 做扎实（它是 22 屏一致的根本，也是后续一切的依赖）。

**需产品/工程拍板的开放项**：
- **D1 主题架构**：① 全局生成 QSS + ThemeService + QPalette（推荐）｜② 纯 QPalette｜③ 预烘两套静态样式表直接换。
- **D2 还原度让步（v1）**：是否接受 backdrop 模糊降级为半透实底、动效暂缓？（推荐：接受）
- **D3 运行时切换范围**：v1 是否要求**已打开的插件对话框**也实时随动？还是「新开即合主题、彻底一致随迭代」？（影响本轮插件改造量，§5.3）
- **D4 工具栏**：本轮是否实现（悬浮）工具栏与全屏沉浸控制？还是仅做静态主界面、工具栏延后？
- **D5 oklch 处理**：烘焙静态 sRGB 表（推荐）vs 运行期转换器。
- **D6 字体**：内嵌 Space Grotesk + Noto Sans SC + JetBrains Mono（许可/体积）vs 替换系统字体（Segoe UI / 微软雅黑 / Cascadia Mono）。

---

*生成：2026-06-19 · 基于只读探查，无代码改动。下一步可据本评估产出实现计划（writing-plans）或先就 D1–D6 拍板。*
