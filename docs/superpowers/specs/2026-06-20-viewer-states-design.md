# JanusPic 看图态 空/加载/错误 状态视图设计 — v1

> 设计来源：`design_handoff_januspic/JanusPic 空态与加载态.html` + `states.css` / `states.js`（视觉/交互参考，纯原生 Qt Widgets 实现）。

## 目标

把当前看图舞台上散落的 `#888` 文本占位（`ImageView::setPlaceholder("加载中…"/"无法打开此图片")` + 关闭后纯空白）升级为一套设计化、主题一致的**状态视图** `StateView`，覆盖三种「无图像可显示」的场景：**欢迎/空（Welcome）· 解码加载（Loading）· 解码失败（Error）**。这是 v1，最低改动面：`StateView` 由 `MainWindow` 持有并覆盖在画布视口上，**ImageView 完全不动**。

## 范围

### v1 包含
- **Welcome**（无文档：启动无 last doc / 关闭文档后）：Janus 双色徽标 + 标题「未打开图片」+ 拖放提示框 + 「打开图片…」（主按钮）/「打开文件夹…」按钮 + 文本版「最近」chips（点击重开，上限 6）。拖放本身已由 MainWindow `dragEnterEvent/dropEvent` 处理，提示框仅视觉。
- **Loading**（`kDocumentLoading`）：不确定态忙碌进度条 + 文件名 + 「解码中…」。
- **Error**（`kDocumentError`）：danger 色标题「无法打开此图片」+ errbox（文件名 + 错误信息，等宽）+ 「重试」/「打开其他图片…」按钮。
- 随全局主题（浅/深）即时刷新（持久控件，非瞬时浮层）。

### v1 明确 deferred（无后端或需新钩子，后续另起）
- **空文件夹态（emptyf）**：需「文件夹已打开但 0 张可显示图」的 navigator 空判钩子，v1 不接（Welcome 已覆盖「无图」通用态）。
- **真实解码进度百分比**：核心异步打开（事件总线 + `singleShot`）无进度信号 → **不伪造百分比**（UI 真实性），用 Qt 原生不确定忙碌进度条。
- **最近文件缩略图**：缩略图需异步加载，v1 用纯文本 chip。
- **圆形 spinner 动效**：用 Qt 原生忙碌进度条替代设计稿的 conic-gradient spinner。
- 欢迎屏支持格式徽标条（emptyf 专属，随 emptyf 一起 deferred）。

## 架构

- **`StateView`**（`ui/src/StateView.{h,cpp}`，**内部非导出类**，仅 MainWindow 使用——与 `SettingsDialog` 同档次；测试把 `.cpp` 编入 `tStateView` 驱动，配 `...ForTest()` 钩子）：`QWidget` 子类，`QStackedWidget` 承载三页（welcome/loading/error）。
  - 由 `MainWindow` 持有 `StateView* m_stateView`，parent = `m_view->viewport()`，几何 = 视口 rect，`raise()` 覆盖画布；`clear()` 时 `hide()`。
  - **为什么 MainWindow 持有而非 ImageView**：`StateView` 需 `ICoreContext`（取主题色）、最近文件、打开动作——全在 MainWindow；ImageView 无 ctx。挂到 `m_view->viewport()` 复用既有 overlay 范式（HUD 同址），ImageView 零改动、零回归面。
- 构造签名：`explicit StateView(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);`
- 三页只构建一次；`show*()` 切 `setCurrentWidget` + `show()`，`clear()` → `hide()`。

### 状态机

```
enum class StateView::Kind { None, Welcome, Loading, Error };
```

| 触发（MainWindow `onDocumentEvent` / 启动） | StateView 调用 |
|---|---|
| 启动 `restoreLastDocument` 无有效 last doc（提前返回处） | `showWelcome()` |
| `kDocumentClosed` | `showWelcome()` |
| `kDocumentLoading` | `showLoading(fileName)` |
| `kDocumentError` | `showError(fileName, message)` |
| `kDocumentOpened`（图像已显示） | `clear()`（隐藏，露出画布 + HUD） |

> Welcome/Loading/Error 三态下 HUD 必为隐藏（`onDocumentEvent` 既有逻辑已在 loading/error/closed 隐藏 HUD）；StateView 与 HUD 在实践中互斥，不抢 z 序。

