# 底部缩略图条（切片 2）实现设计

> 状态：设计已在对话中评审通过（2026-05-22）
> 上游：`docs/日常看图软件_v2_插件化架构.md`（PRD「浏览」域）
> 前序：`docs/superpowers/specs/2026-05-21-kernel-browse-loop-design.md`（切片 1 浏览闭环）
> 范围：内核「浏览」域 —— 底部停靠、可隐藏的缩略图面板

---

## 1. 背景与目标

切片 1 已实现零插件浏览闭环（文件夹扫描、`←/→` 翻页、平滑缩放、最近文件、全屏）。本切片加**底部缩略图条**：让用户一眼看到当前文件夹的全部图片、点击任意一张跳转打开，并与左右翻页**双向高亮同步**。对应 PRD「浏览」域条目「缩略图面板 底部停靠 可隐藏」。

## 2. 范围

### In（本切片交付）
- 底部 `QDockWidget` 缩略图面板：横向 `QListView`（IconMode）+ 自定义 `QAbstractListModel`
- 固定缩略图尺寸（~96px 边长）
- 后台**异步解码**（`QThreadPool`）+ **LRU 缓存**（`QCache`）
- 点击缩略图跳转打开（复用 `MainWindow::openPath`）
- 与翻页**双向同步**：当前图高亮 + 居中滚动
- 可隐藏：`QDockWidget::toggleViewAction()`（视图菜单，Ctrl+T），可见状态持久化到 `IConfigStore`
- `IDirectoryNavigator` 追加 `entries()` 暴露有序路径列表

### Out（后续切片 / 插件，本切片不做）
缩略图尺寸调节（P03 插件）、嵌入式缩略图/金字塔低层快路径、视频首帧缩略图（P42）、拖拽重排 / 多选 / 右键菜单、文件名标签下置（仅 tooltip）、鸟瞰图、`QFileSystemWatcher` 文件监控、翻页预读。

## 3. 关键设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 控件 | ✅ `QListView`(IconMode 横向) + 自定义 `QAbstractListModel` | 虚拟化（只渲染可见项）+ 按需异步加载，可扩展到上千张；`QListWidget` 全量加载、不可取 |
| D2 容器 | ✅ `QDockWidget`(Qt::BottomDockArea) | 自带 `toggleViewAction` 满足"可隐藏"；匹配 PRD"底部停靠"；可持久化可见状态 |
| D3 解码 | ✅ 复用 `ICoreContext::imageSources()` | `ImageSourceRegistry::open()` 已确认线程安全（锁内取快照后解码，`QtImageSource` 用局部 `QImageReader`）；走内核解码 → 将来插件格式自动有缩略图 |
| D4 点击语义 | 单击打开（连 `clicked`，非 `currentChanged`） | 看图器惯例（IrfanView/Honeyview）；用 `clicked` 避免程序化 `setCurrentIndex` 触发回环 |

## 4. 组件与接口

### 4.1 core — `IDirectoryNavigator` 追加 `entries()`
```cpp
// 追加到接口末尾（ABI 追加式，遵守切片1 Codex 教训）
virtual QStringList entries() const = 0;   // 有序绝对路径快照
```
`DirectoryNavigator::entries()` 返回 `m_entries`。

### 4.2 ui — `ThumbnailLoader`（私有于 ui/src）
```cpp
class ThumbnailLoader : public QObject {
    Q_OBJECT
public:
    explicit ThumbnailLoader(janus::core::IImageSourceRegistry* registry,
                             QObject* parent = nullptr);
    void request(const QString& path, int edgePx);   // GUI 线程调用；在飞去重
    void clearPending();                              // 换目录时丢弃在飞登记
signals:
    void ready(const QString& path, const QImage& thumb);  // 队列连接回 GUI 线程
private:
    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QThreadPool                        m_pool;       // 限并发（如 max 4）
    QSet<QString>                      m_inFlight;   // 仅 GUI 线程访问
};
```
- 工作线程：`m_registry->open(path)` → `readFrame(0)` → `scaled(edge, edge, KeepAspectRatio, SmoothTransformation)`（QImage）→ 经 `QMetaObject::invokeMethod(this, ... Qt::QueuedConnection)` 发 `ready`。
- `QImage` 跨线程经队列连接传递（隐式共享、线程安全拷贝）。

