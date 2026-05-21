# 内核浏览闭环（切片 1）实现设计

> 状态：已评审通过（2026-05-21）
> 上游文档：`docs/日常看图软件_v2_插件化架构.md`（PRD v2.0）、`-distillate.md`
> 范围：v2.0 内核「浏览 + 渲染」域的第一个**可用**切片（紧凑闭环）

---

## 1. 背景与目标

现有脚手架（`base / plugin-sdk / core / ui / app / plugins`）与 PRD 分层一致，构建为绿：
- 能用 `QtImageSource`（`QImageReader`，已开 `setAutoTransform`）解码 Qt 支持的格式；
- `DocumentSession.open()` 解码出一张 `QImage`，并在 `EventBus` 发 `document.opened/closed/error`；
- `MainWindow` 用 `QLabel + QScrollArea` 显示，已接 `EventBus` 与 `CommandRegistry`（插件可注入菜单）；
- `PluginManager` 能扫 `plugin.json` 并动态加载 in-process DLL；`sample-hello` 可加载。

但作为「日常看图软件」尚不可用：**不能浏览整个文件夹、无平滑缩放/拖拽、无最近文件、画布是死胡同**（`QLabel.scaled()` 每次重缩放整图、无平移、无叠加层模型）。

**本切片目标**：零插件下，把内核做成一个顺手的日常看图器——打开文件或文件夹后用方向键浏览整个文件夹，滚轮以指针为中心平滑缩放，拖拽平移，适应窗口 / 实际大小 / 全屏，并记住最近文件。对应 PRD 成功标准「内核可单独运行，无任何插件也能打开图片」与迁移原则「先升地基」。

## 2. 范围

### In（本切片交付）
- 文件夹扫描 + 排序（按文件名，数字感知 + 不区分大小写）
- 左右键翻页（**环绕**）；Home/End 到首 / 末
- 看图画布升级为 `QGraphicsView`：滚轮缩放（**指针锚定**）、拖拽平移
- 适应窗口（Ctrl+0）、实际大小（Ctrl+1）、放大 / 缩小（Ctrl+± / 滚轮）、全屏（F11，Esc 退出）
- 打开文件（Ctrl+O）、打开文件夹（Ctrl+Shift+O，打开其首张）
- 最近文件菜单（上限 **5**，持久化）
- 拖拽文件 / 文件夹到窗口打开
- 状态栏信息 + 窗口标题
- `DirectoryNavigator`、`RecentFiles` 的 Qt Test 单元测试（建立 `tests/` 基线）

### Out（留待后续切片，本切片不做）
缩略图条、鸟瞰图、`QFileSystemWatcher` 文件监控、翻页预读相邻帧缓存、GB 级金字塔渲染 + LRU 瓦片缓存、动画（GIF/WebP 多帧，本切片仅显示**第 0 帧**）、会话恢复、JSON 主题、i18n、OpenCV/libtiff/RAW 图像源、自动跳过损坏图。

## 3. 关键设计决策

### D1 — 看图画布用 `QGraphicsView`（已选）

| 方案 | 取舍 |
|---|---|
| **A ✅ 选定** | `QGraphicsView` + `QGraphicsScene` + `QGraphicsPixmapItem`。变换缩放、`AnchorUnderMouse` 指针锚定、`ScrollHandDrag` 平移、`fitInView` 适应皆开箱即得；与上一代 SciMed `PyramidImageViewer` 同款场景图模型；后续鸟瞰图（同 scene 第二个 view）、拾色器 / 放大镜 / 标注（`QGraphicsItem`）天然接入。 |
| B | 自绘 `QWidget` + `paintEvent`。控制力最强、便于将来瓦片渲染直接绘制；但现在要手写缩放 / 平移 / 叠加层命中测试。留给金字塔渲染器真正落地时再考虑。 |
| C | 保留 `QLabel` 加缩放/平移。改动最小但是死胡同，下一切片就要拆掉。否决。 |

**不阻塞未来金字塔渲染**：渲染器落地时改为自绘 `QGraphicsItem` 画瓦片，或用 `IPyramidViewer` 包裹本 view —— 同一接缝。

### D2 — 接口归属
- `IDirectoryNavigator` 归 **core**，由 `CoreContext` 持有；**新增 `ICoreContext::navigator()`**。理由：浏览是内核域，后续 P01 排序 / P04 搜索 / P09 历史插件都要用它。该方法为追加项，对插件无破坏（`ICoreContext` 仅由 `CoreContext` 实现，插件只持有指针调用）。
- `viewer()`（`IPyramidViewer`）**本切片暂不挂上 `ICoreContext`**：尚无消费者，且需要 ui→core 反向注入。待鸟瞰图 / 拾色器出现时再加。`ImageView` 先实现 `IPyramidViewer` 契约，零成本面向未来。
- `RecentFiles` 归 **core**（纯逻辑、可单测），由 `MainWindow` 用 `ctx->config()` 构造；**暂不挂 `ICoreContext`**（P09 历史是另一个更重的插件，与之无关）。

