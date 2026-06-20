# JanusPic 信息与管理对话框三屏合并 — 属性/历史/插件统一中枢（v1）

> 设计来源：`design_handoff_januspic/JanusPic 信息与管理对话框.html` + `info.css` / `info.js`（属性 / 浏览历史 / 插件管理 三屏；第四屏「收藏夹」属插件 P02，跨边界，本轮不并）。
> 预定后续：本刀正是 `2026-06-20-properties-histogram-design.md` §v1-deferred 明确推迟的「浏览历史 / 插件管理 / 收藏夹 合并进同一对话框」。

## 目标

把三个各自独立的内核对话框 —— `ImagePropertiesDialog`（属性 + EXIF + 直方图）、`RecentHistoryDialog`（浏览历史）、`PluginManagerDialog`（插件管理）—— 合并为**单一** `InfoManagerDialog`：左导航轨（`QListWidget`）+ `QStackedWidget` 三页，对标设计稿的统一信息中枢。三类的分组 / 分桶 / 分 tier 逻辑抽成**可测纯函数** `InfoManagerModel`，页面为薄视图装配，复用既有 `HistogramView`。三处现有菜单项各自打开统一对话框并**定位到对应页**（保留肌肉记忆，零菜单膨胀）。

## 范围

### v1 包含

**`InfoManagerModel.{h,cpp}`（纯函数 + 数据结构，编入测试）**
- `groupImageProperties(fileName, ImageMetadata) -> QVector<PropertyGroup>`：「基本」组恒在且**文件名为首行**；其余按 `ExifGroup{Basic,Camera,Lens,Gps,Misc}` 五组（设计的「曝光」项随 EXIF IFD 归入「相机」组），`friendlyLabel` 中文映射（自 `ImagePropertiesDialog` 迁入）；空组不产出。
- `deriveTags(ImageMetadata, fileName) -> QStringList`：格式（扩展名大写，如 `JPEG`）+ `含 GPS`（`gpsLatitude/gpsLongitude` 非空时）。色彩空间 / 位深 metadata 无字段 → 略。
- `historyBucketOf(QDateTime, QDate today) -> HistoryBucket{Today,Yesterday,ThisWeek,Earlier}`：4 桶对齐设计——`days<=0`今天（含异常未来时间）/`==1`昨天/`2..7`本周/其余及无效→更早。
- `groupRecent(QList<RecentEntry>, QDate today) -> QVector<HistoryGroup>`：跳过空 path，组内保序；`timeText` 今/昨 `HH:mm`、本周 `ddd HH:mm`、更早 `yyyy-MM-dd HH:mm`。
- `groupPluginsByTier(QList<PluginEntry>) -> QVector<PluginGroup>`：按 `metadata.tier` 升序，标题 `Tier N`；行含 id/name/version/author/状态/enabled/error/libraryPath/category。
- `pluginStateText(PluginState) -> QString`：状态中文映射（自 `PluginManagerDialog` 迁入）。

**`InfoManagerDialog.{h,cpp}`（`QDialog`）**
- 左 `QListWidget`（`objectName="infoRail"`，行：属性 / 浏览历史 / 插件管理）+ `QStackedWidget`（`infoStack`）三页；`enum class Page{Properties,History,Plugins}` + `initialPage` 入参。
- **属性页**（`infoPropertiesPage`）：左 aside（`propAside`）= 缩略图 `propThumb`（`image.scaled(160,160,KeepAspectRatio,Smooth)`）+ 文件名 `propName` + 尺寸 `propDims`（`W × H（N.N MP）`）+ `HistogramView`（复用）+ 标签 chips `propTags`（`deriveTags`）；右主区 `propMain` = `QScrollArea` 内逐节（节头 + `QFormLayout` 键值，`mono` 行用等宽字体），数据自 `groupImageProperties`。`image.isNull()` → aside 隐藏、主区占位「无打开图像」。
- **历史页**（`infoHistoryPage`）：`QTreeWidget histList`，按桶分组（`groupRecent`），子行 名/路径(tooltip)/时间/大小(`QFileInfo::size()`，≤5 项开销可忽略)；双击文件行 → `emit openRequested(path)` + `accept()`；`histClear` 按钮 → `emit clearHistoryRequested()` + 原地清空。
- **插件页**（`infoPluginsPage`）：`QTreeWidget plugList`，按 tier 分组（`groupPluginsByTier`），子行 名/id/版本/作者/状态 + 启停 `QCheckBox`（带 `pluginId` 属性）；开关 `toggled` **即时** `IPluginManager::setPluginEnabled(id, checked)`（下次启动生效语义不变）；err 行 tooltip 显示 `error`。
- 底部单一「关闭」按钮；继承全局 `ThemeService` QSS，v1 不加 bespoke 样式，仅全标 objectName 备后续。
- signals：`openRequested(QString)`、`clearHistoryRequested()`；构造入参 `fileName, meta, image, recent, IPluginManager*, initialPage`。

