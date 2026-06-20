# JanusPic 对比选片 — 多图并排比对窗口（v1）

> 设计来源：`design_handoff_januspic/JanusPic 对比选片.html` + `compare.css` / `compare.js`（A/B/C/D 槽位、2 联 / 4 联 / A·B 滑块、评级/采用淘汰/最佳、胶片条、同步缩放）。

## 目标

新增看图态「对比选片」窗口：把当前文件夹的若干候选图**并排**显示（2 联 / 4 联），同步缩放比对，点胶片条把任一候选载入「活动窗格」。完全对标既有**幻灯片**的工程形态——`CompareController`（纯状态 + 几何，可单测）+ `CompareWindow`（`Qt::Window`，解码/绘制/胶片条，复用 `ThumbnailModel`）+ `MainWindow` 菜单启动。

## 范围

### v1 包含
- **`CompareController`（纯状态 QObject + 纯几何自由函数，编入测试）**
  - `start(candidates, startIndex)`：槽位初始化 `slots[i] = (startIndex + i) % count`（少图时回绕）。
  - `setMode(CompareMode{Two,Four})`：`paneCount()` 2↔4，切换后钳 `active < paneCount()`。
  - `setActivePane(i)` / `cycleActivePane()`（`(active+1)%paneCount`）/ `loadIntoActivePane(candIndex)`（`slots[active]=candIndex`）/ `setZoom(percent)`（钳 `[50,400]`）。
  - getters：`mode/paneCount/candidateCount/activePane/zoom/candidateAt(pane)/pathForPane(pane)`；信号 `changed()`。
  - `computeCompareRects(QSize viewport, int paneCount, int gap) -> QVector<QRect>`：2→左右 1×2 等分、4→2×2 等分，行优先（0=左上…3=右下），含 gap，互不重叠、不越界。
- **`CompareWindow`（`QWidget`(`Qt::Window`)）**
  - 构造 `(IImageSourceRegistry* sources, const QStringList& paths, int startIndex, parent)`，内建 `CompareController`。
  - 画布 `paintEvent`：`computeCompareRects` 切窗格；每格解码（`sources->open(path)->readFrame(0)`，按 candidateIndex 缓存）按 `KeepAspectRatio × zoom/100` 居中绘制；活动窗格描 accent 边；左上角文件名标签；空槽占位。
  - 点画布窗格 → `setActivePane(命中格)`；`1/2` 键切 2/4 联，方向键 `cycleActivePane`，`Esc` 关闭。
  - 顶/底浮条：`2 联 / 4 联` 段选 + 缩放 `− / % / +`（同步全窗格）。
  - **胶片条**：底部横向 `QListView`(IconMode) + 复用 `ThumbnailModel(sources).setPaths(candidates)`；点某项 → `loadIntoActivePane(row)`。
  - `controllerForTest()` 暴露控制器供单测。
- **`MainWindow` 接线**：View 菜单「对比选片」→ `onCompare()`：`paths = navigator()->entries()`、`startIndex = navigator()->index()`；`<2` 张时状态栏提示并返回；惰性 `m_compare`（`WA_DeleteOnClose`，已存在则 `raise/activate`），`show()`（普通大窗，非全屏）。

### v1 明确 deferred
- 评级 / 收藏★ / 采用·淘汰 / 最佳 及其**落库**（需新评分模型，留 v2）。
- **A·B 滑块对比**（`clip-path` 分屏自绘，中等工作量，留 v2）。
- 独立（非同步）缩放、每格 EXIF 行、胶片条槽位徽标 A/B/C/D、过场动画。
- 主题样式：继承全局 `ThemeService`，v1 仅内联深底 + accent 边（同幻灯片做法），不做专属 QSS。

## 架构

```cpp
// ui/src/CompareController.h（namespace janus::ui）
enum class CompareMode { Two, Four };

class CompareController : public QObject {
    Q_OBJECT
public:
    explicit CompareController(QObject* parent = nullptr);
    void start(const QStringList& candidates, int startIndex);
    void setMode(CompareMode m);
    void setActivePane(int pane);
    void cycleActivePane();
    void loadIntoActivePane(int candidateIndex);
    void setZoom(int percent);                 // 钳 [kMinZoom=50, kMaxZoom=400]

    CompareMode mode() const { return m_mode; }
    int     paneCount() const { return m_mode == CompareMode::Four ? 4 : 2; }
    int     candidateCount() const { return int(m_candidates.size()); }
    int     activePane() const { return m_active; }
    int     zoom() const { return m_zoom; }
    int     candidateAt(int pane) const;       // m_slots[pane]，越界 -1
    QString pathForPane(int pane) const;        // candidates[slots[pane]]，无则 {}
signals:
    void changed();
private:
    QStringList  m_candidates;
    QVector<int> m_slots;          // 固定 4 槽；仅前 paneCount() 有效
    int          m_active = 0;
    CompareMode  m_mode = CompareMode::Two;
    int          m_zoom = 100;
};

// 纯几何（自由函数）：viewport 等分为 paneCount 个窗格，gap 间隔。
QVector<QRect> computeCompareRects(QSize viewport, int paneCount, int gap);
```