## 组件与信号

`StateView` 是哑视图：所有动作经信号回传 MainWindow，MainWindow 连到既有槽。

```cpp
signals:
    void openRequested();                 // 「打开图片…」→ MainWindow::onActionOpen
    void openFolderRequested();           // 「打开文件夹…」→ MainWindow::onActionOpenFolder
    void retryRequested();                // 「重试」→ 重开最后尝试路径
    void recentActivated(const QString& path);   // 最近 chip → MainWindow::openPath
```

- **Welcome 页**：`LogoBadge`（自绘 Janus 双色圆，读 `AccentCyan`/`AccentMagenta`）+ 标题 + 虚线拖放框（提示文案）+ 「打开图片…」(primary `QPushButton`)/「打开文件夹…」+ 最近 chips 行（`setRecentFiles` 动态重建，每个为 flat `QPushButton`，文本=文件名、`toolTip`=全路径，点击 `emit recentActivated(全路径)`，上限 6）。
- **Loading 页**：`QProgressBar`（`setRange(0,0)` 忙碌态）+ 文件名 `QLabel` + 「解码中…」。
- **Error 页**：danger 标题 + errbox `QLabel`（`"%1 — %2".arg(fileName, message)`，等宽）+ 「重试」(`retryRequested`)/「打开其他图片…」(`openRequested`)。

```cpp
void setRecentFiles(const QStringList& paths);   // 仅影响 Welcome chips
void showWelcome();                              // Kind::Welcome
void showLoading(const QString& fileName);       // Kind::Loading
void showError(const QString& fileName, const QString& message);  // Kind::Error
void clear();                                    // Kind::None + hide
```

## 数据流 / MainWindow 接线

- **持有 + 定位**：MainWindow 构造里 `m_stateView = new StateView(m_ctx, m_view->viewport())`；初始几何 = 视口 rect；`raise()`；默认 `clear()`（隐藏）。视口 resize → 经 `eventFilter`（对 `m_view->viewport()` 安装）`QEvent::Resize` 时 `m_stateView->setGeometry(m_view->viewport()->rect())`。
- **信号连接**（构造里一次）：
  - `openRequested` → `onActionOpen`；`openFolderRequested` → `onActionOpenFolder`。
  - `recentActivated(path)` → `openPath(path)`。
  - `retryRequested` → `if (!m_lastOpenPath.isEmpty()) openPath(m_lastOpenPath); else onActionOpen();`。
- **最后尝试路径**：`MainWindow::openPath(path)` 起始处记 `m_lastOpenPath = path;`（新增成员），供「重试」复用。
- **最近文件喂入**：`rebuildRecentMenu()` 末尾追加 `if (m_stateView) m_stateView->setRecentFiles(m_recent ? m_recent->items() : QStringList{});`（最近变更即同步 Welcome chips）。构造里在创建 `m_recent` 后初次喂入。
- **`onDocumentEvent` 改写**（替换两处 `m_view->setPlaceholder(...)`）：
  - `kDocumentLoading`：删 `m_view->setPlaceholder("加载中…")`，改 `if (m_stateView) m_stateView->showLoading(QFileInfo(path).fileName());`。
  - `kDocumentError`：删 `m_view->setPlaceholder("无法打开此图片")`，改 `if (m_stateView) m_stateView->showError(QFileInfo(m_lastOpenPath).fileName(), message);`。
  - `kDocumentClosed`：末尾追加 `if (m_stateView) m_stateView->showWelcome();`。
  - `kDocumentOpened`：开头（设置图像后）追加 `if (m_stateView) m_stateView->clear();`。
- **启动**：`restoreLastDocument()` 改为返回 `bool`（是否发起打开）；两个提前返回点返回 `false`，`openPath` 后返回 `true`。调用处 `QTimer::singleShot(0, this, [this]{ if (!restoreLastDocument() && m_stateView) m_stateView->showWelcome(); });`——无文档恢复时显 Welcome，避免恢复路径下的欢迎闪屏。

> `ImageView::setPlaceholder` 保留（仍是其公共 API，未删，零回归）；MainWindow 不再调用它。

## 主题

