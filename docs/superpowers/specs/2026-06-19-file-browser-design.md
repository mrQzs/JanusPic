# JanusPic 文件浏览（FileBrowserWindow）设计 Spec

> 来源:Claude Design 项目「JanusPic项目设计集成」(`browse.html`)。本地导入副本见
> `design_januspic_integration/`(`browse.html` + `assets/{tokens.css,sprite.svg}` +
> `uploads/{app.css,browse.css,browse.js}`),可直接在浏览器打开作为视觉基准。

## 目标

把 `browse.html`(文件浏览 / 图库界面)落地为 JanusPic 的一个真实 Qt 屏幕:一个独立的
**`FileBrowserWindow`**,提供文件夹树 + 分组缩略图网格(网格/详情两视图)+ EXIF 信息面板 +
面包屑/导航/搜索 + 状态栏,双击图片切到看图窗口打开。忠实于设计稿,但只做 v1 核心,复用现有
内核与 UI 基础设施。

## 关键决策（已与用户确认）

1. **架构形态**:独立顶层窗口 `FileBrowserWindow`(与看图 `MainWindow` 平级),不做成
   MainWindow 模式、也不做成插件。
2. **v1 范围**:忠实核心(见下),暂不做评分/标签/收藏夹树分区/磁盘用量/视频/自绘窗口控件。
3. **令牌**:先用一个小切片把主题地基的令牌表刷新为新 `tokens.css` 的值,再在其上做 browse,
   全应用收敛到同一设计系统。

---

## 切片 0 — 令牌刷新（先行,小、机械）

新 `design_januspic_integration/assets/tokens.css` 较主题地基当初采用的旧令牌已演进。把
`core/src/ThemeTokens.cpp` 的 `kLight`/`kDark` 表更新为新值,使整个应用(及 browse)使用同一
设计系统。**枚举 `ThemeToken` 不变**(仅改表数据)→ 无 ABI 改动。

### 需处理的三处结构差异

1. **浅色 `accent-soft`/`accent-line` 改为 alpha 形式**。新令牌:
   - 浅 `--accent-soft: oklch(0.575 0.135 232 / 0.12)`、`--accent-line: … / 0.42`(品红同理)。
   - 旧地基浅色 soft/line 为不透明。`oklchToSrgb` + `css()` 的 rgba 分支已支持 alpha,改表即可。
   - 影响测试:`tests/ThemeTokensTest.cpp::lightSoftTokenIsOpaque` 现在应改为「浅色 soft 也带
     alpha(0.12 → alpha≈31)」;`accentCyanLightMatchesAccentToken` 期望三元组改为
     `oklch(0.575 0.135 232)`。
2. **无单独 `accent-press` / `accent-2-press`**。新系统把按下态并入更深的 hover(浅色
   `--accent` 0.575 → `--accent-hover` 0.515)。保留枚举项 `AccentCyanPress`/`AccentMagentaPress`,
   其值映射为对应 `*-hover`(即与 hover 同值)。QSS 的 `:pressed`、palette `LinkVisited` 仍可用,
   行为合理(按下=最深)。
3. **品牌双色更新**:`--janus-cyan: oklch(0.70 0.13 215)`、`--janus-magenta: oklch(0.62 0.21 350)`。
   品牌锚目前未进 `ThemeToken` 枚举(logo 自绘才用),记录备查,本切片不引入新枚举项。

### 新令牌取值（浅/深,逐项,来自 tokens.css）

按 `ThemeToken` 枚举顺序给出 `{L,C,H,A}`(bare = A 1.0):

