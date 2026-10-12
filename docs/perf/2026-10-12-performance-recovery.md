# 性能回归修复：双页调度、消除初始化与比较绘制诊断

本轮保留双页方向预取与25ms静默期、消除并行执行策略。完整对照中，双页翻页P50 **167.524 → 114.438ms（−31.69%）**，关闭排空 **44.049 → 10.429ms（−76.32%）**；消除端到端中位数 **15,377.382 → 7,920.279ms（−48.49%）**。64MiB缩略图预算与图像输出契约保持。**比较窗口历史停绘仍未定位，不能宣称修复。**

本报告接续[第二批报告](2026-10-11-second-batch.md)，完整保留首候选失败、独立筛选和最终对照。Release全量246/246测试目标通过，两个原条件性跳过均另行补测通过。同时保留已观察到的代价：双页close()返回增加4.1875ms，消除Run增加6.66%、父子Private采样峰增加0.39%；超分启动区间和放映末窗清理的差值在下文单独核对。不能据主要目标改善宣称所有场景都变快。测试仍来自32GB开发机，真实8GB设备未验收。

## 实现与范围

- 双页复用 `ImageLoadCoordinator` 的在途请求身份、当前页优先准入、可取消额度和排空机制；仍需使用的预取可提升为当前页，避免重建同目标任务。取消后唤醒额度等待者，已进入不透明 codec 的工作仍等待返回。
- 双页继续使用完整 `readFrame(0)`，保持原 **512MiB** 解码缓存字节上限、无额外条目上限、最多两个 active 和六个 wanted。窗口持有超出缓存预算的当前图像，方向改变和绘制可复用；按路径、文件大小与修改时间验证身份。不读取双页不展示的 EXIF。
- 关闭时先清窗口持有和缓存，等待 future、GUI 交付局部图像及加载器排空后销毁。同步 `decodePage` 兼容入口使用同一缓存，读前捕获文件身份、读后验证，不新增第二套缓存。
- 新修正将邻页顺序改为方向感知：初始优先逻辑下一跨页，实际跨页前进/后退后优先对应方向。RTL 仅改变展示，封面配对变化只重新记录跨页索引，均不误改阅读移动偏好。所有当前页交付及信号接收方返回后，再等待 **25ms** 才启动尚未开工的邻页；新请求重置该静默期，已在途同目标可直接提升，关闭停止定时器。当前页准入不增加此延迟，其他加载器默认 `prefetchDelayMs=0`。这给绘制和快速翻关留出机会，并不保证预取之前已经绘制或实际呈现。
- 仅消除模型（protocol 3）默认使用 `ORT_PARALLEL + inter-op 2`；抠图、超分保持 `ORT_SEQUENTIAL + inter-op 1`。ALL 图优化、预打包、禁 CPU arena/禁 memory pattern、模型哈希校验、输入输出文件协议保持。
- 比较窗口诊断须同时开启性能追踪与精确字符串开关 `JANUS_PERF_COMPARE_PAINT_DIAGNOSTICS=1`，记录 update、paint、Expose、native 状态及局部区域。关闭时不新增定时器、线程或文件 I/O；原来的 `QWidget::update()` 行为保持，没有增加定时 repaint。

双页修改源于既有六轮全部 300 次翻页/关闭样本的操作级归因：旧实现整代失效并重复提交仍在途的下一跨页；旧任务在额度等待期间无法取消，需要取得额度才能退出。旧第二批三个 after 轮分别有 62/51/56 个翻页时仍等待额度的旧任务、16/9/16 个关闭时仍等待额度的旧任务。相关区间与 Document worker 的重叠为零，因此不能归因于当时的文档前景任务；scope 起点也不等于 FIFO 实际入队时间。[归因及全部样本](../../build/perf-recovery-dual-analysis.json)、[设计边界](../../build/perf-recovery-dual-design.md)、[首候选冻结源码契约](../../build/perf-recovery-dual-final-source-contract.json)保留推导依据。以上是旧样本归因，不是修复后的性能数字。

## 测量范围与版本

沿用 Windows 32GB 开发机、Qt 6.10.1、MSVC 2022 Release。首个完整候选按 before/after/after/before/before/after 完成 GUI 六场景共 **36 个独立进程**，随后完成 AI 三场景共 **18 次独立调用**，场景和版本各三次。固定 `QT_SCREEN_SCALE_FACTORS=2;2;2;2`、`QT_SCALE_FACTOR=1`。计时期间不并行构建、回归或重分析。新修正已按同一顺序独立重测，不覆盖或与首批样本混合。

基线源码内容 SHA256 为 `5226ea896fe45c3ca216e4d648a9e57d60cf430c6b2ce8161fcb47d2bd10d9ae`，首个完整候选为 `a8be4a42ddafbe523a5ee23fc3f1e316b8df6676211efa5029f011b8f230f108`。见[基线 provenance](../../build/perf-recovery-before/provenance.json)、[基线源码 ZIP](../../build/perf-stage2-accepted-source.zip)、[首候选 provenance](../../build/perf-recovery-final-build/provenance.json)和[首候选源码 ZIP](../../build/perf-recovery-final-source.zip)。这些历史指纹和归档保持不变，不能用来标记后续方向/静默期修正。

accepted冻结源码内容SHA256为 `0f23dc31b904a4d7a8e109834c75b9da2c6195f13e9f9f011e4b8b5c7e8517db`，与独立prefetch筛选源码内容一致；二进制与源码归档身份由 [完整provenance](../../build/perf-recovery-accepted-build/provenance.json) 固定。源码ZIP SHA256为 `481e0b24c1574171f148e27c3637866be5b6ae0cdcc936cf727eaaa7b6bf7b96`。[源码ZIP](../../build/perf-recovery-accepted-source.zip)。新矩阵实际写入 `build/perf-recovery-accepted` 与 `build/perf-recovery-ai-accepted`，与a8be候选及独立筛选的任何样本均不合并。

本报告在全部测量与回归结束后更新；冻结ZIP中保留测量时的报告草稿。发布前逐一核对冻结清单：1230项中仅一项Python派生字节码缓存被分析导入重建，其余1229项一致，包含该缓存对应的脚本源、全部产品与测试源码；随后只更新本报告。差异在发布记录中保留。不能用更新后的整个工作目录哈希替代上述测量身份。[发布复核记录](../../build/perf-recovery-final-report-publication.json)

普通交互 P50/P95 使用保留的原始动作；每进程至少 50 次有效普通动作才报告 P95，同时列出三个进程各自的统计。动作在同进程内有关联，不当作独立机器样本。AI 仅报告三个样本和描述性中位数，不计算 P95。Private Bytes 按同一采样批次求父子进程之和后取峰值，Working Set 分列，不相加独立 lifetime 峰值。请求采样间隔 10ms，事件缓冲 4MiB、每进程诊断文件预算 64MiB。

