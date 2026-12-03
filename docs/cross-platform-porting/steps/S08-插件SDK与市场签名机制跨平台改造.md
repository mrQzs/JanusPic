# S08：插件 SDK 与市场签名机制跨平台改造

## 元信息
- **步骤编号**：`S08`
- **所属里程碑**：`Milestone M3：图形渲染、AI 推理与插件生态跨平台化`
- **前置依赖**：`S02`、`S05`、`S07`
- **后续依赖**：`S09`、`S10`、`S11`
- **预计影响范围**：
  - 插件 SDK 与市场：`plugin-sdk/CMakeLists.txt`、`plugin-sdk/include/janus/plugin/{IPlugin.h,PluginManager.h,PluginMarketplace.h}`、`plugin-sdk/src/{PluginManager.cpp,PluginMarketplace.cpp,MarketSignature.cpp,MarketIo.cpp}`
  - 构建宏与宿主加载：`cmake/JanusHelpers.cmake`、`app/src/main.cpp`
  - 28 个内置插件：`plugins/CMakeLists.txt`、`plugins/ocr/*`、`plugins/geometry/*`、`plugins/favorites/*`、`plugins/screenshot/*`、`plugins/batch/*`、`plugins/keybindings/*`、`plugins/resize/*` 等
  - 打包与宿主 UI：`scripts/make-plugin-market.ps1`、新增 `scripts/make-plugin-market.py`、`ui/src/{PluginHubWindow.cpp,PluginMarketWidget.cpp}`、`tests/CMakeLists.txt`（`tPluginSdkSuite`、`tPluginManagerFixtures`、`tOcrPluginTests`、`t*PluginTests`）

---

## 1. 目标

1. **实现 `janus-plugin-sdk` 与 28 个内置插件在 macOS、Linux 与鸿蒙的统一构建与加载**：修复 `janus_add_plugin` 在 macOS 生成 `.so` 与 `PluginManager` 期望 `.dylib` 的后缀冲突，建立多平台插件搜索路径与 RPATH 机制，并保持 `"janus-plugin-2.3"` ABI 纯 C 导出契约不变。
2. **完成插件市场多平台识别与跨平台密码学签名验证 (`MarketSignature`)**：替换 `PluginMarketplace.cpp` 中硬编码的 `"windows-x64"`，引入基于 OpenSSL `libcrypto`（CMS + 证书公钥 Pinning / Ed25519）的跨平台离线签名验证体系，在非 Windows 端实现与 WinVerifyTrust/CryptoAPI 等价的完整防篡改与吊销校验。
3. **打通关键平台受阻插件的跨端能力**：解除 `plugins/ocr` 的 `if(NOT WIN32) return()` 禁用，落地 macOS Vision / Linux ONNX PP-OCRv4 / 鸿蒙 OCR 后端；将 `plugins/geometry` 硬编码的 `jpegtran.exe` 替换为跨平台进程内 `libjpeg-turbo` (`tjTransform`) 或无后缀捆绑二进制；清理 `plugins/favorites` 的 Win32 DLL 拷贝脚本。
4. **明确“纯算法引擎 vs UI 弹窗”及 GPLv3 合规隔离边界**：为 `S11` 鸿蒙 ArkTS 重构插件参数面板与商店分发合规提前铺平依赖隔离。

---

## 2. 改动范围

