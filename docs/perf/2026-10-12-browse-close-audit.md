# 浏览关闭路径审计（2026-10-12）

本次审计保留 64MiB 缩略图像素预算、同步释放语义、过期任务取消和重开行为。网格隐藏 `update()` 候选已在阶段数据中撤回：它只占约 0.001ms，未改善主要关闭阶段，最终代码继续保留原有无条件视口更新，以减少无实测收益的行为差异。`ThumbnailLoader` 的取消实现没有采用“空请求表即提前返回”，因为 `retainRequests()` 可能已经从请求表移除仍留在 QThreadPool 队列中的已取消任务；关闭仍必须清理这些任务。

StateView 的最近文件 chip 重建也在 `deleteLater()` 前同步清除旧 `QPushButton` 的图标引用。旧控件仍按原方式延迟销毁，只有 GUI 图像引用的生命周期缩短；预检世代、取消和最多六个 chip 的限制不变。

## 现有阶段证据

独立关闭诊断的三次万图样本中，网格隐藏期间 `ui.browse.clear_pixmap_cache` 为 8.7444、7.6101、11.0963ms；其中 `ui.thumbnail_cache.clear_entries` 为 8.6620、7.5312、11.0052ms，占缓存清理约 99%。`ui.browse.clear_viewport_update` 只有 0.0012–0.0016ms，因而本改动没有把主要关闭耗时误标成视口刷新，也没有声称端到端关闭已改善。缓存有序释放候选此前在真实千图/万图 pilot 未显示一致收益，仍保持撤回状态。

## 契约测试

`ThumbnailGridViewTest::hideDrainsPixelsAndRejectsLateResultsUntilReopened` 现在每次隐藏后重复调用两次 `clearPixmapCache()`，然后注入迟到结果并确认缓存仍为空；重新显示后仍能得到新缩略图。`StateViewTest::recentChipsCarryThumbAndPillStyle` 在列表重建后立即确认旧 chip 的 icon 已清除。两项测试验证重复隐藏/析构清理不会保留像素，也不会改变重开时的需求恢复。

本次没有以隐藏 `update()` 的微小阶段差异宣称性能收益。共享后台任务仍在运行，不能据此做独占机器或 8GB 设备验收。
