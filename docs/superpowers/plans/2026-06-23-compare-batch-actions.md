# 对比选片 · 批量操作 v1 — 实现 plan(TDD)

Spec: `docs/superpowers/specs/2026-06-23-compare-batch-actions-design.md`

语义(已拍板):复制采用 + 移走淘汰,均可逆零删除。
分层:纯 planner + 薄 executor(`CullActions`)+ 薄 widget 接线(`CompareWindow`)。

---

## 任务 1 — `CullActions` 纯 planner + 薄 executor(红→绿)

**红**:新建 `tests/CullActionsTest.cpp` + 注册 `tCullActions`(GUILESS,链 janus-base + Qt6::Test;
编入 `CullActions.cpp` + `CullStore.cpp`)。先建 `CullActions.h`(声明)+ `CullActions.cpp`(空桩),
确保编译通过、断言失败。

planner 用例(注入 `exists` 谓词,`CullStore(nullptr)` 内存裁决):
1. `export_plansAdoptedOnly` — a(Adopt) b(None) c(Adopt) d(Reject) → ops 仅 a,c;dst=destDir/<base>。
2. `export_dedupWithinPlan` — 两采用不同目录同名 `img.png` → `img.png` 与 `img (2).png`。
3. `export_dedupAgainstDisk` — `exists(destDir/img.png)=true` → 首个采用得 `img (2).png`。
4. `move_plansRejectedOnly` — 仅 Reject;dst=`<srcDir>/_rejected/<base>`。
5. `move_skipsAlreadyInSubfolder` — 源已在 `_rejected` 内的 Reject 候选 → 不入 ops。
6. `uniqueDestPath_sequence` — desired 占 + `(2)` 占 → 返回 `(3)`。
7. `emptyVerdicts_emptyPlan` — 无对应裁决 → ops 空。

executor 用例(`QTemporaryDir` 真实 FS):
8. `execute_exportCopies` — 建源、规划导出、执行 → dst 存在且 **src 仍在**(复制),ok==N。
9. `execute_moveRelocates` — 建源、规划移动、执行 → 文件入 `_rejected`、**原路径不存在**,ok==N。
10. `execute_reportsFailure` — 计划含不存在的 src → failed≥1。

**绿**:实现 `uniqueDestPath` / `planExportAdopted` / `planMoveRejected` / `executeBatch`。

**验证**:`ctest -R CullActions` 直跑两次(确定性,无 QSettings)。

---

## 任务 2 — `CompareWindow` 接线 + 可测种子(红→绿)

**红**:扩 `tests/CompareWindowTest.cpp`(+3 用例),`tests/CMakeLists.txt` 给 tCompareWindow 加
`CullActions.cpp/.h`:
11. `exportAdoptedToCopiesAdopted` — 标记一张 Adopt → `w.exportAdoptedTo(tempDest)` 返回 1、
    目标文件存在、原件仍在。
12. `moveRejectedToSubfolderRelocates` — 标记一张 Reject → `w.moveRejectedToSubfolder()` 返回 1、
    文件入 `<dir>/_rejected/`、原路径消失。
13. `batchButtonsEnabledByVerdict` — 初始两按钮禁用;Adopt 活动后 `cullExport` 启用;
    Reject 后 `cullMoveReject` 启用。

**绿**:
- `CompareWindow.h`:加 `m_exportBtn`/`m_moveRejectBtn` 成员 + `exportAdoptedTo`/`moveRejectedToSubfolder`
  public 方法 + `candidatePaths()` 私有助手。
- `CompareWindow.cpp`:`buildCullBar` 加两按钮;槽接 `QFileDialog`/`QMessageBox`(薄胶水);
  `refreshCull` 复用 a/rj 设两按钮 `setEnabled`;两种子方法以 `QFileInfo::exists` 谓词规划 + `executeBatch`。

**验证**:`ctest -R CompareWindow` 跑两次(裁决经 `&cfg`,用唯一键 + 双跑校验)。

---

## 任务 3 — 全量构建 + 全绿 + codex 审核

- vs-x64-opencv 全量构建 + `ctest`(期望 81/81:79 旧 + tCullActions + 无新增窗口测试目标)。
  实际新增 ctest 项:`CullActions`(+1);CompareWindow 用例数增但仍是一个 test 目标。
- codex `review --wait --base <plan-commit-sha> --scope branch`。
- 处理裁决:真问题修、误报标注,复审至 clean。
- 提交 master(spec/plan 先随任务 1 提交或合并提交,沿用既往粒度)。

## 风险

- **真实文件 I/O 测试污染**:全部限定在各用例自建的 `QTemporaryDir` 内,自动清理。
- **大小写**:Windows FS 不敏;`exists()` 已不敏,`taken` 以 cleanPath 规整,子文件夹判定用
  `Qt::CaseInsensitive`。
- **移动跨卷**:`_rejected` 必同卷,不触发 rename 跨卷失败。