| Token | 浅(light) | 深(dark) |
|---|---|---|
| Stage | 0.93 0.004 250 | 0.185 0.006 250 |
| StageEdge | 0.875 0.005 250 | 0.115 0.005 250 |
| Surface | 0.985 0.002 250 | 0.175 0.006 250 |
| SurfaceRaised | 1 0 0 | 0.215 0.008 250 |
| SurfaceSunken | 0.965 0.003 250 | 0.135 0.006 250 |
| SurfaceHover | 0.945 0.004 250 | 0.255 0.009 250 |
| SurfaceActive | 0.915 0.005 250 | 0.305 0.011 250 |
| Hairline | 0.90 0.004 250 | 1 0 0 / 0.09 |
| HairlineStrong | 0.82 0.006 250 | 1 0 0 / 0.17 |
| Text | 0.27 0.012 250 | 0.945 0.003 250 |
| TextMuted | 0.46 0.012 250 | 0.72 0.009 250 |
| TextFaint | 0.62 0.010 250 | 0.55 0.009 250 |
| TextOnAccent | 0.99 0 0 | 0.99 0 0 |
| AccentCyan | 0.575 0.135 232 | 0.67 0.135 232 |
| AccentCyanHover | 0.515 0.135 232 | 0.74 0.135 232 |
| AccentCyanPress（=hover) | 0.515 0.135 232 | 0.74 0.135 232 |
| AccentCyanSoft | 0.575 0.135 232 / 0.12 | 0.67 0.135 232 / 0.18 |
| AccentCyanLine | 0.575 0.135 232 / 0.42 | 0.67 0.135 232 / 0.48 |
| AccentMagenta | 0.585 0.205 352 | 0.66 0.205 352 |
| AccentMagentaHover | 0.525 0.205 352 | 0.73 0.205 352 |
| AccentMagentaPress（=hover) | 0.525 0.205 352 | 0.73 0.205 352 |
| AccentMagentaSoft | 0.585 0.205 352 / 0.12 | 0.66 0.205 352 / 0.18 |
| AccentMagentaLine | 0.585 0.205 352 / 0.42 | 0.66 0.205 352 / 0.48 |
| Success | 0.60 0.15 150 | 0.70 0.15 150 |
| Warning | 0.72 0.15 75 | 0.78 0.15 75 |
| Danger | 0.58 0.20 25 | 0.66 0.20 25 |

> 注:深色 `Hairline`/`HairlineStrong` 为白色叠加 alpha(`oklch(1 0 0 / α)`),与旧地基的
> 不透明灰不同;`css()`/palette 已能正确表达。

### 切片 0 验收
- `ThemeTokens`、`ThemeStyleSheet`、`ThemeToggleE2E`、`ThemeService` 等主题测试更新后全绿。
- 全量 ctest 无回归;看图窗口与外观切换在新配色下正常。

---

## 切片 1 — FileBrowserWindow（主体）

### 架构总览

`janus-ui` 新增导出类 `JANUS_UI_API FileBrowserWindow : public QMainWindow`,以
`janus::core::ICoreContext*` 构造。自上而下布局:

```
QMenuBar(文件/编辑/查看/工具/帮助)  + 角落 quick-bar(看图模式、主题切换)
────────────────────────────────────────────────────────────
BrowseToolBar(后退/前进/上一级/刷新 · 面包屑 · 排序 · 搜索 · 视图切换 · 尺寸滑杆 · 信息开关)
────────────────────────────────────────────────────────────
QSplitter(水平)
  ├─ FolderTreePanel(快速访问 + 文件系统树)
  ├─ 中央:ThumbnailGridView(网格) / BrowseDetailsView(详情)  二选一显示
  └─ FileInfoPanel(可开关)
────────────────────────────────────────────────────────────
QStatusBar(文件夹 · 路径 · 计数 · 选择 · 总大小)
```

- 原型的自绘最小化/最大化/关闭(`.winctrls`)用 **Qt 原生标题栏**替代,不自绘。
- 窗口消费全局主题 QSS(qApp 由 `ThemeService` 设置);自定义控件(树/网格/信息/面包屑)另由
  本窗口用 `janus::core::tokenColor()` 生成一份**补充 QSS** 套在窗口上,并订阅事件总线
  `theme.changed` 重建。

### 组件（`ui/src/`,单一职责)

各组件给出:职责 / 关键接口 / 依赖。

#### 1) `BrowseModel`（数据源,网格/详情/信息/状态栏共享）
- **职责**:持有当前目录的条目集合 = 子文件夹(优先)+ 受支持图片;计算分组(按日期 / 按名称)、
  排序、搜索过滤后的可见序列。是该屏的唯一数据真相。
- **条目字段**:`path, name, isFolder, ext, kind(img/raw/gif/folder), pixelSize(QSize), bytes,
  mtime(QDateTime), group(QString), isFavorite(预留,v1 恒 false)`。
- **关键接口(草案,最终签名由 plan 定)**:
  - `void setDirectory(const QString& dir)` — 扫描:子目录用 `QDir`(`QDir::Dirs|NoDotAndDotDot`),
    图片用一个内部 `DirectoryNavigator` 实例(`setCurrent(dir)` + `entries()`),元数据按需惰性补全。
  - `void setGroupMode(GroupMode)`(Date/Name)、`void setSortMode(...)`、`void setSearch(const QString&)`。
  - 视图查询:`int groupCount()`, `QString groupTitle(int)`, `int itemCount(int group)`,
    `const Entry& entryAt(int group, int row)`;或暴露一个扁平的「分组段 + 条目」结构。
  - 信号:`void reset()`(目录/分组/过滤变化后视图重建)。
