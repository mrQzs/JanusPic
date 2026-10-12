# 快速翻页调度与比较窗口停绘诊断

本轮保留“缩小延迟派发范围”的定向修正：快速翻页 P95 从 76.5522ms 降至 70.5282ms（−7.87%），本组后续任务准入大于 10ms 的次数由 10 降为 0，50 窗口模式的关闭释放分布保持上一轮水平。缩略图预算仍为 64MiB，像素算法、图像格式和画质未变。高优先级派发候选已撤回，全部失败尝试和对照数据保留。

这不是所有性能项通过的结论。停留翻页心跳、浏览关闭、比较关闭尾部和双页翻页尾部仍有回退。功能回归和资源合同通过，历史约 60 秒停绘仍未修复；新诊断捕获了一次约 506ms 的短停绘及所属窗口隐藏/恢复消息，见下文。

## 实现与来源

[ImageLoadCoordinator](../../ui/src/ImageLoadCoordinator.cpp) 对启用延迟派发的放映加载器，只有当前图全部在缓存或对应未取消 future 实际完成时，才使用原有的一个普通 queued 回调合并邻居任务；当前图缺失或仍在执行时立即准入，保留并行预取。只检查 `isFinished()`，不取结果、不等待，也不把后台完成当作 GUI 接收。已有取消、文件版本、代际、重入和关闭排空保护保留。

[新增与调整的测试](../../tests/SlideshowImageLoaderTest.cpp) 覆盖真实 future 完成但 GUI 尚未交付、在途邻居升为当前图、缓存命中后同栈关闭、取消、重入和资源归零。[独立代码审阅](../../build/perf-navigation-candidate2-code-review.md) 未发现阻断性正确性问题；这不能抵消下述实测回退。

| 角色 | 内容指纹 | 记录 |
|---|---|---|
| 上一轮最终版，本轮 before | `2cb00b5e972066c710e4ebfeb16e6e9024bfe01be879673f970df56077408ab2` | [冻结来源](../../build/perf-followup-final-build/provenance.json) |
| 已撤回候选 1 | `99d503d2c282929294ce0bdf8dbf248d9db64eb7acae71d14d416aedb87895b3` | [冻结来源](../../build/perf-navigation-candidate-build/provenance.json) |
| 保留候选 2 | `06a30de436c38ad6b76ef893782580f6f88eace3186b18e22e440f917ad2eb71` | [冻结来源](../../build/perf-navigation-candidate2-build/provenance.json)、[源码 ZIP](../../build/perf-navigation-candidate2-source.zip) |

两版均为 Qt 6.10.1 / MSVC x64 Release，`JANUS_AI_WORKER_DELAY_QTGUI=ON`、`JANUS_BUILD_QT_PAINT_DIAGNOSTICS=ON`，其余记录的构建设置一致。实际正式运行使用同一个候选 GUI harness，产品 runtime 仅 `janus-ui.dll` 字节不同。旧 master 没有替代本轮 before；两个候选的独立 ABBAAB 数据没有混池。此报告在源码冻结后编写，未参加该源码指纹。

worker 两版实际 SHA-256 均为 `9940c4098cebe1a7c8ff53f934cc6cebdcbde1a3493b1968731525eaeeed9f95`，187,904 字节。上一轮 QtGui 延迟加载实现保留；本轮没有重跑此前 400 次 worker 启动诊断或 18 次 AI 性能矩阵，不把字节一致扩大为新的启动/AI 耗时结论。此前收益及限制见[上一轮报告](2026-10-12-startup-close-performance.md)。

## 快速翻页及关闭对照

导航为 12 个独立原生进程（ABBAAB，每轮 fast、500ms dwell 各一进程），每进程初始绘制加 50 次手动翻页，25 次前进后 25 次返回。关闭另用 6 个进程、每进程 50 个反复开启/下一张/立即关闭的窗口。下表 P50/P95 均来自每版 150 个动作，单位 ms。

