# JanusPic：双页、无效缩略图工作与停绘诊断

本轮保留“欢迎页可见时才加载最近文件缩略图”的优化。完整对照中，双页翻页 P95 从 123.34ms 降至 117.61ms，突发切图收敛 P95 从 116.92ms 降至 81.94ms；双页 CPU 时间中位数减少 20.09%，进程逻辑读取减少 44.63%。缩略图网格仍为 64MiB，图像算法与画质契约未改变。

结果有混合方向：快速向前、停留向后、双页前的主窗准备和万图关闭仍有数值回退。本轮不宣布所有回退或历史比较窗口停绘已解决。用户明确选择继续共享负载测试；这些是该条件下的观测，不是整机独占、实际 8GB 设备或全部 AI 场景的性能验收。

## 改动与保留范围

- [StateView.cpp](../../ui/src/StateView.cpp) / [StateView.h](../../ui/src/StateView.h)：仅在 Welcome 页实际可见时发起最近文件的存在性检查与缩略图请求；隐藏、切页、重建和析构时取消旧代际。返回欢迎页重新验证文件，避免沿用已删除或替换文件的图标。
- [StateViewTest.cpp](../../tests/StateViewTest.cpp)：覆盖祖先隐藏、非 Welcome 页、文件删除／替换、排队和运行中取消、过期结果及恢复加载。
- 新的 [owner 诊断](../../tests/ComparePaintOwnerProbe.h)、[生命周期诊断](../../tests/GuiLifecycleProbe.h) 仅在独立测试程序按精确开关启用。记录现有窗口和同进程直接 owner，不创建 HWND、不消费原生消息、不触发重绘或激活窗口。生命周期观察设独立有界额度；owner 复用既有 100ms watchdog 及有界追踪缓冲／文件。
- [失败快照](../../tests/BrowseFailureSnapshot.h) 仅在浏览等待失败后、窗口析构前读取 A/B/C 等待条件、库存及 Qt／原生窗口状态。成功路径不执行额外采样，保持原等待、目标绘制和失败语义。

隐藏时当前最近文件行可以保留最多六个已完成的小图标，重建中原有 deleteLater 旧控件还可短暂并存；不能据此称全部图像内存归零。取消是合作式，已经进入的系统文件查询或解码不能强制中断。缓存实现、64MiB 预算、FIFO 额度、位深／alpha／ICC、AI worker 和放映调度实现均保持基线。独立复核见 [StateView 源码审阅](../../build/perf-stability-stateview-code-review.json)。

## 对照身份与执行条件

基线为上一轮冻结源码 `06a30de436c38ad6b76ef893782580f6f88eace3186b18e22e440f917ad2eb71`，本轮最终候选为 `2df9102fc001c574b9dfa92a9a13dc9576554d93272d43ecd2e685a9e2e60bc7`。二者使用同一候选基准程序、原生 Windows Qt 6.10.1、Release、DPR 2 和相同夹具／构建设置；产品库来源分别记录，不改写冻结目录。候选各次诊断修订之间的生产运行库未变化，见 [运行文件差异](../../build/perf-stability-candidate3-runtime-delta.json)。

三个正式矩阵各按 A/B/B/A/A/B 顺序串行执行：guard 30、翻页 12、放映 6，共 48 个独立进程，均成功。比较窗口另有 10 个诊断进程；诊断不计入收益比较。正式观察器关闭，基础追踪按 10ms 采样、4MiB 事件缓冲和 64MiB 物理诊断文件上限运行。各协议保留源码、运行文件、共同 harness、环境和夹具哈希：

- [guard 协议](../../build/perf-stability-guard-v4/protocol.json) / [验证](../../build/perf-stability-guard-v4-generic/validation.json)
- [翻页协议](../../build/perf-stability-navigation-v4/protocol.json) / [验证](../../build/perf-stability-navigation-v4-generic/validation.json)
- [放映协议](../../build/perf-stability-slideshow-v4/protocol.json) / [验证](../../build/perf-stability-slideshow-v4-generic/validation.json)
- [比较诊断协议](../../build/perf-stability-compare-v4/protocol.json) / [验证](../../build/perf-stability-compare-v4-generic/validation.json)

