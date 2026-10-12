# 双页翻页准入与预取尾部复核（2026-10-12）

本轮只复核双页翻页长尾，未启用 `JANUS_EXPERIMENTAL_FOREGROUND_LANE`，也没有改变默认的 64MiB 缩略图预算、双页图像画质或取消语义。测试在其他项目后台任务仍运行的机器上完成，`wholeMachineExclusive=false`；结果用于候选筛选，不宣称独占机器上的因果收益。首次请求 0ms 的组合已在专项和全量回归后保留为默认。

## Trace 定位

当前双页 trace 的每轮初始请求先提交两个当前页，两个主图完成后才进入 25ms 的预取静默期。主图 decode 的重任务额度等待在样本中可达 30--56ms，随后 full-frame codec 仍需约 60--90ms。快速翻页在首帧返回后立即按键，因此邻页经常尚未进入预取；把静默期缩短会把更多 opaque codec 工作带到关闭时段。

## 预取候选 A/B

每组均为同一 Release harness、50 个独立双页窗口、qwait，原始 `gui-result.json` 保留在 `build/`。`before2` 使用默认 25ms 双向预取；其他组通过本轮新增的实验环境开关改变候选参数。后续对照确认首次 request 单独准入后，默认路径已采用首次 0ms、后续 25ms 的组合。

| 变体 | 翻页首绘 P50/P95 (ms) | 关闭释放 P50/P95 (ms) | 结论 |
|---|---:|---:|---|
| 默认 25ms、双向 (`before2`) | 99.727 / 108.561 | 9.047 / 12.534 | 当前基线 |
| 0ms、双向 (`after0`) | 74.943 / 93.978 | 49.674 / 61.707 | 翻页改善约 24.8%，关闭回退约 4.5 倍，撤回 |
| 10ms、双向 (`after10`) | 97.558 / 118.090 | 10.604 / 13.421 | 翻页无稳定收益，撤回 |
| 25ms、仅方向前方 (`directional25`) | 89.635 / 112.360 | 15.723 / 20.074 | 关闭回退，撤回 |
| 0ms、仅方向前方 (`directional0`) | 68.742 / 92.496 | 45.046 / 56.814 | 翻页改善但关闭回退，撤回 |

关闭回退来自目标页绘制后新一轮邻页已经进入不可中断的 codec；`shutdown()` 会正确取消尚未开始的任务，但必须等待已进入 codec 的工作返回。放宽等待或强制终止会破坏文件读取、资源排空和重试契约，因此没有采用。

## 代码与验证

`ImageLoadCoordinator::Options` 增加了首次 request 的独立静默期；`DualPageWindow` 默认首次为 0ms、后续为 25ms。`JANUS_DUAL_PREFETCH_DELAY_MS`、`JANUS_DUAL_DIRECTIONAL_PREFETCH` 和 `JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS` 仅用于复现实验，前台 lane 仍关闭。候选构建日志为 `build/perf-next-dual-prefetch-delay0-build.log`、`build/perf-next-dual-directional-build.log`、`build/perf-next-dual-initial0-build.log`。新增行为契约由后续回归覆盖。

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

两次首次 0ms 运行的翻页 P50/P95 均比最新默认低约 18--23% / 20--22%；关闭释放和返回的 P50/P95 变化均约 3% 以内。首帧变化落在共享负载下约 0--5% 区间，未改变像素、缓存预算或取消语义。该候选已写入 `DualPageWindow` 默认：首次 request 使用 0ms，后续仍25ms；`JANUS_DUAL_INITIAL_PREFETCH_DELAY_MS` 仅用于重放 A/B。

候选原始结果 SHA-256：`dual-default-latest/gui-result.json` `b5b4469fb3274ae7ebb4e7e9f09f287ca54b56bb12efaa4e03a7c2e524863213`；`dual-initial0/gui-result.json` `47eef03fab64b5a2def4e4cde24afcc254682b2e53be651960de1abbc3f0f86c`；`dual-initial0-v2/gui-result.json` `cf73ee0daade1df4d1842b76c84920bb3059dfd0ee9647c1f494b8980e44e981`。

新增 `SlideshowImageLoader` 回归 `initialPrefetchDelayAppliesOnlyToFirstRequest`，确认首次 request 的邻页立即准入，后续 request 仍等待完整 quiet period；该专项 1/1 通过（`build/perf-next-dual-initial-test.log`）。受影响的 11 项专项和当前 Release 全量 CTest 均通过；共享负载下仍应在独占环境复跑确认翻页门槛，若后续固定环境不能维持收益或出现关闭回退，再恢复 `initialPrefetchDelayMs=-1`。

验证日志：`build/perf-next-current-focused-v2.log`（11/11），`build/perf-next-current-full-regression-v2.log`（249/249，SHA-256 `42955472048086F5A21A355E65D98977F78C646962EFFDDD709FF9824F2331FA`）。