- `StateView::applyTheme()`：从 `ctx->services()->get<IThemeService>()` 取 `Text/TextMuted/TextFaint/Surface/SurfaceRaised/SurfaceSunken/Hairline/HairlineStrong/AccentCyan/AccentCyanSoft/AccentCyanLine/AccentMagenta/TextOnAccent/Danger`，生成各页局部 QSS（虚线拖放框、errbox danger 边/字、徽标双色）并 `update()`。null 守卫：无 IThemeService 时退化为 QPalette 默认。
- 随主题切换刷新：覆写 `changeEvent`，于 `QEvent::StyleChange`/`QEvent::PaletteChange`（`ThemeService::apply()` 调 `qApp->setStyleSheet` 会重 polish 全部部件、投递 StyleChange）调 `applyTheme()`。标准控件（按钮/标签/进度条）由全局 `generateStyleSheet` 自动随主题，无需额外处理。
- 降级：`box-shadow`→`QGraphicsDropShadowEffect`（徽标/卡片可选）；动效 v1 暂缓（忙碌进度条用 Qt 原生动画）。

## 测试（离屏 QPA；公共 API 驱动）

新增 `tests/StateViewTest.cpp`，编入 `tStateView`（编 `StateView.cpp`，链 `janus-core`/`janus-base`/`Qt6::Widgets`/`Qt6::Test`，offscreen），构 `CoreContext` + 注册 `FakeThemeService`（仿 SettingsDialogTest/CommandPaletteTest）：

1. **三态切换 + 可见性**：`showWelcome/showLoading/showError/clear` → `currentKindForTest()` 对应；`clear()` 后 `isVisible()==false`，其余可见、且 `QStackedWidget` 当前页正确。
2. **Loading 文件名**：`showLoading("huge.tiff")` → 加载页文件名标签含 `huge.tiff`。
3. **Error 信息**：`showError("bad.psd", "解码失败")` → errbox 文本含 `bad.psd` 与 `解码失败`。
4. **最近 chips**：`setRecentFiles({a,b,c})` 后 `showWelcome()` → chip 数==3（截断验证：传 8 条 → ≤6）；chip 文本为文件名。
5. **信号**：点「打开图片…」(`QPushButton::click()`) → `QSignalSpy(openRequested)` count==1；「打开文件夹…」→ `openFolderRequested`；「重试」→ `retryRequested`；点首个最近 chip → `recentActivated` 参数==该全路径。

> 驱动方式：`...ForTest()` 钩子取当前 Kind / 各页关键控件文本 + `QPushButton::click()`（公共 API，非合成视口鼠标点击），offscreen 稳定。

## 文件清单

**新增**
- `ui/src/StateView.h` / `.cpp` — 状态视图（三页 + 自绘徽标 + 主题）。
- `tests/StateViewTest.cpp`。

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `StateView.{cpp,h}`。
- `ui/src/MainWindow.cpp` / `ui/include/janus/ui/MainWindow.h` — 成员 `m_stateView`/`m_lastOpenPath`；构造创建+定位+连接；`eventFilter` 加视口 resize 同步；`onDocumentEvent` 四分支改写；`restoreLastDocument` 返回 bool + 调用处 Welcome 兜底；`rebuildRecentMenu`/`openPath` 小改。
- `tests/CMakeLists.txt` — 注册 `tStateView`（offscreen）。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tStateView]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R StateView] --output-on-failure`（良性 `'pwsh.exe' is not recognized` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；三态触发、信号契约、主题 token、测试均具体到方法/键名。
- **一致性**：状态机表与 `onDocumentEvent` 四分支改写逐条对应；「重试」依赖 `m_lastOpenPath`，其写入点（`openPath`）已指明；Welcome chips 喂入点（构造 + `rebuildRecentMenu`）一致。
- **范围**：聚焦三态（均映射既有文档生命周期事件）；空文件夹/进度%/缩略图/spinner 明确 deferred，适合单个实现计划。
- **歧义**：「ImageView 不改、保留 setPlaceholder 但不再调用」已明确；启动 Welcome 兜底用 `restoreLastDocument` 返回 bool 避免闪屏，已指定；StateView 覆盖视口与 HUD 的互斥关系已说明。