- **依赖**:`IImageSourceRegistry`(格式识别,判定哪些文件是受支持图片)、`IDirectoryNavigator`
  (排序/过滤/列举图片)、`QDir`(列子目录)、`QFileInfo`(size/mtime)。**像素尺寸**惰性取:优先
  EXIF/解码头,避免整图解码(见信息面板)。
- **分组规则**:日期分组桶「今天/昨天/本周/更早」(按 mtime);名称分组单组「图像」。文件夹永远
  单独成「文件夹」组并排在最前。

#### 2) `BreadcrumbBar`
- **职责**:把当前目录路径拆成可点击段(含盘符/此电脑),点击某段 → 发 `navigate(path)`。
- **接口**:`void setPath(const QString&)`;信号 `void navigate(const QString& dir)`。
- **依赖**:纯 Qt(QHBoxLayout + QToolButton + 分隔符)。

#### 3) `FolderTreePanel`
- **职责**:左栏。两部分——「快速访问」固定项(主文件夹/桌面/下载/图片,经
  `QStandardPaths`)+「设备与文件夹」文件系统树。选中 → 发 `navigate(dir)`。
- **接口**:`void setCurrentDir(const QString&)`(高亮同步);信号 `void navigate(const QString& dir)`。
- **依赖**:`QFileSystemModel`(`setFilter(QDir::Dirs|Drives|NoDotAndDotDot)`)+ `QTreeView`(隐藏
  除名称外的列);快速访问用 `QListWidget` 或自定义项;`QStandardPaths` 取标准目录。
- **暂不做**:收藏夹分区、磁盘用量条(v1 deferred)。

#### 4) `ThumbnailGridView`（网格视图,核心)
- **职责**:渲染 `BrowseModel` 的分组网格:粘性分组标题 + 单元格(缩略图 + 收藏星[预留] +
  RAW/GIF 角标 + 名称 + `尺寸·大小` 说明 + 悬停勾选圈 + 选中描边);文件夹单元为图标+项数。
  支持单元尺寸缩放(120–248px)、点选/多选(勾选圈)、双击/回车打开。
- **缩略图**:复用 **`ThumbnailLoader`**(`request(path, edgePx)` → `ready(path, QImage)` 信号),
  GUI 线程请求、队列回传;换目录调 `clearPending()`。本视图内置 LRU 缓存(参考 `ThumbnailModel`
  的 `QCache` 思路)。
- **实现取向**:自定义 `QScrollArea` + 自绘/流式布局,以支持「分组标题 + 文件夹/图片混排 + 单元
  富装饰」(标准 `QListView` 难表达分组标题与文件夹单元)。单元绘制走自绘(paintEvent)以贴合设计;
  阴影/描边用纯绘制(不依赖 CSS box-shadow)。
- **接口**:`void setModel(BrowseModel*)`、`void setCellSize(int px)`、`void setSelection(...)`;
  信号 `void selectionChanged(QStringList)`、`void activated(const QString& path)`(双击/回车)、
  `void focusEntryChanged(const QString& path)`(单选 → 驱动信息面板)。
- **依赖**:`BrowseModel`、`ThumbnailLoader`、`tokenColor()`(自绘配色)。

#### 5) `BrowseDetailsView`（详情/列表视图)
- **职责**:`QTreeView` 列视图:名称 / 类型 / 修改日期 / 大小 / 尺寸,行内小缩略图;分组用分节。
- **接口**:`void setModel(BrowseModel*)`;复用同一选择/激活信号语义(与网格共享选择状态)。
- **依赖**:`BrowseModel`(适配为 `QAbstractItemModel` 或经轻量代理)、`ThumbnailLoader`(行内小图)。
- **视图切换**:工具栏「网格/详情」段控制中央显示哪一个;两视图共享选择 + 焦点条目。

#### 6) `FileInfoPanel`（右栏信息面板)
- **职责**:展示焦点条目:预览(缩略/已解码图)、名称、`类型·尺寸·大小`、文件区(类型/尺寸/大小/
  修改时间)、相机区(EXIF:机型/曝光/焦距,来自 `ImageMetadata`)、收藏标记(预留)、操作按钮
  (打开→看图、编辑→看图)。空选择显示占位。可由工具栏开关显隐。
