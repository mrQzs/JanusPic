# 停留翻页心跳：隐藏 HUD 更新审计（2026-10-13）

本轮检查了停留翻页的两个定时节拍。测试心跳是独立的 16ms `QTimer`，产品放映窗口另有 100ms `m_frameTimer`，后者更新进度条、时间标签，并在 Ken Burns 开启时请求重绘。完整停留区间的历史回退位于测试心跳的事件间隔，不能直接归因给产品 100ms 定时器。

## 代码候选

`SlideshowWindow` 现在只在控制条可见时刷新 TickBar 和时间标签；控制条隐藏时仍保留 Ken Burns 的 `update()`，因此没有改变图像动画节拍或画质。`showChrome()` 显示控制条后立即同步当前进度和时间；换片路径复用同一个刷新函数。关闭、取消、缓存和图像持有逻辑没有改变。

新增 `hiddenChromeSkipsTicksAndRefreshesOnWake` 回归测试：隐藏控制条 1.2 秒期间时间标签不被后台节拍改写，鼠标唤醒后立即显示当前秒数。

## 共享负载下对照

其他项目后台任务保持运行，以下壁钟数据不能作为独占机器验收。协议均为 Release、Windows 原生窗口、同一 `build/perf-fixtures-v2`、50 次停留翻页（每次至少 500ms），64MiB 缓存与图像质量设置不变。

| 版本 | 停留内部心跳 P50 / P95 / 最大(ms) | 翻页首绘 P50 / P95(ms) |
|---|---:|---:|
| 修改前（历史 off） | 18.2598 / 22.5422 / 32.3362 | 51.9153 / 62.1597 |
| 修改后 run 1 | 16.7800 / 30.0517 / 169.1055 | 50.2369 / 85.8550 |
| 修改后 run 2 | 16.5146 / 31.2964 / 46.5839 | 51.1454 / 80.6974 |
| 修改后 run 3 | 16.3351 / 31.3020 / 46.6201 | 49.6148 / 81.4670 |

候选减少了隐藏 HUD 的无效更新，且专项功能测试通过；本轮共享负载样本没有证明端到端心跳或 P95 改善，不能把候选写成性能收益。完整停留区间心跳仍需独占环境或 WPR/WPA 采样来定位操作系统调度、绘制和后台任务的贡献。

## 可复现证据

- 候选结果：`build/perf-next-dwell-heartbeat-candidate-20261013/gui-result.json`（SHA-256 `7720ce63e6356a19bce454fc36e04fc72f62fa8ac74e9c9608ac2a1ff4ec9b02`）
- 候选补测：`build/perf-next-dwell-heartbeat-candidate-20261013-2/gui-result.json`（SHA-256 `f31b53cb84e82c2f4631fcd01b33f17683bb76240eda5084ac3e4470df9e0efc`）、`build/perf-next-dwell-heartbeat-candidate-20261013-3/gui-result.json`（SHA-256 `6d75532590e2a93aca8305a4ab3cb61d160a17a8eaa4be134b295f26df3147f8`）
- 修改前结果：`build/perf-next-lane-off-dwell/gui-result.json`（SHA-256 `03b3fd175cc877ac768db1cedf7914356ba20c4bd5f1d73bc972fbEEA57525F4`）
- 构建日志：`build/perf-next-dwell-heartbeat-build3.log`（SHA-256 `924e9e8ba1f921fda26f4cd5a7c93a0c9c24082a6de75f860dc6d9f8a9a93044`）
- 专项测试：`build/perf-next-dwell-heartbeat-test3.log`（SHA-256 `fbd732513916aa17c6343b59977e7c903c62c870460b1686d2527225d729f37d`），`SlideshowWindow` 通过。

## 冻结前版本与候选的严格同机 ABBAAB（2026-10-13）

为排除此前不同时间运行造成的构建差异，另在同一台机器上用冻结前提交
`830e160`（A）和候选提交 `e6d301f`（B）交错运行 `A→B→B→A→A→B`。
每个进程使用相同的 Release 构建、Windows 原生窗口、`build/perf-fixtures-v2`、
50 次停留翻页、每次 500ms 停留，以及 64MiB 缩略图预算和同一画质设置。
运行时其他项目后台任务仍在工作，因此这是共享负载下的严格同机对照，
不是独占机器验收；六个进程均成功，trace 完整且丢失事件为 0。

| 版本 | 三进程的 `turn` P50 中位数 | 合并 150 个 `turn` P50 / P95 / 最大(ms) | `gui_heartbeat_p95` 中位数(ms) | `close_release` 中位数(ms) |
|---|---:|---:|---:|---:|
| A 冻结前 | 50.6587 | 50.6422 / 79.9875 / 83.2964 | 31.5724 | 11.3848 |
| B 候选 | 49.8108 | 50.0717 / 67.3509 / 80.0953 | 31.6191 | 12.2287 |

候选的合并 `turn` P95 约下降 15.8%，P50 约下降 1.1%，仍低于采用门槛 20%。
独立停留区间的 GUI 心跳 P95 基本持平（+0.15%），没有证据证明隐藏 HUD
改动修复了心跳回退；`close_release` 在共享负载下反而高约 7.4%，不能将
候选写成关闭收益。因此默认路径仅保留隐藏控件更新削减这一低风险工作量削减，
不宣称端到端性能收益，也不改变动画、计时精度、画质、取消或关闭语义。

原始结果与可复现哈希：

- `build/perf-next-dwell-strict-abbaab/01-A/gui-result.json`：`97fbba1b9a0fb937c4d29f5fceece0f3bc09eb3a0e54177d0533c63d2a75983d`
- `build/perf-next-dwell-strict-abbaab/02-B/gui-result.json`：`b93e42a655d11d6fa6ecada2db63326e10da3a5271a75a74d18db40b42fdbabb`
- `build/perf-next-dwell-strict-abbaab/03-B/gui-result.json`：`02af6e1bd3b497017689987c92856d663cc6272758db4a671476e2fed393b65e`
- `build/perf-next-dwell-strict-abbaab/04-A/gui-result.json`：`ebe57413d25a86c2acd828a39d570cabd0159a412407bdf42ec7a958df540637`
- `build/perf-next-dwell-strict-abbaab/05-A/gui-result.json`：`fd49810f525ccf86124b63f7aa506b53e55828d451824b1c21669c0ba8d77661`
- `build/perf-next-dwell-strict-abbaab/06-B/gui-result.json`：`ac9be7e32d070657564b6e4c8140c4b1efb03073d0b9aeb979bf60347cdbde58`
- 冻结前构建日志 `build/perf-next-dwell-baseline-build.log`：`96c2f0d85b4f823c307fb3409ac2139b8896066f223c712b8bf8aa5a51d04ba6`
- A 基线 `build/perf-dwell-baseline/bin/Release/tGuiPerfBenchmark.exe`：`2f91f129ce122e20ec62d35731cd944ae0800e29d801997f4ee8ea2406715113`
- B 候选 `build/vs-x64/bin/Release/tGuiPerfBenchmark.exe`：`28bab605b3d3177f7a5a09e2bff3ebf090b5b03c4dda8755af2ae0d3fcd1ad97`
