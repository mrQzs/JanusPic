# 片F5（P24）Before/After 对比滑块 —— 看图态泛化

> 差距清单 F03【规划 P24】：编辑时左右拖动分界线对比原图/结果。
> 复用件：`splitXForCanvas`/`splitPercentForX`（`janus::ui` 自由函数，已被对比选片 v3 覆盖测试）+ `CompareWindow::paintSlider` 的「整幅铺底 + clip 一侧 + 分割线」画法。
> 承接 片F3(P30 剪贴板)、片F4(P31 壁纸)——本片编号 F5，功能 P24。

## 决策（已与用户确认）

1. **渲染=跟随缩放平移**：原图在 `ImageView` 变换内绘制（`drawForeground`，场景坐标），
   对比随当前缩放/平移联动；放大到 300% 审片时两侧同为 300%、像素严丝合缝。
   分界抓手在**视口层**恒定粗细（`setWorldMatrixEnabled(false)`）。
2. **范围=最小可用先落地（片F5a）**：仅竖直分界滑块 + 「打开时原图 vs 当前编辑结果」对比 +
   拖动揭示。入口挂视图菜单 + 快捷键（仅有编辑历史时可用）。
   **明确 deferred**：水平滑块 / 淡入淡出对比 / 任意两张图（非编辑前后）。

## 语义

- **原图（before）** = 撤销栈基态 `EditUndoStack` 的 `states[0]`——即当前图**打开时**的帧
  （`openCurrent` 里 `m_undoStack->reset(currentImage())` 建立）。源空间保留，位深不降。
- **结果（after）** = `ImageView` 当前显示帧（`m_item` 的 pixmap，已按显示朝向变换 + 降 8）。
- 分界线左侧显示 before、右侧显示 after。after 由基类正常全幅绘制，drawForeground 只在
  **左半叠加 before**（与 CompareWindow「A 铺底 + B 右半 clip」等效，左右语义对调）。
- 可用性：`m_undoStack->canUndo()`（游标 > 0 ⟺ 当前帧不同于基态）且文档打开。
  历史耗尽（撤到底/换图/关文档）→ 动作置灰并自动关对比。

## 架构

### `EditUndoStack`（增量）
```cpp
QImage baseState() const;        // states.first()（空栈→null）；供 MainWindow 取「原图」
bool   originalRetained() const; // 开图原帧是否仍在栈底(预算逐出会丢弃 states[0])
```
> **Codex 复核高危 1**：预算逐出 `removeFirst()` 会丢弃 `states[0]`（开图原帧），此后
> `baseState()` 返回最老留存历史帧而非原图，而 `canUndo()` 仍为真。以 `m_baseEvicted`
> 记逐出，`originalRetained()` 转假；MainWindow 据此把「前后对比」置灰——**原图已丢弃则
> 禁用对比，绝不拿错误 before 冒充原图**（内存诚实：不常驻额外整帧）。

### `ImageView`（增量）
看图画布补一层「对比叠加」态。几何复用 `splitPercentForX`/`splitXForCanvas`（视口矩形 + 百分比）。
```cpp
// 公共 API
void  setCompareBefore(const QImage& beforeSource);  // 源空间原图；null 清除
void  setCompareEnabled(bool on);
bool  compareEnabled() const noexcept;
bool  compareActive()  const noexcept;   // enabled && before 非空 && 有当前帧
void  setCompareSplit(int percent);      // 钳 [0,100]，默认 50
int   compareSplit()   const noexcept;
protected:
    void drawForeground(QPainter*, const QRectF&) override;   // 叠 before + 分界抓手
    // mousePress/Move/Release：compareActive 时抓手近旁左键拖动改 split（远离仍可平移）
private:
    void rebuildCompareBefore();   // before 源 → 降8 + 当前朝向缓存（setCompareBefore/换朝向时）
    QImage m_compareBeforeSource;  // 源空间原图（真值）
    QImage m_compareBeforeDisplay; // 显示缓存（降8 + orientedCopy，避免逐帧重算）
    bool   m_compareEnabled = false;
    int    m_compareSplit   = 50;
    bool   m_draggingCompare = false;
```
- **绘制**（`drawForeground`）：`seamX = splitXForCanvas(viewport, split)`；
  before 在场景坐标绘于 (0,0)（与 `m_item` 对齐），clip 到 `sceneX ≤ mapToScene(seamX)`；
  分界线 + 圆抓手 + 「原图/结果」角标在视口坐标绘（恒定尺寸，抓手半径按字体度量自适应）。
  接缝色取主题 `AccentCyan`，兜底 `#1ca2c3`（对齐 CompareWindow）。
- **朝向联动**：`applyOrientation` 时若对比活动则 `rebuildCompareBefore()`（before 随之旋转，保持对齐）。
- **异尺寸**（裁剪/缩放编辑后 before≠after）：before 左上对齐绘制，轻微错位可接受（同 v3 设计）。
- **清理**：`clearImage()`（关文档）清空对比源并关态；`setImage()`（换帧/撤销重做）**不动**对比态。

