# 2026-10-12 delivery and window diagnostics

本轮目标是定位快速翻页回退、比较窗口偶发停绘和关闭尾段，保持缩略图 64MiB、图像画质、取消与排空语义。测试在 32GB 开发机上执行；其他项目后台任务继续运行，因此机器不是独占环境，所有差异只作为共享负载条件下的证据。

## 完成预读晋升候选

候选只在新请求把旧 neighbor 变成 primary 且真实 `QFuture::isFinished()` 为真时同步消费一次。运行中、同 primary、取消、文件变更和过期任务仍沿原路径。测试覆盖重入、删除 owner、超预算图像直接交付、缓存优先关闭、文件/token 失效和双页 25ms quiet period。

- `tSlideshowImageLoader`：42/42 通过，0 失败，0 跳过。
- 原生 qwait 对照：24 个进程，before/after ABBAAB，fast、dwell、dual-page、slideshow；协议与原始 trace 校验通过。
- after 快翻每进程出现 25–28 次实际晋升标记；before 为 0。
- 快速翻页首帧 P50 **+4.46%**（+1.510 ms），关闭返回 P50 **+18.15%**，关闭释放 P50 **+15.06%**。dwell 首帧 P50 −1.03%，dual-page 翻页 P50 −1.27%，但不足以抵消快翻回退。候选撤回，不进入默认路径。

候选完整比较报告：[perf-delivery-candidate-compare/report.json](../../build/perf-delivery-candidate-compare/report.json)。原始失败/尝试、候选源副本、diff 和绑定文件均保留在 `build/perf-delivery-*`；封存的旧 render 产物未修改。

## 窗口接收线程栈诊断

新增诊断只在专用 harness、两个显式环境开关和有效 PerfSession 下启用，不安装额外消息过滤器、不创建窗口、不挂起线程、不在线符号化。每个进程最多 64 条 state、32 条 close 记录，48 帧，64 个模块，单次最多 8 个模块查询；模块路径/base/size/PE timestamp 与 RVA 只表达捕获时的顺序查询，不能证明外部调用者、模块生命周期或 `DestroyWindow` 耗时。

6 个固定上一轮产品的诊断进程（compare/browse 交替各 3 次）通过：零 trace 丢失、scope 全配对、最终工作/交付计数归零，浏览缓存峰值仍为 64MiB。compare 的 50 次显式关闭超过 32 条 close 配额，后 18 次被明确标为截断；这是诊断覆盖限制，不是成功样本。栈分析报告：[perf-delivery-stack-analysis-v4/report.json](../../build/perf-delivery-stack-analysis-v4/report.json)。

已知同步 `SendMessage` 与异步 `PostMessage` 调用者边界测试通过（3/3），窗口诊断专项 53/53 通过；协议合成测试 4/4 通过。

## 回归

撤回候选后重新构建并运行完整 Release CTest：**249/249 通过，0 失败，328.58 秒**。受影响专项也分别通过：SlideshowImageLoader 42/42、DirectoryNavigator 30/30、QtPaintProbe 53/53。

主要证据 SHA-256：

- candidate compare report：`d428a06f9c510a1394ccb9a376fe267b828be1c94e6efa41ae029d6d72562d26`
- stack analysis report：`7032325bcb4f0de09f3dc14e6fb713e60df8af57519fde252476c76116ad0142`
- full regression log：`2675315713e5da1064d6fee338ab07264b09838de2d547acbc667f94e85b4`

下一步应单独设计“前台放映优先于缩略图额度等待”的实验：保持全局 max2、取消与防饥饿，补充额度获得/释放角色和队列深度事件，再以快翻开场 1–9 次作为主要观测。
