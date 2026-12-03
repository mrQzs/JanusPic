# S07：AI 推理运行时与跨平台 Worker 进程重构

## 元信息
- **步骤编号**：`S07`
- **所属里程碑**：`Milestone M3：图形渲染、AI 推理与插件生态跨平台化`
- **前置依赖**：`S01`、`S04`
- **后续依赖**：`S08`、`S11`
- **预计影响范围**：
  - AI 核心库：`libs/ai/CMakeLists.txt`、`libs/ai/model-assets.json`、`libs/ai/include/janus/ai/{ModelStore.h,SuperResolution.h,Inpainting.h,OcrModel.h}`、`libs/ai/src/{ModelStore.cpp,InferenceClient.cpp,SuperResolutionClient.cpp,InpaintingClient.cpp,OcrModelClient.cpp,WorkerClient.h,WorkerClient.cpp,WorkerProcess.h,WorkerProcess.cpp,WorkerProtocol.h,WorkerProtocol.cpp}`
  - 推理子进程：`libs/ai/worker/CMakeLists.txt`、`libs/ai/worker/{MattingWorkerMain.cpp,WorkerStartupProbe.h,WorkerQtGuiStartup.h,OcrPostprocess.h}`
  - 下游消费插件：`plugins/ai-inpaint`、`plugins/ai-models`、`plugins/ai-upscale`、`plugins/matting`、`plugins/ocr`（配合 `S08`）
  - 测试：`tests/CMakeLists.txt`（`tAiSuite`、`tAiPerfBenchmark`、`tAiModelsDialog`）

---

## 1. 目标

1. **消除 `libs/ai` 及 `JanusAiWorker` 的 Win32 编译与运行时阻断**：清除 `MattingWorkerMain.cpp` 中无条件 `#include <windows.h>` 与 `LoadLibraryExW` 调用，消除 `WorkerProcess.cpp` / `ModelStore.cpp` / `OcrModelClient.cpp` / `WorkerClient.cpp` 对 `JanusAiWorker.exe`、`onnxruntime.dll`、`DirectML.dll` 的硬编码。
2. **建立多平台 ONNX Runtime 资产清单与硬件加速后端策略**：升级 `libs/ai/model-assets.json`，为 Windows（DirectML）、macOS（CoreML EP / CPU）、Ubuntu Linux（CUDA/ROCm/OpenVINO/CPU）与鸿蒙桌面端（NNRt EP / ARM64 NEON CPU）提供分平台运行库描述、SHA-256 校验与 GPU→CPU 无损自动降级。
3. **重构跨平台隔离进程守护与资源限额机制**：用各平台原生机制（Linux/OHOS `prctl(PR_SET_PDEATHSIG)` + `setrlimit`/`/proc`，macOS 保活管道/`kqueue` + `setrlimit`/`proc_pidinfo` + Helper Bundle 签名）替代 Win32 `CreateJobObjectW` 与 `CREATE_NO_WINDOW`，防止 6 GiB 级模型（如 `BiRefNet Lite`）失控 OOM 或主进程崩溃残留孤儿 Worker。
4. **兼顾受限沙箱环境（macOS Hardened Runtime / 鸿蒙 W^X 签名限制）**：确保 `libonnxruntime` 与 `JanusAiWorker` 在代码签名校验、库验证及不可执行数据目录策略下依然可合法加载或随包安全分发。

---

## 2. 改动范围

