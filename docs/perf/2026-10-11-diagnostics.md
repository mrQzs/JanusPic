# 性能追踪与基线（首个里程碑）

本轮建立后续优化的测量起点，不调整缓存预算、任务淘汰策略、数值算法、模型读取次数或 PNG 压缩参数，不引入 OpenCV/libvips。普通交互面向 8GB 电脑；32GB 开发机的对照结果与真实 8GB 验收必须分开。

本文件保留首个里程碑的测量口径。下述 gzip 时间线选项是后续第一批优化采集中补充的容量支持；旧基线文件与历史结果不作改写。

## 诊断边界

- 宿主统一使用 `janus-base` 的 `PerfScope`、`perfCounter`、`PerfContext`。worker 静态链接 QtCore-only `janus::perf`，不链接宿主业务模块。插件虚接口不变。
- 默认关闭。关闭时不启动采集线程、不创建诊断文件。启用失败不改变业务结果；基准运行器则将不完整采集判为失败。
- 事件环形缓冲最多 4MiB；每进程原始记录、时间线、CSV 和完成凭证合计最多 64MiB。writer 线程将事件打包成最多 64KiB 的原始 NDJSON 批，使用 Qt `qCompress(..., 1)` 压缩；热路径仅写有界事件队列。约每 100ms 刷盘，强杀时可能缺少最后未刷盘批次和 footer。
- 时间线默认导出普通 `trace.json`；可显式启用 `trace.json.gz`。在默认 64MiB 总预算下，普通模式原始记录预算为 16MiB，gzip 模式为 32MiB；两者的事件环形缓冲仍为 4MiB，总文件预算均为 64MiB。header 的 `timelineCompression` 与 `rawBudgetBytes` 记录实际选项。gzip 在采样结束后流式导出，每个独立 gzip 成员最多包含 64KiB 原文，复用 Qt 压缩而不增加部署依赖；事件与采样均不抽样、不删减。容量不足仍明确标记 overflow，测量不能按完整成功接纳。
- 生产者只在队列达到唤醒阈值时在锁外通知 writer：阈值为 `min(64, max(1, capacity/4))`。稀疏事件沿用原采样／刷盘截止时间，stop 立即唤醒并完整排空。footer 的 `enqueuedEvents`、`enqueueNotifications` 和 `queueWakeThreshold` 可复核通知合并；事件时间戳、数量和采样周期不变，未增加额外事件批缓冲。
- `raw.ndjson` 的 header/footer 是普通 JSON 行；`kind=batch` 行使用 `codec=qcompress-zlib`、base64 `data` 字段。解码后仍是原始 JSON 行；无损压缩不抽样、不合并业务事件。Python 的 `raw_records()` 支持旧版普通行和批次，检查长度、截断及尾部数据。C++ 导出器只处理本进程刚写出的文件，不提供不可信原始追踪导入接口。
- 采样默认 100ms，基准固定 10ms。记录 Windows Private Bytes、Working Set、CPU 时间与逻辑 I/O；不支持或采集失败写 unavailable/null，不能解释成零占用。
- 进程组峰值取同批采样的 Private Bytes 总和，保留实际采样时间偏差；不能累加各进程独立峰值。Working Set 分进程展示，共享页面不能相加当作唯一物理内存。OS 进程历史峰值、Job 峰值另列，不冒充测量区间采样峰值。
- operation/parent ID 跨任务、线程、worker 关联；scope 开始标记保留未完成阶段的位置。失败、取消、超时与成功分开，不能混入成功耗时分布。worker 使用独立 sidecar 文件，推理请求/响应协议不变。
- 子进程注册／注销的样本提交与 stop 的停止边界通过短临界区协调。系统查询在锁外进行；stop 已关闭提交入口时，保留子进程句柄交给 writer 的最终快照，业务线程不等待整段报告导出。
- 所有导出完成后原子写入不超过 1KiB 的 `completion.json`，记录最终状态及三个文件的字节数。运行器对 schema 2 追踪强制校验凭证、文件大小和总预算，宿主与 worker 都必须完整；导出失败不会改变图片处理结果，但该次测量无效。
- 缓存、持有者、等待 GUI 交付等计数属于局部逻辑库存。隐式共享 QImage 在可识别的局部集合内去重；QPixmap 使用像素成本估计。不能把这些库存相加当成进程私有内存，也不能精确归因未知 Qt/驱动分配。

## I/O 的解释