素材及模型的计时外哈希会预热系统文件缓存；未清空 OS 缓存，不称为冷盘测试。逻辑 I/O 不等于物理磁盘 I/O，paint 不等于实际屏幕呈现。带比较绘制或 ORT 日志 observer 的批次标记为诊断，不进入正式性能对照。

## 首个完整候选：双页未通过，全部样本保留

`a8be4a42…` 的 36 个 GUI 进程和 18 次 AI 调用均已纳入独立报告。双页下表动作统计分别保留 before/after 各 150 次（3 进程 × 50），P50/P95 为动作合并统计；三进程各自的统计及所有其他 GUI 场景见[完整 matched JSON](../../build/perf-recovery-matched.json)。不得用独立进程中位数的中位数冒充该合并 P50。

| 双页指标 | before | 首候选 after | P50 / 中位变化 |
|---|---:|---:|---:|
| 首次绘制 P50 / P95 ms | 123.137 / 142.951 | 122.920 / 140.073 | −0.18% |
| 翻页目标首绘 P50 / P95 ms | 163.748 / 207.458 | 170.541 / 207.325 | **+4.15%** |
| 关闭释放 P50 / P95 ms | 44.668 / 65.422 | 50.751 / 66.265 | **+13.62%** |
| `close()` 返回 P50 / P95 ms | 2.438 / 3.817 | 4.379 / 5.769 | +79.62% |
| 逻辑缓存字节 P50 | 62,914,560 | 50,331,648 | −20.00% |
| 三进程 lifetime Private 峰中位数 bytes | 489,324,544 | 477,040,640 | −2.51% |

缓存持有降低没有抵消交互回退，**不接受该候选作为双页性能修复完成版**。[决策及原值](../../build/perf-recovery-initial-candidate-decision.json)保留完整来源和结论。没有删除慢样本、筛选窗口或替换基线。

操作级分析支持继续修改预取时机和方向：首候选仍固定先上一跨页，部分邻居在初始目标绘制前进入不可中断的完整读取，下一跨页请求与关闭只能等待其返回。三个 after 进程关闭到最后 worker 完成的中位数为 43.702/43.107/42.361ms，before 为 32.029/34.618/36.852ms；最后交付到销毁仍约 5ms。另有“等待 GUI 交付的 future 占据 active 槽位”的准入差异，不能把全部时间归于单一代码段。原始重复 readFrame 从 before 三轮 2/1/1 降为 after 0/0/0，但单纯减少重复任务没有兑现总耗时收益。[全部 300 窗口工作量](../../build/perf-recovery-dual-matched.json)、[瓶颈报告 v2](../../build/perf-recovery-dual-bottleneck-v2.md)、[逐窗口来源](../../build/perf-recovery-dual-bottleneck-v2.json)

方向预取与25ms静默期由上述证据提出，之后完成独立筛选与完整accepted对照（见下文）。仍保持双页 512MiB 缓存上限、两个 active、六个 wanted，以及既有 64MiB 缩略图预算；没有降低图像尺寸或精度。时间重叠只能证明已开工工作存在，不能据此预先量化新策略收益。

首候选 AI 的 18 次调用均完整，36 个宿主/worker 进程实例关联通过，零丢失、无溢出；额外 observer 事件不存在，三场景各六次的完整输出像素哈希一致。以下列出全部端到端值，次序为各版本的第 1/2/3 次，没有 P95。

| 场景 | before 三次 ms | 首候选 after 三次 ms | 中位变化 |
|---|---|---|---:|
| portrait | 1022.7298 / 1129.6048 / 1107.4283 | 1035.2973 / 1119.5441 / 1010.2560 | −6.51% |
| upscale2 | 1084.5028 / 1185.4353 / 1096.0333 | 1074.6042 / 1086.4149 / 1074.3992 | −1.96% |
| inpaint | 15537.8976 / 15423.8412 / 15470.4546 | 7777.6732 / 7901.1070 / 7801.4572 | **−49.57%** |

| 消除指标中位数 | before | 首候选 after | 变化 |
|---|---:|---:|---:|
| CreateSession ms | 9,583.3310 | 1,755.0177 | −81.69% |
| Run ms | 3,166.9587 | 3,341.1097 | **+5.50%** |
| 同批父子 Private 采样峰 bytes | 794,763,264 | 794,140,672 | −0.08% |

收益来自初始化缩短，Run 回退仍是明确取舍。全部阶段、每次父子同批峰及分列 Working Set、输出哈希见[AI 完整报告](../../build/perf-recovery-ai-final-analysis/report.json)及[全部指标样本 CSV](../../build/perf-recovery-ai-final-analysis/samples.csv)。这些是首候选实测值，与下文新accepted对照分开保留。

## 新修正的完整前后对照

### 独立双页筛选：六轮，不并入正式矩阵

同一 `0f23dc31…` 源码先单独完成 before/after/after/before/before/after 六进程筛选；每轮50次，保留全部300窗口。下表来自筛选自身的三个前/后三进程，不能与后续正式矩阵混池。[筛选 JSON](../../build/perf-recovery-prefetch-matched.json)、[CSV](../../build/perf-recovery-prefetch-matched.csv)

| 场景 / 指标 | 样本前/后 | before P50 / P95 ms | after P50 / P95 ms | P50 Δms / % | P95 变化 |
|---|---|---|---|---|---|
| dual-page / `dual_page_first_paint` | 动作 150/150 | 122.510 / 138.972 | 121.669 / 144.009 | -0.841 / -0.69% | +3.62% |
| dual-page / `dual_page_turn_first_paint` | 动作 150/150 | 159.731 / 211.226 | 113.166 / 130.345 | -46.565 / -29.15% | -38.29% |
| dual-page / `dual_page_close_return` | 动作 150/150 | 2.437 / 3.771 | 6.327 / 8.283 | +3.890 / +159.59% | +119.64% |
| dual-page / `dual_page_close_release` | 动作 150/150 | 45.062 / 68.705 | 9.944 / 12.989 | -35.119 / -77.93% | -81.09% |

| 轮次 | readFrame进入 / 未证明 | 重复readFrame | decode结果计数 | GUI交付结果计数 | 可映射窗口 | 销毁/排空 |
|---|---|---|---|---|---|---|
| 01-before | 314 / 0 | 1 | {"ok": 314, "cancelled": 176} | {"ok": 200, "stale_cached": 194, "cancelled": 96} | 50/50 | 50/0 |
| 02-after | 200 / 0 | 0 | {"ok": 200} | {"ok": 200} | 50/50 | 50/50 |
| 03-after | 200 / 0 | 0 | {"ok": 200} | {"ok": 200} | 50/50 | 50/50 |
| 04-before | 324 / 0 | 1 | {"ok": 324, "cancelled": 166} | {"ok": 201, "stale_cached": 194, "cancelled": 95} | 50/50 | 50/0 |
| 05-before | 322 / 0 | 1 | {"ok": 322, "cancelled": 168} | {"ok": 201, "stale_cached": 194, "cancelled": 95} | 50/50 | 50/0 |
| 06-after | 200 / 0 | 0 | {"ok": 200} | {"ok": 200} | 50/50 | 50/50 |