| 模块 / 文件路径 | 关键符号 / 目标 | 改造类型 | 说明 |
|---|---|---|---|
| `libs/ai/CMakeLists.txt` | `janus-ai`、Win32 `dxgi` 链接条件 | 修改 | 保持 `dxgi` 仅 `if(WIN32)`；在 macOS/Linux 按需链接图形设备探测库（如 IOKit / Metal 枚举或 libdrm/Vulkan） |
| `libs/ai/worker/CMakeLists.txt` | `JanusAiWorker`、`JANUS_AI_WORKER_DELAY_QTGUI` | 修改 | 保持 MSVC `/DELAYLOAD:Qt6Gui.dll` 隔离；配置 macOS/Linux `RPATH`（`@executable_path/../Frameworks` / `$ORIGIN`）及 macOS `Helpers` 安装路径 |
| `libs/ai/model-assets.json` | `runtime`、`gpuRuntime`、`models` | 升级（v2） | 按平台三元组（`windows-x64`、`darwin-arm64`、`darwin-x64`、`linux-x64`、`linux-arm64`、`harmony-arm64`）分发运行库清单，保留 v1 模型条目 |
| `libs/ai/src/ModelStore.cpp` | `runtimePath()`、`status()`、`gpuAdapters()`、`executionPlan()` | 重构 | 动态解析平台 Worker 可执行文件与 `libonnxruntime` 名称；将 `CreateDXGIFactory1` 替换为跨平台加速设备枚举接口 |
| `libs/ai/src/WorkerClient.cpp` & `OcrModelClient.cpp` | `workerRequest()`、`ocrModelStatus()` | 修改 | 移除 `JanusAiWorker.exe` / `onnxruntime.dll` / `DirectML.dll` 字面量；请求 JSON 中 `provider` 枚举支持 `cpu` / `dml` / `coreml` / `cuda` / `openvino` / `nnrt` |
| `libs/ai/src/WorkerProcess.cpp` | `WorkerJob`、`runWorker()`、`runWorkerOnce()` | 重构 | 为 Linux/macOS/OHOS 实现跨平台资源限制、父进程退出联动终止及 `/proc` / `proc_pidinfo` 性能计数器采集 |
| `libs/ai/worker/MattingWorkerMain.cpp` & `WorkerStartupProbe.h` | `loadVerifiedProviderLibrary()`、`GetExecutionProviderApi`、`startupDisableIsOne()` | 修改 | 清理无条件 `<windows.h>` 与 `LoadLibraryExW`；支持按请求加载多平台 EP（CoreML / CUDA / OpenVINO / NNRt）；修复 `wchar_t` 跨平台签名 |
| `tests/CMakeLists.txt` | `tAiSuite`、`tAiPerfBenchmark` | 修改 | 对接 `JANUS_AI_MODEL_ROOT` 与 `JANUS_AI_RUNTIME_HINT` 跨平台测试夹具（tiny ONNX fixtures），验证三端 Worker 握手与回退 |

---

## 3. 实施细节

### 3.1 消除 Win32 硬编码与构建阻断

1. **修复 `MattingWorkerMain.cpp` 与 `WorkerStartupProbe.h`**：
   - 将 `libs/ai/worker/MattingWorkerMain.cpp:40` 的 `#include <windows.h>` 移入 `#ifdef Q_OS_WIN` 保护块（仅用于 Win32 `LoadLibraryExW` 加载已验证路径的 `DirectML.dll`）。
   - 抽取 `loadProviderLibrary(const QString& path)`：
     - `#ifdef Q_OS_WIN`：保留 `LoadLibraryExW(reinterpret_cast<LPCWSTR>(path.utf16()), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)`（先按完整路径预装入已校验 SHA-256 的 `DirectML.dll`，避免被 `System32` 旧版劫持）。
     - `#else`：使用 `QLibrary`（或 `dlopen(path.toUtf8().constData(), RTLD_NOW | RTLD_LOCAL)`）加载共享 provider 库（如 `libonnxruntime_providers_cuda.so`）。
   - 修复 `libs/ai/worker/WorkerStartupProbe.h:20-45`：将 `startupDisableIsOne(const wchar_t* value)` 放入 `#ifdef Q_OS_WIN`（非 Windows 使用 `qEnvironmentVariableIsSet` / `qstrcmp` 读取 `char*` 环境变量），避免在 POSIX 下保留无意义的 `wchar_t` 接口。
   - 检查 `ORTCHAR_T` 用法：`onnxruntime_c_api.h:84-94` 中 `ORTCHAR_T` 在 POSIX 下为 `char`。当前模型加载统一经由 `readVerifiedModel()` 读入内存再调用 `CreateSessionFromArray`，天然规避路径编码差异，后续禁止绕过内存加载直接向 ORT 传裸路径。

