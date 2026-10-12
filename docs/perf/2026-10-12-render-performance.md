# 放映渲染分段与不透明窗口候选对照

本轮补齐了放映绘制阶段的数据，并完成 48 个独立进程的正式 A/B。`WA_OpaquePaintEvent` 候选通过当前精确像素与回归测试，停留翻页和反复关闭有收益，但快速翻页的进程 CPU 中位数增加 **18.37%**，前向动作 P50 增加 **23.54%**。**候选未通过性能验收，已从默认路径撤回。** 保留四个默认关闭的绘制分段、像素合同测试和独立的自然快翻诊断入口；上轮启动、关闭、预读和缓存实现继续保留。以下候选收益均为实验数据，不是最终产品新增收益。

渐晕四边填充实验因像素不一致已撤回。追加的六进程自然快翻对照也存在前向中位延迟回退，CPU 变化则与 qwait 不同，不能据此消除正式回退。最终代码全量回归 249/249 通过。历史比较窗口偶发停绘仍未解决；本轮比较场景通过，不能替代失败的根因证据。

## 来源与实验边界

本轮从上一轮产品基线 `b5314303a4eec70e749a509cb9d411c2d4207b7fa637392bc88a10e82bd1e679` 继续。先增加同一套默认关闭的绘制分段，再以等价分段的两个冻结产品做对照。

| 身份 | 工作区内容 SHA-256 | 冻结记录 |
|---|---|---|
| 分段基线 before | `ae75686b29464c4f34c8dcbb09e3a3a2025fe5bc09d6d219ef7ceb223c506684` | [instrument build](../../build/perf-render-instrument-build/provenance.json) |
| 不透明窗口候选 after | `343cf70a2ca413b5d3fc5bbcef1326f4896224c70aede4475d37bb019626d6e7` | [opaque build](../../build/perf-render-opaque-build/provenance.json) |
| 正式对照共同 harness | `6901263035860b0e5791518bfa6b7fbab49f70427cf77daab3da532c46893a61` | [harness build](../../build/perf-dispatch-candidate2-build/provenance.json) |
| 自然快翻共同 harness | `60e4472a2f6504f13fcf663e251c40da70fcb2b5090af88fd7ed950294fdf33f` | [natural-fast harness](../../build/perf-render-natural-fast-harness-build/provenance.json) |
| 撤回候选后的最终代码 | `5ad701a3637367b49f5a5e456246b2cc3617784692c86134a257fb156c3d870a` | [final build](../../build/perf-render-final-build/provenance.json) |

后两份源码冻结包含本文当时的草稿；最终报告作为冻结后的文档修订单独封存。编译源码与运行文件不因此改写。最终 `SlideshowWindow.cpp` 与 instrument 基线的非空行完全相同，差异仅一处空行；相对于上轮产品仅保留绘制追踪，不启用 opaque 标记，也不删除请求时的刷新。

[冻结源码／运行文件独立核对](../../build/perf-render-opaque-instrumentation-review.md)确认：before 与 after 的 1247 文件源码归档仅 `SlideshowWindow.cpp` 和对应测试不同；唯一生产差异是在构造阶段声明 `WA_OpaquePaintEvent` 及其说明，`paintEvent` 本身及四个分段完全相同。56 个运行文件中仅 `janus-ui.dll` 不同，其余 55 个文件一致。此处说明对照差异范围，不代替最终部署压缩包增量核验。

[预先记录的设计](../../build/perf-render-opaque-ab-design.json)、[正式协议](../../build/perf-render-opaque-ab/protocol.json)固定 ABBAAB 顺序，每组依次执行 fast、dwell、反复放映、compare、dual-page、burst、browse-10000、startup，共 48 个全新进程。每个场景每个产品有三次进程重复。Release、Qt 6.10.1、Windows 原生窗口、实际 DPR 2；素材、设置、线程配置与共同 harness 由协议绑定。旧 private、queue、owner、root、lifecycle 观察器均关闭；保留产品原始追踪及 10ms 进程采样。新增分段在追踪关闭时不启动采样；本轮没有单独证明分段开启开销满足 3% 目标。

