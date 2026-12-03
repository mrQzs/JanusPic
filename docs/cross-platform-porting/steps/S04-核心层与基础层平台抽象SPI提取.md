# S04：核心层与基础层平台抽象 SPI 提取

> **步骤编号**：`S04`  
> **所属里程碑**：M2 — 核心层零平台代码重构与 SPI 抽象  
> **前置依赖**：`S01`、`S03`  
> **后续依赖**：`S05`、`S06`、`S07`  
> **预计影响范围**：`base/CMakeLists.txt`、`base/include/janus/base/*`、`base/src/*`、`core/CMakeLists.txt`、`core/include/janus/core/*`、`core/src/*`、新增 `base/src/platform/{win,macos,linux,harmony}/` 与 `core/src/platform/{win,macos,linux,harmony}/`、`cmake/dependency-boundaries.json`、`scripts/check-dependencies.py`

---

## 1. 目标

实现 **`base/` 与 `core/` 领域业务逻辑层零平台特有代码**：将目前混杂或以 `#ifdef Q_OS_WIN` 方式嵌入在 `base/src/*.cpp` 与 `core/src/*.cpp` 中的全部操作系统 API 调用（Win32、COM、WinRT、WIC、WCS/ICM、Shell 缩略图、Breakpad、RegisterHotKey、PSAPI 采样、硬编码 Windows 路径大小写不敏感语义）彻底抽离为**纯虚平台抽象接口（SPI）**与**独立平台后端实现目录**，为 M3（渲染与 AI）和 M4（macOS / Ubuntu / 鸿蒙三端壳层）提供稳定、无平台污染的内核基座，同时确保原有公开 C++ API 与 Windows 功能行为 100% 等价。

---

## 2. 改动范围

基于全仓实证清单，本步骤涵盖 `base/` 与 `core/` 下全部平台相关点：

### 2.1 `base/` 模块平台依赖清单

| 现有文件与位置 | 平台耦合内容 | SPI / 抽象重构去向 |
|---|---|---|
| `base/include/janus/base/Win32ComScope.h` & `base/src/Win32ComScope.cpp` | `<objbase.h>`, `<qt_windows.h>`, `CoInitializeEx`, `FormatMessageW` | 移入 `base/src/platform/win/`（若 `ui/`/`plugins/ocr` 在 M2 过渡期仍需调用，保留 `WIN32` 条件导出直到 `S05`/`S08` 清理完毕） |
| `base/include/janus/base/WinRtApartmentScope.h` | `<roapi.h>`, `RoInitialize` | 标记为 Windows 专属内部工具，在 `S08` 完成 `plugins/ocr` 解耦后彻底退出公共基座头 |
| `base/src/AutostartManager.cpp:13-16, 51, 69-74` | `QSettings(HKCU\...\Run, NativeFormat)` 与无条件 `.toLower()` | 抽象 `IAutostartService` SPI（`win/` 用现有注册表实现；`macos/` 用 `LaunchAgents` plist；`linux/` 用 `~/.config/autostart/*.desktop`；`harmony/` 用 Ability 自启或返回不支持） |
| `base/src/GlobalHotkeyManager.cpp:5-107` | `<windows.h>`, `HWND_MESSAGE`, `RegisterHotKey`, `WM_HOTKEY` | 抽象 `IGlobalHotkeyService` SPI（`win/` 保留现有 `WndProc` 实现；`macos/`、`linux/`、`harmony/` 在 M4 各自实现或默认返回 `false` 降级） |
| `base/src/CrashHandler.cpp:14-16, 32-55, 89-138` | Breakpad `<client/windows/handler/exception_handler.h>`, `toStdWString()` | 抽象 `ICrashReporter` SPI（`win/` 保留 Breakpad；`macos/` 与 `linux/` 预留 Crashpad/Signal 转储接口；`harmony/` 对接 FaultLogger） |
| `base/src/PerfProcessSampler.cpp:5-80` | `<windows.h>`, `<psapi.h>`, `QueryPerformanceCounter`, `GetProcessMemoryInfo`, `GetProcessTimes`, `GetProcessIoCounters` | 抽象 `IProcessPerfSampler` SPI（`win/` 保留 `psapi`；`linux/` 与 `harmony/` 读取 `/proc/self/statm` & `/proc/self/io`；`macos/` 调用 `mach_task_info` / `proc_pidinfo`） |
| `base/src/TempSessionCleanup.cpp:15-17, 51-57` | `<qt_windows.h>`, `SetFileAttributesW(FILE_ATTRIBUTE_READONLY)` | 抽象 `clearFileReadOnlyAttribute(const QString& path)` 到 `platform/<os>/FileOps_<os>.cpp` |
| `base/src/SingleInstanceGuard.cpp:36-38` | 固定将 `QLocalServer` 锁与 socket 放进 `QDir::temp()` | 通过 `platformIpcRuntimeDir()` 抽象（Linux 优先 `XDG_RUNTIME_DIR` 防 `/tmp` 抢注；macOS 兼容 `$TMPDIR`/App Group；Windows 保持 `QDir::temp()`） |
| **新增** `base/include/janus/base/PathSemantics.h` & `IPathCasePolicy` | 散落在 `base` 与 `core` 的大小写敏感/不敏感硬编码 | 统一提供 `samePath(a, b)`、`normalizePathKey(path)`、`isCaseSensitiveAt(path)` |