2. **统一可执行文件与动态库路径解析 (`ModelStore` / `WorkerProcess` / `OcrModelClient`)**：
   - 在 `libs/ai/src/WorkerProcess.h` / `ModelStore.cpp` 内部提供统一解析器：
     - `workerExecutablePath()`：优先读取 `JANUS_AI_WORKER_PATH`（便于调试及 Flatpak/系统打包覆盖）；默认路径按平台定位：
       - Windows：`<appDir>/JanusAiWorker.exe`
       - macOS：优先 `<appDir>/../Helpers/JanusAiWorker`（`.app/Contents/Helpers/JanusAiWorker`），兼容平铺开发构建 `<appDir>/JanusAiWorker`
       - Linux / 鸿蒙阶段 A：`<appDir>/JanusAiWorker`
     - `sharedLibraryFileName(base)`：`#ifdef Q_OS_WIN` 返回 `<base>.dll`，`#elif defined(Q_OS_MACOS)` 返回 `lib<base>.dylib`，`#else` 返回 `lib<base>.so`。
     - 更新 `ModelStore.cpp:262,282`、`OcrModelClient.cpp:308`、`WorkerClient.cpp:79,89-95`，彻底清除 `.exe` 与 `.dll` 字面量，并修正 `OcrModelClient.cpp:309` 中带 `.exe` 的报错文案 ID（注意遵循 `translations/januspic_en_US.ts` 检查规则，避免硬编码平台文件名进 `qtTrId`）。

### 3.2 多平台推理运行库资产清单 (`model-assets.json` v2) 与加速后端策略

1. **升级 `libs/ai/model-assets.json` 结构**：
   保留 `schemaVersion: 1` 的读取兼容层，升级为 `schemaVersion: 2`，将原先顶层单一 `runtime` / `gpuRuntime` 升级为 `runtimes.<platformTriplet>` 与 `gpuRuntimes.<platformTriplet>` 映射（`models` 列表全平台共用，因为 `.onnx` 模型权重平台无关）：

   | 平台三元组 | 默认 CPU 运行库 | GPU / NPU 加速运行库与 EP | 硬件枚举 (`gpuAdapters()`) 实现策略 |
   |---|---|---|---|
   | `windows-x64` | `onnxruntime-win-x64` (`onnxruntime.dll`) | `windows-ml-runtime` (`DirectML.dll`, `provider: "dml"`) | 保留 `CreateDXGIFactory1` 枚举 |
   | `darwin-arm64` / `darwin-x64` | `onnxruntime-osx` (`libonnxruntime.dylib`) | 内置 **CoreML EP** (`OrtSessionOptionsAppendExecutionProvider_CoreML`, `provider: "coreml"`)，无需额外闭源 DLL | Objective-C++ `MTLCopyAllDevices()`（Metal 设备枚举，区分核显/Apple Silicon ANE/GPU） |
   | `linux-x64` / `linux-arm64` | `onnxruntime-linux` (`libonnxruntime.so`) | 可选 CUDA / OpenVINO / ROCm Provider (`provider: "cuda"` / `"openvino"` / `"rocm"`)，默认 CPU | 读取 `/sys/class/drm/card*/device/{vendor,device}` + Vulkan `vkEnumeratePhysicalDevices`（过滤 `llvmpipe`） |
   | `harmony-arm64` / `harmony-x64` | 随 HAP 捆绑签名 `libonnxruntime.so` | **NNRt (Neural Network Runtime) EP** (`provider: "nnrt"`) 或多线程 ARM64 NEON CPU | 查询 OHOS NNRt 设备列表（`OH_NNDevice_GetAllDevicesID`） |

2. **多平台 EP 装载与 GPU→CPU 无损降级 (`MattingWorkerMain.cpp` & `WorkerProcess.cpp`)**：
   - 将 `WorkerProcess.cpp:126` 与 `MattingWorkerMain.cpp:501` 中写死的 `"dml"` 扩展为统一 Provider 调度器：
     - `dml`：沿用现有 `GetExecutionProviderApi("DML", ...)`。
     - `coreml`：通过 `QLibrary` 从 `libonnxruntime.dylib` 解析 `OrtSessionOptionsAppendExecutionProvider_CoreML`（配置 `COREML_FLAG_USE_NONE` 或 `COREML_FLAG_ENABLE_ON_SUBGRAPH` 允许局部算子自动回落 CPU，避免动态 shape 超分/抠图算子报错）。
     - `cuda` / `openvino`：使用 ORT C API `SessionOptionsAppendExecutionProvider_CUDA_V2` / `OpenVINO`（或动态 Provider Shared 库加载）。
     - `nnrt`：调用 OHOS ORT NNRt EP 注册接口。
   - **保留双阶段容错**：`WorkerProcess::runWorker()` 对任意非 `"cpu"` Provider 均记录 `DeviceStatus`；若 GPU/NPU 推理启动失败、显存溢出或驱动超时，自动剥离 `provider`/`deviceId` 字段、清理半截输出文件，并无损切换 `cpuRuntimePath` 重试一次。