采集在用户允许的共享负载环境运行，本项目构建／测试／分析与自己的原生采集分开。共享负载是限制，**不是已证实的回退原因**。设备仍为 32GB 开发机；未完成真实 8GB 验收，未证明系统文件缓存为冷态，也未测量物理磁盘 I/O、硬件内存带宽或屏幕实际呈现。

## 绘制分段首先确认了什么

新增 `ui.slideshow.paint.background`、`current_layer`、`previous_layer`、`vignette` 四个 scope。图层段包含几何、透明度设置和 drawImage；渐晕段包含渐变／画刷设置和填充。外层 paint 包含其余同步工作。它们都是 GUI 线程墙钟区间，可能包含被调度出去的时间，不能相加后充当 CPU 采样归因。

独立的 [natural 初诊](../../build/perf-render-natural-initial/protocol.json)仅使用 instrument 产品，三个进程各完成 50 次带至少 500ms 停留的自然循环翻页。[独立原始复算](../../build/perf-render-natural-independent-review.json)确认 150 次动作完整、原始事件零丢失、scope 配对完整，每个子段唯一归属同线程 paint；没有把重复 operation ID 当成唯一帧 ID。

| 初诊进程 | 全部／自然阶段 paint 数 | 阶段内 paint 墙钟 ms | 占自然阶段墙钟 |
|---|---:|---:|---:|
| 01 | 1425 / 1423 | 12519.7877 | 45.50% |
| 02 | 1425 / 1423 | 12671.0423 | 46.02% |
| 03 | 1403 / 1401 | 12429.6873 | 43.92% |

合并 paint 墙钟中，背景占 23.89%、当前图层 24.98%、前一图层 26.57%、渐晕 24.26%、外层残余 0.30%。每进程另有两次阶段外绘制，其中一次没有图像层；没有跨阶段边界的 paint。原始首次目标绘制与后续观察时间分开记录。这组初诊没有产品 A/B，不能作为优化收益，也没有混入后面的正式统计。

[Qt 与产品源码审查](../../build/perf-render-source-review.md)表明 Qt 已缓存相同 stops／透明度的渐变查找表，不能把渐晕耗时全部解释为每帧重新生成查找表。`WA_OpaquePaintEvent` 主要避免 Qt 在 `paintEvent` 之前的重复背景准备；因此仅看产品 background 子段也无法衡量其完整收益。

## 48 进程正式 A/B

[v2 统一分析](../../build/perf-render-opaque-ab-analysis-v2/report.json)、[校验结果](../../build/perf-render-opaque-ab-analysis-v2/validation.json)及[独立复核](../../build/perf-render-opaque-ab-independent-review.md)确认全部 48 个进程成功，来源／共同 harness／环境／素材／串行顺序一致，原始追踪完整，资源采样可用，适用逻辑库存最终归零。独立复算与 v2 的 1500 个对应统计字段一致。

以下为主要收益和回退；耗时单位 ms，负变化表示更短。P50/P95 是合并的同类动作样本；每个贡献进程至少有 50 个该类动作才给 P95。前向／反向各 25 次和进程总量只给全部值及中位数，不因三个进程合并成 75 个值就补算方向 P95。

| 场景／端点 | Before P50 | After P50 | ΔP50 | Before P95 | After P95 | ΔP95 |
|---|---:|---:|---:|---:|---:|---:|
| 停留翻页首次绘制观察 | 50.1853 | 45.9718 | −8.40% | 78.8931 | 63.1364 | −19.97% |
| 快速翻页首次绘制观察 | 33.7167 | 34.0637 | +1.03% | 64.0485 | 62.0708 | −3.09% |
| 快速前向翻页 | 34.6845 | 42.8495 | **+23.54%** | — | — | — |
| 反复放映 close release | 38.4038 | 36.6391 | −4.60% | 56.2991 | 48.7416 | −13.42% |
| 反复放映 close return | 4.8516 | 4.8783 | +0.55% | 6.0083 | 5.8291 | −2.98% |
| 双页翻页 | 94.8239 | 94.2931 | −0.56% | 107.0662 | 103.6075 | −3.23% |
| 双页 close return | 5.6933 | 5.8691 | +3.09% | 7.1889 | 6.7288 | −6.40% |
| 突发切图收敛 | 12.6448 | 12.4314 | −1.69% | 81.2171 | 82.3584 | +1.41% |
| 四图比较首次绘制 | 95.0322 | 93.7243 | −1.38% | 122.6057 | 121.1895 | −1.16% |
| 双图比较首次绘制 | 78.7052 | 79.0094 | +0.39% | 96.5390 | 95.6768 | −0.89% |
| 比较 close release | 31.5464 | 31.2002 | −1.10% | 45.0205 | 45.2366 | +0.48% |
| 万图滚动总量，进程中位数 | 40582.5748 | 40261.6984 | −0.79% | — | — | — |
| 万图关闭排空，进程中位数 | 12.5534 | 11.8085 | −5.93% | — | — | — |
| 启动目标首次绘制，进程中位数 | 691.8210 | 696.2618 | +0.64% | — | — | — |

