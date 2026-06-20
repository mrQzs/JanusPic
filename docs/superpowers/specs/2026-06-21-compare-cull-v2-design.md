# JanusPic 对比选片 v2 — 选片决策层（评级 / 采用·淘汰 / 最佳，持久化）

> 设计来源：`design_handoff_januspic/JanusPic 对比选片.html` + `compare.js`（每图 rating / verdict(adopt/reject) / best、计数 adopt·reject·todo）。
> 续 v1：`2026-06-20-compare-cull-design.md`（并排看图 + 同步缩放 + 胶片条）。本刀把「并排看」升级为「并排选」。

## 目标

为对比选片补上**裁决层**：对**活动窗格**当前图打分（0–5）、采用/淘汰、设为最佳（全局唯一），裁决按**路径**持久化（经 `IConfigStore`），窗格上以角标/皇冠/评分点呈现，顶部计数实时更新。裁决逻辑抽成可测 `CullStore`（仿 `RecentFiles` 注入 `IConfigStore`）。

## 范围

### v2 包含
- **`CullStore`（路径→裁决记录，`IConfigStore` 持久化，可测）**
  - `record(path) -> CullRecord{rating, verdict, best}`；未知路径返回默认（0 / None / false）。
  - `setRating(path, n)`（钳 0..5）/ `setVerdict(path, Verdict{None,Adopt,Reject})` / `setBest(path)`（互斥：清其余 best）/ `clearBest()`。
  - `adoptedCount()` / `rejectedCount()`。
  - 持久化：`m_records` 序列化为 JSON 存于 `config->set(key, json)`；构造时 `config->get(key)` 载入。`config==nullptr` 时纯内存（不持久，不崩）。
- **`CompareWindow` v2**
  - 构造新增 `IConfigStore* config = nullptr`（插在 `startIndex` 与 `parent` 之间）→ 内建 `CullStore`。
  - 新增**裁决控制行**（objectName `cullBar`，作用于**活动窗格**路径）：5 星评级（`cullStar1..5`）+ `cullAdopt` / `cullReject` / `cullBest` + 计数标签 `cullCounts`（采用 N · 淘汰 M · 待定 K，待定 = 候选数 − N − M）。
  - 交互：点星 i → `setRating(activePath, i)`（再点同级 = 归零）；点采用/淘汰 → 切换（再点同值 = None）；点最佳 → 切换（互斥）。任一变更 → 刷新计数 + `update()`。
  - 切换活动窗格（`changed`）→ 裁决控件回填活动窗格记录。
  - `paintEvent` 每窗格读 `record(pathForPane)`：右上角裁决角标（采用绿 / 淘汰红）、最佳皇冠、底部评分点；淘汰窗格半透蒙暗。
  - `cullStoreForTest()` 暴露供单测。
- **`MainWindow`**：`onCompare` 传 `m_ctx->config()` 给 `CompareWindow`（裁决落库）。

### v2 明确 deferred
- **A·B 滑块对比**（clip 分屏自绘）→ v3。
- 收藏★：归既有 Favorites 插件（F 键）所有，**不在对比窗重复**（避免双重"收藏"语义）。
- 胶片条逐项徽标（评分点 / 裁决旗）、键盘裁决快捷键、"仅显示采用/待定"筛选、批量操作（移动淘汰文件等）→ 后续。

## 架构

```cpp
// ui/src/CullStore.h（namespace janus::ui）
namespace janus::base { class IConfigStore; }   // 实际 include 其头

enum class Verdict { None, Adopt, Reject };
struct CullRecord { int rating = 0; Verdict verdict = Verdict::None; bool best = false; };

class CullStore {
public:
    explicit CullStore(janus::base::IConfigStore* config,
                       QString key = QStringLiteral("compareCull"));
    CullRecord record(const QString& path) const;
    void setRating(const QString& path, int rating);   // 钳 0..5
    void setVerdict(const QString& path, Verdict v);
    void setBest(const QString& path);                 // 互斥
    void clearBest();
    int  adoptedCount() const;
    int  rejectedCount() const;
private:
    void load();
    void save() const;
    janus::base::IConfigStore* m_config = nullptr;
    QString m_key;
    QHash<QString, CullRecord> m_records;
};
```

```cpp
// CompareWindow 增量
CompareWindow(janus::core::IImageSourceRegistry* sources,
              const QStringList& paths, int startIndex,
              janus::base::IConfigStore* config = nullptr,   // 新增
              QWidget* parent = nullptr);
CullStore* cullStoreForTest() const { return m_cull.get(); }
// 新成员：std::unique_ptr<CullStore> m_cull; + 裁决控件指针 + helper applyRating/applyVerdict/applyBest/refreshCull()
```

