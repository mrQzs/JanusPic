# 双页翻页准入与预取尾部复核（2026-10-12）

本轮只复核双页翻页长尾，未启用 `JANUS_EXPERIMENTAL_FOREGROUND_LANE`，也没有改变默认的 64MiB 缩略图预算、双页图像画质或取消语义。测试在其他项目后台任务仍运行的机器上完成，`wholeMachineExclusive=false`；结果用于候选筛选，不宣称独占机器上的因果收益。首次请求 0ms 保留为实验开关，默认路径继续使用全 25ms，直到独占环境完成直接关闭验证。

## Trace 定位

当前双页 trace 的每轮初始请求先提交两个当前页，两个主图完成后才进入 25ms 的预取静默期。主图 decode 的重任务额度等待在样本中可达 30--56ms，随后 full-frame codec 仍需约 60--90ms。快速翻页在首帧返回后立即按键，因此邻页经常尚未进入预取；把静默期缩短会把更多 opaque codec 工作带到关闭时段。

## 预取候选 A/B

每组均为同一 Release harness、50 个独立双页窗口、qwait，原始 `gui-result.json` 保留在 `build/`。`before2` 使用默认 25ms 双向预取；其他组通过本轮新增的实验环境开关改变候选参数。首次 request 单独准入只保留为实验组合，默认路径仍为全 25ms。

| 变体 | 翻页首绘 P50/P95 (ms) | 关闭释放 P50/P95 (ms) | 结论 |
|---|---:|---:|---|
| 默认 25ms、双向 (`before2`) | 99.727 / 108.561 | 9.047 / 12.534 | 当前基线 |
| 0ms、双向 (`after0`) | 74.943 / 93.978 | 49.674 / 61.707 | 翻页改善约 24.8%，关闭回退约 4.5 倍，撤回 |
| 10ms、双向 (`after10`) | 97.558 / 118.090 | 10.604 / 13.421 | 翻页无稳定收益，撤回 |
| 25ms、仅方向前方 (`directional25`) | 89.635 / 112.360 | 15.723 / 20.074 | 关闭回退，撤回 |
| 0ms、仅方向前方 (`directional0`) | 68.742 / 92.496 | 45.046 / 56.814 | 翻页改善但关闭回退，撤回 |

关闭回退来自目标页绘制后新一轮邻页已经进入不可中断的 codec；`shutdown()` 会正确取消尚未开始的任务，但必须等待已进入 codec 的工作返回。放宽等待或强制终止会破坏文件读取、资源排空和重试契约，因此没有采用。

## 代码与验证

`ImageLoadCoordinator::Options` 增加了首次 request 的独立静默期；`DualPageWindow` 默认首次沿用 25ms，`JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS=0` 才启用首次 0ms 实验。`JANUS_DUAL_PREFETCH_DELAY_MS`、`JANUS_DUAL_DIRECTIONAL_PREFETCH` 和该开关仅用于复现实验，前台 lane 仍关闭。新增行为契约由后续回归覆盖。

原始结果 SHA-256：

- `before2/gui-result.json`: `9aba4e2836a069c200b4ff28f47e5de3eab7235f5aa1ad3596366bc2b63cd07a`
- `after0/gui-result.json`: `c2df49c92fcb07106c27f63b8d80925fea068167f5b3adb0fc9cc962d7f30dc8`
- `after10/gui-result.json`: `6c052636f5e343a83bfcd148156ee55462555ca5b3068efd3126d7c0822e7ec8`
- `directional25/gui-result.json`: `f905f89f33e141c7ff5d2502dc8903c3ea61f40cb9202cabcdaee593897b732`
- `directional0/gui-result.json`: `0a37abd7e874a301b15bbf982f3b0cd552b8dfe1ec6a990ea04188b76896cbb1`

## 后续对照：首次请求单独准入

进一步把静默期只应用于后续 request：首次 request 的 `initialPrefetchDelayMs=0`，后续仍为 25ms。这样初始跨页完成后即可准备下一跨页，翻页复用预取结果；翻页完成后仍保留关闭前的静默期。与同一工作树的最新默认组相比：

| 变体 | 翻页首绘 P50/P95 | 关闭释放 P50/P95 | 关闭返回 P50/P95 |
|---|---:|---:|---:|
| 默认全 25ms (`dual-default-latest`) | 94.721 / 124.711 | 9.404 / 10.746 | 6.276 / 7.407 |
| 首次 0ms (`dual-initial0`) | 73.299 / 99.555 | 9.640 / 10.947 | 6.348 / 7.421 |
| 首次 0ms 重复 (`dual-initial0-v2`) | 77.368 / 96.808 | 9.494 / 11.024 | 6.248 / 7.199 |

两次未门控首次 0ms 运行的翻页 P50/P95 均比最新默认低约 18--23% / 20--22%，但 trace 显示邻页会在首个 `imageReady` 前进入 codec，首图直接关闭可能增加排空。加入“首图交付后立即关闭”门控回归后，同一共享负载的安全门控 A/B 为翻页 67.339/95.532ms，全 25ms 为 77.284/96.125ms；关闭释放约 9.315/11.350ms 对 9.508/10.843ms。P50 约改善 13%，P95 基本持平，未达到默认路径的 20% 门槛，因此首次 0ms 不进入默认验收。

候选原始结果 SHA-256：`dual-default-latest/gui-result.json` `b5b4469fb3274ae7ebb4e7e9f09f287ca54b56bb12efaa4e03a7c2e524863213`；`dual-initial0/gui-result.json` `47eef03fab64b5a2def4e4cde24afcc254682b2e53be651960de1abbc3f0f86c`；`dual-initial0-v2/gui-result.json` `cf73ee0daade1df4d1842b76c84920bb3059dfd0ee9647c1f494b8980e44e981`。

新增 `SlideshowImageLoader` 回归 `initialPrefetchDelayAppliesOnlyToFirstRequest` 和 `initialPrefetchDoesNotStartNeighborBeforePrimaryDeliveryClose`，分别覆盖首次/后续静默期以及首图交付回调立即关闭；后者确认邻页 `opens=0`。安全门控专项通过，默认恢复 `initialPrefetchDelayMs=-1`；未来必须在独占环境同时测首次绘制后直接关闭与快速翻页，确认两项门槛后才可考虑启用。

验证日志：`build/perf-next-gate-final-focused.log`（11/11，SHA-256 `99527506800A54A95ECEFA42FF1B4343C1AB798D6238C41C687ED3CE6DE350F0`），`build/perf-next-gate-final-full.log`（249/249，SHA-256 `24672ADBC28D0E9F39A40ADD098FF0B651BD82573C0267139782BDE5A4B3B89F`）。Python runner 为 38/38，日志 SHA-256 `ECDC7A7E3B74AEB8E56F8F595E167677197FCEE5D68A5EAC7634790DE6F80AA9`。