- **接口**:`void showEntry(const BrowseModel::Entry&)`、`void clear()`;信号
  `void openRequested(path)`、`void editRequested(path)`。
- **依赖**:`janus::core::ImageMetadata`(EXIF 解析,内核已有)、`ThumbnailLoader` 或直接解码预览。
- **暂不做**:评分星、标签(v1 deferred)。

### 数据流

1. 用户经 树 / 面包屑 / 上一级 / 前进后退 / 双击文件夹 设置当前目录。
2. `FileBrowserWindow` 调 `BrowseModel::setDirectory(dir)`:列子目录 + 经 `DirectoryNavigator`
   列受支持图片(应用排序/搜索)→ `reset()`。
3. 网格/详情按模型重建;可见单元向 `ThumbnailLoader::request()` 拉缩略图,`ready` 回来即重绘。
4. 选择变化 → 焦点条目 → `FileInfoPanel::showEntry()`(惰性解析 EXIF)+ 状态栏刷新。
5. 双击/回车图片 → 发 `openImageRequested(path)`。

### 看图集成

- `FileBrowserWindow` 暴露信号 `void openImageRequested(const QString& path)`。
- **接线在 `app/src/main.cpp`**:构造(或惰性持有)`FileBrowserWindow`,把
  `openImageRequested` 连到看图 `MainWindow`(打开该路径并 `raise()`/`activateWindow()`)。
- 反向:看图窗口加一个「浏览…」动作(文件菜单 + 可选 quick-bar),`show()`/`raise()` 浏览窗口
  (惰性构造)。浏览窗 quick-bar 的「看图模式」也发同样的切窗请求。
- 看图仍是主窗口;关闭浏览窗不退出应用。具体「谁拥有谁/关闭语义」由 plan 细化(倾向:两窗口都由
  main 持有,任一关闭仅隐藏,末窗口关闭才退出——或 v1 简单:浏览窗为看图窗的非模态子窗)。

### 主题化

- 全局 QSS/Palette 由现有 `ThemeService` 设在 qApp,浏览窗自动继承基础外壳样式。
- 浏览窗为其自定义控件(树节点、网格单元自绘、信息面板分区、面包屑、分组标题)构建一份**补充
  QSS / 自绘配色**,取色一律经 `janus::core::tokenColor(token, mode)`(切片 0 刷新后的值)。
- 订阅 `kThemeChangedTopic`,在主题/强调色变化时重建补充样式并重绘自绘控件。
- 浏览态强调色 = 青(`ThemeAccent::Viewer`),与设计一致。

### 文件结构（新增,均在 `ui/`）

- `ui/include/janus/ui/FileBrowserWindow.h`(导出)+ `ui/src/FileBrowserWindow.cpp`
- `ui/src/BrowseModel.h/.cpp`
- `ui/src/BreadcrumbBar.h/.cpp`
- `ui/src/FolderTreePanel.h/.cpp`
- `ui/src/ThumbnailGridView.h/.cpp`(必要时含 `ThumbnailCellDelegate`)
- `ui/src/BrowseDetailsView.h/.cpp`
- `ui/src/FileInfoPanel.h/.cpp`
- 改:`ui/CMakeLists.txt`(加源)、`app/src/main.cpp`(接线)、`ui/src/MainWindow.cpp`(「浏览…」动作)
- 复用(不改):`ThumbnailLoader`、`ThumbnailModel` 思路、`ImageMetadata`、`IDirectoryNavigator`、
  `IImageSourceRegistry`、主题引擎。

### 测试

遵循 `janus-ui` 测试约束(内部类编入测试 exe;导出类链接 `janus-ui`;离屏 QPA;异步用 `QTRY_*`;
缩略图测试需要图像源 DLL 在 PATH)。

- **`BrowseModel`** 单测:文件夹优先;日期/名称分组正确;排序;搜索过滤;非图片被 `imageSources`
  排除。用临时目录 + 现有图像夹具(`tests/` 已有 make-pic 等生成的样图)。
- **`BreadcrumbBar`** 单测:路径拆段;点击某段发 `navigate(正确路径)`。
- **`FileInfoPanel`** 单测:给定带 EXIF 的样图,断言机型/曝光等行文本(`ImageMetadata` 真实解析)。
- **`ThumbnailGridView`** 单测(编入源):`setModel` 后用 `QTRY_*` 等缩略图 `ready` → 单元数正确;
  选择/双击发对应信号。