| 模块 / 文件路径 | 关键符号 / 目标 | 改造类型 | 说明 |
|---|---|---|---|
| `cmake/JanusHelpers.cmake` | `janus_add_plugin()`、`janus_add_module()` | 修改 | 为 `APPLE` 插件强制设置 `SUFFIX ".dylib"` 及 `@loader_path` / `@rpath`；为 Linux/OHOS 设置 `$ORIGIN` RPATH |
| `plugin-sdk/src/PluginManager.cpp` | `findPluginLibrary()`、`validVerifiedEntry()`、`PluginManager::scan()` | 修改 | 对齐 `Bundle` (`Contents/PlugIns`) / Linux / 鸿蒙多搜索目录，严格校验软链接与规范路径后缀 |
| `plugin-sdk/src/PluginMarketplace.cpp` | `currentHost()`、`sameHost()` | 修改 | 参数化输出 `windows-x64`、`darwin-arm64`、`darwin-x64`、`linux-x64`、`linux-arm64`、`harmony-arm64`、`harmony-x64` |
| `plugin-sdk/src/MarketSignature.cpp` & `plugin-sdk/CMakeLists.txt` | `verifySignedBytes()` / 平台签名校验 | 重构 | 保留 Windows WinVerifyTrust/CryptoAPI；非 Windows 接入 OpenSSL `libcrypto` CMS `.p7s` + 嵌入信任根证书链/指纹固定（或 Ed25519 备选） |
| `app/src/main.cpp` | `requireTrustedPluginIds`、插件目录扫描（`L246-L293`） | 修改 | 按平台适配默认插件根目录（兼容 macOS `Contents/PlugIns` 与 `Contents/MacOS/plugins`）；保持 28 个受信任 ID 白名单 |
| `plugins/ocr/CMakeLists.txt` & `plugins/ocr/src/OcrEngine.cpp` | `OcrEngine`、WinRT `Windows.Media.Ocr` | 重构 | 移除 `if(NOT WIN32) return()`，抽出平台 OCR 后端：WinRT（Win）/ Vision（macOS）/ ONNX PP-OCRv4（Linux & 通用回退）/ OHOS AI OCR |
| `plugins/geometry/src/GeometryPlugin.cpp` & `CMakeLists.txt` | `jpegtranPath()`、`rotateJpegFile()` | 修改 | 优先引入 `libjpeg-turbo` `tjTransform()` 进程内无损变换；保留外置无后缀 `jpegtran` 路径解析作为兼容兜底 |
| `plugins/favorites/CMakeLists.txt` & `plugins/batch/src/FolderWatch.cpp` | Win32 SQLite 拷贝、`QFileSystemWatcher` | 修改 | 给 SQLite 拷贝加 `if(WIN32)` 守卫；优化 Linux `inotify` watch 配额告警与上限保护 |
| `plugins/CMakeLists.txt` & `CMakeLists.txt` | `JANUS_ENABLE_GPL_PLUGINS`、`JANUS_PLUGINS_HEADLESS` | 新增选项 | 支持 GPLv3 插件隔离开关及鸿蒙无头构建仅编译纯算法引擎目标 |
| `scripts/make-plugin-market.ps1` & `scripts/make-plugin-market.py` | `.jplug` 打包与跨端签名 | 升级 / 新增 | 扩展多平台清单生成与 OpenSSL CMS/Ed25519 跨平台签名，保持 Windows `.p7s` 完全向后兼容 |
| `tests/CMakeLists.txt` | `tPluginSdkSuite`、`tPluginManagerFixtures`、`tOcrPluginTests`、`t*PluginTests` | 修改 | 拆出无 `janus-ui` 依赖的纯算法插件测试；使 `tOcrPluginTests` 仅 `windowsapp` 链接受 `if(WIN32)` 限制，其余跨平台运行 |

---

## 3. 实施细节

### 3.1 CMake 插件产物命名、RPATH 与多端加载路径 (`JanusHelpers.cmake` & `PluginManager`)

1. **修复 macOS `.dylib` 后缀不匹配与 RPATH 缺失**：
   - 现有 `cmake/JanusHelpers.cmake:71-76` 使用 `add_library(${target} MODULE ...)` 且 `PREFIX ""`。在 macOS 上 CMake 对 `MODULE` 默认产出 `<shortid>.so`，而 `plugin-sdk/src/PluginManager.cpp:124` 校验 `Q_OS_MACOS` 时强制要求 `.dylib` 后缀（`.jplug` 校验与 Bundle 签名同样要求 `.dylib`）。
   - 改造 `janus_add_plugin`：
     - 当 `APPLE` 时显式设置 `SUFFIX ".dylib"`，且配置 `BUILD_RPATH "@loader_path/../../Frameworks;@loader_path/.."` 与 `INSTALL_RPATH "@loader_path/../../Frameworks;@loader_path/.."`（同时适配平铺构建目录 `bin/plugins/<id>/<shortid>.dylib` 和 `.app/Contents/PlugIns/plugins/<id>/<shortid>.dylib` 两种层级）。
     - 当 `UNIX AND NOT APPLE`（Linux / 鸿蒙）时保持 `<shortid>.so`，设置 `BUILD_RPATH "$ORIGIN/../..;$ORIGIN"` 与 `INSTALL_RPATH "$ORIGIN/../..;$ORIGIN/lib"`，确保 `dlopen` 时无需设置 `LD_LIBRARY_PATH` 即可定位 `janus-core` / `janus-base` / `janus-ui-kit`。
