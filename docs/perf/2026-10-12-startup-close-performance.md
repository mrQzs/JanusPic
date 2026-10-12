# worker 启动长尾与幻灯片关闭：性能对照与交付记录

本轮实现了 worker QtGui 加载顺序调整、幻灯片请求合并和共享加载器交付重入保护，完成最终构建回归、GUI对照、比较窗口诊断及部署增量核验。保留启动与关闭的针对性优化；**快速连续翻页仍有已测回退，比较窗口历史停绘仍未定位**。被拒绝的两个方案、旧 ready-first 实测和最终构建数据分别保存。

最终幻灯片关闭释放P50 **51.1613→36.9374ms（−27.80%）**，末窗排空三进程中位数 **5.8931→4.0262ms（−31.68%）**；代价是close()返回增加 **2.1376ms**、首绘P50增加1.39%，快速导航P95增加6.34%。本机独立400次启动诊断的完整启动包络P95 **122.490→20.854ms**，但P50增加0.536ms；真实AI18超分端到端中位数增加0.39%，不能称为整体推理加速。真实8GB设备未验收，比较窗口历史约60秒停绘仍未定位。

## 版本与统计口径

本轮接续[上一轮性能修复报告](2026-10-12-performance-recovery.md)，旧轮已合入 master `78b109e94d392128cd40dee1a28d09606c6f6037`。新基线源码内容 SHA256 为 `3d220e53e39ddb3134db4080795efb3dc86eefd2fc550e4cb8e6f19a920c91a9`；56个二进制复用上一轮已验收的相同文件，没有因该次文档、忽略规则与缓存排除提交重新构建。[基线 provenance](../../build/perf-followup-before/provenance.json)

最终冻结源码为 `2cb00b5e972066c710e4ebfeb16e6e9024bfe01be879673f970df56077408ab2`，包含本轮未提交改动；身份由完整源码记录和归档确定，不以 clean/dirty 代替内容校验。[最终 provenance](../../build/perf-followup-final-build/provenance.json)、[最终源码 ZIP](../../build/perf-followup-final-source.zip)。本文在冻结后新增，不属于该冻结源码身份；不得用随后工作区内容替换历史测量哈希。

普通性能组在同一 Windows 32GB 开发机、Qt6.10.1、MSVC Release 下串行采集，固定显示缩放与夹具，顺序为 **before/after/after/before/before/after**。每个动作场景每进程50次，报告合并动作P50/P95及三个进程各自统计；单方向每进程25次不报P95，三次进程峰值和AI只报告原值与中位数。进程内动作有关联，不当作独立机器样本。正式组关闭额外 startup、抓栈和比较绘制 observer。

导航使用同一新增测试程序覆盖两版产品运行库，只替换明确记录的 GUI harness，其他DLL、worker、源码记录仍逐项绑定原冻结。快速与停留500ms是两个独立场景；每次等待新目标首次绘制，25次前进再25次返回，停留在计时外。首次绘制不等于淡入动画结束或DWM实际呈现。[测量入口及边界](../../build/perf-followup-ready-first-usage.md)

常规追踪请求10ms采样、4MiB事件缓冲、每进程64MiB物理输出预算，时间线采用gzip。逻辑I/O不等于物理磁盘I/O；计时外哈希可能预热系统文件缓存，不称为冷盘测试。缓存、窗口、在途图像可能共享像素，逻辑字节不相加冒充Private Bytes。父子Private峰按同一采样批次汇总，Working Set分列。

## 代码改动与保持的契约

