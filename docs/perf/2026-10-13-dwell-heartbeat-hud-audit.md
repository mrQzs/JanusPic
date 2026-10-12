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