关键 CPU 总量保留全部三次进程值；这些是整个进程采样区间内各线程的 CPU 时间，不等于 GUI paint 墙钟。

| 场景 | Before 三值 ms | After 三值 ms | 中位数变化 |
|---|---|---|---:|
| 停留翻页 | 60312.5 / 60500 / 66406.25 | 49781.25 / 47890.625 / 52484.375 | −17.72% |
| 快速翻页 | 8109.375 / 8421.875 / 8890.625 | 10453.125 / 8875 / 9968.75 | **+18.37%** |
| 反复放映 | 12203.125 / 12093.75 / 12140.625 | 11718.75 / 11515.625 / 11218.75 | −5.15% |

快速翻页 lifetime peak Private Bytes 中位数 292007936 → 292208640 bytes（+0.07%），Working Set 389734400 → 391512064 bytes（+0.46%），没有对应的大幅内存收益。停留翻页二者均约 −0.02%。万图目录 lifetime peak Private Bytes +0.43%，Working Set +0.28%。不把这些小差异单独视为确定改进或原因。

完整 **125 个端点**、所有正负变化和全部进程／动作值保存在[独立 JSON 的 metrics](../../build/perf-render-opaque-ab-independent-review.json)与[正式 samples.csv](../../build/perf-render-opaque-ab-analysis-v2/samples.csv)；[独立 Markdown](../../build/perf-render-opaque-ab-independent-review.md)还列出 59 个至少一项统计增加的端点，包括很小的变化与非耗时库存。上表不替代完整报告，不能只保留停留翻页的收益。

## 快速翻页回退已定位到哪个阶段

fast JSON 没有 navigation diagnostics。为此[独立回放](../../build/perf-render-fast-regression-review.json)直接按原始 command_begin／target_observed 的 operation ID 和序号关联，每进程保留 50 个动作、51 个首次目标标记（含初始图像）。每个动作恰有一次目标安装和首次目标绘制；全部 paint／子段也与统一分析逐记录一致。

| 六个 fast 进程按组各合计 150 次动作 | Before paint 数 | After paint 数 |
|---|---:|---:|
| command 后、目标 install 前 | 50 | 94 |
| install 后、首次目标 paint 前 | 159 | 159 |
| 首次目标 paint | 150 | 150 |
| 目标 paint 后、observed 前 | 4 | 10 |
| 每组阶段外准备 paint | 6 | 6 |
| 全部 | 369 | 419 |

新增 50 次 paint 中，44 次发生在新图安装前，绘制的是已有 current／previous 状态。其合计 paint 墙钟 543.3252 → 974.0353ms。install 后但首次目标 paint 前的 159 次均没有 current_layer、只有 previous_layer；这是原始可见的层组合，**不能据此把动画参数 `t=0` 当成已记录事实**。新增六次目标后 paint 的墙钟增量只有 0.4661ms。

前向 command→install P50 从 0.7460 升到 14.4118ms，三个进程各自都从不足 0.8ms 变为 13.6–16.0ms；install→target P50 反而从 27.4494 降至 23.8949ms。75 个前向请求中，关联的预读 decode 在 command 到来时尚未结束的数量从 26 增至 42，已经完成的从 46 降至 28。另有 3 → 5 次同步 request 内安装，保留其没有对应 decode context 的事实，未伪造时间戳。每进程总 decode 仍为 46 次，进程逻辑读取约 400.23–400.30MB，基本不变。

