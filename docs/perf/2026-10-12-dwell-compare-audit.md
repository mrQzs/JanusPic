# 停留翻页心跳与比较窗口停绘审计（2026-10-12）

本轮对上轮冻结版本后的前台额度候选结果、停留翻页心跳分层以及当前比较窗口诊断做代码和原始 trace 复核。没有发现可以在保持行为契约下安全落地的生产修复；现有默认路径保持不变，前台 lane 仍为 opt-in。64MiB 缩略图预算、图像质量、取消和关闭排空语义未改变。

## 停留翻页心跳

`slideshow-navigation-dwell` 使用同一当前 Release 二进制和同一 50 次动作协议（25 次前进、25 次返回、每次命令前 qWait 500ms）。两臂在其他项目后台任务运行时采集，`wholeMachineExclusive=false`，因此只作共享负载下的对照。

| 指标 | lane off | lane on |
|---|---:|---:|
| 目标绘制 turn P50 | 51.92 ms | 52.95 ms (+2.0%) |
| 目标绘制 turn P95 | 62.16 ms | 62.72 ms (+0.9%) |
| dwell 实际等待 P50 / P95 | 501.018 / 513.608 ms | 501.224 / 509.405 ms |
| 内部心跳间隔 P50 / P95 | 18.265 / 22.543 ms | 18.608 / 22.522 ms |
| 内部心跳样本数 | 1380 | 1365 |

完整停留区间内的心跳 P95 基本不变；最大心跳间隔发生在 `outside` 分层（off 731.700ms、on 751.042ms），不在停留区间内，不能作为停留翻页卡顿证据。两臂均 50/50 dwell 成功，trace 丢失和溢出均为零。permit trace 显示 slideshow 等待 P95 26.088→25.654ms、持有时长 P50 77.344→76.233ms，未显示额度等待是回退根因。

因此不改变 Qt timer 类型、qWait 方式或放映动画来制造更小的心跳值；这些会改变基准事件分派而非产品算法。

## 比较窗口停绘

当前 `CompareWindow::imageReady` 在目标仍属于 `m_requestedPaths` 且窗口未关闭时写入 `m_visibleImages`，随后统一调用 `requestCompareUpdate()`；该函数记录诊断并调用原有的 `QWidget::update()`。`paintEvent()` 记录首尾及目标绘制，未见漏掉交付后的更新闭环。比较窗口默认也未启用前台额度 lane。

现有十批 Qt 私有诊断复核覆盖 500 个窗口、1000 个目标请求和1000次目标绘制，500次关闭库存归零；请求到目标绘制最大 133.366ms，最终交付到 paint 进入最大 3.426ms，没有 ≥250ms 样本。当前独立诊断目录 `build/perf-next-compare-diagnostic` 也成功完成，未复现历史约 60 秒停绘。

历史故障仍只有“交付后长时间没有绘制、GUI 心跳持续”的单次证据，缺少当时的 mapped/exposed、UpdateRequest、窗口所属和原生消息状态。因而不能把它归因于 `QWidget::update()` 丢失、窗口最小化、DWM 或外部遮挡，也不能宣称已修复。诊断观察器本身包含 watchdog 和 Qt 私有队列读取，会改变调度，只能用于故障捕获，不能用于性能验收。

## 诊断归类修复

`tGuiPerfBenchmark` 现在在 `gui-result.json` 中分别写出诊断开关的 `requested` 和 `active` 状态，并将任何诊断请求或实际激活的结果标为 `diagnosticOnly=true`、`performanceValid=false`。比较绘制诊断只有在 `JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS=1`、`compare` 场景和有效 `PerfSession` 同时成立时才记为 active；Qt 私有探针使用 `enableComparePaintProbe()` 的实际返回值。`scripts/run-perf.py` 仍会校验诊断结果的完整性，但不会把它们作为原生性能样本拒绝或汇总。Python runner 回归 38/38 通过。

## 诊断归类修复

`tGuiPerfBenchmark` 现在在 `gui-result.json` 中分别写出诊断开关的 `requested` 和 `active` 状态，并将任何诊断请求或实际激活的结果标为 `diagnosticOnly=true`、`performanceValid=false`。比较绘制诊断只有在 `JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS=1`、`compare` 场景和有效 `PerfSession` 同时成立时才记为 active；Qt 私有探针使用 `enableComparePaintProbe()` 的实际返回值。`scripts/run-perf.py` 仍会校验诊断结果的完整性，但不会把它们作为原生性能样本拒绝或汇总。Python runner 回归 38/38 通过。

## 复核输入

- 停留 off：`build/perf-next-lane-off-dwell/gui-result.json`（SHA-256 `03B3FD175CC877AC768DB1CEDF7914356BA20C4BD5F1D73BC972FBEEA57525F4`）
- 停留 on：`build/perf-next-lane-on-dwell/gui-result.json`（SHA-256 `F6473858983F67F8ADEDF7C94245C316D83327A6BE2C84E046E7EBBF014B4469`）
- 比较诊断：`build/perf-next-compare-diagnostic/gui-result.json`（SHA-256 `B9E868FEFBF8A896DA89C7AED8CC577C4F49C4230A2A4A52F9D281BC0A05C89E`）
- 既有十批严格复核：[perf-stability-compare-v4-review-v3](../../build/perf-stability-compare-v4-review-v3/review.md)

后续若再次遇到停绘，应在不改变窗口状态的条件下保留目标 operation ID、最后交付时间、最后一次 `update()` 请求、QWidget/QWindow 状态及 Windows `WM_PAINT` 更新矩形，并尽量取得一份无私有探针的最小原始 trace；当前证据不足以支持更改生产绘制或调度代码。

