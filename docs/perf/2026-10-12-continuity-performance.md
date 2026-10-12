# 连续窗口观察与浏览关闭阶段复核

本轮补齐了测试专用诊断，并完成正确性回归和六个独立原生诊断进程。**没有修改生产算法，也没有新增产品性能收益结论。** 历史比较窗口停绘本轮未复现，仍未定位；浏览关闭仍有约 3.7–4.1ms 未归因。现有证据不支持重新启用已撤回的有序缓存清理，或先优化信息面板。

用户已明确同意“继续测试，并注明共享负载影响”。全部结果来自 32GB 开发机、共享负载环境；没有连续整机负载记录，不能将某个耗时或变化归因于其他项目。这不是独占环境或真实 8GB 设备验收。

## 版本与对照边界

- 产品使用上一轮冻结版本 `b5314303a4eec70e749a509cb9d411c2d4207b7fa637392bc88a10e82bd1e679`。
- 新诊断及测试源码冻结为 `ee4562c0d601a9c12c8ea9c7411f1c19742487fc835be640b7c79589dcbfa040`。独立诊断程序 SHA-256 为 `6cb6bd7958777bcdef6c8cf291174c064dab1c55a48ccd164fd08a692d276295`，241,152 bytes。
- [冻结审核](../../build/perf-continuity-frozen-audit-v2.json)确认生产源码无变化，同一组 52 个 DLL／worker 文件逐字节相同。因此该文件集合部署增量为零；不扩大为完整安装包结论。测试程序不进入产品默认路径。
- 上轮正式性能 A/B、失败样本、被撤回实验和[最终报告](2026-10-12-cadence-performance.md)保持原样，并由[上一轮封存索引](../../build/perf-cadence-seal-final/index.json)关联。本轮没有把不同观察器的数据混成前后收益，也没有重标旧样本。
- 从 b531 到本轮源码清单中的 cadence 报告差异，是前轮冻结后的已记录文档补写；本轮未编辑该已封存报告。

## 本轮代码

[GuiWindowStateProbe.h](../../tests/GuiWindowStateProbe.h)增加显式注册的根窗口事件观察，使用独立精确开关 `JANUS_PERF_GUI_WINDOW_STATE_DIAGNOSTICS=1`，同时要求已开启追踪。观察从 MainWindow／FileBrowserWindow 显示前开始，到其销毁结束，覆盖比较窗口尚未建立及两次比较窗口之间的间隙。默认关闭，无轮询定时器，不创建 HWND，不激活、恢复或重绘窗口，不消费原生消息。

根窗口以 QPointer 跟踪，跨通知只保留弱引用、会话和启用代际。Qt before／after 使用同一操作 ID、不同快照序号，记录事件类型、spontaneous、旧窗口状态及接收者是否销毁。接收者销毁不等于根 QWidget 销毁：已有 QWindow 可先消失，回放对此分别处理。原生消息只是观察点，不能作为原生调用的完整耗时或调用者证据。

上限为同时 8 个根、每会话 16 次注册；Qt／原生普通事件各 1024 次，关键事件各 256 次。同一会话关闭后重新启用不重置额度、身份序号或截断标志。关闭关键通知不会被长时间滚动的普通通知耗尽。逐根增量字段必须按原始记录顺序回放，不能按操作 ID 合并前后状态。

[GuiLifecycleProbe.h](../../tests/GuiLifecycleProbe.h)增加显式关闭范围，只在 `browser.close()` 周围观察当前根、后代 QWidget 及已有 QWindow 的相关事件，每会话独立限额 512 次。原 browser／grid 阶段保留，避免对同一次通知重复包围。已脱离树的控件和范围之后的 DeferredDelete 不在该范围内。

[GuiPerfBenchmark.cpp](../../tests/GuiPerfBenchmark.cpp)在关闭计时前，额外保存最多 512 个同线程 QObject 的身份字典，帮助将事件接收者对应到控件类。它不持有控件，不创建原生句柄；只是顺序快照，不能证明之后的对象地址未复用。字典和诊断本身的成本属于本轮诊断进程，不混入普通性能 A/B。普通基准保留原绘制、关闭、取消与排空终点。

## 原生诊断结果