这支持“更多命令到来时预读尚未就绪、因而多画旧状态”的阶段解释，但没有单独归因 Qt 失效区域、事件分派、decoder 执行与共享负载之间的关系。150 次 raw marker 总量为 5830.9491 → 5796.0316ms；前向总量仅 +2.23%，反向总量 −3.97%。所以前向 P50 +23.54% 不是每次动作均匀变慢。raw marker 端点与正式计时器之间有少量记录／读钟开销，保留为不同指标，未替换正式结果。

[阶段补充说明](../../build/perf-render-fast-regression-stage-review.md)保存完整分段。不能把新增 paint 墙钟直接解释成全部 CPU 回退，也不能直接删除 request 时的旧画面 update：Ken Burns 依赖 controller 的时钟／index，暂停或同帧缓存命中时还可能没有后续 root update。抑制这些绘制必须另证曝光、HUD、转场和运镜行为不变。

## 六进程自然快翻追加诊断

[预定设计](../../build/perf-render-natural-fast-design.json)与[新协议](../../build/perf-render-natural-fast-ab/protocol.json)仍使用相同两个冻结产品，ABBAAB、每进程 50 次动作，仅把共同普通 harness 替换成自然快翻版本。阶段内只进入一次 `QApplication::exec`，零延迟单次 timer 异步派发下一条命令，Paint 后的 queued callback 观察目标。零延迟表示没有最小停留要求，不保证实际等待为零。准备和阶段结束后排空仍用原 qwait；原始绘制完成与观察端点保持分开。

该矩阵始终是 `diagnosticOnly=true`、`performanceValid=false`、`productComparisonEligible=false`，不与正式 qwait 或 natural-dwell 合并。[完整结果](../../build/perf-render-natural-fast-ab-analysis/report.json)、[所有样本](../../build/perf-render-natural-fast-ab-analysis/samples.csv)和[完整性校验](../../build/perf-render-natural-fast-ab-analysis/validation.json)均保留。六进程首次执行全部成功，300 次动作、每进程 51 个目标标记、零丢失及完整 scope 配对，适用预算和库存归零检查通过。

| 自然快翻端点，ms | Before P50 | After P50 | ΔP50 | Before P95 | After P95 | ΔP95 |
|---|---:|---:|---:|---:|---:|---:|
| 目标绘制观察 | 34.6117 | 41.2099 | **+19.06%** | 69.2883 | 64.1711 | −7.39% |
| 前向观察 | 39.2034 | 44.2841 | **+12.96%** | — | — | — |
| 反向观察 | 33.3910 | 29.3706 | −12.04% | — | — | — |
| command → 原始目标绘制 | 30.2949 | 36.9939 | **+22.11%** | 64.7552 | 59.3823 | −8.30% |
| 原始目标绘制 → 观察 | 4.4390 | 4.1652 | −6.17% | 6.4009 | 5.1793 | −19.08% |

进程 CPU 三值 before 为 10078.125 / 8625 / 10375ms，after 为 10765.625 / 9187.5 / 9562.5ms，中位数 **−5.12%**；这是三个进程的重复，不计算 P95。采样峰值 Private Bytes 中位数 291860480 → 292098048 bytes（+0.08%），Working Set 389185536 → 389537792 bytes（+0.09%）。单次终末 close return/release 中位数分别 −1.46% / −6.02%，不能与反复关闭 50 次或 qwait 的关闭上下文合并。其他正负端点也全部保留。

[独立原始回放](../../build/perf-render-natural-fast-independent-review.json)复核每目标安装、绘制及预读关系；[独立统计交叉检查](../../build/perf-render-natural-fast-independent-crosscheck.json)的 37 个端点、1850 个统计字段及全部样本数组与统一分析一致。每组总 paint 508 → 539，command 后 install 前的双层 paint **88 → 157**；install 后目标前 paint 232 → 211，目标 paint 150 → 150。阶段内而不在 command 区间的 paint 28 → 9，故不能照搬 qwait 的新增 50 帧解释。前向 command→install P50 约 0.186 → 16.4814ms，command 到来时匹配 decode 尚未完成的前向目标 29/75 → 47/75，方向与 qwait 一致。