**`MainWindow` 接线**
- `onImageProperties` / `onRecentHistory` / `onPluginManager` 各构造 `InfoManagerDialog`（同一套数据：当前 `fileName`/`m_currentMeta`/`doc->currentImage()` + `m_recent->entries()` + `m_pluginManager`），`initialPage` 各异；历史页 `openRequested` → 打开文件、`clearHistoryRequested` → `m_recent->clear()` + `rebuildRecentMenu()`。`onImageProperties` 去掉「无图早退」（改由属性页占位处理，使无图时仍可从其它入口开此页）。
- 删除 `ImagePropertiesDialog` / `RecentHistoryDialog` / `PluginManagerDialog` 三类及其测试；`ImageHistogram`（`HistogramView`）保留复用。

### v1 明确 deferred
- oklch 专属样式（结构优先；继承全局主题即可，仅留 objectName）。
- 属性：GPS 小地图 → 坐标文本行；色彩空间 / 位深 / 收藏★ 标签（metadata 无 / 需收藏服务）；节头图标（图标 sprite 未移植）。
- 历史：缩略图、「在文件夹中显示」（平台调用）。
- 插件：每项描述文本（`PluginMetadata` 无 desc 字段 → 以 `category` 代或空）、tier 副标题（「· 体验」非 metadata）、详情抽屉、市场 / 安装 / 更新 / 评分（无后端，见 `UI落地可行性评估`）。
- 收藏夹页（属插件 P02，跨边界）。

## 架构

```cpp
// ui/src/InfoManagerModel.h（namespace janus::ui）
struct PropertyRow   { QString key, value; bool mono = false; };
struct PropertyGroup { QString title; QVector<PropertyRow> rows; };
QVector<PropertyGroup> groupImageProperties(const QString& fileName,
                                            const janus::core::ImageMetadata& meta);
QStringList            deriveTags(const janus::core::ImageMetadata& meta, const QString& fileName);

enum class HistoryBucket { Today, Yesterday, ThisWeek, Earlier };
struct HistoryRow   { QString path, fileName, timeText, sizeText; };
struct HistoryGroup { HistoryBucket bucket; QString title; QVector<HistoryRow> rows; };
HistoryBucket          historyBucketOf(const QDateTime& when, const QDate& today);
QVector<HistoryGroup>  groupRecent(const QList<janus::core::RecentEntry>& entries, const QDate& today);

struct PluginRow   { QString id, name, version, author, category, statusText, error, libraryPath; bool enabled; };
struct PluginGroup { int tier; QString title; QVector<PluginRow> rows; };
QVector<PluginGroup>   groupPluginsByTier(const QList<janus::plugin::PluginEntry>& entries);
QString                pluginStateText(janus::plugin::PluginState state);
```

```cpp
// ui/src/InfoManagerDialog.h（namespace janus::ui）
class InfoManagerDialog final : public QDialog {
    Q_OBJECT
public:
    enum class Page { Properties, History, Plugins };
    InfoManagerDialog(const QString& fileName,
                      const janus::core::ImageMetadata& meta,
                      const QImage& image,
                      const QList<janus::core::RecentEntry>& recent,
                      janus::plugin::IPluginManager* plugins,
                      Page initialPage = Page::Properties,
                      QWidget* parent = nullptr);
signals:
    void openRequested(const QString& path);
    void clearHistoryRequested();
private:
    QWidget* buildPropertiesPage(...);  // 用 groupImageProperties/deriveTags + HistogramView
    QWidget* buildHistoryPage(...);     // 用 groupRecent
    QWidget* buildPluginsPage(...);     // 用 groupPluginsByTier；switch toggled -> setPluginEnabled
    QListWidget*    m_rail = nullptr;
    QStackedWidget* m_stack = nullptr;
};
```

## 数据流

- 属性：`MainWindow` 把 `fileName`/`m_currentMeta`/`doc->currentImage()` 传入；无图（动图/未打开）→ aside 隐藏，主区占位。
- 历史：`m_recent->entries()` → `groupRecent`；双击 → `openRequested` → 宿主打开；清空 → `clearHistoryRequested` → `m_recent->clear()`。
- 插件：`m_pluginManager->entries()` → `groupPluginsByTier`；翻开关即时 `setPluginEnabled`。

## 测试（离屏 QPA）