文件大小/显式处理字节、进程逻辑 I/O、物理磁盘 I/O 是不同指标。报告单列诊断自身原始文件字节，以及采样结束后导出的时间线/CSV 字节。进程逻辑 I/O 包含诊断写入，不直接当作图像读写量。

AI PNG 协议保留文件交换、原子输出提交和全部位深。私有 `PerfImageIo.h` 统计设备 `readData`/`writeData` 的字节、调用数和累计耗时，另记显式 finalize；不构造完整 PNG 内存副本。Qt 内部非虚函数的最终 flush 无法通过子类截获，仍包含在 PNG 总 span 中。因此不能将“总 span 减设备耗时”称为纯编解码 CPU，也不能把设备调用等同物理磁盘延迟。

物理磁盘、缺页与分配热点另用 [WPR/WPA 资源分析](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/recording-for-resource-based-analysis)。本基线不驱逐 OS 文件缓存，不使用“磁盘冷读”标签。

## 使用

手动诊断（PowerShell；输出目录必须绝对路径）：

```powershell
$env:JANUS_PERF_DIR = 'D:\Code\JanusPic\build\manual-perf'
$env:JANUS_PERF_DISABLE = '0'
& .\build\vs-x64\bin\Release\JanusPic.exe
Remove-Item Env:JANUS_PERF_DIR
```

可选 `JANUS_PERF_MODE=test` 或 `JANUS_PERF_SAMPLE_MS=10..1000`；平时不设置这些变量。`JANUS_PERF_DISABLE=1` 覆盖环境启动开关。每次会话生成独立 UUID 子目录，不覆盖已有结果。

手动诊断需要压缩时间线时，在启动程序前另外设置 `$env:JANUS_PERF_COMPRESS_TIMELINE = '1'`，结束后用 `Remove-Item Env:JANUS_PERF_COMPRESS_TIMELINE` 清除。不设置该变量时保持普通 JSON 时间线；它本身不会开启诊断，仍需设置 `JANUS_PERF_DIR`。

构建与准备（先结束所有构建，再运行测试/夹具进程，避免 Windows DLL 被占用）：

```powershell
cmake --preset vs-x64 -DJANUS_MSVC_COMPILE_JOBS=2
cmake --build build/vs-x64 --config Release --parallel 2
$env:PATH = 'C:\Qt\6.10.1\msvc2022_64\bin;' + $env:PATH
$env:QT_PLUGIN_PATH = 'C:\Qt\6.10.1\msvc2022_64\plugins'
$env:QT_FORCE_STDERR_LOGGING = '1'
python -B scripts/run-perf.py --exe build/vs-x64/bin/Release/tPerfBenchmark.exe --ui-exe build/vs-x64/bin/Release/tGuiPerfBenchmark.exe --tiff-exe build/vs-x64/bin/Release/tTiffPerfBenchmark.exe --fixtures build/perf-fixtures-new --photo-input <本地JPEG照片> --prepare-only --output build/perf-prepare-new
```

夹具预生成并记录哈希：照片、高熵/渐变 8/16-bit、导航目录、千/万图目录、4096²显示图以及独立编码的 RGBA16 TIFF 瓦片。浮点内存金字塔从已校验 16-bit 输入转换，转换在算法计时区间外，但在阶段追踪内。TIFF 默认 512 瓦片有/无原生概览；`--tiff-full-matrix` 扩展 256/512/1024。不能用高度压缩的超大逻辑尺寸 TIFF 替代真实 I/O 夹具。

```powershell
python -B scripts/run-perf.py --exe build/vs-x64/bin/Release/tPerfBenchmark.exe --ui-exe build/vs-x64/bin/Release/tGuiPerfBenchmark.exe --tiff-exe build/vs-x64/bin/Release/tTiffPerfBenchmark.exe --fixtures build/perf-fixtures-new --samples 50 --output build/perf-baseline-new
```

运行器为每个场景创建独立进程，禁止覆盖输出，校验夹具并记录代码状态、构建、相邻运行库哈希和机器信息。常规场景默认 50 次样本，P50/P95 统一采用 nearest rank；GUI `startup` 单独展开为 50 个新进程。单场景可重复 `--scene` glob；GUI 可用 `--skip-core --ui-scene navigation`。`--trace off` 使用新输出目录做开销对照。两组必须串行、同一二进制/素材/线程配置；不得与构建、模型安装或其他基准并发。

