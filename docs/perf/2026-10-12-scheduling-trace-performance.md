# 2026-10-12 scheduling trace and regression

本轮先补齐共享重任务额度的角色时间线，暂不改变额度调度。`ui/src/TracedImageWorkPermit.h` 是 loader 内部 RAII 适配器；`ThumbnailLoader` 和 `ImageLoadCoordinator` 仍调用同一个 `CancelableHeavyWorkPermit`，因此全局 FIFO、max2、取消检查和 64MiB 缩略图预算没有变化。

每个加载器现在可以在诊断开启时记录：

- `<prefix>.permit_wait`：只覆盖进入共享额度的等待和构造；未获额度或已取消的请求为 `cancelled`。
- `<prefix>.permit_hold`：从成功获得额度开始，到释放额度之后结束；持有期间取消会标记 `cancelled`。

诊断关闭时不创建事件名、不创建 `PerfScope`，只执行原有额度 RAII。测试覆盖 wait/hold 边界、取消不产生假成功，以及关闭诊断不创建输出文件。

## 验证

- `SlideshowImageLoader`：35/35 通过；新增追踪测试 3 项，日志 `build/perf-next-trace-loader.txt`，SHA-256 `81A726FDB8FC67E0F40659779E7B952B3B1EF8BB2114AF5FCBECB1E9F69E7B27`。
- 受影响专项：`DirectoryNavigator`、`SlideshowImageLoader`、`QtPaintProbe` 均通过；其中 `QtPaintProbe` 使用刷新后的诊断目标。
- Release `ALL_BUILD` 完成，日志 `build/perf-next-all-build.log`，SHA-256 `86687D33ABEC7F0B18ECABBE8D7D043E50C46FB4041DD7890AA04322C65067B0`。
- Release CTest：**249/249 通过，0 失败，216.07 秒**；日志 `build/perf-next-full-regression-trace-v2.log`，SHA-256 `2BD4D7A5E0C3E6028C4D71D59E72EB1CB5EB98BED4AE082744FBCBAA189BD24E`。

之前撤回候选的旧“撤回后全量”日志曾使用过期的增量 MOC/测试产物；本轮删除对应 AUTOGEN 文件、刷新源时间并从 `ALL_BUILD` 重建后重新验证，因此不再把旧日志作为当前源码证据。可信的无候选 GUI before 仍是 `build/perf-render-final-build`；它不包含本轮追踪代码，只用于历史性能对照，不能作为本轮 tracing overhead 的严格 A/B。

## 下一步

新的 wait/hold 事件将用于判断快翻前 1–9 次中，真正的前台加载是否在缩略图额度之后排队。若端到端收益成立，再以共享 `HeavyWorkQueue` 的前台 lane 做独立候选：前台与后台各自 FIFO，前台最多连续两个额度后让出一个后台额度，默认行为保持不变，候选需重新跑快翻、停留翻页、双页、比较关闭和全量回归。共享后台任务未暂停，本轮任何性能差异都应标注为非独占机器对照。