- 幻灯片仅在当前图已被缓存或在途任务覆盖时，将额外请求派发合并为一个带owner生命周期的队列回调；缺失的当前图仍立即准入。回调读取最新wanted集合，不捕获旧路径，重复请求不累积无界回调，关闭清除pending并排空。放映 `prefetchDelayMs=0`，没有给正常翻页新增固定静默期；其他调用的 `deferRequestDispatch` 默认false。
- 共享加载器在外发库存信号后重新检查当前primary角色，防止信号接收方重入请求、把旧当前图降为邻居后，旧图仍被交付为当前图。QPointer检查覆盖同步销毁，交付局部图像释放后才允许报告drained。重入、重复合并、关闭、取消、失败重试和外部像素最终释放由专项回归覆盖。
- worker在 **Windows+MSVC+shared QtGui** 下默认启用 `JANUS_AI_WORKER_DELAY_QTGUI`；显式OFF不被覆盖，其他平台、工具链及static Qt沿用普通链接。使用标准MSVC delay-load机制，在main内固定栈probe之后、QCoreApplication之前一次性解析全部QtGui导入。缺失依赖或导出在业务前失败，不产生ready/result，不读取GO、图像、模型或ORT。没有新增第三方DLL，也未修改系统设置、DLL搜索路径或Qt DLL。
- 模型哈希、实际传给ORT的模型缓冲校验、PNG文件协议、ORT策略、位深、alpha、ICC和取消契约保持。缩略图预算仍为 **64MiB**；未扩大双页512MiB或幻灯片既有缓存预算。已进入不透明codec的工作仍须等待返回，优化仅能避免尚未派发的无效工作。
- 新增Qt6.10.1专用私有绘制观测目标，只有明确诊断开关与追踪同时启用才记录。它不主动update/repaint、不创建原生句柄；notify中同步销毁由QPointer保护。该组始终是诊断，不能进入正式性能样本。

## 两个拒绝方案与旧 ready-first 结果

各组使用自己的六轮对照，**不跨时段混池**。首候选源码 `0c84b2a3…` 的导航方案虽然部分停留指标改善，快速翻页P50 **50.8829→99.5149ms（+95.58%）**，P95 **77.3094→112.5823ms**，因此拒绝。[完整结果](../../build/perf-followup-slideshow-navigation-analysis-v2/matched.json)、[逐窗核验](../../build/perf-followup-slideshow-navigation-verification/report.json)。最初分析器因新增独立Qt诊断target的CMake键差异退出；失败目录保留，后续v2只对这一个已说明的键作比较适配，未修改元数据。

第二候选 `054b0f64…` 无条件把request派发延后一个事件循环。完整36进程中，幻灯片首绘P50 **83.5936→111.9996ms（+33.98%）**；三个after进程的初始请求→首次提交中位数为27.3001–31.7560ms，before为0.1001–0.1042ms。尽管关闭前少提交任务，首绘回退不接受。导航快速P50也增加4.23%。[完整100项对照](../../build/perf-followup-dispatch-gui-analysis/matched.json)、[36进程raw复核](../../build/perf-followup-dispatch-gui-review-resumed-v2/report.json)、[导航结果](../../build/perf-followup-dispatch-navigation-analysis/matched.json)

第二候选的资源验证仍作为独立事实保留：12个浏览进程缩略图峰值67,060,224bytes，低于67,108,864bytes预算，关闭归零；比较、双页、放映分别300窗口逐窗库存归零；6个burst进程各2500请求、50个最终目标绘制，结束后pending/submitted归零。这不能抵消首绘回退，也不是最终构建重新实测了这36个进程。原raw分析暂停记录、零→零比较缺少百分比字段的失败记录和新v2完整重算均保留。[复核解释](../../build/perf-followup-ready-first-gui-review-summary/review-notes.md)

旧 ready-first `bd4a8530…` 恢复前景立即派发，再独立完成幻灯片6进程和导航12进程。下表属于该候选，最终重入保护修改后的GUI不得直接继承。