### D3 — 默认打开显示模式
每次打开一张图：图尺寸大于视口 → 适应窗口；否则 → 实际大小（1:1）。会话级记忆缩放留待「会话」域。

## 4. 组件与接口

### 4.1 `core` — 新增 `IDirectoryNavigator` / `DirectoryNavigator`
```cpp
// core/include/janus/core/IDirectoryNavigator.h
namespace janus::core {
class JANUS_CORE_API IDirectoryNavigator {
public:
    virtual ~IDirectoryNavigator() = default;
    // 以 seedPath（文件或目录）为基准扫描所在目录，建立排序后的图片列表，
    // 把游标定位到 seed（目录则定位首张）。返回是否至少有一张可显示图片。
    virtual bool    setCurrent(const QString& seedPath) = 0;
    virtual QString next()        = 0;   // 移动游标到下一张并返回其路径（环绕）；空列表返回 {}
    virtual QString previous()    = 0;
    virtual QString first()       = 0;
    virtual QString last()        = 0;
    virtual QString currentPath() const = 0;
    virtual int     index()       const = 0;   // 当前游标下标；空列表为 -1
    virtual int     count()       const = 0;
};
}
```
- 实现 `DirectoryNavigator`（私有于 `core/src/`）构造时注入 `IImageSourceRegistry*`，扫描时以其 `supportedExtensions()` 为过滤器（将来插件新增的格式自动纳入浏览）。
- 排序用 `QCollator`（`setNumericMode(true)`、`setCaseSensitivity(Qt::CaseInsensitive)`），保证 `img2.png` 排在 `img10.png` 前。
- 列表为 `setCurrent` 时的快照（无文件监控，下一切片补）。

### 4.2 `core` — 新增 `RecentFiles`
```cpp
// core/include/janus/core/RecentFiles.h
namespace janus::core {
class JANUS_CORE_API RecentFiles {
public:
    explicit RecentFiles(janus::base::IConfigStore* config, int maxItems = 5);
    void        add(const QString& path);  // MRU 置顶、去重、截断到 maxItems、立即持久化
    QStringList items() const;             // 由近到远
    void        clear();
};
}
```
- 持久化经 `IConfigStore`（QSettings 背书）。键名形如 `recentFiles`。
- 去重以规范化绝对路径比较；不存在的路径在读取展示时仍保留（点击若失效再走 `document.error`）。

### 4.3 `core` — `ICoreContext` / `CoreContext` 改动
- `ICoreContext` 追加：`virtual IDirectoryNavigator* navigator() const noexcept = 0;`
- `CoreContext::Impl` 增 `DirectoryNavigator navigator{&imageSources};` 成员并实现 `navigator()`。

### 4.4 `ui` — 新增 `ImageView`（私有于 `ui/src/`）
```cpp
// ui/src/ImageView.h
namespace janus::ui {
class ImageView : public QGraphicsView, public janus::core::IPyramidViewer {
    Q_OBJECT
public:
    explicit ImageView(QWidget* parent = nullptr);
    void setImage(const QImage& img);   // 替换当前图，按 D3 默认模式应用
    void clearImage();
    void fitToWindow();                 // 模式 -> Fit
    void actualSize();                  // 模式 -> Actual（1:1）
    void zoomIn();                      // 模式 -> Free
    void zoomOut();
    // IPyramidViewer
    QSize   imageSize() const noexcept override;
    qreal   zoom()      const noexcept override;
    void    setZoom(qreal factor)       override;
    QPointF center()    const noexcept  override;
    void    setCenter(QPointF pt)       override;
signals:
    void zoomChanged(qreal factor);
protected:
    void wheelEvent(QWheelEvent*)   override;   // 指针锚定缩放
    void resizeEvent(QResizeEvent*) override;   // Fit 模式下随窗口重适应
private:
    enum class Mode { Fit, Actual, Free };
    // QGraphicsScene* + QGraphicsPixmapItem*；缩放钳制 [kMinZoom, kMaxZoom]（约 0.02x~64x）
};
}
```
- 渲染开 `SmoothPixmapTransform`；`setTransformationAnchor(AnchorUnderMouse)`、`setDragMode(ScrollHandDrag)`。
- `setImage` 后按 `Mode` 应用；`Fit` 模式 `resizeEvent` 重新 `fitInView`。