### `MainWindow`（增量）
```cpp
QAction* m_beforeAfterAct = nullptr;         // 视图 ▸ 前后对比（objectName actBeforeAfter）
void onBeforeAfterToggled(bool on);          // toggled 槽
void refreshBeforeAfterAction();             // 可用/勾选态联动（并入 refreshUndoActions 调用）
```
- 建菜单：视图菜单加 checkable「前后对比」，默认快捷键 `\`（Lightroom 惯例，无冲突），
  `addAction` 使全屏隐藏菜单时仍生效，初始置灰。
- `onBeforeAfterToggled(on)`：on 且可用 → `setCompareBefore(baseState())` + `setCompareEnabled(true)`；
  否则 `setCompareEnabled(false)`。
- `refreshBeforeAfterAction()`：`avail = undoStack->canUndo() && document 打开`；
  置灰同步；不可用且当前勾选 → 静默取消勾选 + 关对比 + 清 before。并入 `refreshUndoActions()`
  末尾调用，天然随编辑/撤销/换图/关文档全生命周期联动（`openCurrent`/`applyImage`/关文档均已调它）。

## 数据流

- 开对比：菜单/`\` → `onBeforeAfterToggled(true)` → view 取基态原图 + 启用 → 重绘叠加。
- 拖动：抓手近旁 press/move → `setCompareSplit(splitPercentForX(viewport, x))` → `viewport()->update()`。
- 编辑：`applyImage` 换 after → after 自动更新，before(基态)不变，对比持续有效。
- 撤到底/换图/关文档：`reset`/`clear` → `refreshUndoActions` → `refreshBeforeAfterAction` 关态置灰。

## 测试（离屏合成鼠标不可靠 → split 数学靠纯函数，窗口层验状态 + 不崩）

### `tEditUndoStack`（既有 8 用例不动，+2）
- `baseStateReturnsOriginalAcrossEdits`：`reset(blue)` → `baseState()==blue`；push(red) 后仍 blue；
  undo 后仍 blue；`clear()` 后 `baseState().isNull()`。
- `originalRetainedUntilBaseEvicted`（Codex 高危 1 回归）：600B 预算连推四编辑触发逐出后
  `canUndo()` 仍真但 `originalRetained()` 转假、`baseState()!=blue`；`reset` 换图后又真。

### `tImageViewCompare`（新，直接编入 ImageView.cpp + AerialOverlay.cpp + CompareController.cpp）
1. `defaultsOff`：`compareEnabled()==false`、`compareActive()==false`、`compareSplit()==50`。
2. `splitClamps`：`setCompareSplit(-5)→0`、`150→100`、`60→60`。
3. `activeRequiresBeforeAndImage`：仅 `setCompareEnabled(true)`（无 before/无图）→ `compareActive()==false`；
   `setImage` + `setCompareBefore(nonnull)` + enable → `compareActive()==true`。
4. `paintSmokeDoesNotCrash`：置图 + before + enable 后 `grab()` 不崩（走 drawForeground），
   split 取 0/50/100 各绘一次。
5. `clearImageResetsCompare`：active 后 `clearImage()` → `compareActive()==false`、`compareEnabled()==false`。
6. `setBeforeNullClears`：`setCompareBefore(QImage())` → `compareActive()==false`。
7. `orientationKeepsActive`：active 后 `rotateRight()` → 仍 `compareActive()`、`grab()` 不崩（before 缓存重建）。
8. `beforeCacheRealignsAfterRotateThenSetImage`（Codex 高危 2 回归）：`rotateRight()` 后两者同为 150×200；
   `setImage`（模拟撤销/重做复位朝向）后 before 缓存重建回 200×150，与 after 尺寸恒等。

### `tMainWindowUndo`（既有 7 用例不动，+2；经 `actBeforeAfter`/`IImageEditUiService` 观察）
- `beforeAfterActionFollowsHistory`：开图无编辑 → `actBeforeAfter` 置灰；`applyImage` 后启用；
  `trigger()` → `isChecked()`；`undoAct->trigger()` 撤到底 → `actBeforeAfter` 置灰且 `!isChecked()`。
- `switchingImageResetsBeforeAfter`：`applyImage` + 勾选 → 换图 → `actBeforeAfter` 置灰且 `!isChecked()`。

## 文件清单

**修改**
- `ui/src/EditUndoStack.h` / `.cpp` —— `baseState()`。
- `ui/src/ImageView.h` / `.cpp` —— 对比态 + `drawForeground` + 拖动 + 朝向联动 + 清理（含 `CompareController.h`）。
- `ui/include/janus/ui/MainWindow.h` / `ui/src/MainWindow.cpp` —— 菜单动作 + 槽 + 联动。
- `tests/EditUndoStackTest.cpp`（+1）、`tests/MainWindowUndoTest.cpp`（+2）。
- `tests/CMakeLists.txt` —— 新 target `tImageViewCompare`。

**新增**
- `tests/ImageViewCompareTest.cpp`。
- 本设计文档。

（无新增生产源文件；纯扩展既有类。）

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "ImageViewCompare|EditUndoStack|MainWindowUndo|Compare" --output-on-failure`