静默期邻居准入按冻结源码重放核对：02-after 可证明50/50窗口，其中0个启动邻居，0个unknown；03-after 可证明50/50窗口，其中0个启动邻居，0个unknown；06-after 可证明50/50窗口，其中0个启动邻居，0个unknown。本夹具快速翻页并立即关闭，after邻居都未启动；收益不能推论为所有阅读节奏更快。长期停留与反向阅读暂无独立性能基准；timer arm/timeout未直接观测，不能据重放伪造精确25ms唤醒时间。

筛选 after 的150个窗口均销毁且六项逻辑库存清零。读取进入是源码契约支持的 readFrame 调用证据，不是物理磁盘读取；取消与成功保持独立。快速翻关夹具没有证明长停留或反向阅读的预取收益。[逐窗口工作量与映射限制](../../build/perf-recovery-dual-prefetch-matched.json)

### accepted 完整 GUI：六场景、36进程、100项指标

六轮顺序固定为 before/after/after/before/before/after，场景与版本各三进程，全部正式窗口使用 Windows 原生平台与固定 DPR=2；采集完整、零丢失，无附加 observer/profile。动作P50/P95由保留的全部动作重算；每进程不足50次的总量或峰值只列三个进程中位数，P95用“—”。[全部100项及逐进程样本](../../build/perf-recovery-accepted-matched.json)、[完整CSV](../../build/perf-recovery-accepted-matched.csv)

| 场景 / 指标 | 样本前/后 | before P50 / P95 ms | after P50 / P95 ms | P50 Δms / % | P95 变化 |
|---|---|---|---|---|---|
| browse-1000 / `browse_scroll_all` | 进程 3/3 | 2,545.394 / — | 2,484.830 / — | -60.564 / -2.38% | — |
| browse-1000 / `browse_scroll_forward` | 动作 666/666 | 7.076 / 12.131 | 7.076 / 11.516 | +0.000 / +0.01% | -5.07% |
| browse-1000 / `browse_scroll_return` | 动作 663/663 | 2.790 / 7.901 | 2.869 / 7.880 | +0.079 / +2.85% | -0.27% |
| browse-1000 / `browse_close_drain` | 进程 3/3 | 11.862 / — | 11.492 / — | -0.370 / -3.12% | — |
| browse-10000 / `browse_scroll_all` | 进程 3/3 | 35,982.541 / — | 36,239.164 / — | +256.624 / +0.71% | — |
| browse-10000 / `browse_scroll_forward` | 动作 6666/6666 | 7.823 / 10.955 | 7.827 / 11.145 | +0.004 / +0.05% | +1.74% |
| browse-10000 / `browse_scroll_return` | 动作 6663/6663 | 8.047 / 11.465 | 8.059 / 11.107 | +0.012 / +0.15% | -3.13% |
| browse-10000 / `browse_close_drain` | 进程 3/3 | 12.753 / — | 12.727 / — | -0.026 / -0.21% | — |
| compare / `compare_two_first_paint` | 动作 150/150 | 78.092 / 96.382 | 78.664 / 97.989 | +0.572 / +0.73% | +1.67% |
| compare / `compare_four_first_paint` | 动作 150/150 | 96.606 / 124.195 | 95.994 / 121.950 | -0.612 / -0.63% | -1.81% |
| compare / `compare_close_release` | 动作 150/150 | 32.423 / 37.734 | 31.883 / 37.361 | -0.540 / -1.67% | -0.99% |
| slideshow / `slideshow_first_paint` | 动作 150/150 | 81.786 / 120.728 | 80.175 / 112.835 | -1.611 / -1.97% | -6.54% |
| slideshow / `slideshow_close_return` | 动作 150/150 | 2.821 / 3.581 | 2.749 / 3.420 | -0.072 / -2.55% | -4.50% |
| slideshow / `slideshow_close_release` | 动作 150/150 | 55.849 / 65.022 | 54.325 / 63.805 | -1.524 / -2.73% | -1.87% |
| slideshow / `slideshow_all_closed_drain` | 进程 3/3 | 6.855 / — | 16.906 / — | +10.051 / +146.63% | — |
| dual-page / `dual_page_first_paint` | 动作 150/150 | 122.978 / 148.272 | 123.761 / 141.510 | +0.783 / +0.64% | -4.56% |
| dual-page / `dual_page_turn_first_paint` | 动作 150/150 | 167.524 / 217.313 | 114.438 / 129.990 | -53.086 / -31.69% | -40.18% |
| dual-page / `dual_page_close_return` | 动作 150/150 | 2.451 / 3.650 | 6.639 / 8.820 | +4.188 / +170.84% | +141.67% |
| dual-page / `dual_page_close_release` | 动作 150/150 | 44.049 / 61.486 | 10.429 / 13.959 | -33.620 / -76.32% | -77.30% |
| burst / `burst_image_available` | 动作 150/150 | 4.825 / 107.780 | 4.728 / 105.249 | -0.096 / -2.00% | -2.35% |
| burst / `burst_converge` | 动作 150/150 | 13.346 / 117.495 | 13.457 / 114.358 | +0.111 / +0.83% | -2.67% |

三个进程各自的动作P50或场景总量如下；不由这三个数计算P95，也不替代上表合并动作P50。

