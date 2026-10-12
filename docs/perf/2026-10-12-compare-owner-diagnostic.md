# 比较窗口所属窗口绘制诊断（2026-10-12）

本轮针对历史“图像已交付但比较窗口长时间没有绘制事件”继续做只读诊断。测试在其他项目后台任务仍运行时完成，`wholeMachineExclusive=false`；运行结果只用于定位，不作为独占机器性能验收。诊断开关只用于 `tGuiPerfQtDiagnostic`，不改变生产 QWidget 绘制行为。

## 观测范围

`ComparePaintOwnerProbe` 继续记录比较窗口当前所属 HWND 的身份、可见/最小化状态、Qt 父窗口匹配关系和窗口消息；本轮增加 `WM_PAINT` 记录，消息过滤器不消费、不重派发消息。每轮同时保留 compare paint、Qt 私有队列和 owner watchdog 流。

专用 50 轮运行产物：

- 结果：[gui-result.json](../../build/perf-next-compare-owner/gui-result.json)
- 原始 trace：[raw.ndjson](../../build/perf-next-compare-owner/trace/perf-28196-d75ce145-a1fd-47e1-8e24-1c11687c7c33/raw.ndjson)
- 结果 SHA-256：`A63445E64BA8BBEDE718594A5AFB3D85CBF655880240203A280EF0F307A9DF20`
- trace SHA-256：`9995D59E10B2CA2DA741864F26908E06E5436919C4372BD188F907990BA126EB`

结果被正确标记为 `diagnosticOnly=true`、`performanceValid=false`；`owner.enabled=1`、`owner.watchdog=109`、`owner.native=350`。

## 结果

50/50 轮中所属窗口均满足：同进程、有效 HWND、可见、非 iconic，并且 HWND 与 Qt 父窗口匹配。`WM_PAINT` 记录与 owner watchdog 均持续出现。图像交付到下一次 compare paint 的中位数约 870.1µs，P95 约 1306.8µs，最大值约 3214.5µs；paint 事件最大间隔约 91.592ms。该样本没有出现约 60 秒的 owner 停绘，也没有看到 owner 被隐藏或最小化。

这排除了本次运行中“所属窗口不可见/被最小化导致比较窗口停止绘制”的解释，但不能证明历史停绘已修复；历史约 60 秒停绘仍未复现，尚不能提交生产重绘改动。下一次独占环境复现应把 owner `WM_PAINT` 与 compare `paint_begin` 的时间线对齐，重点查找消息队列停滞、线程阻塞或 DWM/桌面状态变化。

## 验证

- Release 构建：`tGuiPerfQtDiagnostic`、`tQtPaintProbeTest` 成功。
- `QtPaintProbe` 回归通过；`trackedMessage(WM_PAINT)` 断言和消息不消费测试通过。