| 旧 ready-first 指标 | before | after | 变化 |
|---|---:|---:|---:|
| 幻灯片首绘P50 / P95 ms | 83.4955 / 104.1351 | 82.5346 / 100.4590 | P50 −1.15% |
| 关闭释放P50 / P95 ms | 55.6816 / 68.7601 | 40.3136 / 58.6459 | P50 −27.60% |
| close()返回P50 / P95 ms | 2.9659 / 3.9241 | 5.0711 / 6.5237 | **+2.1052ms / +70.98%** |
| 末窗排空，全部三值ms | 58.9381 / 5.8939 / 59.0997 | 3.9194 / 4.0888 / 3.6677 | 仅三值中位数，不报P95 |
| 快速导航P50 / P95 ms | 51.0252 / 79.6534 | 48.8137 / 82.1267 | P50 −4.33%；前向P50 +14.49% |
| 停留导航P50 / P95 ms | 49.6643 / 58.1187 | 50.4396 / 75.0822 | P50 +1.56%；P95 +29.19% |

放映300窗口均完成初始绘制、关闭和释放；每窗7项库存归零。每进程提交由150降至100，立即Next后新增提交由50降至0；实际进入读取的任务before三值106/103/106，after均100，不能把少提交50个任务称为少解码50次。取消和stale均单独计数。导航每进程51次请求/绘制、25前/25返，没有额外自动翻页，7项库存最终归零。[全部44项对照与分进程值](../../build/perf-followup-ready-first-gui-review-summary/report.json)、[幻灯片逐窗归因](../../build/perf-followup-ready-first-slideshow-review/report.json)、[导航核验](../../build/perf-followup-ready-first-navigation-verification/report.json)

## worker启动：机制证据、诊断与真实AI分开

独立抓栈第二版第09次命中main之前的慢启动。匹配本机PE CodeView GUID/age的Microsoft public PDB显示主线程等待loader队列，另一线程经过MUI语言回退初始化路径进入 `NtDelayExecution`；本机小范围反汇编的竞争初始化分支使用100ms相对延迟。它支持**这一次**loader内部MUI初始化竞争的解释，不能证明每次历史慢启动同因，也不能确定当时处理哪个DLL的manifest。早期无匹配符号的邻近导出名已纠正，不据此宣称注册表I/O瓶颈。抓栈暂停样本不参与性能收益。[符号与原地址](../../build/perf-followup-startup-public-symbols/symbolized.md)、[完整机制及失败记录](../../build/perf-followup-worker-report-draft.md)

两个预声明的独立EOF启动组均按ABBA串行固定执行，分别50/50和200/200；没有合池或替换慢样本。两版同开startup observer，以有效参数但不发GO、stdin EOF、精确 `handshake_failed`/exit1结束，**不是成功AI性能样本**，也没有实际宿主的生产Job/GO流程。完整启动包络包括移入main后的QtGui加载，身份查询开销不扣除。

| 独立组：launch→PerfSession完成，ms | Before P50 / P95 | After P50 / P95 | ≥80ms before / after |
|---|---:|---:|---:|
| 100次，每版50 | 18.005450 / 75.362975 | 18.290650 / 19.784975 | 3/50 / 0/50 |
| 400次，每版200 | 18.284850 / 122.489685 | 18.820850 / 20.853930 | 15/200 / 0/200 |

400次组P95降低82.97%，但P50增加0.536ms/2.93%；200个after零命中不证明稀有等待彻底消失。含EOF处理和诊断导出的退出包络P95为131.408600→30.495425ms、P50为27.233250→27.749500ms。P95采用各组type-7插值；**本轮未单独验证该startup observer开销≤3%**，两组均保留 `diagnosticOnly=true/performanceValid=false`。[100次全部样本](../../build/perf-followup-startup-prefix-v2/analysis/report.json)、[400次全部样本](../../build/perf-followup-startup-prefix-confirm/analysis/report.json)

正式AI组关闭额外observer，用真实宿主/worker、资源Job和GO，三场景各前后三次，共18调用/36进程。以下保留全部端到端值；AI不报P95。

