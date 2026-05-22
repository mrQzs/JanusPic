# 内存优化设置对话框（切片 3b）实现设计

> 状态：设计已在对话中评审通过（2026-05-22）
> 前序：切片3a（FrameCache 当前硬编码 256MB / >32MP 不缓存）
> 范围：让预读缓存预算可视化配置 + 持久化 + 即时生效

---

## 1. 背景与目标
切片3a 的 `FrameCache` 预算是硬编码常量。本切片加「设置 → 内存优化设置…」对话框：用户在 **省内存 / 平衡 / 流畅 / 自定义** 间选择，**立即生效**并**持久化**，下次启动沿用。

## 2. 范围
### In
- `FrameCache::setBudget()` 运行时调整
- `IDocumentSession::setCacheBudget()`（接口末尾追加）+ `DocumentSession` 委托
- `MemorySettingsDialog`（QDialog：3 预设 + 自定义 + 两个 spinbox）
- `MainWindow`：「设置(&S)」菜单 + 「内存优化设置…」动作 + 启动应用 + 持久化

### Out
其他设置项（主题/快捷键/语言 → 未来设置中心）、按系统可用内存自适应、巨图"地板价"内存（金字塔渲染器）。

## 3. 关键决策
- **即时生效**：`QCache::setMaxCost` 调整即触发必要淘汰；单帧上限即时更新。
- **数值为真源**：config 存 `cacheBudgetMB` + `maxFrameMP`（+ `preset` 仅用于对话框回显哪个单选）。
- **MainWindow 驱动**：启动读 config 应用、对话框确定后写 config 并应用；core 不依赖 IConfigStore（保持 DocumentSession 构造不变）。

## 4. 组件与接口

### 4.1 core — `FrameCache::setBudget`
```cpp
void setBudget(qint64 maxBytes, qint64 maxEntryBytes) {
    QMutexLocker lock(&m_mutex);
    m_cache.setMaxCost(int(std::max<qint64>(1, maxBytes / 1024)));   // 触发必要淘汰
    m_maxEntryKb = int(std::max<qint64>(1, maxEntryBytes / 1024));
}
```

### 4.2 core — `IDocumentSession` / `DocumentSession`
- `IDocumentSession` 末尾追加：`virtual void setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) = 0;`
- `DocumentSession`：`void setCacheBudget(qint64 b, qint64 e) override { m_cache.setBudget(b, e); }`

### 4.3 ui — `MemorySettingsDialog`（`ui/src/MemorySettingsDialog.{h,cpp}`）
```cpp
class MemorySettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit MemorySettingsDialog(QWidget* parent = nullptr);
    void    setValues(const QString& preset, int budgetMB, int maxMP);  // 初始化回显
    QString preset()   const;   // "low" | "balanced" | "performance" | "custom"
    int     budgetMB() const;
    int     maxMP()    const;
private:
    // 三个预设 QRadioButton + 一个“自定义”QRadioButton；两个 QSpinBox(MB/MP)；QDialogButtonBox
    // 预设值：low(128,16) balanced(256,32) performance(512,64)
    // 选预设 -> spinbox 填该预设值并 setEnabled(false)；选自定义 -> 启用 spinbox
};
```
- spinbox 范围：MB 64–4096，MP 4–256。

### 4.4 ui — `MainWindow`
- 菜单：在「插件」与「帮助」之间插入「设置(&S)」菜单，含「内存优化设置…」动作。
- 私有 helper `applyMemoryBudgetFromConfig()`：读 `memory/cacheBudgetMB`(默认 256)、`memory/maxFrameMP`(默认 32)，调 `m_ctx->document()->setCacheBudget(qint64(mb)*1048576, qint64(mp)*4000000)`。
- 构造末尾调用一次 `applyMemoryBudgetFromConfig()`（启动应用）。
- 动作槽 `onMemorySettings()`：`MemorySettingsDialog dlg(this); dlg.setValues(配置值); if (dlg.exec()==Accepted) { 写 config(preset/MB/MP) + applyMemoryBudgetFromConfig(); }`

## 5. 数据流
- 启动：MainWindow 构造 → `applyMemoryBudgetFromConfig()` → `setCacheBudget`。
- 改设置：设置菜单 → 对话框（config 初始化）→ 确定 → 写 config + `applyMemoryBudgetFromConfig()`（即时生效，超额缓存即刻淘汰）。

## 6. 边界
- 换算：`maxBytes=MB×1048576`，`maxEntryBytes=MP×4,000,000`（≈像素×4 字节，与 `FrameCache` 判定口径一致）。
- 取消对话框：不写 config、不改预算。
- config 无值：用默认 平衡(256/32)。
- 自定义数值越界：spinbox 范围已钳制。

## 7. 测试
- `FrameCache::setBudget`：Qt Test（调小总预算 → 触发淘汰；调小单图上限 → 之前可缓存的大图不再缓存）。
- 对话框 / 菜单 / 持久化 / 即时生效 = 手动验收。

## 8. 受影响文件
**新增**：`ui/src/MemorySettingsDialog.{h,cpp}`；`tests/FrameCacheTest.cpp` 增用例
**修改**：`core/include/janus/core/FrameCache.h`（+setBudget）、`core/include/janus/core/IDocumentSession.h`（+setCacheBudget）、`core/src/DocumentSession.{h,cpp}`（+委托）、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`（设置菜单+应用+对话框）、`ui/CMakeLists.txt`（登记新源）

## 9. 验收标准
1. 菜单栏出现「设置 → 内存优化设置…」，打开对话框、回显当前设置。
2. 选「省内存/平衡/流畅」→ 数值框随之变化并禁用；选「自定义」→ 可编辑。
3. 确定后**立即生效**（如从流畅切省内存，浏览大图内存随之下降），且**重启后保持**。
4. 取消不改动设置。
5. `FrameCache::setBudget` 单测通过；既有 5 个测试不回归；构建绿。