```cpp
// ui/src/CompareWindow.h（namespace janus::ui）
class CompareWindow : public QWidget {
    Q_OBJECT
public:
    CompareWindow(janus::core::IImageSourceRegistry* sources,
                  const QStringList& paths, int startIndex, QWidget* parent = nullptr);
    CompareController* controllerForTest() const { return m_ctrl; }
protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;   // 点窗格设活动
private:
    QImage decodeCandidate(int candidateIndex);    // open->readFrame(0)，按 index 缓存
    janus::core::IImageSourceRegistry* m_sources = nullptr;
    CompareController* m_ctrl = nullptr;
    ThumbnailModel*    m_stripModel = nullptr;
    QListView*         m_strip = nullptr;
    QHash<int, QImage> m_decoded;                  // candidateIndex -> 解码图
};
```

## 数据流

- 启动：`MainWindow::onCompare` 取 `navigator()->entries()` + `index()` → `CompareWindow(imageSources(), paths, idx)`。
- 载图：胶片条 `clicked(row)` → `m_ctrl->loadIntoActivePane(row)` → `changed()` → `update()`（重绘活动窗格）。
- 缩放/模式：浮条按钮 → controller setter → `changed()` → `update()`。

## 测试（离屏 QPA；解码用 `CoreContext::registerBuiltinImageSources`）

### `tCompareController`（纯函数 + 状态，编入 `CompareController.cpp`；GUILESS）
1. **start 槽位初始化**：6 候选、startIndex=2、默认 Two → `paneCount()==2`、`candidateAt(0)==2`、`candidateAt(1)==3`、`activePane()==0`、`zoom()==100`。
2. **setMode 扩展**：Four → `paneCount()==4`、`candidateAt(2)==4`、`candidateAt(3)==5`。
3. **setMode 收缩钳 active**：先 `setActivePane(3)` 再 `setMode(Two)` → `activePane() < 2`。
4. **loadIntoActivePane**：`setActivePane(1)` + `loadIntoActivePane(5)` → `candidateAt(1)==5`、`pathForPane(1)` 末尾匹配第 5 候选。
5. **cycleActivePane 回绕**：Two 下 0→1→0。
6. **setZoom 钳位**：`setZoom(5)` → 50；`setZoom(9999)` → 400。
7. **computeCompareRects 2 联**：viewport 800×600、gap 8 → 2 矩形等宽、全高、`r1.left() >= r0.right()`、并集不越界。
8. **computeCompareRects 4 联**：→ 4 矩形 2×2，等尺寸，互不重叠。

### `tCompareWindow`（控件冒烟，offscreen；编入 `CompareWindow/CompareController/ThumbnailModel/ThumbnailLoader`）
9. **构造与默认**：3 张临时 PNG、startIndex=0 → `controllerForTest()->paneCount()==2`、`candidateCount()==3`；胶片条 `findChild<QListView*>("compareStrip")` 的 model `rowCount()==3`。
10. **模式切换**：经控制器 `setMode(Four)` → `paneCount()==4`，窗口不崩（`update()`）。
11. **载图改活动窗格**：`setActivePane(1)` + `loadIntoActivePane(2)` → `pathForPane(1)` 指向第 3 张。
12. **解码接通**：构造后 `decodeCandidate(0)` 返回非空（真实 PNG 经 builtin sources 解码）。

## 文件清单

**新增**
- `ui/src/CompareController.h` / `.cpp`、`ui/src/CompareWindow.h` / `.cpp`
- `tests/CompareControllerTest.cpp`、`tests/CompareWindowTest.cpp`

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `CompareController.{cpp,h}` + `CompareWindow.{cpp,h}`。
- `ui/include/janus/ui/MainWindow.h` — 加 `onCompare()` 槽 + `class CompareWindow;` 前置 + `CompareWindow* m_compare` 成员。
- `ui/src/MainWindow.cpp` — `#include "CompareWindow.h"`；`buildMenus` 加「对比选片」；实现 `onCompare`。
- `tests/CMakeLists.txt` — 注册 `tCompareController`（GUILESS）+ `tCompareWindow`（offscreen + opencv bin 在 PATH，同 `tSlideshowWindow`）。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Compare" --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；控制器/几何/窗口/接线/测试均具体到方法与 objectName。
- **一致性**：`CompareController`/`CompareMode`/`computeCompareRects`/`CompareWindow`/`controllerForTest`/objectName(`compareStrip`) 贯穿头/实现/接线/测试；与幻灯片同构（`*Controller` 纯状态 + `*Window` 解码绘制 + MainWindow 惰性成员 + `nav->entries()/index()` 启动），降低集成风险。
- **范围**：聚焦 2/4 联 + 同步缩放 + 胶片条载图；评级/落库、A·B 滑块、独立缩放、槽位徽标明确 deferred；单计划可完成。
- **歧义**：①缩放为「fit×百分比」叠加（100=fit），范围 [50,400]，**v1 全窗格同步**；②槽位初始化用 `(startIndex+i)%count`（少于 paneCount 时回绕重复，可接受）；③启动需 `≥2` 候选，否则状态栏提示返回；④胶片条复用 `ThumbnailModel`（与主窗缩略图条同源）。