### `tInfoManagerModel`（纯函数，编入 `InfoManagerModel.cpp`）
1. **属性·基本恒在**：空 meta → 恰一组「基本」，首行 key=「文件名」、value=传入名。
2. **属性·EXIF 分组**：含 Camera+Gps 条目 → 产出「相机」「GPS」组且「基本」在最前；`friendlyLabel` 把 `0x010F`→「相机制造商」。
3. **属性·空组不产出**：仅 Camera 条目 → 无「镜头/GPS/杂项」组。
4. **deriveTags**：`a.JPG` + 有 `gpsLatitude` → 含 `JPEG` 与 `含 GPS`；无 GPS → 不含 `含 GPS`。
5. **historyBucketOf 边界**：今天→Today、昨天→Yesterday、3 天前→ThisWeek、8 天前→Earlier、invalid→Earlier、未来→Today。
6. **groupRecent**：混合时间 → 组序 今天/昨天/本周/更早，跳过空 path，组内保序，今天行 `timeText` 形如 `HH:mm`。
7. **groupPluginsByTier**：tier 0/1 混合 → 升序两组 `Tier 0`/`Tier 1`，组内保序，行字段映射正确。
8. **pluginStateText**：`Error`→「错误」、`Initialized`→「已启用」等。

### `tInfoManagerDialog`（控件，offscreen；编入 `InfoManagerDialog.cpp` + `InfoManagerModel.cpp` + `ImageHistogram.cpp`；用内联 `FakePluginManager : IPluginManager`）
9. **初始页定位**：`Page::History` 构造 → `infoStack` 当前页 `infoHistoryPage`，轨当前行=历史。
10. **轨切换**：选轨「插件管理」→ stack 切到 `infoPluginsPage`。
11. **属性页传图**：16×16 非空 QImage → 含 `HistogramView` 且 `histogram().total>0`；`propDims` 文本含 `16 × 16`；`propAside` 可见。
12. **属性页无图**：null image → `propAside` 隐藏、不崩（占位可见）。
13. **历史打开**：双击某文件行 → `QSignalSpy` 捕获 `openRequested` 且 path 正确；对话框 `accept`。
14. **历史清空**：点 `histClear` → 捕获 `clearHistoryRequested`；`histList` 文件行清空。
15. **插件即时落地**：翻某行开关 → `FakePluginManager::setPluginEnabled(id, 新值)` 被以正确参数调用。
16. **插件分组**：Fake 返回 tier 0/1 各一 → `plugList` 两个 tier 顶层组。

## 文件清单

**新增**
- `ui/src/InfoManagerModel.h` / `.cpp`、`ui/src/InfoManagerDialog.h` / `.cpp`
- `tests/InfoManagerModelTest.cpp`、`tests/InfoManagerDialogTest.cpp`

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `InfoManagerModel.{cpp,h}` + `InfoManagerDialog.{cpp,h}`；删 `ImagePropertiesDialog` / `RecentHistoryDialog` / `PluginManagerDialog` 六行。
- `ui/src/MainWindow.cpp` — include 改 `InfoManagerDialog.h`；`onImageProperties`/`onRecentHistory`/`onPluginManager` 改造。
- `tests/CMakeLists.txt` — 注册 `tInfoManagerModel` + `tInfoManagerDialog`（offscreen 模板）；删 `tImagePropertiesDialog` + `tRecentHistoryDialog` 两块。

**删除**
- `ui/src/ImagePropertiesDialog.{h,cpp}`、`RecentHistoryDialog.{h,cpp}`、`PluginManagerDialog.{h,cpp}`
- `tests/ImagePropertiesDialogTest.cpp`、`tests/RecentHistoryDialogTest.cpp`
- （`ImageHistogram.{h,cpp}` 保留复用；`friendlyLabel`/`bucketOf`/`timeText`/`stateText` 迁入 `InfoManagerModel`）

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "InfoManager" --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；纯函数签名、页 objectName、测试用例均具体。
- **一致性**：`InfoManagerModel`/`InfoManagerDialog`/`Page`/objectName 贯穿头/实现/接线/测试；迁入函数（`friendlyLabel`/`bucketOf`/`stateText`）来源标明；删除清单与全仓引用核验一致（仅 MainWindow + CMake + 自身 + 两旧测试 + docs）。
- **范围**：聚焦三屏合并 + 三纯函数 + 容器；主题/地图/缩略图/抽屉/市场/收藏夹明确 deferred；单计划可完成。
- **歧义**：①「本周」定义为 2..7 天（替代旧 5 桶的过去 7/30 天，对齐设计 4 桶）；②插件改为**即时落地**（单一关闭按钮，无 Cancel 回滚；下次启动生效不变）；③属性主区用 `QScrollArea`+分节 `QFormLayout`（非表格）；④插件描述用 `category` 代（metadata 无 desc）。