| 指标 | before P50 | after P50 | before P95 | after P95 |
|---|---:|---:|---:|---:|
| 快速翻页目标首绘 | 49.5674 | 48.5318（−2.09%） | 76.5522 | 70.5282（−7.87%） |
| 停留翻页目标首绘 | 49.0477 | 48.9813（−0.14%） | 65.8286 | 66.9644（+1.73%） |
| 放映首绘 | 79.3217 | 79.2398 | 92.7172 | 91.5280 |
| 放映关闭释放 | 38.1649 | 37.6671（−1.30%） | 54.9632 | 53.8871（−1.96%） |
| 放映同步关闭返回 | 4.8568 | 4.9352（+1.61%） | 5.9767 | 6.2561（+4.67%） |

快翻各进程 P50：49.5674 / 50.2594 / 48.0621 → 49.6446 / 48.6186 / 47.8390ms，并非每个进程都更快；最大单次 89.8169→101.1514ms。停留各进程 P50：49.809 / 48.666 / 49.048 → 49.660 / 51.140 / 48.045ms，其进程中位数的中位增加 1.25%。方向每进程只有 25 次，不报告方向 P95；快翻返回方向合池 P50 改善，但进程中位数的中位增加 1.44%。完整精度、全部 30 项指标见[导航审阅](../../build/perf-navigation-candidate2-navigation-review.md)及[逐动作 CSV](../../build/perf-navigation-primary-v2-analysis/samples.csv)。

原始事件解释了修正针对的部分：快翻每进程 43 个后续提交全部能关联请求，未知父操作为 0；大于 10ms 的准入延迟次数由 4 / 3 / 3 降为 0 / 0 / 0，最大值 18.8655 / 19.5165 / 18.0740 → 1.5809 / 2.6340 / 1.0920ms。每进程仍然 45 个提交和 read-entry，前后均 133 个成功加 2 个 stale；没有减少读取/解码次数。request→install、GUI 绘制及观察延迟仍需分开看，不能宣称所有长尾消失。

停留场景每进程 50 个目标都同步命中缓存，但心跳 P95 的三个进程值为 31.3871 / 25.7539 / 25.5913 → 31.4685 / 31.1685 / 27.0843ms，中位增加 5.4146ms（+21.02%）。目前证据不能唯一归因，也不将它称为噪声。快翻 CPU 中位 +2.30%；内存峰值接近不变。[正式 JSON](../../build/perf-navigation-primary-v2-analysis/matched.json)、[原始回放](../../build/perf-navigation-primary-v2-raw/report.json)保留全部数据。

关闭组全部 300 窗口的七项逻辑库存最终为零。before 每轮 100 个提交、100 个 read-entry；after 106 个提交、仍为 100 个 read-entry，新增 6 个任务均在读取前取消。末窗排空只有三个进程样本：4.2911 / 3.8511 / 3.8997 → 4.0555 / 4.1719 / 4.1872ms，中位 +0.2722ms（+6.98%），不计算 P95。关闭释放分布保留，不等于每个关闭阶段更快；CPU +2.93%，Private Bytes 峰值中位 +253,952B（+0.11%）。[完整关闭审阅](../../build/perf-navigation-candidate2-close-review.md)、[正式 JSON](../../build/perf-navigation-slideshow-v2-analysis/matched.json)、[逐窗回放](../../build/perf-navigation-slideshow-v2-raw/report.json)。

## 其余场景与仍存在的回退

guard 为五场景 × ABBAAB 共 30 个独立进程，全部目标计数、原生运行资格和资源合同通过；86 项性能指标中有 52 项在至少一种统计口径下增加，不能称性能全通过。[完整逐进程与全指标审阅](../../build/perf-navigation-candidate2-guard-review.md)、[CSV](../../build/perf-navigation-guard-v2-analysis/matched.csv)、[原始回放](../../build/perf-navigation-guard-v2-raw/report.json)。

