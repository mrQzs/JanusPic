# 浏览关闭清理后续审计（2026-10-13）

本轮继续以 64MiB 缩略图预算、关闭后缓存归零、同步资源排空和现有画质为约束。测试机器仍有其他项目后台任务运行，以下是共享负载下的分层结论，不作为独占环境或 8GB 设备验收数据。

历史三次万图关闭诊断中，`ui.thumbnail_cache.clear_entries` 分别耗时 8.662、7.531、11.005ms，占缓存清理约 99%；`ui.browse.clear_viewport_update` 仅约 0.001ms。该阶段主要对应同步销毁缓存条目持有的 `QPixmap` 引用，无法从 trace 精确归因到 Qt/驱动的物理释放。

已复核的候选均撤回：按 LRU 逐项移除的试验约 8.35ms，随后容器回收约 4.2ms，仍同步销毁相同数量的 `QPixmap`，没有稳定的端到端收益；交换容器或延迟析构只能把同样的释放成本移出当前计时，或在窗口关闭后继续持有图像内存，违反关闭后缓存归零和资源排空契约；将 `QPixmap` 析构移到工作线程也不安全。

因此本轮不改生产清理路径，不改变 LRU 顺序、64MiB 预算、取消行为或画质。下一步需要在独占负载下用 WPR/WPA 或等效 Qt/图形后端采样，确认释放成本来自 Qt 对象销毁、映射内存还是驱动资源，再评估可验证的批量释放方案。

## 后端分层复核（e6d，2026-10-13）

在当前冻结版本的 10k 夹具上再次采集完整 trace（机器仍有其他项目后台任务）。`browse_close_return` 为 11.7449ms，`close_drain` 为 11.8631ms；关闭前缓存 792 entries / 67,060,224B，关闭后为 0。进程 Private Bytes 从 229,400,576B 降至 167,817,216B。结果文件 SHA-256 为 `8BA308...`，原始 trace SHA-256 为 `3841D0...`，完整文件位于 `build/perf-browse-backend-current2/`。

关闭阶段的非析构路径合计约 0.03ms：`window_hide` 0.2961ms、`clear_demand` 0.0020ms、`invalidate_loader` 0.0071ms、`clear_recency` 0.0408ms、`clear_diagnostics` 0.0168ms、`clear_viewport_update` 0.0010ms；`thumbnail_cache.clear_entries` 8.2140ms，整体 `clear_pixmap_cache` 8.2839ms，约 99% 仍由同步 `QPixmap` 条目析构占用。`thumbnail.destroy_drain` 1.416ms 发生在浏览对象作用域结束后，不能作为 close-return 优化收益。

该分层没有发现可安全默认落地的生产改动：延迟或跨线程析构会违背关闭后归零和 Qt GUI 线程契约。保留同步清理，后续仍需独占负载下的 WPR/WPA 或等效图形后端采样。
