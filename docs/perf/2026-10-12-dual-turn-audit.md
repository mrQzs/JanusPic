# 双页翻页热点审计与文件身份检查优化（2026-10-12）

## 证据

`build/perf-recovery-dual-accepted-matched.json` 的六个 50 窗口对照显示，上一轮 before 每个进程约 490 个完成的加载操作，`localPoolQueueMs` P50 为 80.27–92.34ms、P95 为 143.68–162.08ms；after 保留候选每进程约 200 个操作，P50 为 0.11–0.14ms、P95 为 3.28–4.53ms。重复提交和重复完整读取已经为零。

after 的 `permitWaitMs` P50 为 16.24–16.84ms、P95 为 44.60–46.14ms，`applicationAdmissionMs` P95 仍为 133.80–138.14ms。`closeToLoaderDrainedMs` P50 仅 1.71–1.77ms，`closeToDestroyEndMs` P50 为 8.38–8.52ms。当前尾部主要来自请求准入和共享重任务额度，不能归因于 QWidget 绘制或关闭析构。

## 改动

`ui/src/ImageLoadCoordinator.cpp` 的 `decode()` 在无元数据的完整分辨率路径中，读后已经完成文件身份校验；函数退出前又执行一次相同的 `sameFile()`（同步 `QFileInfo` stat）。现在保留：额度取得后的身份检查、读后身份检查，以及启用元数据时 metadata 后的身份检查；无元数据路径在退出处只保留取消标志检查，不重复做文件 stat。取消、文件变更丢弃、缓存键、画质和关闭排空语义不变。

这是每次无元数据完整解码减少一次同步文件 I/O 的局部优化。当前没有把它扩大解释为端到端百分比收益；下一轮双页前后台 lane 对照应单独记录其影响。

## 验证

- Release 构建：`build/perf-next-dual-stat-opt-build.log`
- 新增 `asyncFullFrameRejectsFileChangedDuringReadWithoutMetadata` 回归：codec 在读取过程中修改文件时，不交付、不缓存旧帧；下次显式请求读取并缓存新版本，关闭归零。
- `DualPageWindow` 与 `SlideshowImageLoader` CTest：新增测试后 2/2 通过，9.74s，`build/perf-next-dual-stat-opt-tests-v2.log`
- 完整回归由主代理在合并当前 lane/诊断改动后执行；本审计不改动 64MiB 缩略图预算。

性能数据来自共享负载机器，`wholeMachineExclusive=false`；统计文件和旧冻结版本保持不变。