3. **沙箱与动态库签名合规策略（针对 macOS 与鸿蒙）**：
   - **macOS Hardened Runtime**：官方在线下载的 `libonnxruntime.dylib` 不含开发者自己的 Team ID 签名，在启用 Hardened Runtime 时默认会被 `dlopen` 拒绝。实施采用双轨合规方案：
     1. **首选方案（随安装包分发签名）**：在发布版 `.dmg` 构建期（`S12`）将经过校验的 `libonnxruntime.dylib` 预置进 `JanusPic.app/Contents/Frameworks/` 并由发布者证书统一 `codesign`，`ModelStore` 启动探测到应用包内已签名且版本匹配的 `libonnxruntime.dylib` 时直接设为 `Ready`，用户无需二次下载 80 MB 运行库且 100% 满足公证与 Library Validation！
     2. **按需下载兜底**：若因包体瘦身需按需下载到 `AppLocalDataLocation/models`，则仅向独立的 `JanusAiWorker` Helper 二进制授予 `com.apple.security.cs.disable-library-validation`（主进程 `JanusPic` 保持完整 Library Validation 不降级）。
   - **鸿蒙桌面端 W^X 限制**：鸿蒙应用沙箱禁止从可写目录 `filesDir` 执行 `dlopen` 或 `execve` 未签名的二进制代码；因此 `libonnxruntime.so` 必须随 `.hap` 的 `libs/arm64-v8a/` 打包并随包签名，`ModelStore` 在鸿蒙端只负责下载和 SHA-256 校验纯数据 `.onnx` 模型权重文件，不下载 `.so`。

### 3.3 跨平台进程隔离、内存硬限与孤儿防泄漏 (`WorkerProcess.cpp`)

当前 `WorkerProcess.cpp:38-78,172-212` 仅在 `#ifdef Q_OS_WIN` 下绑定 `WorkerJob`（`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` + 4 GiB / 8 GiB 内存限额 + `ActiveProcessLimit=1` + Peak Commit/I/O 统计），非 Windows 目前完全无约束运行，极易导致 6 GiB 级 `BiRefNet Lite` 模型触发 Linux OOM Killer 或在主进程崩溃后残留僵尸进程。

1. **Linux / HarmonyOS 隔离实现 (`WorkerGuard_posix.cpp`)**：
   - **父进程死亡联动 (`KILL_ON_JOB_CLOSE` 等价)**：在 `QProcess::setChildProcessModifier`（执行于 `fork()` 后、`execve()` 前）中调用 `prctl(PR_SET_PDEATHSIG, SIGTERM)`，并在设置完成后立即检查 `getppid() != expectedParentPid` 防止 `fork` 与 `prctl` 之间极短窗口内的竞态；同时保留仅在主进程绑定完成后才写入 `GO\n` 的握手门控。
   - **内存上限**：在 `setChildProcessModifier` 中调用 `setrlimit(RLIMIT_DATA, ...)` / `RLIMIT_AS`（注意虚拟地址空间 `RLIMIT_AS` 对多线程 glibc arena 与 ONNX 映射的放大效应，推荐按模型档位设 `RLIMIT_AS` 适当余量或优先配合 Linux `systemd-run` / cgroup v2 `memory.max`（可用时）控制物理 RSS+Swap 上限为 4 GiB / 8 GiB）；同时 Worker 内部保留 `DisableCpuMemArena` 与 `DisableMemPattern`。
   - **性能计数器采集**：Worker 退出前/宿主轮询读取 `/proc/<pid>/status` 中的 `VmHWM`（峰值 RSS）及 `/proc/<pid>/io` 中的 `read_bytes` / `write_bytes`，以及 `wait4` / `getrusage(RUSAGE_CHILDREN)` 的用户态与内核态 CPU 时间，写入与 Windows 完全同名的 `janus::base::perfCounter("ai.job.*")` 指标。

2. **macOS 隔离实现 (`WorkerGuard_mac.mm` / `.cpp`)**：
   - **父进程死亡联动**：macOS 不存在 `PR_SET_PDEATHSIG`。保留当前协议中“Worker 在 `stdin` 上阻塞读取 `GO\n` 后继续运行”的机制，在 Worker 内部启动轻量看门狗线程（或 `dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, ppid, DISPATCH_PROC_EXIT, ...)` 借助 `kqueue` `EVFILT_PROC` / `NOTE_EXIT` 零轮询监听父进程退出，或监听专用保活匿名管道 EOF）：一旦宿主进程崩溃，内核立即在毫秒级唤醒 `NOTE_EXIT` 回调并执行 `_exit(1)` 自杀回收全部模型内存。
   - **内存上限与计数**：在 `setChildProcessModifier` 中设置 `setrlimit(RLIMIT_DATA, ...)`（macOS 64 位下 `RLIMIT_AS` 对 Mach VM 映射约束较严格，结合内置分配预算监控）；退出时通过 `proc_pid_rusage(pid, RUSAGE_INFO_V4, ...)` 获取 `ri_phys_footprint`（真实物理足迹峰值）与 `ri_diskio_bytesread/written`、`ri_user_time`/`ri_system_time`。