各原生性能采集期间，本任务未并行运行其他原生测试、编译或原始数据回放。其它工作区任务保持运行，见 [用户选择](../../build/perf-stability-user-environment-choice.json) 和 [单次环境观察](../../build/perf-stability-environment-observation.json)。该观察不是连续负载记录，不能用来证明某个回退由共享负载导致。未清除系统文件缓存，不声称磁盘冷读；正式测试的连续窗口状态未知。绘制完成也不等于 DWM 或屏幕实际呈现。

动作使用 nearest-rank P50/P95，每标签有三个进程；每进程一次的总量、峰值、最后排空只报告三个原值及中位数，不计算三个数的 P95。快速／停留放映翻页的向前、向后子项每进程各 25 次，不报方向 P95；千图／万图滚动另有足量样本。全部首轮、慢样本、数值上升都保留。

## 正式观测

下表为动作 P50/P95；注明“中位数”的行为每进程一次测量。完整逐进程值见 [端点与资源表](../../build/perf-stability-final-tables/report.md)，[130 项完整结果](../../build/perf-stability-formal-v4-review/report.json) 和 [CSV](../../build/perf-stability-formal-v4-review/metrics.csv)。共有 62 项至少一个统计数值上升，包含很小的库存／资源变化，不能直接称作 62 项性能回退。

| 端点 | 基线 → 候选 | 变化 |
|---|---:|---:|
| 双页翻页 P50 / P95 | 103.0696 / 123.3398 → 98.2527 / 117.6087ms | −4.67% / −4.65% |
| 双页首开 P95（不同端点） | 134.0331 → 115.3180ms | −13.96% |
| 突发切图收敛 P50 / P95 | 13.4728 / 116.9188 → 13.6505 / 81.9355ms | +1.32% / −29.92% |
| 快速翻页 P50 / P95 | 50.5152 / 73.0240 → 48.0021 / 73.4789ms | −4.97% / +0.62% |
| 停留翻页 P50 / P95 | 50.1089 / 77.8803 → 50.9610 / 78.4491ms | +1.70% / +0.73% |
| 放映关闭释放 P95 | 55.7372 → 53.0245ms | −4.87% |
| 放映最后全部排空，中位数 | 4.3380 → 3.9994ms | −7.81% |
| 千图往返总耗时，中位数 | 2659.2676 → 2599.2905ms | −2.26% |
| 万图往返总耗时，中位数 | 46107.2100 → 46190.6441ms | +0.18% |
| 万图关闭返回，中位数 | 11.3467 → 12.9125ms | +13.80%（+1.5658ms） |
| 比较两图 / 四图首绘 P95 | 98.4683 / 122.2286 → 98.9009 / 126.3791ms | +0.44% / +3.40% |

不能被整体分布掩盖的子项：快速向前 P50 为 52.5782→63.9148ms（+21.56%），停留向后为 50.3886→62.2528ms（+23.55%）。双页场景每轮**先打开主窗图像**的 `image_available` 为 61.4787→71.8981ms（P50 +16.95%，P95 +11.00%）；它发生在进入双页窗口之前，不是双页翻页图像可用端点。放映关闭返回 P95 也上升 1.63%。保留这些回退，不将其直接归为噪声。

| 资源，三个进程中位数 | CPU | 进程逻辑读取 | 采样 Private 峰值 |
|---|---:|---:|---:|
| 双页 | 46671.875→37296.875ms（−20.09%） | 3902.2784→2160.8532MiB（−44.63%） | 430.6641→430.0195MiB |
| 突发切图 | 12343.75→10546.875ms（−14.56%） | 1588.1390→1270.4054MiB（−20.01%） | 362.2969→362.9805MiB |
| 万图 | 67015.625→67437.5ms（+0.63%） | 1284.5592→1284.5594MiB | 219.6680→219.9883MiB |

Private 与 Working Set 分列，完整三个原值见 [资源明细](../../build/perf-stability-final-tables/resource-process-values.json)。逻辑 I/O 包含诊断活动，不是物理磁盘 I/O；内存峰值基本持平，本轮收益主要来自少做无效解码，不能宣称大幅降低进程峰值内存。

