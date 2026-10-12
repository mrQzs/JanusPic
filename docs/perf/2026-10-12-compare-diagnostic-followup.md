# 比较窗口停绘诊断复核（2026-10-12）

本轮用当前 Release 二进制单独运行比较场景，打开 `JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS=1` 和 `JANUS_PERF_COMPARE_QT_PRIVATE_DIAGNOSTICS=1`。诊断结果不作为性能样本；原始 trace 保留在 `build/perf-next-compare-diagnostic`。

trace 含 13,288 个 `ui.compare.diag.*` 事件、300 个 `image_ready` 更新标记、314 个 `paint_begin`，每个 `image_ready` 都找到后续 `paint_begin`。交付后下一次绘制间隔最大 2.3334 ms，P95 1.7147 ms，中位数 1.0071 ms；本轮没有复现“图像已交付后长时间无绘制”。

诊断继续记录 QWidget 的 `UpdateRequest`/`UpdateLater`/可见状态、QWindow expose/surface、Windows 原生 WM_PAINT 更新矩形，以及 `mapped`、`exposed`、`visibleRegion` 和 GUI heartbeat。由于本轮没有长停绘段，尚不能排除偶发的原生窗口状态或外部系统调度因素；比较窗口仍不启用前台额度 lane，避免把两类问题混在一起。