这次实际 decode 数 before 为 47 / 46 / 47，after 为 46 / 46 / 46；两个 before 进程逻辑读取约 406.77MB，其余约 400.23–400.30MB。不能把 qwait 的“双方固定 46 次／读取量基本相同”移用到这组。前向 25 动作总量的进程中位数约 −0.74%，再次说明 P50 增加并非每次均匀变慢。新增旧状态绘制与前向安装等待在两种派发下同向，CPU 方向却不同；没有隔离 Qt 调度、预读领先量、绘制和外部负载各自的因果贡献。**自然对照不证明 qwait 回退只是基准伪影，也不改变撤回决定。**

新入口的 [native](../../build/perf-render-natural-fast-harness-native.log) 与 [offscreen](../../build/perf-render-natural-fast-harness-offscreen.log) 测试各 16 项通过，覆盖零停留 50 目标、单层事件循环、超时和取消。新 [协议审阅](../../build/perf-render-natural-fast-helper-review.md)及[38 项合成校验](../../build/perf-render-natural-fast-tests-v2.log)验证样本身份、时间顺序、初始帧归属和失败／丢失拒绝。修前 15 项负例失败日志及对应源码副本保留；这是采集前工具校验修正，没有重采成功矩阵或替换不利样本。

## 渐晕实验与正确性验证

渐晕候选保留同一绝对坐标渐变，只跳过透明圆内保守矩形，改为填充四边；没有增加图像缓存。独立 raster 矩阵 280 个 case 中 260 个完全一致、20 个失败，累计 95 个差异像素、154 个差异字节，padding 差异为零。失败也出现在整数 DPR 2、3，且差异位于仍绘制的条带，不能只归咎于 fractional DPR。

[决策与完整分布](../../build/perf-render-vignette-decision.md)、[原始结果](../../build/perf-render-vignette-exact.json)已保留。该候选**撤回，不进入生产路径，不放宽精确像素容差**；没有测得或声称其性能收益，也没有用其他格式在有限矩阵通过来宣布普遍等价。

不透明窗口候选的现有验证为：

- [完整 Release 构建](../../build/perf-render-full-build.log)及[全量 CTest](../../build/perf-render-full-regression.log)：249/249 通过。
- [Windows 原生 DPR 2 像素／生命周期测试](../../build/perf-render-opaque-final-native.log)：10 passed、0 failed、0 skipped。
- [offscreen DPR 1.25 对照](../../build/perf-render-opaque-final-fractional.log)：10 passed、0 failed、0 skipped；这组不是原生多屏验收。
- [Windows 原生诊断探针补充](../../build/perf-render-probe-native.log)：6 passed、0 failed、0 skipped。

像素测试比较标记关闭／开启的实际 render，覆盖奇偶及横竖窗口尺寸、HUD 开关、空图、带 alpha 的真 16 位低位源、32/64 位绘制目标，检查完整不透明覆盖、ICC／源像素保留，以及 polish、show、字体变化、resize、hide/reopen 后标记仍成立。配对 render 之间不主动处理事件。它证明的是这组矩阵，不能扩大为所有格式、主题、驱动、多屏与动态转场的普遍证明。

## 失败、分析修正与限制

首次 offscreen 正确性测试没有输出，被 root 终止；当时进程仍 responding，但没有调用栈或窗口内容证据。原因保留为 unknown，不能与历史比较窗口停绘或共享负载直接合并。[首次尝试记录](../../build/perf-render-opaque-first-test-attempt.json)和空日志均保留；显式补齐测试插件路径与 stderr 环境后的[新日志](../../build/perf-render-opaque-before-exact-v2.log)单独保存，不把失败当成快速成功。

正式 48 进程捕获没有因此失败。首次统一分析的合同检查错用 `slideshow_close_return/release`，而 navigation 场景实际是 `slideshow_navigation_close_return/release`，产生 [KeyError](../../build/perf-render-opaque-ab-analysis/failure.json)。修正写入新 comparator 与新 analysis-v2 目录，原失败、旧工具、原始捕获均保留，没有重采或替换不利样本。独立统计随后核对通过。审阅还明确了方向 P95 门槛、各场景动作数及跨场景预算／归零检查，相关[初审](../../build/perf-render-compare-independent-review.md)和[复审](../../build/perf-render-compare-independent-followup.md)保留。

fast 深入回放首版要求每次 install 都有 decode context，在同步 request 交付上拒绝；[首个日志](../../build/perf-render-fast-regression-review-run.log)保留。新版显式记录 request scope 内交付及未知 decode 时间，[v2 回放](../../build/perf-render-fast-regression-review-run-v2.log)通过，未强行补造关联。