## 自审（设计作者）

- **占位扫描**：无 TBD；语义/几何/绘制/拖动/清理/测试均具体。
- **一致性**：`compareActive`/`setCompareSplit`/`baseState`/`splitPercentForX`/objectName `actBeforeAfter`
  贯穿头/实现/测试；`refreshBeforeAfterAction` 并入既有 `refreshUndoActions`，复用其全生命周期挂点。
- **范围**：聚焦竖直滑块 + 编辑前后；水平/淡入淡出/任意两图 deferred；单片可完成。
- **歧义**：①before 源空间保留、显示按当前朝向缓存对齐；②异尺寸左上对齐、轻微错位可接受；
  ③抓手近旁抓取、远离仍平移；④离屏不测真实拖拽，靠 `splitPercentForX` 纯函数 + 状态/不崩冒烟。
- **风险**：`\` 裸键快捷键——沿用既有裸键（方向键/F2/Delete）+ 片F3a 抢键守卫，文本控件不误触。

---

## 片F6：完整 P24（方向 + 淡入淡出 + 悬浮控制条）

承接片F5（竖直分屏对比），补齐 P24 剩余能力。已与用户确认：做**水平滑块 + 淡入淡出**，
控制面用**悬浮控制条**；「任意两张图」判定为对比选片窗 A·B 滑块已覆盖，看图态不重复。

### 片F6a：ImageView 方向 + 淡入淡出（后端）

- `CompareController.h`：新增 inline `splitYForCanvas`/`splitPercentForY`（x 轴对偶，横向滑块）。
- `ImageView`：
  - `enum class CompareStyle { Split, Fade }`、`enum class CompareAxis { Vertical, Horizontal }`；
    `setCompareStyle/Axis/Fade` + getters；`m_compareFade` 默认 50；`compareChanged()` 信号。
  - `drawForeground`：Split 按方向裁一侧（竖→左半、横→上半）；Fade 用 `setOpacity(fade/100)`
    整幅叠 before。视口层分界线/圆抓手（握柄线沿拖动方向）/「原图·结果」角标按方向摆位。
  - 拖动：Split 时按 `compareAxis` 取轴（竖 x、横 y）改 split；Fade 无画布拖动。
  - `compareSeam()`/`comparePointerPos()` 方向感知。
- 测试（`tImageViewCompare` +6）：默认样式/轴/fade；fade 钳位；水平分区像素归属；
  Fade 混合中心色（fade=100≈原图、0≈结果、50≈混合）；三样式×轴绘制冒烟；`compareChanged` 计次。

### 片F6b：悬浮控制条 CompareBar（UI）

- 新 `CompareBar`（仿 `FullScreenBar` 骨架）：viewport 子控件，贴下缘居中，surface 面板自绘 +
  阴影；内容 `SegmentedControl`[分屏|淡入淡出] · [竖|横]（仅分屏） · `QSlider` 不透明度（仅淡入淡出）。
  变更发 `styleChanged/axisChanged/fadeChanged`；`syncFrom()` 用 `QSignalBlocker` 防回环回写；
  `setTheme()`（palette 兜底）；`applyStyleVisibility` 按样式显隐方向段/滑杆并 relayout。
- `MainWindow`：`m_compareBar` 挂 viewport；信号→`setCompareStyle/Axis/Fade`；
  `ImageView::compareChanged`→`refreshCompareBar`（syncFrom + 显隐 + relayout + raise）；
  `retintCompareBar`（SurfaceRaised/Hairline 令牌 + changeEvent）；eventFilter viewport Resize→relayout。
- 测试：`tCompareBar`（新，6 例：控件齐全/默认/样式切换显隐/信号/`syncFrom` 防回环/贴底居中）；
  `tMainWindowUndo` +1（开/关对比→控制条显隐，经 objectName `compareBar` 观察）。

### 片F6 文件清单

**修改**：`CompareController.h`、`ImageView.{h,cpp}`、`MainWindow.{h,cpp}`、
`ui/CMakeLists.txt`、`tests/CMakeLists.txt`、`ImageViewCompareTest.cpp`、`MainWindowUndoTest.cpp`。
**新增**：`ui/src/CompareBar.{h,cpp}`、`tests/CompareBarTest.cpp`。

（deferred 保留：任意两张图 → 复用对比选片窗 A·B 模式。）
