# 对比选片 · 批量操作 v1 — 设计 spec

## 背景与目标

对比选片已具备完整裁决层(评级 / 采用·淘汰 / 最佳 + 计数 + 持久化 + 胶片条徽标)。
裁决至今仍是「抽象标记」——用户看完一组照片、判完采用/淘汰后,没有任何**落地到文件系统**
的动作。本切片补上裁决的「出口」:把裁决一键转化为真实的文件归类。

设计稿(`design_handoff_januspic/对比选片`)未包含批量动作 UI,故本切片为**新功能区**,
交互自定义,但严格沿用既有裁决配色与控件风格。

## 范围(v1)

两个由裁决驱动的文件动作,**均可逆、零删除**(用户已拍板「复制采用 + 移走淘汰」):

1. **导出采用(Export adopted)**
   - 把所有 `Adopt` 裁决的候选**复制**到用户所选的目标文件夹。
   - 非破坏:原文件原地保留。

2. **移走淘汰(Move rejected)**
   - 把所有 `Reject` 裁决的候选**移动**到其**源目录下的 `_rejected` 子文件夹**。
   - 可逆:文件仅被相对挪位,未删除;用户可手动移回或删除。

两动作都不调用回收站、不硬删除,把破坏性降到最低。

### 非目标(v1 不做)

- 不做硬删除 / 回收站(后续切片可加,需再确认)。
- 移动后**不**实时改写候选列表 / 胶片条(本窗口是一次性裁决会话,动作后给结果反馈即可;
  陈旧的解码/徽标为已知 v1 局限,关闭窗口即清)。
- 不做撤销栈(动作本身可逆,且有执行前确认)。

## 架构(沿用「纯函数 planner + 薄执行器 + 薄 widget」)

镜像 `computeRgbHistogram`+`HistogramView`、`CompareController`+`CompareWindow` 的既有分层。

### 新文件 `ui/src/CullActions.h/.cpp`(namespace `janus::ui`)

**纯规划层(无文件 I/O;磁盘存在性以谓词注入 → 确定性可测):**

```cpp
enum class BatchAction { ExportAdopted, MoveRejected };
struct FileOp  { QString src; QString dst; };          // dst 已消歧
struct BatchPlan { BatchAction action; QVector<FileOp> ops; };
using PathExists = std::function<bool(const QString&)>; // 注入磁盘存在性

// 采用 → destDir/<basename>,Explorer 风格重名消歧
BatchPlan planExportAdopted(const QStringList& candidates, const CullStore& cull,
                            const QString& destDir, const PathExists& exists);

// 淘汰 → <srcDir>/<subfolder>/<basename>,消歧;跳过本身已在 subfolder 内的候选(幂等)
BatchPlan planMoveRejected(const QStringList& candidates, const CullStore& cull,
                           const QString& subfolder, const PathExists& exists);

// 免冲突命名:desired 被占则 "name (2).ext"、"name (3).ext"…;taken 累计本计划内已选 dst
QString uniqueDestPath(const QString& desiredPath, const PathExists& exists, QSet<QString>& taken);
```

**薄执行层(真实 FS;以 `QTemporaryDir` 测):**

```cpp
struct BatchResult { int ok = 0; int failed = 0; QStringList errors; };
BatchResult executeBatch(const BatchPlan& plan);
```

- `ExportAdopted`:逐 op `QDir().mkpath(dstDir)` → `QFile::copy(src, dst)`。
- `MoveRejected`:逐 op `mkpath(dstDir)` → `QFile::rename(src, dst)`(同卷移动)。
- 计 ok/failed,失败追加可读 error。

### 薄 widget 接线(`CompareWindow`)

- 裁决行新增两按钮(沿用 cull bar 样式):
  - `cullExport`「导出采用…」、`cullMoveReject`「移走淘汰…」。
- 启用态由**本次候选**的裁决数驱动(在 `refreshCull` 内复用已统计的 a/rj):
  采用数>0 才启用导出;淘汰数>0 才启用移走。
- **可测种子(避开模态对话框)**——直接吃目标、返回成功数:
  - `int exportAdoptedTo(const QString& destDir)` — 以 `QFileInfo::exists` 谓词规划 + 执行,返回成功数。
  - `int moveRejectedToSubfolder()` — 规划移动到 `_rejected` + 执行,返回成功数。
- 按钮槽(薄胶水,不单测):
  - 导出:`QFileDialog::getExistingDirectory` → `exportAdoptedTo` → `QMessageBox` 反馈。
  - 移走:`QMessageBox::question` 执行前确认 → `moveRejectedToSubfolder` → `refreshCull/update` → 反馈。

## 免冲突命名规则

`uniqueDestPath`:`QFileInfo` 取 `completeBaseName`+`suffix`;desired 若 `exists()` 或已在
`taken` 中,则尝试 `stem (2).ext`、`stem (3).ext`…直至空位。命中即写入 `taken`(防同名源互撞)。
键以 `QDir::cleanPath` 规整。

## 边界与决策

- **跨卷导出**:`QFile::copy` 天然支持;移走仅在源目录子树内,必同卷。
- **再导出进同一文件夹**:dst==src → `exists(src)` 真 → 消歧为 `(2)`,绝不覆盖原文件。
- **重复移走**:跳过本身已在 `_rejected` 内的候选(大小写不敏比较),避免 `_rejected/_rejected`。
- **移动后陈旧解码/徽标**:v1 接受,关闭窗口即清(见非目标)。
- **裁决记录键为旧路径**:移动后记录陈旧但无害,不清理。

## 测试策略(TDD)

- **新 `tCullActions`(GUILESS,注入 `exists` + `QTemporaryDir`)**:规划(仅采/仅淘、消歧、
  撞盘消歧、跳子文件夹、序列消歧、空计划)+ 执行(复制保留原件、移动挪位、缺源记失败)。
- **扩 `tCompareWindow`**:`exportAdoptedTo` 真复制、`moveRejectedToSubfolder` 真挪位、
  两按钮按裁决启用。CullStore 用内存或唯一键 ConfigStore,执行双跑校验(规避 QSettings 累积)。

## 影响面

- 新增:`ui/src/CullActions.{h,cpp}`、`tests/CullActionsTest.cpp`。
- 改动:`ui/CMakeLists.txt`(加源)、`tests/CMakeLists.txt`(注册 tCullActions + tCompareWindow 加源)、
  `CompareWindow.{h,cpp}`(两按钮 + 两可测种子 + 启用态)。
- 不动 PRD §7.2(UI 打磨/功能区,非插件能力行)。