| 指标 | before第1/2/3进程 ms | after第1/2/3进程 ms |
|---|---|---|
| browse-1000 / `browse_scroll_all` | 2,534.686 / 2,545.394 / 2,595.979 | 2,484.830 / 2,749.963 / 2,467.016 |
| browse-1000 / `browse_scroll_forward` | 7.000 / 7.015 / 7.301 | 6.848 / 7.594 / 6.856 |
| browse-1000 / `browse_scroll_return` | 2.804 / 2.788 / 2.780 | 2.794 / 3.126 / 2.714 |
| browse-1000 / `browse_close_drain` | 11.862 / 11.308 / 12.520 | 12.300 / 11.484 / 11.492 |
| browse-10000 / `browse_scroll_all` | 37,135.375 / 35,427.985 / 35,982.541 | 36,289.221 / 35,765.801 / 36,239.164 |
| browse-10000 / `browse_scroll_forward` | 7.958 / 7.739 / 7.807 | 7.891 / 7.717 / 7.876 |
| browse-10000 / `browse_scroll_return` | 8.226 / 7.919 / 8.028 | 7.963 / 8.073 / 8.095 |
| browse-10000 / `browse_close_drain` | 12.753 / 12.529 / 13.212 | 14.316 / 12.727 / 11.746 |
| compare / `compare_two_first_paint` | 79.611 / 77.812 / 78.016 | 77.613 / 77.372 / 79.637 |
| compare / `compare_four_first_paint` | 96.606 / 94.643 / 96.486 | 95.906 / 94.954 / 96.279 |
| compare / `compare_close_release` | 32.589 / 32.815 / 31.974 | 31.912 / 31.678 / 31.685 |
| slideshow / `slideshow_first_paint` | 81.495 / 81.432 / 83.340 | 80.368 / 80.175 / 79.333 |
| slideshow / `slideshow_close_return` | 2.739 / 2.862 / 2.813 | 2.698 / 2.748 / 2.799 |
| slideshow / `slideshow_close_release` | 55.985 / 55.009 / 56.536 | 54.416 / 54.943 / 53.644 |
| slideshow / `slideshow_all_closed_drain` | 6.651 / 6.855 / 6.885 | 61.059 / 16.906 / 5.483 |
| dual-page / `dual_page_first_paint` | 124.527 / 122.173 / 122.397 | 129.099 / 123.731 / 120.247 |
| dual-page / `dual_page_turn_first_paint` | 171.399 / 168.697 / 153.114 | 114.438 / 111.496 / 120.077 |
| dual-page / `dual_page_close_return` | 2.451 / 2.385 / 2.508 | 6.736 / 6.669 / 6.574 |
| dual-page / `dual_page_close_release` | 44.204 / 42.469 / 44.049 | 10.286 / 10.453 / 10.301 |
| burst / `burst_image_available` | 4.843 / 4.835 / 4.750 | 4.728 / 4.704 / 4.755 |
| burst / `burst_converge` | 13.512 / 13.273 / 13.334 | 13.341 / 13.424 / 13.574 |

以下每格是三个独立进程的采样峰中位数（bytes），无P95；包括准备/收尾，不能归为单次操作内存。Working Set可能含共享页；缓存、窗口持有、pending图像不能相加为Private Bytes。

| 场景 | Private bytes前→后 | 变化 | Working Set bytes前→后 | 变化 |
|---|---|---|---|---|
| browse-1000 | 190,136,320 → 189,587,456 | -0.29% | 299,343,872 → 298,745,856 | -0.20% |
| browse-10000 | 229,945,344 → 228,589,568 | -0.59% | 336,412,672 → 335,216,640 | -0.36% |
| compare | 200,810,496 → 200,818,688 | +0.00% | 301,268,992 → 301,142,016 | -0.04% |
| slideshow | 230,629,376 → 229,908,480 | -0.31% | 328,953,856 → 330,072,064 | +0.34% |
| dual-page | 489,435,136 → 451,698,688 | -7.71% | 608,415,744 → 574,599,168 | -5.56% |
| burst | 380,809,216 → 381,321,216 | +0.13% | 479,223,808 → 480,075,776 | +0.18% |

**耗时回退完整清单。** 以下列出100项中所有正向的耗时差值（包含场景总量、CPU时间和心跳统计），不以小样本或“噪声”解释掉回退，也不据此作统计显著性结论。

| 场景 | 指标 | 统计量 | 前→后 ms | 绝对Δms | 变化 |
|---|---|---|---|---|---|
| browse-1000 | `browse_scroll_forward` | P50 | 7.076 → 7.076 | +0.0005 | +0.01% |
| browse-1000 | `browse_scroll_return` | P50 | 2.790 → 2.869 | +0.0794 | +2.85% |
| browse-1000 | `gui_heartbeat_max` | 三进程中位数 | 514.852 → 516.619 | +1.7668 | +0.34% |
| browse-1000 | `gui_heartbeat_p95` | 三进程中位数 | 19.401 → 19.795 | +0.3938 | +2.03% |
| browse-10000 | `browse_scroll_all` | 三进程中位数 | 35,982.541 → 36,239.164 | +256.6239 | +0.71% |
| browse-10000 | `browse_scroll_forward` | P50 | 7.823 → 7.827 | +0.0038 | +0.05% |
| browse-10000 | `browse_scroll_forward` | P95 | 10.955 → 11.145 | +0.1902 | +1.74% |
| browse-10000 | `browse_scroll_return` | P50 | 8.047 → 8.059 | +0.0121 | +0.15% |
| burst | `burst_converge` | P50 | 13.346 → 13.457 | +0.1107 | +0.83% |
| burst | `gui_heartbeat_max` | 三进程中位数 | 662.426 → 669.068 | +6.6419 | +1.00% |
| burst | `gui_heartbeat_p95` | 三进程中位数 | 20.016 → 21.009 | +0.9937 | +4.96% |
| burst | `harness_window_startup` | 三进程中位数 | 657.141 → 663.915 | +6.7737 | +1.03% |
| compare | `compare_two_first_paint` | P50 | 78.092 → 78.664 | +0.5715 | +0.73% |
| compare | `compare_two_first_paint` | P95 | 96.382 → 97.989 | +1.6064 | +1.67% |
| compare | `gui_heartbeat_max` | 三进程中位数 | 654.580 → 667.312 | +12.7322 | +1.95% |
| compare | `image_available` | 三进程中位数 | 59.533 → 59.976 | +0.4435 | +0.74% |
| dual-page | `dual_page_close_return` | P50 | 2.451 → 6.639 | +4.1875 | +170.84% |
| dual-page | `dual_page_close_return` | P95 | 3.650 → 8.820 | +5.1705 | +141.67% |
| dual-page | `dual_page_first_paint` | P50 | 122.978 → 123.761 | +0.7826 | +0.64% |
| dual-page | `gui_heartbeat_p95` | 三进程中位数 | 27.034 → 27.947 | +0.9132 | +3.38% |
| slideshow | `gui_heartbeat_max` | 三进程中位数 | 661.077 → 661.497 | +0.4201 | +0.06% |
| slideshow | `gui_heartbeat_p95` | 三进程中位数 | 60.837 → 60.855 | +0.0180 | +0.03% |
| slideshow | `slideshow_all_closed_drain` | 三进程中位数 | 6.855 → 16.906 | +10.0510 | +146.63% |

双页 `close()` 返回本身为 2.4511 → 6.6386ms，绝对变化 **+4.1875ms**（+170.84%）；它与等待资源排空后销毁的 `close_release` 是不同边界，不能用总排空改善掩盖前者。

比较场景第0个双图/四图窗口原值单列，不从统计池移除。

| 轮次 | 首个双图 ms | 首个四图 ms |
|---|---|---|
| 01-before | 127.4143 | 124.5289 |
| 02-after | 128.2791 | 127.0830 |
| 03-after | 130.6338 | 126.2298 |
| 04-before | 133.5251 | 131.9787 |
| 05-before | 130.9294 | 123.1941 |
| 06-after | 129.3000 | 122.6020 |