| 场景，ms | before全部三值 | after全部三值 | 中位变化 |
|---|---|---|---:|
| 抠图 | 1009.6257 / 1004.7739 / 1104.6829 | 1020.5392 / 1003.5686 / 1042.8507 | +1.08% |
| 超分2× | 1164.0656 / 1080.2586 / 1062.4242 | 1084.5257 / 1084.4971 / 1074.4317 | **+0.39%** |
| 消除 | 8153.8244 / 7827.7491 / 7984.0029 | 7816.6112 / 7689.9769 / 7903.8185 | −2.10% |

同批父子Private峰中位变化分别−0.36%、+0.04%、−0.04%；全部原值、Session/Run分段、分列Working Set及完整像素哈希留在[AI完整报告](../../build/perf-followup-ready-first-ai-analysis/report.json)与[样本CSV](../../build/perf-followup-ready-first-ai-analysis/samples.csv)。前后源与输出像素哈希一致，采集完整且零丢失/溢出。正式 `process_start→worker_main` 边界包含进程创建、loader/CRT、Qt/perf初始化；worker_main在QCoreApplication/PerfSession之后、读取GO之前，因此不能叫纯pre-main或单独GO等待。[全部边界原值](../../build/perf-followup-ready-first-ai-boundaries/report.json)、[边界澄清](../../build/perf-followup-ready-first-ai-boundaries/boundary-clarification.md)

两冻结版本的五类依赖/启动错误共10/10契约测试通过：错误参数、QtGui缺失/损坏、缺少导出、正常依赖下不发送GO后取消，均无伪业务结果并完成回收。损坏QtGui的细分NTSTATUS前后不同，但均属启动依赖失败/CrashExit，不承诺每个原生错误码一致。[逐例结果](../../build/perf-followup-delaygui-failure-results-v3/report.json)。首版prefix退出后查询映像名失败、首版抓栈误命中、失败助手v1/v2预检错误均保留，不能用后续成功覆盖。[失败资料索引](../../build/perf-followup-worker-report-draft.md)

## 最终二进制审计与回归

最终56文件与ready-first冻结逐项审计：54个字节相同，只有worker和UI DLL不同。worker同为187,904bytes，历史SHA `6e27fee2…` 与最终 `9940c409…` 仅6字节不同，全部位于COFF及两条debug-directory时间戳。只把这三个明确4字节字段置零后，整个文件SHA相同；机器码、导入/延迟导入、重定位、异常展开和调试载荷一致。AI静态依赖闭包不含UI DLL。[完整审计及局限](../../build/perf-followup-final-binary-audit.md)、[结构化审计](../../build/perf-followup-final-binary-audit.json)

因此上述AI18和400次诊断可作为相同worker实现的既有证据，**仍标记历史文件真实SHA，不能声称最终SHA参加了旧采集**。文件时间戳/哈希仍可能影响OS缓存或安全策略，机器码等价不保证所有系统状态下性能相同。UI DLL确有代码变化，故最终GUI单独重测，不能借worker审计免验收。

最终Release全量 **248/248通过，312.42s**；已启用 `JANUS_AI_SMOKE_ASSETS`，真实AI无跳过。Qt明细仍有14条SKIP：RAW2、JXL1、AV1能力门1、快照3、Windows shell视频缩略图4、英语OCR语言包1，以及音乐/TIFF各1。后两项另用最终构建补测，3个进程均通过，Qt总数6/3/3、零失败零跳过；其余12项条件限制继续保留，不能写“全量零跳过”。[全量日志](../../build/perf-followup-final-full-regression.log)、[逐例明细](../../build/perf-followup-final-ctest-details.log)、[optional结果](../../build/perf-followup-final-optional-regression/results.json)

Python **64项通过**，依赖边界检查 **769个C/C++文件通过、零例外**。[Python日志](../../build/perf-followup-final-python-tests.log)、[依赖日志](../../build/perf-followup-final-dependencies.log)、[构建日志](../../build/perf-followup-final-build.log)