千图／万图缓存峰值均为 67,060,224 bytes，低于 67,108,864-byte 预算；正常关闭缓存为零。64MiB 是该缓存预算，不是整个进程预算。原始回放与压缩明细保留实际记录索引：[guard](../../build/perf-stability-guard-v4-raw/report.json)、[翻页](../../build/perf-stability-navigation-v4-raw/report.json)、[放映](../../build/perf-stability-slideshow-v4-raw/report.json)。

千图／万图每进程实际缩略图读取分别仍为 1208 / 19208 次，两侧相同，本轮没有再降低该场景的重复解码。快速放映主图读取分别为基线 46 / 45 / 45、候选 45 / 45 / 46，部分已安装目标的重复读归属仍未知，也不宣称完整重复读减少。放映关闭场景只减少了未进入读取的取消请求，实际主图读取两侧均为每进程 100 次。

双页场景三个基线进程均有 335 次缩略图读取／解码，三个候选均为 50 次，每进程减少 285 次（85.07%）。候选的 recent-loader 标记到实际 request／decode 父链确认最近文件分支没有提交或解码；基线缺少该消费者标记，因此只认定总数减少，不能逐次把旧 285 次归到 StateView。每进程 50 次双页翻页的最后发布页，额度等待超过 1ms 的次数从 49 / 47 / 47 降为 1 / 0 / 2，中位等待约 11.61–14.90ms 降至 0.0007–0.0008ms；双页 coordinator 本身每进程仍有 200 次成功读取。[工作量与阶段证据](../../build/perf-stability-v4-raw-findings-v2/report.json)

停留翻页各进程 50 次均命中展示缓存，请求到安装图像约 0.16ms；本次向后方向的增加落在安装之后到目标绘制之间。该阶段包含绘制、事件调度与未分类时间，不能据此直接断言动画或系统等待就是根因。`image_available` 的主窗准备含义另有 [冻结源码核对](../../build/perf-stability-endpoint-clarification.md)，纠正数值表中的简写标签，原始数值不变。

进一步的 [18 进程阶段复核](../../build/perf-stability-endpoint-phases-v2/report.json) 保留每次动作与覆盖：快速向前的服务读取没有同量级变慢，主要差异出现在当前请求到安装的区间；预读可能在请求前开始，阶段中位数不能相加。停留向后最终 Paint 自身约 9.17–9.31ms，增加主要位于安装到最终 Paint 开始之前。双页前主窗的读取和 posted→GUI 两段均有差异，额度等待接近零。上述观察尚不能区分动画节拍、Qt 事件调度、系统调度和共享负载，下一轮应沿这些具体区间补证。

## 停绘、关闭与心跳诊断

两次早先中断均未删除、替换或并入成功样本：

1. 原 guard 尝试 27 个进程，26 成功、1 失败，另 3 个未开始。失败发生在 2099 次成功 forward 后，缩略图已取消、缓存和在途库存清零，心跳继续而约 60 秒无绘制；该记录没有窗口状态，原因仍未知。[失败审计](../../build/perf-stability-guard-failure-review/report.json)、[清理时序纠正](../../build/perf-stability-guard-failure-review/timing-correction.md)。
2. 后续六进程浏览诊断为 5 成功、1 失败。新快照与事件链确认：第 963 次成功 forward 后，WindowStateChange → browser Hide → grid Hide → cancel → 缓存清零 → 四次 stale 回投，随后约 60 秒无绘制。失败时 Qt minimized、未 exposed／mapped，Win32 `IsIconic=true`、`showCommand=2`；A 新绘制计数、B 无在途任务均真，C 可见目标完成为假。此进程观察额度未截断。**最小化的触发者未知**；不能据此归因用户操作、共享负载或旧比较窗口故障。[小型失败摘要](../../build/perf-stability-browse-diagnostic-failure-review/findings.json)、[关键事件回放](../../build/perf-stability-browse-diagnostic-failure-critical/report.json)、[源码入口复核](../../build/perf-stability-browse-minimized-source-review.json)。

新的完整正式矩阵全部通过，不能据此抹掉这两次失败。比较窗口独立诊断完成 500 个窗口／1000 个目标；请求到绘制最大 133.3661ms，最后交付到绘制最大 8.3278ms，没有 ≥250ms 或 ≥1s 目标等待。所有窗口闭合，八类关闭库存归零。19 个严格请求区间没有 owner 样本，125 个没有队列样本，均保持 unknown。历史约 60 秒比较停绘尚未复现、定位或宣告修复，浏览最小化证据不替代它。[比较回放](../../build/perf-stability-compare-v4-raw/summary.md)。