缩略图保持默认64MiB字节预算；双页仍为原512MiB上限。本次未扩大任一缓存。

| 场景 | 关闭前逻辑像素bytes前 | 后 | 关闭后bytes三进程 |
|---|---|---|---|
| browse-1000 | 67,060,224 | 67,060,224 | 0 / 0 / 0（各版本） |
| browse-10000 | 67,060,224 | 67,060,224 | 0 / 0 / 0（各版本） |

正式双页工作量按窗口生命周期关联，失败、取消和未知映射保持各自类别：

| 轮次 | readFrame进入 / 未证明 | 重复readFrame | decode结果计数 | GUI交付结果计数 | 可映射窗口 | 销毁/排空 |
|---|---|---|---|---|---|---|
| 01-before | 341 / 0 | 2 | {"ok": 341, "cancelled": 149} | {"ok": 205, "stale_cached": 194, "cancelled": 91} | 50/50 | 50/0 |
| 02-after | 200 / 0 | 0 | {"ok": 200} | {"ok": 200} | 50/50 | 50/50 |
| 03-after | 200 / 0 | 0 | {"ok": 200} | {"ok": 200} | 50/50 | 50/50 |
| 04-before | 329 / 0 | 1 | {"ok": 329, "cancelled": 161} | {"ok": 201, "stale_cached": 194, "cancelled": 95} | 50/50 | 50/0 |
| 05-before | 312 / 0 | 1 | {"ok": 312, "cancelled": 178} | {"ok": 200, "stale_cached": 194, "cancelled": 96} | 50/50 | 50/0 |
| 06-after | 200 / 0 | 0 | {"ok": 200} | {"ok": 200} | 50/50 | 50/50 |

静默期邻居准入按冻结源码重放核对：02-after 可证明50/50窗口，其中0个启动邻居，0个unknown；03-after 可证明50/50窗口，其中0个启动邻居，0个unknown；06-after 可证明50/50窗口，其中0个启动邻居，0个unknown。本夹具快速翻页并立即关闭，after邻居都未启动；收益不能推论为所有阅读节奏更快。长期停留与反向阅读暂无独立性能基准；timer arm/timeout未直接观测，不能据重放伪造精确25ms唤醒时间。

after三个进程的各50次窗口均观察到 held/cache/pending/processing/inflight/queued 六项归零并排空销毁。before部分字段没有观测，不能填零或据此认定泄漏。逻辑释放不保证OS提交量立即下降。[完整逐窗口证据](../../build/perf-recovery-dual-accepted-matched.json)

突发切图的以下计数来自整场景完成scope汇总，包含准备/预取；不是最后50个目标的独占归因。decode scope进入不等于实际codec读取；read_full/read_scaled入口单列，取消不算成功。

| 轮次 | worker结果 | decode结果 | open_source结果 | 实际read调用结果 |
|---|---|---|---|---|
| 01-before | {"cancelled": 97, "cancelled_before_decode": 3, "ok": 52} | {"cancelled": 97, "ok": 52} | {"ok": 52} | {"ok": 52} |
| 02-after | {"cancelled": 96, "cancelled_before_decode": 4, "ok": 52} | {"cancelled": 96, "ok": 52} | {"ok": 52} | {"ok": 52} |
| 03-after | {"cancelled": 97, "cancelled_before_decode": 3, "ok": 52} | {"cancelled": 97, "ok": 52} | {"ok": 52} | {"ok": 52} |
| 04-before | {"cancelled": 98, "cancelled_before_decode": 2, "ok": 52} | {"cancelled": 98, "ok": 52} | {"ok": 52} | {"ok": 52} |
| 05-before | {"cancelled": 97, "cancelled_before_decode": 3, "ok": 52} | {"cancelled": 97, "ok": 52} | {"ok": 52} | {"ok": 52} |
| 06-after | {"cancelled": 97, "cancelled_before_decode": 3, "ok": 52} | {"cancelled": 97, "ok": 52} | {"ok": 52} | {"ok": 52} |

### accepted AI：每场景三个前/后三样本

以下仅来自新 accepted 独立分析：18次调用、36个宿主/worker实例全部关联，完整退出、零丢失、无溢出，附加ORT/绘制observer与实验profile均关闭。全部三次值保留，n=3只报告描述性中位数，没有P95。[完整阶段与资源报告](../../build/perf-recovery-ai-accepted-analysis/report.json)、[所有原始指标样本CSV](../../build/perf-recovery-ai-accepted-analysis/samples.csv)

| 场景 | before三次 ms | after三次 ms | 端到端中位数前→后 ms | 变化 |
|---|---|---|---|---|
| portrait | 1119.0699 / 1017.7144 / 1147.4001 | 1028.2368 / 1011.5585 / 1008.929 | 1,119.0699 → 1,011.5585 | -9.61% |
| upscale2 | 1080.1491 / 1083.715 / 1071.8088 | 1081.2896 / 1192.6163 / 1191.231 | 1,080.1491 → 1,191.2310 | +10.28% |
| inpaint | 15400.1421 / 15377.3822 / 15321.7721 | 7920.2792 / 7957.0375 / 7811.6473 | 15,377.3822 → 7,920.2792 | -48.49% |

| 场景 | 指标（n=3） | before中位数 | after中位数 | 变化 |
|---|---|---|---|---|
| portrait | CreateSession ms | 76.1210 | 74.2369 | -2.48% |
| portrait | Run ms | 296.3788 | 297.5062 | +0.38% |
| portrait | 同批父子Private峰 bytes | 156,188,672 | 159,043,584 | +1.83% |
| portrait | 宿主Working Set采样峰 bytes | 26,755,072 | 27,615,232 | +3.21% |
| portrait | worker Working Set采样峰 bytes | 149,131,264 | 154,091,520 | +3.33% |
| upscale2 | CreateSession ms | 20.9275 | 21.3888 | +2.20% |
| upscale2 | Run ms | 652.5223 | 653.4696 | +0.15% |
| upscale2 | 同批父子Private峰 bytes | 78,962,688 | 78,839,808 | -0.16% |
| upscale2 | 宿主Working Set采样峰 bytes | 23,416,832 | 23,453,696 | +0.16% |
| upscale2 | worker Working Set采样峰 bytes | 89,489,408 | 89,399,296 | -0.10% |
| inpaint | CreateSession ms | 9,435.6033 | 1,737.3891 | -81.59% |
| inpaint | Run ms | 3,133.9405 | 3,342.7023 | +6.66% |
| inpaint | 同批父子Private峰 bytes | 793,645,056 | 796,753,920 | +0.39% |
| inpaint | 宿主Working Set采样峰 bytes | 23,928,832 | 23,494,656 | -1.81% |
| inpaint | worker Working Set采样峰 bytes | 740,831,232 | 743,403,520 | +0.35% |