### 4.5 `ui` — `MainWindow` 改造
- 中央控件 `QLabel/QScrollArea` → `ImageView`（私有持有）。
- **文件菜单**：打开（Ctrl+O）、打开文件夹（Ctrl+Shift+O）、最近文件（子菜单 ≤5 + 「清除」）、退出。
- **浏览**：←/→ 上一张 / 下一张，Home/End 首 / 末（经 `ctx->navigator()` 取路径 → `ctx->document()->open()`）。
- **视图**：适应窗口（Ctrl+0）、实际大小（Ctrl+1）、放大 / 缩小（Ctrl+± ），全屏 F11、Esc 退全屏（全屏时隐藏菜单栏 + 状态栏，退出还原）。
- **拖放**：`dragEnterEvent/dropEvent` 接受单个图片文件或文件夹。
- **状态栏**：`名称 — 宽×高 — 第 N/共 M — 缩放%`；订阅 `ImageView::zoomChanged` 刷新缩放百分比。
- 保留既有 `EventBus`（`document.*`）订阅与 `CommandRegistry` 装配逻辑不动。

## 5. 数据流

**打开（文件 / 文件夹 / 最近 / 拖放）**
1. `navigator()->setCurrent(path)`（扫描目录，定位游标）。
2. `document()->open(navigator()->currentPath())`。
3. `DocumentSession` 解码 → 发 `document.opened {path}`。
4. 既有 `onDocumentEvent(opened)` → `imageView->setImage(document()->currentImage())`（按 D3 默认模式）→ 更新标题 / 状态栏 → `RecentFiles::add(path)` → 重建最近文件菜单。

**翻页**：←/→ → `path = navigator()->next()/previous()` → `document()->open(path)` → 同上事件流。

**缩放 / 平移**：完全在 `ImageView` 内（滚轮 / 拖拽），经 `zoomChanged` 反映到状态栏。

## 6. 错误处理与边界
- 解码失败 → 既有 `document.error` → 状态栏提示（不变）。游标停在已移动位置（自动跳过损坏图留待后续）。
- 空文件夹 / 仅一张：next/prev 为空操作（环绕回自身）。
- 目录在 `setCurrent` 后变化：列表为快照，不实时刷新（文件监控属下一切片）。
- GIF/WebP：仅显示第 0 帧（动画为后续独立项）。

## 7. 测试策略
- **Qt Test**（`QtTest`，随 Qt 自带，无新依赖）覆盖纯逻辑：
  - `DirectoryNavigator`：扫描过滤、`QCollator` 数字感知排序、定位、环绕翻页、空 / 单元素、目录 seed。
  - `RecentFiles`：MRU 置顶、去重、截断到上限、持久化往返（用临时 `IConfigStore`）。
- `ImageView` / `MainWindow` 为 UI，走**手动运行验收**（见 §9）。
- 建立 `tests/` 目录与 CMake 目标，作为 PRD Phase A 测试基线起点（GoogleTest 待后续随 vcpkg 决策再引入）。

## 8. 受影响文件与构建改动
**新增**
- `core/include/janus/core/IDirectoryNavigator.h`、`core/src/DirectoryNavigator.{h,cpp}`
- `core/include/janus/core/RecentFiles.h`、`core/src/RecentFiles.cpp`
- `ui/src/ImageView.{h,cpp}`
- `tests/CMakeLists.txt`、`tests/DirectoryNavigatorTest.cpp`、`tests/RecentFilesTest.cpp`

**修改**
- `core/include/janus/core/ICoreContext.h`（加 `navigator()`）、`core/src/CoreContext.cpp`（持有并实现）
- `core/CMakeLists.txt`、`ui/CMakeLists.txt`（按现有写法登记新源文件）
- `ui/src/MainWindow.cpp`、`ui/include/janus/ui/MainWindow.h`（画布替换 + 动作 + 拖放）
- 根 `CMakeLists.txt`（`enable_testing()` + `add_subdirectory(tests)`）；`tests` 链接 `Qt6::Test`（根需 `find_package(Qt6 ... Test)`）

## 9. 验收标准
零插件、Debug 构建下：
1. 启动 → 打开图片 / 文件夹 → ←/→ 可浏览该文件夹**全部**图片，Home/End 跳首末。
2. 滚轮以**指针为中心**平滑缩放；按住拖拽平移；Ctrl+0 适应、Ctrl+1 实际、Ctrl+± 缩放。
3. F11 进 / 退全屏（隐藏并还原菜单栏 + 状态栏）。
4. 最近文件菜单出现已开文件（≤5），点击可重开；重启后仍在。
5. 拖拽文件 / 文件夹到窗口可打开。
6. 状态栏显示 `名称 — 宽×高 — 第 N/共 M — 缩放%`。
7. `DirectoryNavigator`、`RecentFiles` 单测全过。
8. 构建保持绿；`sample-hello` 仍能加载、插件菜单注入不受影响。

## 10. 现状与 PRD 差异（非本切片阻塞，待后续决策）
- **Qt 版本**：PRD 锁 6.7 LTS，实际构建用本机 6.10.1。
- **依赖来源**：PRD 要求 vcpkg，实际用本地预编译 `3rdparty/`（且 OpenCV 因 CUDA 12.8 依赖默认 `JANUS_USE_OPENCV=OFF`）。
- **EXIF 库**：PRD 要 exiv2，`3rdparty/` 里是 `libexif`（仅 EXIF 插件落地时相关）。