缩略图／胶片的现有 64MiB 上限未改；它不是整个进程的内存上限。放映仍使用独立 256MiB／8 帧缓存、至多两个 active job 和三个 wanted 项；比较／双页保持独立 512MiB 缓存及至多两个 active job。适用的 cache、inflight、processing、pending delivery 与窗口持有逻辑库存均最终为零。**逻辑归零不等于所有 Private Bytes 或 Qt／驱动分配均已归还操作系统**，Private Bytes 与 Working Set 仍分列。

## 最终交付与后续定位

`WA_OpaquePaintEvent` 已从产品构造函数撤回，未引入按翻页速度切换属性、暂停旧图绘制、减少画质或增加缓存来抵消回退的路径。精确像素测试仍比较默认模式与显式开启的实验模式；生命周期测试自行 opt-in，不要求产品默认开启。最终 native 日志确认 polish/show 后默认标记均为 false。

- [最终完整 Release 构建](../../build/perf-render-final-build.log)及[全量回归](../../build/perf-render-final-regression.log)：**249/249 通过，318.55 秒**。
- [最终 native DPR 2 像素合同](../../build/perf-render-final-pixels-native.log)：10/10；[offscreen DPR 1.25](../../build/perf-render-final-pixels-fractional.log)：10/10；[原生探针补测](../../build/perf-render-final-probe-native.log)：6/6，均无失败／跳过。
- [全量详细日志](../../build/perf-render-final-regression-details.log)实际有 **19 条内部条件 SKIP**，不能把 249 个目标通过写成所有内部路径覆盖。四个 Qt 原生探针路径已另行补测，仍有 15 条未覆盖。相较候选的 18 条，本次新增既有 `DirectoryNavigatorTest::mtimeSortTiesFallBackToName` 的“连续创建文件未得到同一 mtime”前提跳过；未选择性重跑来隐藏该记录。其余受 RAW、JXL/AV1、快照、Shell 视频缩略图、OCR、真实音频／大 TIFF 夹具等条件限制。
- Python runner 34 项、依赖边界 30 项及 779 个 C/C++ 文件的依赖检查均通过，见本轮 [runner](../../build/perf-render-runner-python-tests.log)、[boundary](../../build/perf-render-boundary-python-tests.log)、[dependencies](../../build/perf-render-dependency-check.log)。它们覆盖的脚本／依赖边界未因之后的 harness 扩展变化；新的自然快翻校验另有上述 38 项。

[最终源码与运行文件核对](../../build/perf-render-final-source-review.json)分别绑定 instrument 与 b531：产品仅保留四个绘制 scope，缓存、位深／alpha／ICC、算法、worker、预读与关闭路径未变。最终 56 个冻结运行文件相对 b531 仅 `janus-ui.dll` 和普通 benchmark 不同，其余 54 个一致；benchmark 变化用于诊断，不作为产品收益。

[部署子集实测](../../build/perf-render-final-deployment/report.json)使用相同的 52 个 DLL＋worker 文件、固定 ZIP 时间戳／属性及 DEFLATE9。相对 b531，原始字节增量 **0**，ZIP 30441246 → 30441203 bytes（**−43 bytes**），仅 `janus-ui.dll` 内容变化，没有新增运行依赖。这是相同冻结运行文件子集，排除主程序、benchmark、子目录插件／资源、模型和 PDB，**不是完整便携包或安装包增量**。

[最终状态审计](../../build/perf-render-final-state-audit.json)与[证据索引](../../build/perf-render-seal-final/index.json)保留三组自然初诊、48 进程正式对照、六进程自然快翻、失败尝试、原始数据／时间线、源码／运行文件及各版分析。既有各轮 seal 不修改。本轮没有新增 commit、push 或 merge。

后续应以已保留的默认路径继续定位预读完成与 GUI 安装的时序，并捕获比较窗口真实停绘时的窗口状态和调用来源；不能以成功样本宣布历史故障修复。mtime 并列测试还应另行改成显式相同时间戳的确定夹具。真实 8GB 验收、历史比较停绘归因、浏览关闭残余开销和追踪开启 3% 开销目标仍未完成，整体优化目标保持 active。