独立复核保留了原始状态样本与删除标记的区别，并使用真实 `close_requested` 事件判断 Hide 顺序。Qt Hide 与原生 WM_SHOWWINDOW 隐藏各 500 次，均发生在关闭请求时或之后，没有观察到 owner 最小化；无采样区间仍未知。[比较窗口独立复核](../../build/perf-stability-compare-v4-review-v3/review.md)

关闭的独立基线诊断未重现约 22ms 模态。三次万图 outer close 为 12.5209 / 10.9339 / 12.7840ms，其中 grid Hide 为 8.7009 / 8.2163 / 8.7165ms；关键通知并集之外剩余 2.52–3.72ms 未归因。关键额度完整，普通／dispatcher 额度已耗尽，不能把未观察时间归到某个 Windows API。[关闭诊断](../../build/perf-stability-lifecycle-close-review/report.md)。

停留场景每进程心跳 P95 的三值中位数为 31.0435→31.0788ms（+0.11%）。此前独立生命周期诊断中，心跳通知自身 P95 约 0.0062–0.0066ms，不能把约 31ms 间隔当作回调 CPU 阻塞。Qt 的 qWait 测试循环包含未被 dispatcher aboutToBlock 覆盖的等待，Windows 16ms CoarseTimer 的公开类型也不能证明底层仍为 coarse；这些事实尚不足以唯一解释间隔来源。[dispatcher 回放与源码证据](../../build/perf-stability-dwell-dispatch-review.json)。本轮不改变动画、计时精度或关闭语义来制造好看的样本。

A/A 校准也完整保留：相同产品字节的双页翻页 P95 曾相差 +7.03%，首开为另一端点（+9.20%）；这说明本机重复性有限，但不证明任何已见回退就是噪声。[A/A 端点校正](../../build/perf-stability-aa-endpoint-correction.md)。

## 验证、部署与交付状态

- 最终 Release CTest：248/248，通过，320.86 秒。[完整日志](../../build/perf-stability-full-regression-v2.log)
- 64 项 Python 基准测试通过；依赖边界覆盖 773 个 C/C++ 文件，零例外。新诊断、快照、回放及协议合成测试均留有单独记录。
- 全量记录有 16 个条件跳过入口；两项原生窗口检查、音乐和实际 TIFF 文件的内存边界专项已另行覆盖。该 TIFF 为合成高压缩、8GiB 逻辑像素夹具，专项使用 offscreen，不是实际 8GB 设备或真实大文件性能验收。余下 12 项受真实 RAW、编解码能力、快照开关、Shell 缩略图或 OCR 语言包条件限制，不能称这些分支已覆盖。[回归汇总](../../build/perf-stability-final-regression-summary.json)、[原生专项](../../build/perf-stability-snapshot-native.log)、[音乐／TIFF](../../build/perf-stability-optional-regression/results.json)
- 1237 个冻结源文件、56 个当前 Release 运行文件与候选相符，零差异。[状态审计](../../build/perf-stability-final-state-audit.json)
- 同一 52 文件 DLL＋worker 子集仅 `janus-ui.dll` 改变：原始增量 2560 bytes，固定参数 ZIP 增量 1154 bytes。候选 3 的生产运行文件与该测量候选相同；这不是完整安装包增量，不含主程序、模型、额外资源和 PDB。worker 字节未改变，未重测或新宣称超分启动收益。[部署对照](../../build/perf-stability-deployment/report.json)

保留有实际工作量与端到端证据支持的 StateView 优化；未引入未验证组件，未自动恢复测试窗口，未放宽失败条件。方向翻页、主窗准备阶段、万图关闭和历史比较停绘继续列为待解释项。共享负载条件下的数值不替代固定环境复测和真实 8GB 验收。

原始样本、时间线、协议、失败尝试和前后完整表都保留在各捕获目录。[证据索引](../../build/perf-stability-seal-final/index.json) 与 [SHA-256 清单](../../build/perf-stability-seal-final/manifest.json) 仅封存证据，不表示所有性能目标已验收。工作树本轮改动尚未提交。