[预先固定的协议](../../build/perf-continuity-root-close-capture/protocol.json)为比较／万图浏览交替三轮。比较仅启用新根窗口观察；浏览另外启用生命周期及关闭范围观察。每个进程使用同一产品、同一诊断程序、同一夹具与 qWait 完成等待，全部六次成功，无重试或替换。协议、原始样本、资源采样、JSON／CSV 和 Perfetto 时间线由[完整分析](../../build/perf-continuity-root-close-analysis/report.json)、[逐值 CSV](../../build/perf-continuity-root-close-analysis/samples.csv)和[校验记录](../../build/perf-continuity-root-close-analysis/validation.json)索引。

全部原始追踪零丢失、阶段开始／结束配对完整。根窗口普通／关键额度和关闭专用额度均未截断；浏览中原有普通生命周期／dispatcher 额度仍会截断，不能把原始文件完整误说成所有通知都被观察。

比较共 150 次窗口循环、300 次目标绘制观察，未出现历史约 60 秒的停绘超时。每个进程各有 50 个两联、四联及关闭样本；下表为逐进程 nearest-rank P50／P95，单位 ms，全部保留，不剔除较慢样本。

| 进程 | 两联首绘 P50 / P95 | 四联首绘 P50 / P95 | 关闭释放 P50 / P95 |
|---|---:|---:|---:|
| 01 | 78.9139 / 96.9469 | 99.7826 / 121.5265 | 31.4723 / 44.7897 |
| 03 | 80.0757 / 96.1104 | 95.5776 / 123.9008 | 30.6857 / 44.3273 |
| 05 | 79.9919 / 97.6335 | 97.3882 / 123.8821 | 30.6864 / 45.6735 |

这是带诊断的原生结果，包含原有完成轮询观察延迟，不是物理屏幕呈现，也不能与普通 harness 计算产品收益。

三个比较进程各记录 281 帧根状态，根注册、最终销毁和 Qt 前后配对完整。最大相邻快照间隔分别为 219.5017、210.7109、219.7513ms。三个浏览进程各 36 帧，最大间隔为 43.6788、41.9822、43.3064s。观察器一直注册不等于每个瞬间都被采样；这些事件间隙的状态保持 unknown，不以“没有事件”推出连续可见。未复现不等于修复，状态与 spontaneous 也不指认发起者。

[独立根窗口复核](../../build/perf-continuity-window-review.json)确认合计 951 帧、66 组 Qt 前后配对和 807 个原生消息。已观测快照中没有最小化状态；没有非空根 owner，不将缺失的 owner 状态标成正常。根注册覆盖全部比较循环，但循环之间精确的 QObject 空窗没有单独时间戳。300 个目标观测的最大耗时为 128.9704ms，仍不能解释历史失败。

## 关闭耗时的可归因范围

三次万图往返均完成 2222 个正向与 2221 个返回滚动观测。缩略图缓存峰值均为 67,060,224 bytes，低于 67,108,864 bytes（64MiB），关闭后的已发布缓存逻辑字节均为零。该值不代表全进程私有内存归零，也不证明所有其他持有者已释放。

关闭调用计时与 trace 外层范围略有区别，下表明确分列。仅有三个关闭样本，报告全部值，不计算关闭 P95或作为至少 50 次独立关闭的最终收益验收。

| 浏览进程 | close 返回计时 | close trace 外层 | grid clear | 已有 Hide 之外新增子控件覆盖 | 剩余未归因 |
|---|---:|---:|---:|---:|---:|
| 02 | 13.5617 | 13.5544 | 8.8235 | 0.5448 | 3.9700 |
| 04 | 14.5769 | 14.5718 | 9.7600 | 0.5180 | 4.0574 |
| 06 | 14.4606 | 14.4565 | 9.9148 | 0.5722 | 3.7420 |

单位为 ms。上述列并非可以直接相加的互斥阶段；grid clear 已包含在 grid Hide 内，新增覆盖及剩余量按同一线程、同一 close 外层内的区间并集计算。关闭排空观察终点分别为 13.7153、14.7225、14.6018ms，保留原谓词，不扩称所有窗口外资源都已销毁。

每次关闭均观察到 137 次通知，512 次额度没有截断。关闭前身份字典均有 282 项且无截断；135 个通知可对应前快照地址，两个微小 ParentChange 通知的地址不在字典中，保留未知。具体子控件中，除 grid Hide 外，主要是 toolbar、splitter 等的 WindowDeactivate，小阶段仍可能嵌套，不合计成独占耗时。