### 2.2 `core/` 模块平台依赖清单

| 现有文件与位置 | 平台耦合内容 | SPI / 抽象重构去向 |
|---|---|---|
| `core/src/WicRuntime.{h,cpp}` & `WicImageSource.{h,cpp}` & `CoreContext.cpp:24,113` | `<wincodec.h>`, `<wrl/client.h>`, `CLSID_WICImagingFactory` | 迁入 `platform/win/`，通过 `IPlatformImageDecoder` SPI 注册（Windows 注册 `WicImageSource`；macOS 在 `S09` 可选接入 `ImageIO`；Linux/OHOS 空注册表或通用软解兜底） |
| `core/src/DisplayColor.cpp:197-245, 299-346` | `<windows.h>`, `<icm.h>`, `QWindowsScreen`, `WcsGetDefaultColorProfile`, `GetICMProfileW` | 抽出 `IMonitorColorProfileProvider` SPI（具体各端实现落地归 `S06`，`S04` 完成 SPI 定义与 `win/` 后端迁出；注意 `QScreen*` 入参解耦在 `S05` 彻底清理） |
| `core/src/SystemThumbnailer.cpp:13-118` | `<shobjidl_core.h>`, `IShellItemImageFactory`, `HBITMAP`, `GetDIBits` | 抽出 `ISystemThumbnailProvider` SPI，Win32 COM 实现迁入 `platform/win/` |
| `core/src/VideoThumbnailer.cpp:5-266` | `<propsys.h>`, `<propkey.h>`, `SHGetPropertyStoreFromParsingName`, `IPropertyStore` | 抽出 `IVideoThumbnailProvider` SPI（保留 `resolutionLabel`/`formatDuration`/`isPermanentFailure`/`mergeStaRetry` 纯逻辑在 `VideoThumbnailer.cpp`，Win32 Shell/COM 迁入 `platform/win/`） |
| `core/src/DirectoryNavigator.cpp:24-26` | `samePath()` 无条件 `Qt::CaseInsensitive` | 改用 `janus::base::PathSemantics::samePath()` |
| `core/src/RecentFiles.cpp:57, 83` | `add()`/`remove()` 无条件 `Qt::CaseInsensitive` | 改用 `janus::base::PathSemantics::samePath()` |
| `core/src/EditRecord.cpp:25` | `indexKey()` 无条件 `.toCaseFolded()` | 改用 `janus::base::PathSemantics::normalizePathKey()` |
| `core/src/ImageAttributes.cpp:113` & `core/src/LibraryIndexStore.cpp:28,118,436,774,1510,1541` | 分散的 `#ifdef Q_OS_WIN` 大小写折叠与 SQLite `COLLATE NOCASE` | 统一收敛至 `PathSemantics`，消除 `core/src` 中 `#ifdef Q_OS_WIN` 分支 |

---

## 3. 实施细节

### 3.1 目录隔离与边界规范（衔接 `02-UI与核心功能拆分设计.md`）

1. **SPI 层与平台实现物理隔离**：
   - 遵循 `02-UI与核心功能拆分设计.md` §3–§4 定义的架构收敛方向：将纯 C++20/POD/UTF-8 抽象接口声明沉淀到独立轻契约层 `platform-spi/include/janus/spi/`（`SpiTypes.h`、`CorePlatformSpi.h`、`InfraPlatformSpi.h`，命名空间 `janus::spi`，`dependency-boundaries.json` 中 `allows: []`），而平台原生实现（`win/`、`macos/`、`linux/`、`harmony/`）放置在 `platform/<os>/` 或 `base/src/platform/<os>/`、`core/src/platform/<os>/` 中，在 `CMakeLists.txt` 仅按目标 OS 条件编入对应后端，并将系统库（Windows `ole32`、`psapi`、`windowscodecs`、`shell32`、`gdi32`、`propsys`、`mscms`）严格绑定在 `if(WIN32)` 块内。
   - 若在增量演进期先置于 `base/src/platform/` 与 `core/src/platform/`，亦须保证公共头文件（`base/include/`、`core/include/`）与领域业务逻辑源码（`core/src/*.cpp`、`base/src/*.cpp`）与 `platform-spi` 完全同构，并在合并进入 M2 门禁前同步完成 `cmake/dependency-boundaries.json` 登记。