| 指标 | before | after | 口径与限制 |
|---|---:|---:|---|
| 千图关闭排空 | 12.3913ms | 22.1959ms | 三进程中位，+9.8046ms / +79.12% |
| 万图关闭排空 | 13.0238ms | 21.2544ms | 三进程中位，+8.2306ms / +63.20% |
| 比较关闭释放 P95 | 34.6776ms | 39.7852ms | +14.73%，较高尾部主要在 06-after |
| 双页翻页 P95 | 115.9086ms | 127.1883ms | +9.73%，三个 after 进程 P95 均高于对应顺位 before |
| 突发切图收敛 P95 | 115.7299ms | 15.4422ms | 每进程尾值差异明显，CPU +6.51%、逻辑读 +3.45% |
| 万图往返全程 | 41.4415s | 31.9158s | 三进程中位 −22.99%，Private 峰值 +2.50%、WS +3.18% |

浏览关闭约 12/22ms 两档均见于 before 和 after，但来源未知，不能以样本少为由抹掉回退。万图总耗时三个值为 41.6569 / 31.2456 / 41.4415 → 31.0147 / 31.9158 / 40.3461s。这些路径未启用本轮放映调度开关，目录/缩略图代码未变化；不能把收益或回退直接归因该修正。突发切图额外逻辑读为 57,655,086B，不是物理磁盘读取量。

12 个浏览进程的缩略图预算均为 67,108,864B，峰值均为 67,060,224B，关闭后为 0。比较、双页分别 300 窗口、600 次目标绘制，全部对应库存归零；突发切图每进程 2,500 请求、50 次最终目标绘制，pending/submitted 最终为 0。导航、放映缓存仍为既有 256MiB/8 项（本场景峰值 96MiB），比较/双页仍为既有 512MiB；64MiB 是缩略图预算，不是全应用总内存上限。各持有者逻辑字节不相加冒充进程实际分配。

## 比较窗口：新的短停绘线索

[队列观察器](../../tests/ComparePaintQueueProbe.h) 仅用于专用 Qt 6.10.1 private 诊断目标，精确开关 `JANUS_PERF_COMPARE_QT_QUEUE_DIAGNOSTICS=1` 默认关闭，还要求原 private 开关和 PerfSession。沿用既有 100ms watchdog，以 `tryLock` 最多扫描 4,096 槽，记录真实 UpdateRequest/UpdateLater、队列批次、同步丢弃条件、纹理锁和现有 HWND 更新区域。不新增线程/定时器，不主动更新/重绘、消费事件或创建 HWND。正式性能组全部关闭这些观察器。

独立 after-only 十轮的[专门回放](../../build/perf-navigation-compare-v2-raw/summary.json)校验了 500 窗口、1,000 次目标绘制、2,000 个 worker 和 2,000 次交付，八项库存全部关闭归零。40,290 个 Qt private 快照、3,426 次 UpdateRequest 均保留；队列共 1,076 个样本，1,074 完整、2 次锁忙不可用、0 截断，500 窗口都至少有一个完整样本。没有达到预定 1s 阈值的异常，但不能忽略较短停绘。

08-after 的第 49 窗、四图请求 97，request→目标绘制 505.8934ms，最后交付→paint 进入 417.0694ms。相对该窗首请求 81.3024ms 时收到 `WM_SHOWWINDOW(wParam=0,lParam=1)`，564.2560ms 收到 `WM_SHOWWINDOW(wParam=1,lParam=3)`；微软将这两个 reason 定义为所属窗口正在最小化/恢复。中间五个队列样本显示 Qt widget 可见、原生 HWND 不可见、`WA_Mapped=0`，dirty 状态保留、纹理未锁。HWND 与 handle generation 保持一致。详见[消息官方定义](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-showwindow)。

两个通知相隔 482.9536ms，恢复后 7.2759ms 进入 paint、9.9446ms 目标完成；正式 close 在此之后。完整[短停绘复核](../../build/perf-navigation-compare-v2-window49-review.md)和[时序上下文](../../build/perf-navigation-compare-v2-window49-context.json)还核对了 Qt 6.10.1 的 unmapped 保留 dirty 路径，以及基准和应用的窗口操作。没有发现应用最小化入口实际被调用的证据。