音乐补测实际解码、暂停/恢复、自然结束、损坏音频及静音输出通过。TIFF补测使用代表8GiB逻辑RGBA64像素的700,148bytes压缩文件，验证金字塔有界读取及主窗口路径；它不是8GB电脑、物理8GiB文件或冷盘基准，offscreen截图也不代表原生屏幕呈现。

## 最终GUI：独立六轮对照及逐窗释放

最终 `2cb00b5e…` 的幻灯片6进程、导航12进程全部完成，固定顺序、完整源码/二进制、夹具、显示、observer关闭和无丢事件/溢出校验通过。导航只替换明示的共同harness，未放宽其他运行库或源码身份。新增worker加载选项作为生产实验差异记录，独立Qt诊断target选项单列，其他CMake设置严格相同。两组共44项指标完整保留：[幻灯片JSON](../../build/perf-followup-final-slideshow-analysis/matched.json)/[CSV](../../build/perf-followup-final-slideshow-analysis/matched.csv)、[导航JSON](../../build/perf-followup-final-navigation-analysis/matched.json)/[CSV](../../build/perf-followup-final-navigation-analysis/matched.csv)、[所有原值及回退汇总](../../build/perf-followup-final-gui-review-summary/report.md)。没有混入bd4a旧候选。其他场景保留此前36进程对照、同源审查与本次全量回归，不宣称最终又跑了一次36进程矩阵。

| 最终指标 | before | after | 变化与口径 |
|---|---:|---:|---|
| 幻灯片首绘P50 / P95 ms | 79.0358 / 92.0770 | 80.1321 / 93.3667 | +1.39% / +1.40% |
| 关闭释放P50 / P95 ms | 51.1613 / 61.6247 | 36.9374 / 53.3576 | **−27.80% / −13.42%** |
| close()返回P50 / P95 ms | 2.7461 / 3.5364 | 4.8837 / 6.5175 | **+2.1376ms / +77.84%**；P95 +84.30% |
| 末窗排空，全部三值ms | 5.8096 / 5.8931 / 6.2538 | 5.1868 / 3.5933 / 4.0262 | 中位−31.68%，不报P95 |
| 快速导航P50 / P95 ms | 51.3460 / 73.0575 | 49.2458 / 77.6896 | −4.09% / **+6.34%** |
| 快速前向 / 返回P50 ms | 54.6816 / 33.6169 | 49.6245 / 35.5749 | −9.25% / **+5.82%**；各进程25次，无方向P95 |
| 停留导航P50 / P95 ms | 50.3452 / 79.3808 | 49.6092 / 73.1093 | −1.46% / −7.90% |
| 快速导航最终关闭释放，全部三值ms | 13.6148 / 11.9266 / 12.6931 | 11.3856 / 10.7203 / 19.3233 | 中位−10.30%，保留after第三轮较慢值 |
| 停留导航最终关闭释放，全部三值ms | 18.4813 / 15.3342 / 13.4388 | 11.0909 / 15.0197 / 12.4014 | 中位−19.13% |
| 放映采样Private峰三进程中位数bytes | 229,572,608 | 228,331,520 | −0.54%，不是每动作统计 |
| 快速 / 停留导航采样Private峰变化 | — | — | +0.12% / −0.064%，各三个进程中位数 |

下表按before01/04/05与after02/03/06顺序保留每进程P50/P95，不能用合并动作P50替代进程间变化。特别是快速导航合并P50下降，但三个after进程的P50分别高于同次序before；不同进程、前后方向的分布构成影响合并分位数，**不能据合并P50宣称快速导航一致加速**。