Private为每次同采样批次的父子之和再取峰，Working Set按进程分列。不同指标的中位数可能来自不同次调用，不能相加为一个样本。若Run增加，初始化收益不能消除这个取舍；上表保留其完整方向与幅度。

| 场景 | 输入完整像素SHA256（6/6一致） | 输出完整像素SHA256（6/6一致） |
|---|---|---|
| portrait | `5ca462a70c21f04a75f6c5a121260446c3947a2cbbd9b0e5a6e8c7a5bf72e968` | `d17896500767514da63570fa7cbd26fb1281a81f865436fa0f6db5fe6c4d19fd` |
| upscale2 | `9486d120eb696d1ab686eba363f6276616790965510b5a473382b605d2152aec` | `03a984d40d5a025d580f66a1b936773ab4fcb1e5db4d1dbd762fbdff5fcebc9d` |
| inpaint | `df1157906cf8f3b13541fd4590231910be574807c9e2e2cc7c9918446342dd0d` | `42e1ea2e57ff8bb96233d92fcf7d535b49597e6f7f02926331661505234f346a` |

素材仍为512×512的8位性能输入。其它位深/ICC/alpha契约由正确性回归覆盖，不以这三组性能素材代替。

### 额外回退的阶段复核

超分端到端中位数增加10.28%，全部六次保留。慢的两次after样本，宿主process_start开始至worker_main开始约132ms，其他四次约19–22ms；worker_main结束之后的保存/退出边界约17–19ms。增加集中于worker主流程之前，不能归为超分数值核或退出导出。该边界包含进程与CRT/DLL/Qt/PerfSession启动；现有事件无法进一步细分，不能猜作文件缓存、杀软或“噪声”，也不宣称这项回退已修复。[六次阶段与源码核对](../../build/perf-recovery-upscale-tail-review.md)、[原始记录索引](../../build/perf-recovery-upscale-tail-review.json)

`slideshow_all_closed_drain` 从最后一次close()返回后开始，等待所有关闭窗口的QPointer清空；文档/导航器排空在其后，不计入这项。before三值为6.6514/6.8546/6.8848ms，after为61.0589/16.9056/5.4834ms，中位数增加10.051ms（146.63%）。它是末次关闭后的剩余窗口寿命，不是50次关闭总量；也不能用150次close_release的中位改善掩盖这个差值。两个慢after的末窗均仍有任务处于不可中断读图：一例在关闭前约0.076ms刚进入新邻居读取，关闭后还需56.466ms才posted；另一例等待早先预取的约12.236ms尾部。其余四次均在读图前取消，posted仅需约0.12–0.21ms。原始事件明确了等待对象，但不足以认定某处源码增量改变了该调度概率。六次worker、GUI交付、延迟销毁阶段及限制见[专项核对](../../build/perf-recovery-slideshow-drain-review.md)、[事件索引](../../build/perf-recovery-slideshow-drain-review.json)。

## 消除执行策略：已完成的选择证据

同二进制策略实验采用 A/B/B/A/A/B 六次独立调用，A 为当时的顺序默认（sequential/inter-op 1），B 为 parallel/inter-op 2；保持 intra-op 4、ALL 图优化、预打包及其他模型选项一致。源码指纹 `fcbc1985863be1c59beae891226e2213c9da1bc5a9f40ea9a5c2163c298e2ec0`。常规性能追踪开启，额外 ORT 日志 observer 关闭；每次使用新宿主、新 worker 和新 Session。

| 指标 | 顺序中位数 | 并行中位数 | 变化 |
|---|---:|---:|---:|
| 端到端调用 ms | 15,613.079 | 7,859.269 | −49.662% |
| CreateSession ms | 9,621.438 | 1,743.028 | −81.884% |
| Run ms | 3,190.195 | 3,385.417 | **+6.119%** |
| 同批父子 Private 采样峰 bytes | 793,325,568 | 794,144,768 | +0.103% |
| worker lifetime Private 峰 bytes | 788,615,168 | 789,200,896 | +0.074% |

每组 n=3，全部六次值及逐指标来源见[样本 CSV](../../build/perf-recovery-parallel-profile-analysis/samples.csv)和[完整汇总](../../build/perf-recovery-parallel-profile-analysis/report.json)，无样本筛选。收益主要来自初始化，Run 增加是明确取舍；指标中位数可能来自不同轮次，不能相加构造一个样本。端到端边界为 client 调用至 worker 退出，不含之后的输出哈希及结果释放。6/6 完整像素 SHA256 均为 `42e1ea2e57ff8bb96233d92fcf7d535b49597e6f7f02926331661505234f346a`；性能素材为 512×512 的 8 位输入，不能推论全部内容或硬件。

更早的三类候选各自按 A/B/B/A/A/B 运行，合计 18 次。每类只与其同时段三个控制样本比较，没有跨时段合并九个控制样本。

| 候选 | 端到端中位数 ms：控制 → 候选 | 同批 Private 峰中位数 bytes：控制 → 候选 | 结论 |
|---|---:|---:|---|
| extended 图优化 | 14,767.577 → 13,358.994 | 794,505,216 → 588,754,944 | 不采用：完整像素哈希不同 |
| basic 图优化 | 15,034.758 → 13,907.981 | 795,033,600 → 588,476,416 | 不采用：完整像素哈希不同 |
| 禁预打包 | 15,359.058 → 15,131.961 | 794,615,808 → 794,005,504 | 不采用：端到端仅 −1.48%，Run +8.20% |

全部 18 次样本、不同像素哈希及来源保留于[CSV](../../build/perf-recovery-session-profiles-analysis/samples.csv)和[JSON](../../build/perf-recovery-session-profiles-analysis/report.json)。extended/basic 的像素不同不等于已证明视觉变差，但不满足保持原输出的门槛；禁预打包的三个样本范围与控制重叠，不足以支持替换默认。历史 profile 继续固定原顺序配置，不再称为相对新并行默认的单因素实验。

诊断将主要初始化延迟缩小至执行计划区间：单次顺序/并行观测中，DeviceBasedPartition 内部标记至初始化张量保存开始分别约 7,924.507/59.072ms。这两次使用不同冻结源码并带日志开销，不能用作正式收益百分比。固定 ORT v1.31 源码存在复用张量 freelist 扫描及 stream 计划的线性查找，支持随规模出现二次复杂度的热点假说，但没有函数级 CPU 采样证明该区间全部耗在某个循环。不得称为“预打包 8 秒”或已独立优化某一内存复用算法。[顺序观测](../../build/perf-recovery-session-tail-observation-analysis/report.json)、[并行观测](../../build/perf-recovery-parallel-observation-analysis/report.json)、[官方源码映射](../../build/perf-recovery-optimizer-map-v2.json)