- **`FileBrowserWindowE2E`**(链接 `janus-ui`):临时夹具目录构造窗口 → `QTRY_VERIFY` 网格填充 →
  选择某图 → 信息面板/状态栏更新 → 双击发 `openImageRequested(path)`。

### v1 暂不做（deferred）

评分(0–5)、标签、收藏夹树分区与收藏星接线(需收藏插件私有存储)、磁盘用量条、视频缩略图/时长、
自绘窗口控件、文件监控自动刷新(`DirectoryNavigator` 注明属后续切片)。

### 风险

- **R1 网格自绘工作量**:分组 + 文件夹/图片混排 + 富单元自绘是本切片最大头;plan 须切到足够细
  (布局计算、单元绘制、滚动/命中测试、缩略图按需请求分开成任务)。
- **R2 像素尺寸惰性获取**:`尺寸` 列/说明需要图片宽高;整图解码代价高。倾向用解码头(`QImageReader::size()`)
  或缩略图解码副产物;plan 明确来源,避免阻塞 GUI。
- **R3 详情视图与网格共享选择**:两视图共享 `BrowseModel` + 选择状态,需清晰的选择模型(放在窗口或
  模型层),避免双份状态漂移。
- **R4 双窗口生命周期**:browse↔viewer 的持有/关闭语义在 main.cpp,需明确(见「看图集成」)。

### 验收标准

1. 切片 0:主题测试更新后全量 ctest 全绿,无回归;新配色生效。
2. 切片 1:`FileBrowserWindow` 在真实目录上可浏览——树/面包屑导航、网格与详情切换、缩略图异步出图、
   搜索过滤、信息面板 EXIF、状态栏计数;双击图片切到看图窗口打开;主题浅/深切换浏览窗同步;
   全部新测试 + 既有套件全绿。

---

## 设计修订（基于 Codex 审核,commit d60aa8d 之后）

Codex 对本 spec 做了一轮设计评审,12 条均为有效设计问题(非编码误报)。以下逐条给出决策,作为
plan 的强约束;与前文「留作 plan 细化/风险」的开放项一致,此处收口。

1. **窗口生命周期与关闭语义(F1,High)**:`FileBrowserWindow` 与看图 `MainWindow` 均由
   `main()` 持有(浏览窗惰性 `new` 后由 main 拥有)。**关闭浏览窗 = 隐藏,不退出应用**;看图为主
   窗口。设 `qApp->setQuitOnLastWindowClosed(false)`,改由「看图主窗口关闭」驱动退出(或显式
   `quit()`)。browse↔viewer 的跨窗信号用 `QPointer` + 接收方存活检查,避免悬挂连接。
2. **大目录异步扫描(F2,High)**:`BrowseModel::setDirectory()` **不得在 GUI 线程同步整扫**。
   用 `QtConcurrent`/工作线程做目录枚举(子目录 `QDir` + 图片经独立 `DirectoryNavigator`),完成后
   经队列回主线程 `reset()`;扫描期间模型处于 `Loading` 态。换目录立即作废上一次扫描(生成号/
   `QFutureWatcher` 取消),结果回来按当前生成号校验后才采用。
3. **网格虚拟化(F3,High)**:`ThumbnailGridView` **必须虚拟化**——仅为可视区(+少量缓冲行)
   实例化/绘制单元;滚动范围由 条目数 / 列数 / 单元尺寸 计算;缩略图请求**仅对可视单元**发起,
   滚动停驻后再补,离屏不请求;LRU 缓存上限受控。这是 R1 的硬性要求。
4. **空/加载/错误态(F4,Medium)**:定义并实现:扫描中(Loading 占位)、空文件夹、无受支持图片、
   目录不可访问/无权限、文件已删除/解码失败。参考看图侧既有处理(`MainWindow` 空夹提示与占位)。
   网格区与信息面板都要有对应占位文案。
5. **排序/搜索契约(F5,Medium)**:排序枚举 `SortMode { Name, Date, Size, Type }`(对应
   `IDirectoryNavigator::setSortMode` 的字符串模式);搜索经 `IDirectoryNavigator::setNameFilter(text,
   NameFilterMode)`,v1 用 `Substring`,无效正则/通配 → 空结果并状态栏提示;**文件夹恒按名称排序且
   永远置顶**,搜索过滤同时作用于图片与文件夹名。
