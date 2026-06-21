# JanusPic 对比选片打磨 — 胶片条裁决徽标

> 设计来源：`design_handoff_januspic/JanusPic 对比选片.html` + `compare.js`（`renderStrip`：缩略图上叠 slot 徽标 A/B/C/D、评分点、裁决旗、最佳星）。
> 续对比选片 v1–v3：本刀给胶片条缩略图叠加「当前所在窗格 + 裁决态」一目了然的徽标。

## 目标

为对比窗胶片条的每个候选缩略图叠加状态徽标：① 若该候选正载入某窗格，显示槽位字母 **A/B/C/D**；② 裁决色点（采用绿 / 淘汰红）；③ 最佳星；④ 评分点。徽标随裁决 / 槽位变更实时刷新。「候选→窗格」归属抽成可测纯函数 `CompareController::paneOfCandidate`，绘制走轻量 `CompareStripDelegate`。

## 范围

### 包含
- **`CompareController::paneOfCandidate(int candidateIndex) -> int`**（纯函数）：返回该候选当前所在窗格下标（`0..paneCount-1`），不在任何当前窗格则 `-1`。
- **`CompareStripDelegate`（`QStyledItemDelegate`，新）**：先调基类绘制缩略图，再叠加徽标——
  - 左上：槽位字母（`paneOfCandidate>=0` 时 `A/B/C/D`，accent 底）。
  - 右上：裁决色点（Adopt 绿 / Reject 红；None 不绘）。
  - 右上角下方：最佳星 `★`（best 时）。
  - 底部：评分实心点 `●×rating`。
  - 数据来源：`CompareController::paneOfCandidate` + `CullStore::record(model->pathAt(row))`。
- **`CompareWindow` 接线**：`m_strip->setItemDelegate(new CompareStripDelegate(m_ctrl, m_cull.get(), m_stripModel, this))`；`changed` 时 `m_strip->viewport()->update()` 刷新徽标。

### deferred
- 收藏星（归 Favorites 插件）、胶片条内拖拽排序、徽标动画、点击徽标直接改裁决（仍经裁决控制行）。

## 架构

```cpp
// CompareController.h 增量
    int paneOfCandidate(int candidateIndex) const;   // 候选所在窗格(0..paneCount-1)，不在则 -1
```

```cpp
// ui/src/CompareStripDelegate.h（namespace janus::ui）
#include <QStyledItemDelegate>
namespace janus::ui {
class CompareController;
class CullStore;
class ThumbnailModel;

class CompareStripDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    CompareStripDelegate(CompareController* ctrl, CullStore* cull,
                         ThumbnailModel* model, QObject* parent = nullptr);
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override;
private:
    CompareController* m_ctrl = nullptr;
    CullStore*         m_cull = nullptr;
    ThumbnailModel*    m_model = nullptr;
};
}
```

## 数据流

- 渲染：`QListView` 对每个 index 调 `CompareStripDelegate::paint` → 基类画缩略图 + 读 `paneOfCandidate(row)` / `record(pathAt(row))` 叠徽标。
- 刷新：裁决控制行 / 切活动窗格 / 载图 → `changed` → `m_strip->viewport()->update()` → 重绘徽标。

## 测试（离屏 QPA）

### `tCompareController`（扩展，既有 11 用例不动）
1. **paneOfCandidate 命中**：`start({0..5}, 0)` Two → `paneOfCandidate(0)==0`、`paneOfCandidate(1)==1`、`paneOfCandidate(2)==-1`（超出 paneCount）。
2. **Four 扩展**：`setMode(Four)` → `paneOfCandidate(2)==2`、`paneOfCandidate(3)==3`。
3. **载图改归属**：`setActivePane(0)` + `loadIntoActivePane(5)` → `paneOfCandidate(5)==0`、`paneOfCandidate(0)==-1`。

### `tCompareWindow`（扩展，既有 13 用例不动）
4. **delegate 已安装**：`findChild<QListView*>("compareStrip")->itemDelegate()` 可 `qobject_cast<CompareStripDelegate*>` 非空。
5. **徽标绘制冒烟**：给候选 0 设 Adopt + rating，`m_strip` `render()` 到 QImage 不崩。

## 文件清单

**新增**
- `ui/src/CompareStripDelegate.h` / `.cpp`

**修改**
- `ui/src/CompareController.h` / `.cpp` — `paneOfCandidate`。
- `ui/src/CompareWindow.cpp` — 安装 delegate + `changed` 刷新胶片条。
- `ui/CMakeLists.txt` — `_sources` 加 `CompareStripDelegate.{cpp,h}`。
- `tests/CompareControllerTest.cpp` — 加 3 用例。
- `tests/CompareWindowTest.cpp` — 加 2 用例 + 编入 `CompareStripDelegate.cpp`。
- `tests/CMakeLists.txt` — `tCompareWindow` 加编 `CompareStripDelegate.{cpp,h}`。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Compare" --output-on-failure`

## 自审（设计作者）

- **占位扫描**：无 TBD；`paneOfCandidate`/delegate/接线/测试均具体。
- **一致性**：`paneOfCandidate`/`CompareStripDelegate`/objectName `compareStrip` 贯穿头/实现/测试；delegate 复用 v2 `CullStore` + 控制器槽位，徽标颜色沿用窗格角标（采用绿 `#2f9e44`/淘汰红 `#c92a2a`/最佳黄 `#ffd43b`）。
- **范围**：聚焦胶片条徽标；收藏星、拖拽排序、点击改裁决 deferred；单计划可完成。
- **歧义**：①槽位字母仅在候选位于「当前 paneCount 内的窗格」时显示（Slider/Two 时 2 个、Four 时 4 个）；②徽标只读不可点（裁决仍经控制行）；③离屏徽标绘制只冒烟（render 不崩），徽标归属逻辑由 `paneOfCandidate` 纯函数覆盖。