当前测试运行器默认使用 `--timeline-compression gzip`，为启用追踪的子进程设置压缩选项；手动启动应用的默认行为不变。运行不支持该选项的旧构建，或需要普通 JSON 对照时，显式传入 `--timeline-compression plain`。运行器按实际生成的文件验证编码、物理字节数与完成凭证；gzip 截断、校验失败或同一进程同时存在两种时间线均判为无效。比较前后数据时须记录并保持采集配置一致；旧版普通文件继续按原口径读取。

GUI 开／关对照保留相同的目标绘制与库存观测，测量采集、队列和写盘的增量；它不是诊断观测全部移除后的产品开销。核心场景先保存运行期统计，再关闭文档、排空任务、清空缓存并记录逻辑库存归零和进程内存；这不意味着 Qt 分配器、线程栈或 CoreContext 对象已销毁。

300 次解码释放场景先分配并触页固定的 300 个原生样本槽（当前 31,200 字节），取得最后一次内存值与增长斜率之后才生成 JSON 和耗时数组。这样排除逐轮保存 JSON 对斜率的污染；指标仍是包含分配器及诊断保留的进程 PrivateUsage 增长信号，不能单凭它证明或否定解码器泄漏。

AI 单列；只使用事先下载并审计的模型，无基准内下载：

```powershell
python -B scripts/run-perf.py --exe build/vs-x64/bin/Release/tPerfBenchmark.exe --fixtures build/perf-fixtures-new --skip-core --ai-exe build/vs-x64/bin/Release/tAiPerfBenchmark.exe --ai-assets 3rdparty/ai-assets --ai-model-root build/perf-models --ai-image <本地照片> --ai-scene portrait --ai-scene general --ai-scene upscale2 --ai-scene upscale4 --ai-scene inpaint --output build/perf-ai-new
```

每个 AI 操作默认 3 个新进程，保留全部样本；少于 50 个样本时 P95 为 null。AI 成功必须同时有完整宿主和 worker 追踪，且 worker parent ID 能对应宿主操作。耗时截至客户端返回/worker 退出；输出哈希与图像释放另外记录，不计入推理耗时。

## 结果与验收

- 原始数据：每场景 result、样本、进程日志、`raw.ndjson`、`summary.csv`。
- 汇总：`run-metadata.json`、`samples.csv`、`summary.json/csv`；同指标分别计算分布，不能混合首帧、关闭和滚动指标。
- 资源：`resources.json`、逐进程/进程组 CSV。采样峰值可能漏掉短于采样周期的瞬时峰，必须连同采样间隔阅读。
- 时间线：每进程为 `trace.json` 或 `trace.json.gz`；跨进程合并产物为 `merged-trace.json`，输入含 gzip 时输出 `merged-trace.json.gz`，兼容 [Perfetto 的 Chrome JSON 格式](https://perfetto.dev/docs/getting-started/other-formats)。合并保留共同 QPC 时间轴，优先 worker 自采样并去掉宿主对该 worker 的重复采样。合并时间线属于运行器在采样结束后生成的独立分析产物，不计入任何被测进程的 64MiB 诊断文件预算；每进程预算仍包括其原始记录、时间线、CSV 与完成凭证。
- GUI 使用原生可见 Windows 窗口。分别计图像可用、首次目标绘制、清晰瓦片完成与事件循环停顿；绘制完成不代表屏幕已呈现。`harness_window_startup` 仅从 MainWindow 构造到窗口 exposed，不是完整进程启动。`--allow-offscreen` 只用于正确性，不能作为显示性能基线。
- `startup` 是 Qt＋查看窗口基准：从 `main` 入口计到 Qt 初始化、窗口 exposed、固定目标图可用与目标绘制完成。不包含进入 `main` 前的 PE/DLL/CRT 加载，也不包含正式应用的全部插件扫描等启动流程；OS 文件缓存不受控，不能称为磁盘冷启动。
- 导航新增 `target_first_paint`：同一 steady clock 上从 `openImage` 调用前到目标 `paintEvent` 结束。`paint_observation_lag` 单列绘制结束到轮询发现的延迟。旧 `navigation_first_paint` 仍保留原轮询端点；新旧分布不能混合。其他 GUI 场景仍按各自原观测边界解释。
- 正常 CTest 验证追踪边界、PNG 字节/像素一致性及现有质量/取消回归；计时比较不作为共享 CI 的毫秒硬阈值。脚本测试验证输入、失败、完整性、跨进程关联与统计。
- 实际 8GB 硬件、额外内存压力环境、ETW 专项与组件 A/B 各自独立记录；未测量不得标为通过。后续优化须与本轮素材和场景对照，保留原始数据，不将没有实测收益的实验接入默认路径。