并行观测的请求配置为 parallel/inter-op 2，`execution_fallback_count=0`，只表示捕获期间没有 ORT 明确回退日志，不是直接查询有效 Session 选项或测量 OS 线程数。七条固定初始化边界完整；图优化器仍有四个缺少 begin 的 manager end、一条截断日志，配对缺口如实保留。生产默认仅采用消除并行策略，保留诊断用 `sequential-baseline`；普通使用忽略实验环境变量。

## 比较窗口诊断与历史故障边界

历史偶发停绘仍未复现、未归因，也未宣称修复。用户已明确确认当时没有操作测试窗口。旧失败中图像已交付、GUI 心跳持续，却缺少当时的 update/exposure/native 状态；不能归因于用户操作、遮挡、锁屏或未经观测的系统状态。Qt mapped/exposed 与更新合并路径只是待验证假说。[原失败采集](../../build/perf-stage2-accepted/01-before/006-ui-compare-1/)、[历史分析](../../build/perf-stage2-accepted-failure-diagnosis.md)

新增 observer 曾引入独立的释放后访问：基类 `event()` 处理 `DeferredDelete` 可同步销毁窗口，诊断随后仍访问 `this`。原诊断第 07 批退出 `0xC0000005`；匹配的本机 PDB 将 Qt6Widgets.dll RVA `0x75044` 定位为 `QWidget::windowHandle +4`，支持该路径。已加 `QPointer` 存活检查和诊断开/关 × `deleteLater`/`WA_DeleteOnClose` 回归。没有 dump 或调用栈，不把符号解析当作完整崩溃栈证明；此诊断器崩溃与更早停绘分开归档。[修复依据](../../build/perf-recovery-compare-diagnostic-uaf.md)、[错误事件](../../build/perf-recovery-native-crash-event.json)、[符号解析](../../build/perf-recovery-native-crash-symbol.json)、[原诊断及未启动批次状态](../../build/perf-recovery-compare-diagnostics-original-analysis-v2/summary.md)

以下为此前单独冻结版本的独立诊断，未并入0f23正式性能矩阵；十个进程各50轮：**10/10 完整退出 0，500 窗口、1000 目标请求/目标绘制，2000 worker 和 2000 GUI 交付全部 ok**。raw、时间线及完成凭据完整，零丢失、无溢出。交付至目标绘制最长 **6.3001ms**，没有达到 1 秒调查阈值的请求。1000 个 mapped/exposed 不一致观察段、1000 次派发内无 paint 的 UpdateRequest 均未达到延迟调查条件；瞬态差异本身不代表故障。[摘要](../../build/perf-recovery-compare-diagnostics-v2-analysis/summary.md)、[完整结果](../../build/perf-recovery-compare-diagnostics-v2-analysis/summary.json)、[原始十批采集](../../build/perf-recovery-compare-diagnostics-v2/)

500 次关闭均依次观察到 close_requested、loader_drained、window_drained，且基准确认窗口 QPointer 已清空。窗口持有字节/数量、缓存字节/数量、在途路径、排队路径、待交付字节、处理中字节八项逻辑库存全部归零。共享 QImage 的缓存和持有不能相加为进程内存，也不代表分配器立即向 OS 归还提交页。[逐窗口释放证据](../../build/perf-recovery-compare-diagnostics-v2-review.json)

第 01 批仍有全场景心跳最大值 **1110.9991ms**，对应计数在首个 Compare 快照之前 **121.7645ms**（展开 raw 记录 241，微秒计数为 1110999）。因此不能称整个场景没有长 GUI 停顿。以上是附加观测的诊断证据，不并入正式性能；应用绘制不等于 DWM/屏幕呈现，成功完成的诊断批次不能证明历史故障已解决。[第 01 批分析](../../build/perf-recovery-compare-diagnostics-v2-analysis/01.json)

补充静态排查核对应用update调用、updates开关、Qt事件/映射路径等八条边界，仍未发现能定位历史停绘的新证据。旧采集缺少Qt私有脏区域、updateRequestSent、消息队列及完整native状态；当前源码审阅不能补回这些历史观测。未据此增加周期repaint或show/raise等默认行为，也没有新增原生重现。[冻结0f23源码静态复核](../../build/perf-recovery-compare-static-followup.md)

## 回归、限制与部署

- 首个完整候选 Release 全量 CTest **246/246**，307.50 秒；受影响专项先行通过 **9/9**。全量通过不等于每个条件性测试都未跳过；消除专项明确 **21 passed / 0 failed / 0 skipped**，约 74.87 秒。[全量日志](../../build/perf-recovery-full-regression.log)、[详细日志](../../build/perf-recovery-ctest-details.log)、[先行专项](../../build/perf-recovery-focused.log)
- 消除覆盖真实 8/16 位独立 FP32 参考、顺序/并行完整像素字节相等、format/ICC/alpha/未选区保留、源图/mask 不变；显式验证 worker 的五项请求配置、退出和环境恢复。另有预取消、真实 worker 启动后的取消、资源回收与重试，不声称取消恰好覆盖 CreateSession 或 Run 内部某一时刻。
- 双页覆盖在途预取提升、open 后取消、旧排队不读文件、额度全部被占用时仍可关闭、不透明 codec 完成前不销毁、实际像素清理、失败重试、RGBA64/alpha/ICC、超预算持有与文件变更。共用缓存兼容入口和重入 shutdown 也有回归。
- 已有 Python 验证两组分别 **64/64**、**33/33**，不合并为互不重复的测试数；诊断分析器另有 **11 项**轻量合成检查通过。依赖边界 **764 文件 / 0 例外**，翻译 **1,863 条**通过。[Python 验证](../../build/perf-recovery-python-validation.log)、[诊断 Python 验证](../../build/perf-recovery-python-diagnostics.log)、[合成检查](../../build/test-perf-recovery-compare-diagnostics.py)、[依赖](../../build/perf-recovery-final-dependencies.log)、[翻译](../../build/perf-recovery-translations-validation.log)
- 首候选独立只读代码审查未发现新增阻断问题，列出基线及 14 个实际审阅文件哈希；该结论不替代性能或回归，也不覆盖之后的方向/静默期修正。[审查记录](../../build/perf-recovery-final-code-review.json)

**新修正Release全量CTest 246/246通过，310.18秒。** 对应冻结源码 `0f23dc31b904a4d7a8e109834c75b9da2c6195f13e9f9f011e4b8b5c7e8517db`。[全量日志](../../build/perf-recovery-accepted-full-regression.log)、[详细Qt日志](../../build/perf-recovery-accepted-ctest-details.log)

原全量运行有两个条件性SKIP：`SlideshowMusicRuntimeTest::initTestCase()` 未开启真实音频smoke，`MainWindowPyramidTest::nativeGigabyteFixtureThroughMainWindow()` 未提供可选TIFF。不能把246/246写成所有Qt用例零跳过。

两个原SKIP另行启用后补跑三进程，保留原CTest日志而不改写其跳过状态。[补测结果](../../build/perf-recovery-optional-regression/results.json)

