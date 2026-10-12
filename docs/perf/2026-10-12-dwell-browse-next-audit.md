# 停留心跳与浏览关闭后续审计（2026-10-12）

本次审计针对两个尚未证明修复的问题：停留翻页心跳长尾，以及浏览窗口关闭返回/排空回退。测试仍在共享负载环境执行（其他项目后台任务保持运行），因此壁钟结果只用于分层定位，不能作为独占机器验收。64MiB 缩略图预算、画质、取消和同步释放契约保持不变。

## 停留翻页心跳

当前 `slideshow-navigation-dwell` 的完整停留区间心跳 P95 在前台额度 lane off/on 中为 22.543ms / 22.550ms（分别 1380 / 1365 个样本），P50 为 18.260ms / 18.608ms，最大值为 32.336ms / 29.002ms。区间外 P95 为 25.088ms / 21.424ms，但最大间隔为 731.700ms / 751.042ms；这些间隔落在启动或收尾，不在停留窗口内，不能归因于停留翻页。两臂均 50/50 个动作完成，trace 和分层样本丢失均为零。停留等待 P95 为 513.608ms / 509.405ms；slideshow permit wait P95 约 26.088ms → 25.654ms，未显示额度等待是心跳回退根因。

代码复核显示播放中的 `m_frameTimer` 每 100ms 更新进度条和时间标签，并在 Ken Burns 开启时请求重绘。这些调用属于现有动画与画质节拍；改用另一种 timer、改变 qWait/事件分派或跳过重绘都会改变工作负载和视觉语义。本轮没有找到既能降低区间内心跳、又不改变节拍、取消和画质契约的安全默认优化，因此保持生产路径不变。

因此本轮没有改变产品计时器类型、自动播放节拍、qWait 或动画调度。那些改动会改变工作负载的事件分派，而不是优化图像加载路径。

## 浏览关闭分层

当前共享负载 10k 场景记录：缓存 792 项、逻辑像素估计 67,060,224 bytes（64MiB 内预算），往返滚动 36,864.18ms，关闭返回 13.93ms，排空 14.08ms，关闭后逻辑缓存为 0。历史正式 pilot 的关闭审计显示 10k `ui.thumbnail_cache.clear_entries` 占缓存清理约 99%；视口 `update()` 阶段仅约 0.001ms。

旧候选的 trace 还显示，按 LRU 逐项移除并没有带来稳定端到端收益：一次 10k 关闭的 `clear_lru_oldest_first` 约 8.35ms，容器回收约 4.2ms；它仍然同步销毁相同数量的 `QPixmap` 引用。把清理改成后台或延迟会暂时保留图像引用，违反关闭后缓存为零和当前 loader/资源排空契约，故不落地。

## 新增默认关闭的分层诊断

为下次独占环境复现补齐了以下阶段事件，未改变生产行为：

- `ui.browse.window_hide` 与 `ui.browse.invalidate_video_thumbs`：浏览窗隐藏及视频共享队列失效。
- `ui.browse.details_release_thumbnails`：详情视图整体释放。
- `ui.browse.details_clear_demand`、`ui.browse.details_invalidate_loader`、`ui.browse.details_clear_holders`、`ui.browse.details_clear_icon_cache`：详情视图请求、loader、已安装图标 holder 和 512 项图标缓存分别计时。

这些事件只在已有诊断会话启用时写入有界 trace，不修改缩略图 loader 接口或缓存淘汰顺序。下一次复现应比较网格 `clear_entries`、详情 holder/icon 清理和两个 loader 的排空时间，并同时记录各阶段的 in-flight/pending bytes；在此之前不把单次共享负载关闭时间宣称为算法收益。

## 验证

- Release 受影响构建：`tBrowseDetailsView`、`tFileBrowserWindowE2E` 成功。
- 受影响测试：BrowseDetailsView、FileBrowserWindowE2E 2/2 通过。

