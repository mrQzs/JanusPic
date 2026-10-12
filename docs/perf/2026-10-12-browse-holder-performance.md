# 2026-10-12 浏览详情 holder 释放优化

万图目录的详情窗口此前在隐藏/关闭时遍历 `m_thumbByPath` 全量条目，并逐项清空图标。`m_requested` 会保留本目录已经请求过的路径，不能作为实际像素持有者集合；图标缓存淘汰也不能释放行上的 `QIcon` 引用。

本轮增加 `m_realizedThumbItems`，它是不拥有对象的 `QSet<QStandardItem*>`，只登记真正安装了非文件夹缩略图的行。图片、视频回填和图标缓存命中都通过 `installThumbnailIcon()` 登记；重建模型前先清掉旧指针集合，隐藏/关闭时只清集合中的图标再释放集合。64MiB 缩略图缓存、画质、取消和迟到结果丢弃规则保持不变。

## 验证

- `BrowseDetailsView`：**16/16 通过**，包括 1025 行稀疏目录只回填一行后隐藏释放，以及重建前清 holder、旧路径迟到回投丢弃、新路径正常回填。日志 `build/perf-next-browse-holder-test-v2.txt`，SHA-256 `37E99BA4DC269360718AA306C316729B91141B815E5CCA19D9EE1BB3D2CF9170`。
- holder Release 构建日志 `build/perf-next-browse-holder-build-v2.log`，SHA-256 `73C1F13A5878348BACEF35F2D9A269B4B31E9B35DBE4201D703EE2D6C6B8FAF1`。
- 与额度追踪合并后的 Release CTest：**249/249 通过，0 失败，215.89 秒**。日志 `build/perf-next-full-regression-holder.log`，SHA-256 `0FC971BECE286FB69D3E0D0EFF0FA0075E988F42C051B55246EC00CAA3E1C0F4`。

本轮保留的是算法/生命周期对照：关闭路径从全量目录规模降为实际持有缩略图规模；没有把共享后台任务下的壁钟差异宣称为独占机器性能收益。后续如需量化关闭耗时，应在同一机器负载下用 1k/10k 目录分别采集 close-return、drained 和 destroyed 三个端点。