| 补测进程 | 退出码 | PASS条目 | SKIP条目 | 来源 |
|---|---|---|---|---|
| 01-music-runtime | 0 | 6 | 0 | [Qt日志](../../build/perf-recovery-optional-regression/01-music-runtime.qt.log) |
| 02-tiff-fixture | 0 | 3 | 0 | [Qt日志](../../build/perf-recovery-optional-regression/02-tiff-fixture.qt.log) |
| 03-main-window-tiff | 0 | 3 | 0 | [Qt日志](../../build/perf-recovery-optional-regression/03-main-window-tiff.qt.log) |

包括静音实体输出用例在内，本次补测没有SKIP。

TIFF夹具为逻辑8GiB RGBA64、磁盘不足1MiB的高度压缩文件，只验证有界访问；不是8GB电脑、物理8GiB文件或冷盘实验。主窗口补测使用offscreen平台，不证明原生屏幕呈现。音乐在载入前静音，补测不混入性能样本。

新增契约覆盖初始前向、实际后退、RTL/封面配对不误改方向、端点邻页，以及静默期替换、重入交付、重试与关闭清理。单额度机器的调度行为本轮仅作静态核对，没有独立单额度性能矩阵；多额度开发机的收益不能外推为该配置实测。

部署比较覆盖两版同名的 **52个相邻DLL/worker文件**，使用固定时间戳、排序及DEFLATE level9。[部署报告](../../build/perf-recovery-accepted-deployment/report.json)、[复算脚本](../../build/measure-perf-recovery-deployment.py)

| 范围 | before bytes | after bytes | 增量bytes |
|---|---|---|---|
| 匹配子集未压缩 | 72,906,752 | 72,925,696 | +18,944 |
| 匹配子集ZIP | 30,427,936 | 30,435,423 | +7,487 |

这不是完整安装包：不含主exe、benchmark、冻结清单外的插件/资源、AI模型与PDB。没有替换ORT运行库或引入OpenCV/libvips；部署报告记录的子集增量不能改写成完整应用零增量。

所有实验仍在 32GB 开发机上，真实 8GB 设备验收未完成；没有把限制内存/压力模拟写成实机结论。采样可能漏过瞬时峰；未做 WPR/WPA 物理 I/O、缺页或分配栈分析。少量文件身份查询仍在 GUI 线程；不支持取消的不透明 codec 仍须等其返回。额外 observer 开销没有用本轮正式开关矩阵验收，不能据此宣称代表场景均低于 3%。

保留方向预取/25ms静默期与消除parallel/inter-op 2默认策略：目标场景具有可复算的端到端收益，画质与资源释放回归通过，缩略图预算不变。a8be双页候选未通过的结论、extended/basic像素不一致、禁预打包收益不足的撤回结论保持。主要目标收益不覆盖其它回退；比较历史停绘、超分启动边界、放映末窗调度及真实8GB设备仍有调查或验收边界。没有引入第三方组件或凭未测收益替换默认算法。

原始样本、Perfetto时间线、源码/构建快照、JSON/CSV、测试日志、失败尝试与本报告由[封存脚本](../../build/seal-perf-recovery-evidence.py)统一归档。[证据ZIP](../../build/perf-recovery-evidence.zip)与[完成索引](../../build/perf-recovery-evidence-index.json)配套使用；索引是封存成功标志，包含ZIP校验值和[逐文件清单](../../build/perf-recovery-evidence-manifest.json)。

## 复算与证据

复算使用新输出路径，避免覆盖已留证据。首候选、独立筛选与完整accepted矩阵分别保存；生成器保留build审阅稿，最终文档另由发布脚本加入复核结论。

| 证据 | 入口与已有结果 |
|---|---|
| 首候选完整 GUI / AI | [旧运行入口](../../build/run-perf-recovery-final-all.py)、[GUI matched](../../build/perf-recovery-matched.json)、[AI 报告](../../build/perf-recovery-ai-final-analysis/report.json)、[未通过决策](../../build/perf-recovery-initial-candidate-decision.json)；原始输入 `build/perf-recovery-final` / `build/perf-recovery-ai-final` 保留 |
| 新 accepted GUI / AI | [GUI JSON](../../build/perf-recovery-accepted-matched.json)、[GUI CSV](../../build/perf-recovery-accepted-matched.csv)、[AI报告](../../build/perf-recovery-ai-accepted-analysis/report.json)、[AI样本](../../build/perf-recovery-ai-accepted-analysis/samples.csv)；原始输入 `build/perf-recovery-accepted` / `build/perf-recovery-ai-accepted` |
| 首候选双页回退归因 | [瓶颈 v2](../../build/perf-recovery-dual-bottleneck-v2.md)、[逐窗 JSON](../../build/perf-recovery-dual-bottleneck-v2.json)、[全部工作量](../../build/perf-recovery-dual-matched.json) |
| 双页原始归因与修复后工作量 | [旧样本归因脚本](../../build/perf-recovery-dual-analysis.py)、[修复对照分析器](../../build/analyze-perf-recovery-dual.py)、[已验证源码契约](../../build/perf-recovery-dual-final-source-contract.json) |
| 消除策略全部 24 次调用 | [早期 18 次样本](../../build/perf-recovery-session-profiles-analysis/samples.csv)、[并行策略 6 次样本](../../build/perf-recovery-parallel-profile-analysis/samples.csv)、[策略分析器](../../build/analyze-perf-recovery-parallel-profile.py) |
| ORT 初始化观测 | [观测分析器](../../build/analyze-perf-recovery-optimizer.py)、[名称映射](../../build/perf-recovery-optimizer-map-v2.json)、[并行观测结果](../../build/perf-recovery-parallel-observation-analysis/report.json) |
| 比较绘制与资源排空 | [分析器](../../build/analyze-perf-recovery-compare-diagnostics.py)、[库存复核脚本](../../build/summarize-perf-recovery-compare-diagnostics.py)、[原始采集](../../build/perf-recovery-compare-diagnostics-v2/) |

GUI/AI 正式矩阵、ORT 日志观测、比较诊断和历史失败各自保留，不能互相替代；最终归档清单须把原始样本、CSV/JSON、时间线、源码快照、失败记录、helper 与本报告关联起来。

独立双页筛选：[JSON](../../build/perf-recovery-prefetch-matched.json)、[CSV](../../build/perf-recovery-prefetch-matched.csv)；accepted双页：[工作量](../../build/perf-recovery-dual-accepted-matched.json)、[冻结契约](../../build/perf-recovery-dual-accepted-source-contract.json)。

报告复算：[生成器](../../build/write-perf-recovery-final-report.py)；[原始审阅稿输入SHA256清单](../../build/perf-recovery-final-report-inputs.json)。

发布复核：[脚本](../../build/finalize-perf-recovery-report.py)、[记录](../../build/perf-recovery-final-report-publication.json)。