这将本次短停绘收窄到原生隐藏/恢复与 Qt 映射状态，而不是图像尚未解码。上述 reason 也可能来自 `ShowOwnedPopups` 相关操作，不能据此证明 owner 实际最小化。没有 owner HWND/状态或触发源记录，nativeEvent 的 `MSG.hwnd` 也未单独写入 trace；尚不能定位谁触发变化，也不能仅凭条件推断 `sync()` 实际走了哪个分支。用户先前已说明未操作测试窗口，本报告不将其归因用户操作。历史约 60 秒停绘仍未复现、未定位、未修复；下一步应补 owner 身份/状态与原生变化触发链，而不是添加强制 repaint。诊断数据 `performanceValid=false`，观察器的 3% 开销目标尚未验收。

## 回归、部署和证据

全量 Release CTest 串行 **248/248 通过，313.79s**，含真实 AI 资产路径；[执行日志](../../build/perf-navigation-full-regression.log)、[完整 Qt 明细](../../build/perf-navigation-ctest-details.log)。Python **64/64** 通过；[日志](../../build/perf-navigation-python-tests.log)。依赖边界 **770 个 C/C++ 文件、0 例外**通过；[日志](../../build/perf-navigation-dependencies.log)。五个受影响 Qt 专项另已通过，最终全量重复覆盖；[专项日志](../../build/perf-navigation-candidate2-focused.log)。

全量日志有 **15 个条件跳过**，不能写成零跳过：mtime 同戳前提未成立 1、真实 RAW 素材 2、JXL/AV1 硬门各 1、截图开关 3、Windows shell 视频缩略图管线 4、英语 OCR 语言包 1、真实音乐运行时开关 1、主窗口 TIFF 夹具 1。随后[独立补测](../../build/perf-navigation-optional-regression/results.json)三个进程全部通过，Qt totals 分别 6 / 3 / 3，0 skip，补齐静音 FFmpeg 音乐和 TIFF/主窗口路径；其余 **13 个原条件项仍未覆盖**，未删除原跳过记录。主窗口 TIFF 补测与 CTest 一样使用 offscreen，不代表屏幕实际呈现。高度压缩 TIFF 只代表 8GiB 逻辑像素，不是物理 8GiB 文件或 8GB 设备测试。

[部署对照](../../build/perf-navigation-deployment/report.json)重哈希同样 52 项 DLL+worker，原始总量 72,933,888→72,933,888B，固定参数 ZIP 30,439,618→30,439,627B（+9B）。仅 `janus-ui.dll` SHA 改变，大小仍 3,496,960B；没有新第三方依赖。该子集沿用原 inventory 的 fixture DLL，未包含主程序、测试/诊断 exe、外部插件/资源、模型和 PDB，不能冒充完整安装包增量。

撤回候选 1 的完整 12 进程[对照](../../build/perf-navigation-primary-analysis/matched.json)及[回放](../../build/perf-navigation-primary-raw/report.json)仍保留：高优先级派发令停留翻页 P50 49.6393→61.2682ms（+23.43%），快翻 P50 +0.87%；虽然快翻 P95 下降，也未采用。`candidate-build-v2.log` 是该候选的构建命令修正，不是候选 2；最初构建目标名称错误的日志同样保留。

所有正式组使用 10ms 采样、每进程 4MiB 事件缓冲、64MiB 文件上限，receipt/原始文件完整且无事件丢失，原始样本和 Perfetto 时间线仍在各 capture 目录。普通动作 P95 至少每进程 50 次；三个进程的总耗时/峰值只给全部值与中位数，绝不从 3 个数制造 P95。进程内动作相关、两个候选是顺序迭代，未声称统计显著性。paint 完成不等于显示器实际呈现，采样峰值可能漏掉瞬时峰，逻辑 I/O 不等于物理磁盘流量。本机为 32GB 开发机，8GB 实机验收仍未完成。

本轮代码保留定向快翻收益，未宣称全场景性能验收完成；所有回退保留为后续问题。最终[当前源码/运行库核验](../../build/perf-navigation-final-state.json)和[证据索引](../../build/perf-navigation-seal-final/index.json)分别记录被测文件一致性与封存完整性。索引的 `performanceAcceptance=not-assessed` 不替代本文的有条件保留结论。当前仅完成工作区修改，本轮未额外提交、推送或合并。