QWindow Close 范围分别为 13.5237、14.5445、14.4319ms，几乎包围整个调用，**这是外层范围，不是已经定位了全部成本**。独立复核见[关闭复核数据](../../build/perf-continuity-close-review-final.json)。新增子控件阶段只能再解释约 0.5ms，仍不足以定位剩余 3.7–4.1ms，也不支持将其直接命名为 native hide、磁盘 I/O、分配器或共享负载成本。

再将根 QWidget 的其他已观察事件纳入并集，仍未覆盖的区间为 3.9112、3.9993、3.6889ms。独立源码审阅确认 Qt 在 Close 被接受后会销毁平台窗口资源；这是可发生的调用路径，不是已经量出 `DestroyWindow` 的时间。前段原生隐藏路径同理。[关闭复核说明](../../build/perf-continuity-close-review-final.md)分别保留了前后区间、源码位置和调用栈仍缺失的限制。

对上轮三个关闭诊断的[独立区间复算](../../build/perf-continuity-close-intervals.json)还表明，整个 browser Hide 仅 0.1561–0.2695ms，包含信息面板清理。现有这些样本不支持先将 2–4ms 补集归因于信息面板并改动它。后续应补短关闭区间的调用栈／调度证据，再选择生产候选；继续保留同步 clear、取消与释放行为。

## 验证与保留决定

- [全量 Release 回归](../../build/perf-continuity-full-regression.log)：248/248 个 CTest 目标通过，320.07s；[逐项日志](../../build/perf-continuity-full-regression-details.log)保留。
- [探针离屏专项](../../build/perf-continuity-probe-focused-details.log)：43 passed、4 skipped；四个原生函数另跑，[原生日志](../../build/perf-continuity-probe-native.log)为 6 passed（含 init／cleanup）、0 failed、0 skipped。
- 新测试覆盖默认关闭、无比较窗口的间隙、删除与重入、跨会话、同会话重启额度、工作线程、原生消息不消费及真实最小化／恢复。真实窗口状态变化由测试夹具主动发起，只验证探针，不冒充历史失败复现。
- [性能运行器 34 项](../../build/perf-continuity-runner-tests.log)、[依赖检查器 30 项](../../build/perf-continuity-boundary-tests.log)、[最终协议 25 项](../../build/perf-continuity-protocol-tests-receiver-lifetime.log)均通过；[依赖边界检查](../../build/perf-continuity-dependencies.log)为 777 个 C/C++ 文件、零例外。

全量目标通过不代表所有条件分支执行。内部共 18 个 skip：RAW 2、JXL 1、AV1 1、snapshot 3、Shell video 4、OCR 1、native Qt 4、music 1、MainWindow TIFF 1。其中 native Qt 四项已在本轮补跑，其余条件与旧专项证据沿用边界，不计为本轮重测。

本轮保留诊断和测试，未加入新的默认生产优化，也未撤销此前方向预取及启动／关闭实现。双页、快速翻页、停留心跳、重复解码的后续优化仍须独立实验；本轮六进程没有重新验收这些性能端点。

冻结审核器初版因本机 Python 不支持 `hashlib.file_digest` 而失败；改用兼容的流式 SHA-256 后 v2 通过。[初版失败日志](../../build/perf-continuity-frozen-audit.log)和原脚本保留，这不是产品或原生采集失败。回放器还在采集前补正了“QWindow 接收者销毁”与“根 QWidget 销毁”的区别，增加测试后再冻结协议；不存在事后修改已绑定的采集工具。

封存器初版读取 CTest 混合编码日志时失败，尚未写出最终审计或封存清单；[失败日志](../../build/perf-continuity-seal.log)保留。v2 直接按原始字节识别 ASCII 的 SKIP 标记，原始日志不转换，说明文本单独解码；封存命令的输出不再写入正在封存的文件集合。

本报告新增于诊断源码冻结之后，最终状态审计须单列这一文档差异。[最终状态审计](../../build/perf-continuity-final-state-audit.json)与[封存索引](../../build/perf-continuity-seal-final/index.json)记录最终身份；封存和诊断通过均不代表尚未解决的性能目标已完成。