2. **宿主扫描路径收敛 (`app/src/main.cpp:289-292`)**：
   - 将单一的 `applicationDirPath()/plugins` 抽取为 `resolveBuiltinPluginsDir()`：
     - macOS：优先 `<appDir>/../PlugIns/plugins`（标准 `.app/Contents/PlugIns/plugins`），若不存在则回退 `<appDir>/plugins`（兼容 `ctest` 及命令行裸二进制运行）。
     - Linux：优先 `<appDir>/plugins`（AppImage/构建目录），其次 `<appDir>/../lib/januspic/plugins`（`.deb` FHS 安装布局 `/usr/lib/januspic/plugins`）。
     - 鸿蒙：读取 HAP `bundleCodeDir/libs/<abi>` 下的扁平化 `.so`（因 HAP 打包要求共享库位于单一 ABI 目录，`PluginManager` 在 `Q_OS_OHOS` 下支持 `<id>` 到 `libjanus_plugin_<shortid>.so` + `rawfile/plugins/<id>/plugin.json` 的映射加载）。

### 3.2 插件市场跨平台化与密码学签名验证 (`PluginMarketplace` & `MarketSignature`)

1. **多平台宿主三元组 (`PluginMarketplace.cpp:127-128`)**：
   - 将硬编码的 `"windows-x64"` 替换为由 CMake 注入的 `JANUS_HOST_PLATFORM`（编译期确定目标 OS + CPU 架构）：
     `windows-x64`、`darwin-arm64`、`darwin-x64`、`linux-x64`、`linux-arm64`、`harmony-arm64`、`harmony-x64`。
   - 同步更新 `scripts/make-plugin-market.ps1` 与新建跨平台 Python 工具 `scripts/make-plugin-market.py`：在 `.jplug` 清单中写入 `host.platform`、`host.qtVersion`、`host.abi = "janus-plugin-2.3"`、`host.buildType`，并在 `PluginHubWindow` / `PluginMarketWidget` 拉取远程 `plugins-catalog.json` 时精确过滤匹配当前端架构的条目。