2. **硬性源码洁癖检查**：
   - `base/include/`、`base/src/*.cpp`（不含 `platform/`）以及 `core/include/`、`core/src/*.cpp`（不含 `platform/`）中**严禁再出现任何 `#ifdef Q_OS_WIN`、`#ifdef _WIN32`、`<windows.h>` 或 Win32/Cocoa/OHOS 原生头文件**。
   - 保持 `cmake/dependency-boundaries.json` 无环且 `exceptions: []` 零例外。

### 3.2 核心 SPI 接口契约设计

与 `02-UI与核心功能拆分设计.md` §4.2–§4.3 保持命名与契约一致，门面类维持现有公共 ABI 不变：

1. **`base` 基础设施 SPI（`janus::spi` / `InfraPlatformSpi.h`）**：
   - **`IAutostartService`**（替代 `AutostartManager.cpp` 内 `HKCU\...\Run`）：提供 `status` / `setEnabled` / `clearStaleEntry` / `registeredCommand` 三态操作。
     - **关键设计点**：`AutostartManager` 原有的 `SettingsFactory` 注入测试缝完全保留——当外部传入自定义 `factory`（单元测试模式）时直接走内存/临时 `QSettings`，仅当 `factory == nullptr`（生产默认后端）时才委托 `IAutostartService`。
   - **`IGlobalHotkeyService`**（替代 `GlobalHotkeyManager.cpp` 内 `HWND_MESSAGE`+`RegisterHotKey`）：提供 `registerHotkey` / `unregisterHotkey` / `setCallback` / `isSupportedOnCurrentSession()`。
   - **`ICrashReporter`**（替代 `CrashHandler.cpp` 内 Breakpad 硬绑定）：提供 `initialize` / `writeDiagnosticDump` / `backendName()`。
   - **`IProcessPerfSampler`**（替代 `PerfProcessSampler.cpp` 内 `psapi`）：提供 `sampleCurrentProcess()` 返回 `ProcessPerfSample`（WorkingSet/PrivateBytes/CPU User&Kernel Ns/IO 读写字节）。
   - **辅助基础能力**：`clearFileReadOnlyAttribute(path)`（`TempSessionCleanup.cpp`）与 `platformIpcRuntimeDir()`（`SingleInstanceGuard.cpp`，Linux 优先 `XDG_RUNTIME_DIR`）。

2. **`core` 领域内核 SPI（`janus::spi` / `CorePlatformSpi.h`）**：
   - **`IPlatformImageDecoder`**（替代 `WicImageSource` + `WicRuntime`）：提供 `backendName`、`supportedExtensions`、`canHandle`、`probeSize`、`decode`；`CoreContext::registerBuiltinImageSources()` 通过适配器注册该 SPI（Windows 注册 `WicImageSource`；macOS 在 `S09` 可选接入 `ImageIO`；Linux/OHOS 为空或走编解码库兜底），彻底消除 `CoreContext.cpp` 对 `WicImageSource.h` 的直接 `#include`。
   - **`IMonitorColorProfileProvider`**：按屏幕 ID/原生显示标识获取原始 ICC 字节流与文件路径（`MonitorIccResult`），具体跨端色彩探测实现落地归 `S06`，`S04` 先完成 SPI 契约抽离与 `win/` 后端迁出。
   - **`ISystemThumbnailProvider` & `IVideoThumbnailProvider`**：`SystemThumbnailer` 与 `VideoThumbnailer` 对外静态签名、错误码分类（`isPermanentFailure`）、`resolutionLabel` / `formatDuration` / `mergeStaRetry` 等纯函数原封不动留在 `core/src/`，仅将 `IShellItemImageFactory` / `IPropertyStore` 移入 `platform/win/`。
   - **`IPathCasePolicy`（配合 `janus::base::PathSemantics`）**：统一路径大小写敏感判断与规范化比较键。

### 3.3 `PathSemantics` 路径大小写敏感策略设计

解决此前 `DirectoryNavigator`、`RecentFiles`、`EditRecord`、`LibraryIndexStore` 语义分裂问题：

1. **判定策略**：
   - **Windows**：默认路径大小写不敏感（`Qt::CaseInsensitive`）。
   - **Linux / 鸿蒙桌面**：默认路径大小写敏感（`Qt::CaseSensitive`）。
   - **macOS（APFS 混合卷支持）**：对指定路径所在的挂载卷调用 `pathconf(dirUtf8, _PC_CASE_SENSITIVE)`（或 `NSURLVolumeSupportsCaseSensitiveNamesKey`）并按挂载点做轻量缓存（仅数十字节，无热路径 I/O 损耗）：若卷开启大小写敏感则返回 `Qt::CaseSensitive`，默认 APFS 返回 `Qt::CaseInsensitive`。
