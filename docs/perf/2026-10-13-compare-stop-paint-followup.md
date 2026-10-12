# 比较窗口停绘诊断补充（2026-10-13）

本轮只扩展独立 Qt-private 诊断目标，没有修改 `CompareWindow` 的绘制、更新、取消或窗口生命周期路径。缩略图 64MiB 预算和画质契约保持不变。

## 旧失败的可复算定位

历史失败原始 trace 为
`build/perf-stage2-accepted/01-before/006-ui-compare-1/trace/perf-40996-d3079296-ca40-4b9f-9804-7942ade42487/raw.ndjson`。
按 `ui.compare.paint` scope 的结束到下一次开始重放，最大空窗为 **16,433.0137ms**。空窗前后的同一比较窗口操作仍有 paint；空窗内 GUI heartbeat 仍持续，间隔约 15--45ms，且没有 `ui.compare.*` 事件。因此这份证据表明当时 GUI 线程没有整体停止，但不能说明为什么比较窗口没有收到或执行更新请求。该失败版本没有 owner、原生消息和 Qt private 队列快照，不能凭旧 trace 归因。

## 诊断补充

仅在 `tGuiPerfQtDiagnostic`／`tQtPaintProbeTest` 中：

- owner native 过滤器继续不消费消息、不修改 `result`；增加 `WM_SETREDRAW`、`WM_SYNCPAINT`、`WM_ERASEBKGND`、`WM_NCPAINT`、`WM_WINDOWPOSCHANGING` 和 `WM_DPICHANGED` 的被动记录。
- 每个 owner watchdog/native snapshot 记录当前 GUI thread ID 以及 `GetQueueStatus(QS_ALLINPUT)` 的 current/changed 位；这区分“队列为空”和“仍有待处理消息”。
- native 消息边界另记录 `GetUpdateRect` 的存在和物理更新矩形。它与 Qt private dirty region 分开，不会调用 `ValidateRect`、`UpdateWindow`、`repaint` 或派发消息。

## 当前复核

在仍有其他项目后台任务运行的共享负载条件下，当前 Release 诊断二进制完成 50/50 次比较循环，四项统计完整，未出现停绘失败：

- owner native 事件 750 次，GUI queue current 2,404 次，`GetUpdateRect` 750 次，100ms watchdog 104 次；trace dropped/overflow 均为 0。
- 最大 compare paint 空窗 **88.8537ms**，没有接近历史秒级停绘。
- 结果被标记 `diagnosticOnly=true`、`performanceValid=false`，不能作为性能 A/B 样本。

结果：[gui-result.json](../../build/perf-next-compare-owner-queue-20261013-v2/gui-result.json)（SHA-256 `878924056758CCBC7349B10E45EEC2A96130F52A9A738CD8920DC48314E94BF4`）；[raw.ndjson](../../build/perf-next-compare-owner-queue-20261013-v2/trace/perf-53220-79a16bca-12af-4b82-b0b9-a65572b667d2/raw.ndjson) SHA-256 `297B633AC5F5168267D8C76E4A07F246161BAB42B92610E6C54C42FCE94EA2ED`。

## 回归

- `tQtPaintProbeTest`：53/53 通过（包括过滤器不消费和新消息覆盖）。
- `nativeOwnerIdentityMatchesQtParentAndFilterDoesNotConsumeMessages`：通过。
- `tGuiPerfQtDiagnostic --scenario compare`：50/50 成功。

下一次若再出现长空窗，应优先对齐同一时间段的 owner native 消息、GUI queue bits、`GetUpdateRect`、Qt dirty/update 状态和 heartbeat；在得到这种证据前不增加周期性 repaint、show/raise 或强制同步绘制。