| 指标，ms | before三个进程P50 / P95 | after三个进程P50 / P95 |
|---|---|---|
| 幻灯片首绘 | 78.3186/93.4877；78.5162/92.0386；80.7849/92.0770 | 81.5484/88.8859；79.4396/96.0253；79.0705/92.1388 |
| 幻灯片关闭释放 | 50.6161/63.0218；50.5214/61.4236；53.0438/61.6247 | 37.7593/48.8557；36.5628/54.3154；36.4719/53.8824 |
| 幻灯片close()返回 | 2.7000/3.3240；2.7083/3.4355；2.8386/3.8944 | 4.9415/7.1846；4.8693/6.1849；4.8391/6.3643 |
| 快速导航 | 39.3743/70.6645；35.2278/73.6281；52.2437/73.5077 | 48.4946/72.8085；48.0148/75.5723；55.4252/84.6284 |
| 停留导航 | 49.0629/54.1937；54.1778/79.3808；51.1316/80.5513 | 50.0393/78.1214；49.1977/73.1093；49.5772/53.6877 |

其余向上变化也保留：放映image_available +2.25%、心跳P95的三进程中位数+2.82%；快速导航心跳最大值+0.75%、心跳P95中位数 **20.9988→28.0050ms（+33.36%）**，进程逻辑写入+2.32%，采样Working Set峰+0.34%，lifetime Private/Working Set峰+0.125%/+0.137%；停留心跳P95中位数+1.10%、逻辑读取增加216bytes。这些不是统计显著性结论，也不无证据归为噪声。三个心跳P95原值、全部资源三值和所有正向变化均在上述完整44项汇总中。

针对快速导航另做了窄raw归因，未运行新基准或修改样本。六个进程均为45次提交、45次进入读取，未增加总解码调用；300次目标翻页均来自同步缓存命中或当前请求之前已经提交的worker，未发现新增当前图冷启动。每进程43次后续邻居提交，before全在request内，中位0.1339/0.1377/0.1354ms、最大≤0.216ms；after全在request返回后，中位0.3772/0.4867/0.3669ms，最大18.4703/18.1194/22.3397ms，其中超过10ms分别2/4/2次，且仍全部早于当前目标绘制。**存在可测的邻居准入延迟，不能据总解码量不变否认调度代价。** 未安装到当前图的1–2个worker缺少路径载荷，完整逐路径重复读取数记为未知，不猜为零。[逐请求证据](../../build/perf-followup-final-navigation-path/report.json)、[窄归因结论](../../build/perf-followup-final-navigation-path/findings.md)

回退也不是主要由绘制后的基准polling造成：以raw `first_target_paint`为终点，request→paint的进程P50仍为before **32.6537/30.6829/48.0182ms**、after **44.3195/43.2566/51.0772ms**。基准elapsed减去raw区间的中位数仅before4.5257/4.2485/4.3732ms、after4.1709/4.1734/4.7825ms；该差还包含键派发前缀，不能称为纯polling耗时。raw没有MetaCall起始事件，worker交付也会pump，因此无法独占归因每次迟发或量化它解释全部翻页回退。本轮证据支持关闭无效工作的减少，同时暴露快速导航代价；不据合并P50把调度方案写成已无条件接受。

原始生命周期验证覆盖300个放映窗口：每窗初始目标绘制、关闭、加载器排空/销毁均对应，缓存、缓存数量、在途路径、排队路径、等待交付字节、处理字节、窗口持有字节七项最终归零。每进程提交150→100、立即Next新增提交50→0；read-entry为before **102/106/104**、after **100/100/100**。成功/stale/取消独立计数，少提交50次不等于少解码50次。after三轮仍有0/2/1个stale结果，不伪称全部工作有效。[300窗原始证据](../../build/perf-followup-final-slideshow-review/report.json)

最后一个窗口之前的49个加载器均已完成销毁；before最后worker在close后约0.13–0.18ms posted，after则在close前14.26–16.73ms已posted。末窗排空值是close()返回后的额外等待，不包含已经计入且变慢的close()调用；二者不能互相替代。外层decode scope跨close包含额度等待，不等同codec正在读，GUI交付到销毁区间也可能含close之前时间，不能据此虚构关闭后GUI阻塞。

