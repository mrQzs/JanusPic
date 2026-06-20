# JanusPic 对比选片 v3 — A·B 滑块叠看（split 分屏）

> 设计来源：`design_handoff_januspic/JanusPic 对比选片.html` + `compare.js`（`renderSlider`：A 全幅 + B 按 `--split` clip 叠在右侧 + 可拖手柄）。
> 续 v1/v2：并排看（2/4 联）+ 选片决策层。本刀补**第三种对比模式**：A·B 像素级叠看。

## 目标

为对比选片增加 `Slider` 模式：窗格 A（槽 0）全幅铺底，B（槽 1）按竖直分割线 `split%` 裁剪叠在右半，拖动分割线改 `split`，左看 A 右看 B、缝隙处像素级对比。split 状态与几何抽成可测纯逻辑（规避离屏鼠标合成不可靠）。

## 范围

### v3 包含
- **`CompareController` 增量**
  - `CompareMode` 增 `Slider`；`paneCount()`：Slider→2（A/B 两槽）。
  - `setMode(Slider)`：钳 `active < 2`。
  - split 状态：`setSplit(int percent)`（钳 [0,100]）/ `int split() const`（默认 50）；变更 emit `changed()`。
  - 纯几何自由函数：`splitXForCanvas(QRect canvas, int pct) -> int`（`left + width*pct/100`）、`splitPercentForX(QRect canvas, int x) -> int`（`clamp((x-left)*100/width, 0, 100)`，宽 0 防除零）。
- **`CompareWindow` 增量**
  - 模式段选加第三个 `A·B`（objectName `cmpSliderBtn`），并入互斥 `QButtonGroup`；`changed` 同步三按钮态。
  - `keyPressEvent`：`3` → `Slider`（保留 1/2）。
  - `paintEvent`：`mode==Slider` 时走 `paintSlider`——A(槽0) 与 B(槽1) 各按 `KeepAspectRatio × zoom` 居中铺 canvas；A 裁剪到整 canvas、B 裁剪到 `[splitX, 右]`；竖直分割线 + 抓手；A/B 文件名角标（左/右）。否则走既有网格绘制。
  - 拖动：`Slider` 模式下 `mousePressEvent`/`mouseMoveEvent`（按住）→ `setSplit(splitPercentForX(canvasRect(), x))`；`mouseReleaseEvent` 结束。非 Slider 仍是「点窗格设活动」。
- 裁决层（v2）在 Slider 模式照常作用于活动槽（A/B）。

### v3 明确 deferred
- 独立（非同步）缩放、抓手贴图美化、A·B 之外的多图滑块、动画过场。
- 胶片条槽位徽标（A/B）、键盘细调 split。

## 架构

```cpp
// CompareController.h 增量
enum class CompareMode { Two, Four, Slider };   // 新增 Slider
// 类内新增：
    void setSplit(int percent);                 // 钳 [0,100]
    int  split() const { return m_split; }
// 私有：int m_split = 50;
// paneCount(): return m_mode == CompareMode::Four ? 4 : 2;   // Slider 同 2

// 自由函数（与 computeCompareRects 同处）
int splitXForCanvas(const QRect& canvas, int splitPercent);
int splitPercentForX(const QRect& canvas, int x);
```

```cpp
// CompareWindow 增量
protected:
    void mouseMoveEvent(QMouseEvent*) override;     // 新增（拖 split）
    void mouseReleaseEvent(QMouseEvent*) override;  // 新增
private:
    void paintSlider(QPainter& p, const QRect& canvas);
    bool m_draggingSplit = false;
```

## 数据流

- 切 Slider：`cmpSliderBtn` 或 `3` 键 → `setMode(Slider)` → `changed` → 三按钮同步 + `update()` → `paintSlider`。
- 拖动：canvas 内 press/move → `setSplit(splitPercentForX(canvas, x))` → `changed` → `update()`（重绘分割）。

## 测试（离屏 QPA）

### `tCompareController`（v3 扩展，既有 7 用例不动）
1. **Slider 模式 paneCount/clamp**：`setActivePane(3)`（先 Four）→ `setMode(Slider)` → `paneCount()==2`、`activePane()<2`。
2. **setSplit 钳位**：`setSplit(-5)`→0、`setSplit(150)`→100、`setSplit(60)`→60；默认 `split()==50`。
3. **splitXForCanvas**：`QRect(100,0,800,600)`、pct 50 → 500；pct 0 → 100；pct 100 → 900。
4. **splitPercentForX**：同 canvas，x 500 → 50；x 50（越左）→ 0；x 2000 → 100；宽 0 → 0（不崩）。

### `tCompareWindow`（v3 扩展，既有 11 用例不动）
5. **A·B 按钮切模式**：`findChild<QPushButton*>("cmpSliderBtn")` 存在；`click()` → `controllerForTest()->mode()==CompareMode::Slider`、`paneCount()==2`。
6. **Slider 绘制不崩**：切 Slider 后 `update()`（构造即含两张候选）——冒烟（控制器 mode/ paneCount 正确，窗口存活）。
> split 拖动数学由 `splitPercentForX` 纯函数覆盖；离屏合成鼠标拖动不可靠，故 window 层只验按钮/模式/不崩，不模拟拖拽。

## 文件清单

**修改**
- `ui/src/CompareController.h` / `.cpp` — `CompareMode::Slider` + split 状态 + 两几何自由函数。
- `ui/src/CompareWindow.h` / `.cpp` — A·B 按钮 + `paintSlider` + 拖动 + 三按钮同步 + `3` 键。
- `tests/CompareControllerTest.cpp` — 加 4 用例（既有不动）。
- `tests/CompareWindowTest.cpp` — 加 2 用例（既有不动）。

（无新增文件 / 无新增 CMake target。）

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Compare" --output-on-failure`

## 自审（设计作者）

- **占位扫描**：无 TBD；模式/几何/绘制/拖动/测试均具体。
- **一致性**：`CompareMode::Slider`/`setSplit`/`split`/`splitXForCanvas`/`splitPercentForX`/`paintSlider`/objectName `cmpSliderBtn` 贯穿头/实现/测试；`paneCount` Slider 走既有「非 Four → 2」分支，既有 2/4 用例不受影响；三按钮经互斥 `QButtonGroup`（v2 已建）+ `changed` 同步（沿用键鼠一致模式）。
- **范围**：聚焦第三模式 + split；独立缩放、抓手美化、胶片条徽标 deferred；单计划可完成。
- **歧义**：①A/B 各自 `KeepAspectRatio` 居中铺 canvas（同尺寸候选对齐，异尺寸轻微错位可接受）；②split 拖动即 `setSplit(splitPercentForX)`，范围 [0,100]；③Slider 下裁决仍作用活动槽；④离屏不测鼠标拖拽，靠纯几何函数 + 按钮/模式冒烟。