## 数据流

- 启动：`MainWindow::onCompare` → `CompareWindow(sources, paths, idx, m_ctx->config())` → `CullStore(config)` 载历史裁决。
- 裁决：点 `cullBar` 控件 → `m_cull->setX(activePath, …)` → `save()` + `refreshCull()`（计数+控件）+ `update()`（角标）。
- 切换活动窗格：点窗格 → `CompareController::setActivePane` → `changed` → `refreshCull()` 回填控件。

## 测试（离屏 QPA）

### `tCullStore`（持久化逻辑；用真实 `ConfigStore`，仿 `tRecentFiles`）
1. **rating 钳位**：`setRating(p,9)`→`record(p).rating==5`；`setRating(p,-1)`→0。
2. **verdict + 计数**：两路 Adopt、一路 Reject → `adoptedCount()==2`、`rejectedCount()==1`。
3. **best 互斥**：`setBest(p1)` 后 `setBest(p2)` → `record(p1).best==false`、`record(p2).best==true`。
4. **clearBest**：清后无 best。
5. **未知路径默认**：`record("x")` == {0, None, false}。
6. **持久化往返**：`CullStore s1(cfg)` 写若干 → 析构；`CullStore s2(cfg, 同 key)` → 记录复现。
7. **null config**：`CullStore(nullptr)` setRating 不崩、内存可读、save 无操作。

### `tCompareWindow`（v2 扩展，offscreen；既有 7 用例不动）
8. **采用作用于活动窗格**：`setActivePane(1)` + 点 `cullAdopt` → `cullStoreForTest()->record(activePath).verdict==Adopt`；`cullCounts` 文本含「采用 1」。
9. **评级**：点 `cullStar3` → 活动窗格记录 `rating==3`。
10. **最佳互斥跨窗格**：活动=0 点 `cullBest`；切活动=1 点 `cullBest` → 路径0 记录 best==false、路径1 best==true。
11. **切换活动回填**：路径0 设 Adopt、路径1 None；`setActivePane(0)` 后再 `setActivePane(1)` → 控件状态随活动记录变（断言经 store 记录 + 控件 checked）。
12. **构造传 config 落库**：传真实 ConfigStore 构造 → 点采用 → 新建同 config 的 `CullStore` 能读到该裁决。

## 文件清单

**新增**
- `ui/src/CullStore.h` / `.cpp`、`tests/CullStoreTest.cpp`

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `CullStore.{cpp,h}`。
- `ui/src/CompareWindow.h` / `.cpp` — 构造加 `IConfigStore*`；裁决控制行 + 角标绘制 + 回填。
- `ui/src/MainWindow.cpp` — `onCompare` 传 `m_ctx->config()`。
- `tests/CompareWindowTest.cpp` — 加 v2 用例（既有不动）。
- `tests/CMakeLists.txt` — 注册 `tCullStore`（链 `janus-base`）；`tCompareWindow` 加编 `CullStore.cpp`。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Cull|Compare" --output-on-failure`

## 自审（设计作者）

- **占位扫描**：无 TBD；store 方法/控件 objectName/测试均具体。
- **一致性**：`CullStore`/`Verdict`/`CullRecord`/`cullStoreForTest`/objectName(`cullBar`/`cullAdopt`/`cullReject`/`cullBest`/`cullStarN`/`cullCounts`) 贯穿头/实现/接线/测试；`CullStore(IConfigStore*)` 仿 `RecentFiles`；构造新 `config` 参数插在 `startIndex` 与 `parent` 之间——**MainWindow 调用须显式传 `config` + `this`**（否则 `this` 会误绑 config），v1 测试 3 参调用不受影响（config/parent 取默认）。
- **范围**：聚焦裁决层 + 持久化；A·B 滑块、收藏（归插件）、胶片条徽标、键盘裁决明确 deferred；单计划可完成。
- **歧义**：①裁决作用于**活动窗格**路径（非全部）；②采用/淘汰/评级**再点同值取消**，最佳互斥切换；③"待定"= 候选数 − 采用 − 淘汰（窗口算，store 只给 adopt/reject 计数）；④持久化用 config 单键 JSON（量级=本文件夹裁决数，可接受；大规模 SQLite 留后续）；⑤收藏不在对比窗，避免与 Favorites 插件双重语义。