导航12进程各51请求/51目标绘制（初始加50次手动，25前/25返），合计600次真实目标翻页，未发现额外自动请求；每个窗口关闭后七项库存归零。目标索引来自冻结harness及逐次成功等待，不从无路径载荷的operationId猜测。[导航逐窗验证](../../build/perf-followup-final-navigation-verification/report.json)

## 比较诊断、部署与证据封存

最终10个原生比较诊断批次全部通过严格解析：500窗口、1000目标请求/绘制、2000个worker/交付，原始记录、结束标记及gzip均完整，零丢失/溢出。500窗在首次drained和最终状态的八项库存全部归零。31字段按窗口序号及操作ID回放，共40,654个快照、20,048组闭合notify（含500次删除）、1,058次watchdog和3,519次UpdateRequest。[严格验收](../../build/perf-followup-compare-private-analysis/summary.json)、[完整诊断解释](../../build/perf-followup-compare-private-review.md)

未观察到≥1秒的请求/交付绘制、私有状态或心跳异常；诊断组请求→目标绘制最大141.6192ms，交付→paint进入最大4.1570ms。短暂mapped/exposed不一致最长0.3617ms，dirty且两个全类型posted计数为零最长12.6668ms。这些瞬态不能直接归为丢失重绘；postedEvents统计所有事件，也不等于内部updateRequestSent。100ms watchdog及额外observer会影响调度，全部数据仍标记diagnosticOnly=true/performanceValid=false，不进入正式A/B耗时比较。

**历史约60秒停绘仍未复现、未定位，不能宣称已修复。** 用户已明确当时没有操作测试窗口。本批成功也不能排除低概率或被观测改变的故障。此前一次focused无日志失败、观测器自身销毁时UAF修复与历史停绘没有已证明的同一原因。[此前静态审查与边界](../../build/perf-followup-dispatch-code-review.md)

同口径52个相邻运行库文件（包含worker）的固定时间戳、排序、DEFLATE9 ZIP比较已完成并通过CRC/SHA校验：原始文件总量增加 **8,192bytes**，压缩包增加 **4,195bytes**。范围不含主exe、独立probe、外部插件/resources、模型、PDB与installer；这是指定运行库集合的增量，不是完整安装包增量。无新增第三方运行库。[部署报告](../../build/perf-followup-final-deployment/report.json)

原始trace、冻结源码/二进制、失败尝试、复算helper、日志及本报告保留在本工作区，由[封存脚本v2](../../build/seal-perf-followup-evidence-v2.py)生成[逐文件SHA/大小清单](../../build/perf-followup-seal-final-v2/manifest.json)与[完成索引](../../build/perf-followup-seal-final-v2/index.json)。本轮使用manifest-only模式，不另复制成大型ZIP；必须连同原文件保留，单独的清单不能恢复数据。索引只验证选定文件的完整性，不代替各实验的性能验收；旧recovery阶段的共享helper和数据继续使用其既有封存记录。

第一次封存因Windows Python对`.exe`路径stat与句柄fstat合成不同执行权限位而停止，[失败索引](../../build/perf-followup-seal-final/index.json)保留。v2只在这一个跨来源比较中使用文件类型位，仍严格比较设备、inode、大小、时间戳及属性；路径前后、句柄前后、最终路径与重新枚举校验不变。33项轻量检查及实际worker单文件读取通过。[兼容性修复审计](../../build/perf-followup-seal-stat-audit.md)

本轮改动位于 `codex/startup-close-performance` 工作区，尚未再次提交或合入master；前一轮已提交并推送的master仍为 `78b109e94d392128cd40dee1a28d09606c6f6037`。真实8GB设备、物理磁盘I/O专项以及新增诊断observer的≤3%开销目标未在本轮验收。