3. **鸿蒙桌面端受限子进程兼容模式**：
   - 鸿蒙 Stage 模型对任意二进制 `fork/exec` 有严格管控。`WorkerProcess` 在 `Q_OS_OHOS` 下抽象出两级执行策略：若鸿蒙系统能力（如 PC 版受信任 ChildProcess / Ability 多进程服务）允许拉起独立进程，则沿用独立进程 + 管道 IPC；若运行在禁止 `fork/exec` 的严格沙箱容器下，则通过同一协议序列化接口自动路由至**进程内隔离工作线程模式（`InProcessIsolatedRunner`）**，并在任务结束后强制触发 `Session` 销毁与 `mallopt(M_PURGE, 0)` 归还堆内存。

---

## 4. 验证方式

1. **静态与跨平台编译检查**：
   - 在 Windows、macOS（arm64/x64）与 Ubuntu 24.04 上编译 `janus-ai` 与 `JanusAiWorker`，验证零 `<windows.h>` / `LoadLibraryExW` 编译错误，且 `python -B scripts/check-dependencies.py` 通过（`janus-ui` 仍严禁直接链接 `janus-ai`）。
2. **离线 Tiny ONNX 夹具端到端测试 (`tAiSuite`)**：
   - 复用 `scripts/generate-ai-test-fixtures.py` 生成的极简 ONNX 测试模型与本地模拟 HTTP/文件资产目录，在三端运行 `ctest -R tAiSuite -V`：
     - **握手门控测试**：启动 `JanusAiWorker` 不发送 `GO\n`，确认 Worker 在未放行前不读取任何模型/不加载 `libonnxruntime`，超时后安全退出。
     - **孤儿与内存上限测试**：在 Linux/macOS/Windows 下通过测试钩子强杀（`SIGKILL` / `TerminateProcess`）宿主测试进程，验证 `JanusAiWorker` 在 500 ms 内自动退出无残留；触发超限分配验证返回稳定错误码而非宿主机死机。
     - **GPU 失败回退测试**：注入无效 `provider` 或故障设备 ID，验证 `runWorker()` 自动记账 `DeviceStatus` 并切换 CPU 运行库成功完成推理。
3. **真机硬件加速基准 (`tAiPerfBenchmark`)**：
   - 在 Apple Silicon Mac 上验证 CoreML EP 推理延迟与 `ri_phys_footprint`（对比纯 CPU EP 加速比），在 Ubuntu GPU 环境验证 CUDA/OpenVINO/CPU 闭环，在 Windows 上全量复跑 `nightly.yml` 中的 `-RequireOrtFixtureTests` 验证零退化。

---

## 5. 回滚方案

1. **运行期强制 CPU 回退开关**：
   - 在 `ModelStore` / `ConfigStore` 中保留 `ai/devicePreference = "cpu"` 与环境变量 `JANUS_AI_FORCE_CPU=1`，任何平台加速后端（CoreML / CUDA / OpenVINO / NNRt）发生驱动兼容异常时，无需发版即可一键降级为纯 CPU EP。
2. **Asset 清单版本兼容**：
   - `ModelStore` 解析器保留对 `model-assets.json` v1（`runtime` / `gpuRuntime`）与 v2（`runtimes.<triplet>`）的双格式兼容读取；若新清单解析失败，可安全回退到仅启用已校验的本地 CPU 运行库或提示“当前平台暂未提供在线加速包”。
3. **进程模式降级**：
   - `WorkerProcess` 资源限额绑定失败时（如部分受限容器环境不支持 `prctl` 或 `setrlimit` 调整），通过配置开关 `JANUS_AI_ALLOW_UNCONSTRAINED_WORKER=1`（仅测试/受控容器）或严格分块上限降级，生产默认仍坚持“限额绑定失败则拒绝加载大模型”的安全底线。
