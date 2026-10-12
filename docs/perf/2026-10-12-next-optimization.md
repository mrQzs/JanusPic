# 双页、浏览关闭与比较诊断后续优化（2026-10-12）

本轮以当前冻结 Release 运行库为基准，继续保持 64MiB 缩略图缓存预算、图像画质、位深/alpha/ICC、取消和关闭排空语义。测试在其他项目后台任务运行时完成，`wholeMachineExclusive=false`；壁钟差异只作为共享负载下的对照。

## 已落地

- `ImageLoadCoordinator::decode()` 在无元数据的完整分辨率路径中保留读前、读后文件身份检查和取消检查，移除函数末尾重复的 `QFileInfo` stat。启用元数据时仍在 metadata 后重新校验。新增读取期间文件变更回归测试，旧帧不会交付或入缓存。
- `BrowseDetailsView` 增加非拥有的 `m_realizedThumbItems` holder 索引。释放时只清理实际安装过缩略图的条目，重建模型前先清空旧指针集合；缓存容量和图像引用关系未改变。StateView 最近文件 chip 在 `deleteLater()` 前同步清空旧 icon 引用。
- `GuiPerfBenchmark` 和 runner 记录诊断开关的 requested/active 状态。比较窗口绘制诊断、Qt 私有探针、自然调度实验均标为 `diagnosticOnly=true`、`performanceValid=false`，避免直跑基准被误算为性能样本。
- 双页增加独立的首次请求预取静默期和门控回归，但首次 0ms 目前只保留为实验开关。未门控 A/B 虽有 18--23% 的翻页 P50 改善，却会在首个 `imageReady` 前启动邻页 codec；安全门控后共享负载 P50 约改善 13%、P95 基本持平，未达到默认门槛，因此默认仍为全 25ms。

网格隐藏时跳过 viewport 更新的候选已撤回：阶段数据中该阶段仅约 0.001ms，而 `clear_entries` 占关闭清理约 99%，没有实测收益。

## 证据

双页审计显示 after 的主要等待仍在请求准入和共享重任务额度（`permitWaitMs` P95 约 44–46ms，`applicationAdmissionMs` P95 约 134–138ms），loader 排空 P50 约 1.7ms、销毁结束 P50 约 8.4ms；因此没有改动绘制或关闭析构路径来掩盖真正热点。前台 lane 继续 opt-in，未达到默认路径的收益门槛。

当前版本真实 Windows 10k 浏览场景（共享负载）记录：扫描 3002.48ms、往返滚动 36864.18ms、关闭返回 13.93ms、关闭排空 14.08ms，关闭后缓存像素估计为 0。旧冻结二进制在同一共享负载下未在合理窗口内完成，已中止，不作为 before 样本；历史冻结报告中的 before 数据继续保留。

比较窗口最新所属窗口诊断增加了 owner `WM_PAINT` 记录：50/50 轮 owner 可见、非最小化、同进程并匹配 Qt 父窗口，交付到下一次 paint P50/P95 约 0.87/1.31ms，最大 paint 间隔约 91.6ms；仍未复现历史约 60 秒停绘，未改生产重绘逻辑。停留翻页完整 dwell 区间心跳 P95 基本持平（off/on 约 22.54/22.55ms），长尾只出现在区间外启动/收尾；浏览关闭分段诊断显示详情 holder/icon 清理与视频队列失效可以独立计时，但网格 `clear_entries` 仍是主要同步释放成本，三次万图 trace 为 7.531--11.005ms，约占缓存清理 99%。

## 验证

- 受影响 Release 专项：11/11 通过，日志：[perf-next-gate-final-focused.log](../../build/perf-next-gate-final-focused.log)，SHA-256 `99527506800A54A95ECEFA42FF1B4343C1AB798D6238C41C687ED3CE6DE350F0`。
- 全量 Release CTest：249/249 通过，181.73s，SHA-256 `24672ADBC28D0E9F39A40ADD098FF0B651BD82573C0267139782BDE5A4B3B89F`。日志：[perf-next-gate-final-full.log](../../build/perf-next-gate-final-full.log)。
- Python runner：38/38 通过。日志：[perf-next-gate-final-runner.log](../../build/perf-next-gate-final-runner.log)，SHA-256 `ECDC7A7E3B74AEB8E56F8F595E167677197FCEE5D68A5EAC7634790DE6F80AA9`。
- 比较诊断直跑复核：[classified-v2](../../build/perf-next-compare-diagnostic-classified-v2/gui-result.json) 明确记录 `requested=true/active=true`、`diagnosticOnly=true`、`performanceValid=false`。
- 语法检查 `py_compile` 和 `git diff --check` 通过；后者只有既有 LF/CRLF 转换提示。

当前可接受的默认优化是 holder 生命周期索引、StateView icon 引用及时释放和无元数据路径的重复 stat 移除。双页首次 0ms、浏览 `QPixmap` 同步销毁和 dwell 区间外长尾均暂不进入默认路径；比较停绘、双页共享额度长尾和网格 `clear_entries` 仍需独占环境的 WPR/WPA 或等效后端采样，本轮壁钟数据受共享后台任务影响，不能直接写成 8GB 设备验收。