2. **跨平台 `MarketSignature` 验证设计（保持零降级安全性）**：
   - Windows 上现有机制使用 Authenticode 校验宿主 `JanusPic.exe` 签名并提取发布者证书指纹作为 Trust Pin，随后用 `CryptMsg` 验签目录与 `.jplug` 的 CMS `.p7s` 分离签名（`MarketSignature.cpp:36-280`）。
   - 非 Windows 平台实现与之一致的三重校验链（链接 OpenSSL `libcrypto` ≥ 3.0，随构建/系统提供）：
     1. **静态内嵌信任根与公钥指纹 Pinning**：在编译期通过 CMake 注入官方发布公钥/根证书 DER（或 SHA-256 SPKI Pin，对应 `JANUS_UPDATE_PUBLISHER`），防止非 Windows 平台缺失 Authenticode PE 头时信任根悬空。
     2. **CMS (PKCS#7) `.p7s` 离线验签**：使用 OpenSSL `CMS_verify()` + `d2i_CMS_bio()` 对 `catalog.json.p7s` 与 `<plugin>.jplug.p7s` 执行完整 X.509 签名验证，强制校验证书 `ExtendedKeyUsage` 包含 `id-kp-codeSigning` (`1.3.6.1.5.5.7.3.3`)、证书有效期（对比当前时间或签名时间戳）以及签名者证书匹配发布者 Pinning，完全复用同一套 `.p7s` 签名文件！
     3. **兼容平台原生代码签名双校验（macOS）**：在 macOS 上，除 `.p7s` 外，对已解包落盘待加载的 `.dylib` 可额外调用 `SecStaticCodeCreateWithPath` + `SecCodeCheckValidity` 检查平台代码签名或 ad-hoc/团队签名一致性（防止 Hardened Runtime 加载崩溃）。
   - **安全不变量全平台统一**：保留 `MarketIo.cpp` 与 `PluginManager.cpp:116-150` 的软链接/重解析点拒绝（`!isSymbolicLink()`）、64 MiB 包大小上限、128 文件上限、220 字符安全路径校验及元信息二次比对。

### 3.3 全量 28 个内置插件跨平台梳理与重点改造

基于对 `plugins/*` 全部 28 个插件的逐一排查，除 23 个纯 Qt/C++ 插件已天然跨平台外，针对 5 类平台相关/受限插件制定精确改造方案：

1. **离线 OCR 插件 (`plugins/ocr`)**：
   - 移除 `plugins/ocr/CMakeLists.txt:1-4` 的 `if(NOT WIN32) return()` 封锁；仅将 `windowsapp` 链接放入 `if(WIN32)`；补充 `OcrEngine` 的多后端接口 `IOcrBackend`：
     - **Windows (`OcrEngine_win.cpp`)**：保留现存 `Windows.Media.Ocr` C++/WinRT 实现与 `OcrModelClient` / `TableOcrClient` ONNX PP-OCRv4 双引擎。
     - **macOS (`OcrEngine_mac.mm`)**：使用 Apple 原生 **Vision Framework (`VNRecognizeTextRequest`)**，设置 `recognitionLevel = VNRequestTextRecognitionLevelAccurate` 与 `recognitionLanguages`（支持 `zh-Hans`, `zh-Hant`, `en-US`, `ja-JP`），将 `VNRecognizedTextObservation` 归一化边界框精确转换为 JanusPic 像素坐标系；同时保留 ONNX PP-OCRv4（`S07`）用于表格 OCR (`TableOcrClient`)。
     - **Linux (`OcrEngine_linux.cpp`)**：Linux 无系统内置 OCR API，默认直连 `S07` 的本地 **ONNX PP-OCRv4 (`OcrModelClient` + `JanusAiWorker`)** 作为主离线 OCR 引擎（首次使用时通过 UI 引导按需下载并 SHA-256 校验 PP-OCRv4 模型），实现与 Windows/macOS 对等的离线识别与表格识别体验。
     - **鸿蒙桌面端 (`OcrEngine_ohos.cpp`)**：对接 HarmonyOS Core Vision Kit OCR 能力，不可用时回退 `S07` ONNX/NNRt PP-OCRv4。
   - **翻译表同步**：由于所有平台现在均纳入 `ocr` 目标，调整根 `CMakeLists.txt:112-125` 简化 `_janus_translation_extra_sources`，确保 `janus_update_translations` 输出在四端完全一致。

2. **几何裁剪与无损旋转插件 (`plugins/geometry`)**：
   - 问题：`plugins/geometry/src/GeometryPlugin.cpp:44-47` 硬编码调用 `<appDir>/jpegtran.exe`。
   - 改造：在 `plugins/geometry/CMakeLists.txt` 中优先链接 `libjpeg-turbo` (`turbojpeg`) 的 `tjTransform()` C API，在进程内直接基于内存缓冲区执行无损 JPEG 旋转（90°/180°/270°）、翻转与 MCU 对齐裁剪，同时使用 `LibExif`/原图 APP 段透传保留 EXIF/ICC 元数据；仅在未启用 `turbojpeg` 时作为后备调用跨平台路径解析的 `jpegtran`（Windows 加 `.exe`，POSIX 无后缀，遵循 `QStandardPaths::findExecutable` 与同目录优先原则）。该改造同时消除了 macOS App Sandbox / 鸿蒙沙箱对 `QProcess` 拉起外部工具的权限阻碍。

3. **截图插件 (`plugins/screenshot`)**：
   - `ScreenshotPlugin` 本身仅调用 `ui-kit` 的 `uikit::ScreenshotSession`；由 `S05` 抽象的 `IScreenCaptureBackend` 分别在 `S09`（macOS `ScreenCaptureKit`）、`S10`（Linux X11 / Wayland `xdg-desktop-portal`）与 `S11`（鸿蒙媒体截屏接口）完成实现，`ScreenshotPlugin` 无需平台条件宏即可工作。

4. **收藏夹与批量文件夹监听 (`plugins/favorites`、`plugins/batch`)**：
   - `plugins/favorites/CMakeLists.txt` 中的 `Qt6Sql.dll` / `qsqlite.dll` 拷贝命令加上 `if(WIN32)` 守卫；macOS/Linux 由统一打包脚本处理 `sqldrivers` 插件部署。
   - `plugins/batch/src/FolderWatch.cpp`：在 Linux 上对 `QFileSystemWatcher` 增加 `/proc/sys/fs/inotify/max_user_watches` 触顶检测与错误透传提示，避免监控大型图库目录时静默丢事件。

5. **算法引擎与 UI 分离及 GPLv3 合规隔离**：
   - 梳理全部 28 个插件的纯算法层（如 `GeometryEngine`, `ResizeEngine`, `ColorAdjustEngine`, `Lut3D`, `WatermarkEngine`, `MosaicEngine`, `AnnotationDoc`, `FrameEngine`, `AutoEnhanceEngine`, `RedEyeEngine`, `MagnifierEngine`, `LensCorrection`, `ConvertEngine`, `BatchEngine`, `PaletteEngine`, `PdfBuilder`, `SliceEngine`, `CollageEngine`, `KeybindingsStore`, `FavoritesStore`, `QrCodeEngine`）：新增 CMake 构建模式 `JANUS_PLUGINS_HEADLESS`（用于 `S11` 鸿蒙端），跳过依赖 `QWidget`/`PluginDialogHost` 的 `*Dialog.cpp`，仅编出纯算法引擎库供 N-API 桥接与 ArkTS 参数面板调用。
   - 针对 `LICENSING.md` 记录的 GPL-3.0-or-later 组件（`plugins/keybindings`、`plugins/resize` 等），新增 CMake 选项 `JANUS_ENABLE_GPL_PLUGINS`（默认 `ON`，用于开源直发安装包；当需要编译纯 Apache-2.0 合规商业分发包时可设为 `OFF` 剔除相关目标）。

---

## 4. 验证方式

1. **插件加载与 ABI 夹具测试 (`tPluginManagerFixtures` & `tPluginSdkSuite`)**：
   - 在 Windows、macOS、Ubuntu 上运行 `ctest -R "tPluginManagerFixtures|tPluginSdkSuite" -V`：
     - 验证 12 个测试夹具插件（`.dll` / `.dylib` / `.so`）在三端均能通过 `PluginManager` 的 `janus-plugin-2.3` ABI 校验、依赖拓扑排序、版本冲突拒绝与异常回滚。
     - 补充 `MarketSignatureTest` 跨平台测试用例：使用测试用 RSA/ECDSA CA 证书生成 CMS `.p7s` 签名，验证正常验签通过、篡改字节拒绝、过期证书拒绝、缺失 CodeSigning EKU 拒绝及软链接逃逸拒绝。
2. **重点插件跨端回归测试**：
   - `tGeometryPluginTests`：在三端执行 JPEG 无损 90°/180°/270° 旋转与裁剪，校验输出像素与原图 EXIF/ICC 完整保留且无外部 `jpegtran.exe` 依赖报错。
   - `tOcrPluginTests`：在 macOS 验证 Vision 中英文识别结果与坐标映射；在 Linux 使用 tiny PP-OCRv4 ONNX 测试夹具验证离线识别端到端通畅；在 Windows 保持 WinRT + ONNX 双路径全绿。
3. **翻译与依赖边界门禁**：
   - 运行 `python -B scripts/check-dependencies.py` 与 `ctest -R tTranslationManager -V`，确认全部 28 个插件均严守 `dependency-boundaries.json`（零插件直接依赖 `janus-ui`），且恢复跨平台 `ocr` 构建后翻译 ID 100% 一致。

---

## 5. 回滚方案

1. **插件市场签名降级与灰度控制**：
   - 若某平台暂未部署正式签名密钥，可由打包开关控制仅加载随主程序发布的 `requireTrustedPluginIds` 白名单内置插件（28 个插件全部通过内置白名单加载，不走市场验签），`PluginMarketplace::currentHost()` 返回禁用市场安装提示，不影响内置核心功能。
2. **插件功能开关回退**：
   - `plugins/ocr` 可通过 `-DJANUS_ENABLE_OCR_PLUGIN=OFF` 独立关闭；`plugins/geometry` 在 `turbojpeg` 不可用时自动回退无后缀 `jpegtran` 子进程或提示切换为软件重编码路径；`JANUS_ENABLE_GPL_PLUGINS=OFF` 可即时剥离 GPL 组件。
3. **Windows 完全零回归**：
   - `MarketSignature.cpp` 中 `#ifdef Q_OS_WIN` 分支与 `scripts/make-plugin-market.ps1` 的 Windows Authenticode / CryptoAPI 逻辑完整保留，确保 Windows 既有已发布 `.jplug` 插件生态 100% 向后兼容。