2. **统一替换**：
   - `DirectoryNavigator::samePath`、`RecentFiles::add/remove`、`EditRecord::indexKey`、`AutostartManager::commandsEquivalent`、`LibraryIndexStore` 路径比较与 SQLite 索引键生成全部调用 `PathSemantics::samePath` / `PathSemantics::canonicalCompareKey`。
   - **Windows 行为**：`PathSemantics` 在 Windows 返回与旧逻辑 100% 等价的小写折叠结果，现有 Windows 测试零变化。

### 3.4 `IProcessSampler` Linux / macOS 实现要点

- **Linux / 鸿蒙**：`monotonicNs()` 使用 `std::chrono::steady_clock`（高精度单调钟）；`sampleSelf()` 解析 `/proc/self/statm`（RSS/VSZ 页数 × `sysconf(_SC_PAGESIZE)`）、`/proc/self/stat` 或 `getrusage(RUSAGE_SELF)`（用户态/内核态 CPU 时间）及 `/proc/self/io`（读写字节），使性能基线探针 `PerfTrace` 在非 Windows 同样具备真实采样能力。
- **macOS**：`sampleSelf()` 使用 `proc_pidinfo(getpid(), PROC_PIDTASKINFO, ...)` 与 `proc_pid_rusage` 获取真实物理内存占用（`pti_resident_size`）、CPU 时间与磁盘 I/O。

---

## 4. 验证方式

1. **“核心层零平台代码”静态守卫检查**：
   在本地与 CI 运行静态检查脚本（或扩展 `scripts/check-dependencies.py` 增加 `--strict-core-portability` 模式）：
   - 扫描 `base/include/`、`base/src/*.cpp`、`core/include/`、`core/src/*.cpp`（显式排除 `*/src/platform/*`）：
   - 断言 `#ifdef Q_OS_WIN`、`#ifdef _WIN32`、`windows.h`、`wincodec.h`、`shobjidl`、`icm.h`、`dxgi.h`、`psapi.h`、`Breakpad` 命中数均为 **0**。
2. **Windows 全量无退化回归**：
   ```powershell
   python -B scripts/check-dependencies.py
   ./scripts/ci-windows.ps1 -Configuration Debug -Stage All
   ./scripts/ci-windows.ps1 -Configuration Release -Stage All
   ```
   预期：`AutostartManager`、`GlobalHotkeyManager`、`CrashHandler`、`WicRuntime`、`WicImageSource`、`WicRegistryE2E`、`SystemThumbnailer`、`VideoThumbnailer`、`DisplayColor`、`DirectoryNavigator`、`RecentFiles`、`EditRecord`、`LibraryIndexStore`、`PerfTrace` 全部通过。
3. **Linux / macOS 跨平台单测验证**：
   - 运行 `tBaseSuite` 与 `tCoreSuite` 全量跨平台用例：
     - 验证 `PerfProcessSampler` 在 Linux `/proc` 或 macOS `proc_pidinfo` 下返回非零真实进程内存数据；
     - 新增 `PathSemantics` 跨平台测试（验证在大小写敏感目录下 `foo.png` 与 `Foo.png` 在 `DirectoryNavigator`、`RecentFiles` 与 `EditRecord` 中被视为两个独立条目，不互相覆盖）。

---

## 5. 回滚方案

本步骤按四个正交子批次逐步合入，每批次均可独立回退：

1. **批次 1（`PathSemantics` 收敛）**：保留原 `Qt::CaseInsensitive` 行为开关作为回退基线，若卷探测有异常可暂切回 compile-time `Q_OS_WIN` 判定。
2. **批次 2（`base` SPI 抽离）**：因 `AutostartManager`、`GlobalHotkeyManager`、`CrashHandler`、`PerfTrace` 公共头文件与函数签名保持不变，若任一 `platform/win/` 后端有问题，可单独回退该 SPI 文件而不影响 `core/`。
3. **批次 3（`WicImageSource` 迁出）**：`core/src/platform/win/` 下保留完整 `WicRuntime` 与 `WicImageSource` 代码，通过 `git revert` 单提交即可恢复原静态位置。
4. **批次 4（缩略图与 ICC SPI 抽离）**：保留 `SystemThumbnailer`、`VideoThumbnailer`、`DisplayColor` 对外接口不动，出问题时仅替换对应 `platform/win/` 实现文件。
