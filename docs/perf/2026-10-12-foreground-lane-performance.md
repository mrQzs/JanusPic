# 前台额度候选对照（2026-10-12）

本轮针对快翻和双页延迟验证了一个可回滚的共享 `HeavyWorkQueue` 前台 lane。默认仍为后台 FIFO；只有设置 `JANUS_EXPERIMENTAL_FOREGROUND_LANE=1` 时，放映和双页的当前帧才使用前台 lane。比较窗口、缩略图和其他调用者未启用。

候选在共享后台任务运行期间采集，因此 `wholeMachineExclusive=false`。两臂使用同一份当前源码、同一套 Release DLL、同一素材目录、同一 qwait 调度和 50 次动作；结果是性能对照证据，不是独占机器验收。

| 场景 | 指标 | off | on | 变化 |
|---|---|---:|---:|---:|
| slideshow fast | turn P50 | 37.20 ms | 36.62 ms | −1.6% |
| slideshow fast | turn P95 | 78.86 ms | 73.30 ms | −7.0% |
| slideshow dwell | turn P50 | 51.92 ms | 52.95 ms | +2.0% |
| slideshow dwell | turn P95 | 62.16 ms | 62.72 ms | +0.9% |
| dual page | first paint P50 | 124.86 ms | 116.00 ms | −7.1% |
| dual page | turn P50 | 123.21 ms | 116.60 ms | −5.4% |
| dual page | close return P50 | 8.78 ms | 8.37 ms | −4.7% |

双页样本有改善，但未达到设计门槛的 20%；停留翻页略有回退。因此本轮不将 lane 纳入默认路径，只保留 opt-in 实验和诊断。没有降低画质、改变 64MiB 缩略图预算或取消/关闭语义。

前台 trace 增加 `scheduler.permit_lane_foreground` 和 `scheduler.permit_lane_background` instant，可与已有 `permit_wait` / `permit_hold` 按 operation ID 对齐。lane 仍只影响额度准入，不能抢占已经在 Qt worker pool 中排队或运行的任务；已运行邻居提升为 primary 时保留原 lane，这是有意的复用语义。

验证：最终受影响 CTest 6/6 通过，`ThreadPoolTuning` 16/16；Release 全量构建在 `build/perf-next-foreground-all-build.log` 完成，之后对受影响目标做了最终重建。性能原始结果保留于 `build/perf-next-lane-off-fast`、`build/perf-next-lane-on-fast`、`build/perf-next-lane-off-dwell`、`build/perf-next-lane-on-dwell`、`build/perf-next-lane-off-dual` 和 `build/perf-next-lane-on-dual`。

外部项目后台任务未暂停，所有差异均标注为共享负载影响；下一轮若要接受 lane，需在暂停共享负载的环境重跑同协议，并同时观察前台等待、后台首个恢复结果、Private Bytes 和关闭排空。