6. **拖放(F6,Medium)→ v1 明确不做**:浏览窗 v1 不支持拖入/拖出(导航靠树/面包屑/双击)。列入
   §deferred,后续切片再加(拖文件夹导航、拖图打开、拖出复制)。
7. **共享缩略图加载器(F7,Medium)**:**整个浏览窗只用一个 `ThumbnailLoader` 实例**(由窗口持有),
   注入给网格 / 详情 / 信息面板共用,避免多个线程池重复解码。
8. **失效结果防护(F8,Medium)**:`ThumbnailLoader::clearPending()` 不能取消正在运行的解码,
   `ready` 仍可能迟到回来。自绘网格需用**生成号 / 路径有效性校验**(仿 `ThumbnailModel::onReady` 的
   `m_paths` 校验)丢弃过期回包,换目录不串图。
9. **browse.html 仅视觉参考(F9,Medium)**:本仓库无 `QWebEngineView`/`QWebChannel` 约定。
   **`browse.html` 仅作视觉基准,不做运行时 HTML 集成**;实现为纯原生 Qt 控件(自绘 + QSS)。
10. **第二个 QMainWindow 与插件父窗(F10,Medium)**:现有插件用 `QApplication::activeWindow()`/
    首个顶层 `QMainWindow` 找父窗(favorites/keybindings/filters 等)。v1 **浏览窗不作为插件宿主**、
    不挂插件菜单;「打开/编辑」一律先 `raise()`+`activateWindow()` 看图主窗口再交其处理,确保插件
    动作运行时活动窗口是看图窗。文档显式声明:插件仍以看图 `MainWindow` 为父。
11. **主题订阅用既有排队回调范式(F11,Medium)**:浏览窗订阅 `kThemeChangedTopic` 时,必须仿
    `MainWindow::wireBusSubscriptions()` 用 `QPointer` + `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`
    切回 GUI 线程后再改 UI(总线可能从非 GUI 线程 publish)。
12. **详情视图与选择模型(F12,Low / 即 R3)**:`BrowseModel` 暴露稳定可索引结构(分组段 + 段内行);
    `BrowseDetailsView` 用 `QAbstractItemModel` 适配(或 BrowseModel 本身即 model)含分组行;**选择状态
    单一来源**(由窗口持有一个 selection 集合 / `QItemSelectionModel`),网格与详情共享、不双份;
    列排序点击复用 `SortMode`;行激活语义同网格(双击/回车 = `activated`)。

§「v1 暂不做」据 F6 增补:**拖放**。其余 deferred 不变。

### 复审补遗（第二轮 Codex 后,F5/F11 部分项 + 3 个新点）

- **F5a 升降序默认与控件**:默认排序方向——日期=降序(最新在前)、名称/类型/大小=升序;排序选择器
  带一个方向切换(经 `IDirectoryNavigator::setSortMode(mode, descending)`)。**文件夹恒按名称升序且置顶**,
  不随图片排序方向改变。
- **F5b 搜索模式范围**:**v1 搜索仅 `Substring`**(无模式切换 UI)。`Wildcard`/`Regex`(底层
  `IDirectoryNavigator` 已支持)连同「无效模式 → 空结果 + 状态栏提示」一并**划入 deferred**——避免出现
  无 UI 入口的死规格。增补 §「v1 暂不做」:**通配符/正则搜索模式**。
- **F11b 事件总线退订**:`FileBrowserWindow` 订阅 `kThemeChangedTopic` 后**保存 `SubscriptionId`,在析构时
  `eventBus()->unsubscribe(id)`**,防止窗口销毁后回调悬挂(与看图侧一致)。
- **新点 1 · 模型状态机信号**:`BrowseModel` 增 `enum class State { Loading, Ready, Empty, Error }` 与信号
  `void stateChanged(State state, const QString& detail)`(`detail` 承载无权限/路径无效等错误文案)。视图据此
  在网格区与信息面板切换 加载中/空/错误 占位,替代仅靠 `reset()`。
- **新点 3 · 浏览窗菜单构成**:v1 菜单栏收为 **文件 / 查看 / 帮助** 三项,去掉会变空的 编辑/工具:
  - 文件:打开文件夹、在看图中打开、关闭。
  - 查看:网格/详情切换、信息面板开关、主题(浅/深)。
  - 帮助:关于。
  排序·分组·搜索·视图切换·尺寸 全部在**浏览工具栏**承载,不依赖任何插件动作(与 F10「浏览窗非插件宿主」一致)。