### 4.3 ui — `ThumbnailModel`（私有于 ui/src）
```cpp
class ThumbnailModel : public QAbstractListModel {
    Q_OBJECT
public:
    ThumbnailModel(janus::core::IImageSourceRegistry* registry, QObject* parent = nullptr);
    void    setPaths(const QStringList& paths);  // 仅当与现列表不同才 begin/endResetModel
    QString pathAt(int row) const;
    int     rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
private slots:
    void onReady(const QString& path, const QImage& thumb);
private:
    QStringList                       m_paths;
    ThumbnailLoader*                  m_loader = nullptr;
    mutable QCache<QString, QPixmap>  m_cache;       // LRU，计数上限 ~512
    mutable QSet<QString>             m_requested;    // 已触发请求，防重复
    int                               m_edge = 96;
};
```
- `data(DecorationRole)`：命中 `m_cache` 返回 `QPixmap`；否则首次触发 `m_loader->request(path, m_edge)` 并返回占位图。
- `data(ToolTipRole)` 返回完整路径；`DisplayRole` 可返回文件名（或留空只显图）。
- `onReady`：`QPixmap::fromImage` 写入 `m_cache`；若 path 仍在 `m_paths`，对其行 `emit dataChanged`。
- `setPaths`：列表变化时 `clearPending` + `m_requested.clear()`，reset model（缓存保留，供同图复用）。

### 4.4 ui — `MainWindow` 改造
- 成员：`QDockWidget* m_thumbDock`、`QListView* m_thumbView`、`ThumbnailModel* m_thumbModel`。
- 构造：建 dock（BottomDockArea），内嵌 `QListView`，配置 `setViewMode(IconMode)`、`setFlow(LeftToRight)`、`setWrapping(false)`、`setMovement(Static)`、`setIconSize(96)`、`setFixedHeight(~140)`、`setSelectionMode(SingleSelection)`、`setHorizontalScrollMode(ScrollPerPixel)`、`setUniformItemSizes(true)`；`setModel(m_thumbModel)`。
- `connect(m_thumbView, &QListView::clicked, ...)` → `openPath(m_thumbModel->pathAt(index.row()))`。
- 新增 `void syncThumbnails()`：`m_thumbModel->setPaths(navigator()->entries())`（变了才重建）→ `setCurrentIndex(navigator()->index())` + `scrollTo(index, PositionAtCenter)`。在 `onDocumentEvent(opened)` 末尾调用。
- 视图菜单加 `m_thumbDock->toggleViewAction()`（文案"缩略图栏(&T)"，快捷键 Ctrl+T）。
- 可见状态：构造时读 `config()->get("ui/thumbStripVisible", true)` 设初值；`connect(m_thumbDock, &QDockWidget::visibilityChanged, ...)` 写回 config。

## 5. 数据流
打开 / 翻页 → `document.opened` → `syncThumbnails()`：列表变则重建条 → 高亮当前并居中滚动；视图滚动时 `data(DecorationRole)` 懒触发解码 → `ready` 异步回来 → `dataChanged` 局部刷新该格；点击缩略图 → `openPath` → 事件回流再高亮（`clicked` 不触发回环）。

## 6. 线程与缓存
- `ThumbnailLoader::m_pool` 限并发（如 4）；`request` 在 GUI 线程登记 `m_inFlight` 去重，工作线程解码，`ready` 经队列连接回 GUI。
- `onReady` 移除 `m_inFlight`；若 path 已不在当前列表则丢弃（换目录场景）。
- `QCache<QString,QPixmap>` 计数型 LRU（~512），限内存；换目录不清缓存（同图秒出）。

## 7. 错误与边界
- 解码失败（`open` 返回 null 或 `readFrame` 空）→ 不发 `ready`，该格保留占位图，不崩。
- 换目录 → 旧在飞结果按"路径不在列表"丢弃。
- 空目录 → 空条（rowCount 0）。
- `currentImage` 与缩略图相互独立解码；缩略图是降采样副本，不影响主视图精度。

## 8. 测试
- `DirectoryNavigator::entries()` 加 Qt Test 用例（核心、可单测：返回与翻页一致的有序列表）。
- `ThumbnailModel` / `ThumbnailLoader` / 缩略图条 = **手动验收**（UI + 异步线程，与切片1 UI 部分一致）。

## 9. 受影响文件
**新增**：`ui/src/ThumbnailLoader.{h,cpp}`、`ui/src/ThumbnailModel.{h,cpp}`
**修改**：`core/include/janus/core/IDirectoryNavigator.h`、`core/src/DirectoryNavigator.{h,cpp}`（+entries）、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`（dock+model+sync+persist）、`ui/CMakeLists.txt`（登记新源）、`tests/DirectoryNavigatorTest.cpp`（+entries 用例）

## 10. 验收标准
零插件、Debug 下：
1. 打开文件夹 → 底部出现缩略图条，缩略图**逐步异步出现**（不卡 UI）。
2. `←/→` 翻页 → 缩略图条当前项**高亮并居中滚动**同步。
3. 点击某缩略图 → 主视图跳转到该图，条高亮随之更新。
4. Ctrl+T（或视图菜单）切换缩略图栏显隐；重启应用保持上次显隐状态。
5. 大目录（数百张）滚动流畅，内存不无限增长（LRU 生效）。
6. `DirectoryNavigator::entries()` 单测通过；既有 13 个用例不回归。
7. 构建绿；`sample-hello` 仍加载、插件菜单注入不受影响。
