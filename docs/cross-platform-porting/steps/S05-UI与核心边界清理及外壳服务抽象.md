# S05：UI 与核心边界清理及外壳服务抽象

> **步骤编号**：`S05`  
> **所属里程碑**：M2 — 核心层零平台代码重构与 SPI 抽象  
> **前置依赖**：`S04`  
> **后续依赖**：`S08`、`S09`、`S10`、`S11`  
> **预计影响范围**：`core/include/janus/core/DisplayColor.h`、`core/src/DisplayColor.cpp`、`ui-kit/src/ScreenshotCapture.cpp`、`ui-kit/CMakeLists.txt`、`ui/include/janus/ui/*`、`ui/src/*`、`ui/CMakeLists.txt`、`app/src/main.cpp`、`cmake/dependency-boundaries.json`

---

## 1. 目标

在 `S04` 完成 `base`/`core` 平台 SPI 抽离的基础上，彻底清理 **`core` 与 `ui` 之间最后残留的 GUI/窗口系统边界耦合**，并将 `ui/`、`ui-kit/`、`app/` 中所有绑定操作系统的桌面外壳能力抽象为标准服务接口，达成以下三项工程目标：

1. **核心层彻底脱离 `QScreen` / `QGuiApplication`**：清除 `core/include/janus/core/DisplayColor.h` 与 `core/src/DisplayColor.cpp` 中残留的 `QScreen*`、`QGuiApplication` 与 `QNativeInterface::QWindowsScreen` 依赖，使 `core` 真正做到不依赖任何窗口显示系统对象；
2. **桌面外壳能力全部 SPI 化**：将文件关联、打开方式、系统分享、壁纸/锁屏、文件管理器定位、无边框窗控、托盘浮窗、打印机诊断、自更新签名安装、全局截图抓取从 `MainWindow` / `SettingsDialog` / `PrintPreviewDialog` / `ScreenshotCapture` 剥离到 `platform/<os>/` 后端；
3. **固化跨语言/多端 UI 业务门面边界**：梳理 `TrayLifecycleCoordinator`、`ViewerTabModel`、`BrowseModel`、`FileAssociation` 格式目录、`WallpaperSetter::prepareImageFile` 等纯状态逻辑，确保 macOS / Linux（复用 Qt Widgets）与 **鸿蒙桌面（`S11` ArkUI + N-API 壳层）** 能够共享同一套应用状态机而无需重写核心业务。

---

## 2. 改动范围

| 模块与文件 | 现状耦合实证 | 本步改造动作 |
|---|---|---|
| `core/include/janus/core/DisplayColor.h:10, 63-64` & `core/src/DisplayColor.cpp:9, 12, 299-346` | `detectMonitorProfile(const QScreen* screen)` 直接引入 `QScreen`、`QGuiApplication` 与 `QNativeInterface::QWindowsScreen` | 将核心接口参数抽象为纯值对象 `DisplayScreenDescriptor { QString screenName; quintptr nativeDisplayHandle = 0; QByteArray platformToken; }`；`const QScreen*` 到 `DisplayScreenDescriptor` 的转换桥接函数上移到 `ui/`（或 `ui-kit/`） |
| `ui/src/FileAssociation.{h,cpp}` & `ui/src/SettingsDialog.cpp:2851-2862` | 纯格式目录 `formatCatalog()`/`computeAssocSummary()` 与 Win32 COM `DefaultAppProbe`、HKCU 注册表写入、`ms-settings:defaultapps` 深链混在同文件 | 拆出 `IFileAssociationService`（纯目录/状态模型保留跨平台；Win32 COM/Registry/Settings URI 移入 `ui/src/platform/win/FileAssociation_win.cpp`；非 Windows 提供平台注册表/Portal 适配点与能力查询 `isSupported()`） |
| `ui/include/janus/ui/WindowsOpenWithController.h` & `.cpp` | 命名绑定 `Windows*` 且内部含 `SHOpenWithDialog` | 收敛至 `IHostShellService::showOpenWithDialog`，原 `WindowsOpenWithController` 保留为兼容薄门面调用新 SPI（或按统一命名迁移） |
| `ui/include/janus/ui/WindowsFileExplorerController.h` & `.cpp` | `SHParseDisplayName` + `SHOpenFolderAndSelectItems`（COM） | 收敛至 `IHostShellService::revealInFileManager`，Win32 实现迁入 `platform/win/`，提供异步封装契约 |
| `ui/include/janus/ui/WindowsShareController.h` & `.cpp` | C++/WinRT `Windows.ApplicationModel.DataTransfer` | 抽象 `IShareService`（`isSupported()` + `shareFiles(owner, paths, outError)`），使 UI 在不支持原生分享的桌面环境隐藏或降级分享按钮 |
| `ui/include/janus/ui/WindowsLockScreenController.h` & `.cpp` & `ui/src/WallpaperSetter.{h,cpp}` | C++/WinRT `LockScreen::SetImageFileAsync`；`HKCU\Control Panel\Desktop` + `SystemParametersInfoW` | 抽象 `IWallpaperService`（`setDesktopWallpaper(...)` / `supportsLockScreen()` / `setLockScreenWallpaper(...)`）；保留 `WallpaperSetter::prepareImageFile` 等纯缩放/预合成逻辑 |
| `ui/src/UpdateInstaller.{h,cpp}` & `ui/src/UpdateDialog.cpp` | Win32 `WinVerifyTrust`、Authenticode 签名人比对、`GetFileVersionInfoW`、Inno `.exe` 提权执行 | 抽象 `IAppUpdateService` 与 `ISignatureVerifier`（验签详情在 `S08`/`S12` 深化），Windows Authenticode 实现迁入 `platform/win/` |
| `ui/src/MainWindow.cpp:1603-1715`、`TitleBarHitTest.cpp`、`WindowControls.cpp`、`TrayFlyoutPanel.cpp:438-453` | `DwmExtendFrameIntoClientArea`、`WM_NCCALCSIZE`、`WM_NCHITTEST` (`HTMAXBUTTON`)、`GetDpiForWindow`、`SetForegroundWindow` | 抽象 `IWindowChromeBridge` & `ITrayHostAdapter`，将 `dwmapi`/`user32` 消息钩子从 `MainWindow.cpp` 完全迁入 `platform/win/` |
| `ui/src/PrintPreviewDialog.cpp:1048-1105` | `#ifdef Q_OS_WIN` 调用 `OpenPrinterW`/`GetPrinterW` (`winspool.drv`) | 抽象 `IPrinterStatusService`（Windows spooler 探测迁至 `platform/win/`；POSIX 预留 CUPS/IPP 探针或优雅空诊断） |
| `ui-kit/src/ScreenshotCapture.cpp:57-197` & `ui-kit/CMakeLists.txt:42-44` | `#ifdef Q_OS_WIN` `EnumWindows` + `DwmGetWindowAttribute` + `dwmapi`/`user32` 链接 | 抽象 `IScreenCaptureBackend` SPI 至 `ui-kit/src/platform/<os>/`，`dwmapi user32` 仅在编译 `ScreenshotCapture_win.cpp` 时链接 |
| `app/src/main.cpp:46-90, 289-292, 309-310` | `GetStdHandle`、`windows:fontengine=gdi`、`applicationDirPath()/plugins`、缺少 `QFileOpenEvent` 处理 | 抽出 `AppPlatformBootstrap`（前置字体/控制台环境钩子、平台插件搜索目录表、全局 `QFileOpenEvent` 转发桥接） |
| `ui/CMakeLists.txt:279-281` | `dwmapi user32 shell32 ole32 shlwapi windowsapp wintrust crypt32 version` 直接列在 `janus-ui` 顶层 | 将所有 Win32/WinRT 系统库严格限定给 `ui/src/platform/win/` 后端文件使用，非平台文件禁用系统库符号 |

---

## 3. 实施细节

### 3.1 彻底清除 `core/` 的 GUI/屏幕耦合

1. **改造 `DisplayColor.h`（`core/include/janus/core/DisplayColor.h:60-64`）**：
   - 删除前向声明 `class QScreen;` 与 `#include <QGuiApplication>`（`DisplayColor.cpp:9`）。
   - 定义纯平台无关显示屏描述符：
     ```cpp
     struct JANUS_CORE_API DisplayScreenDescriptor {
         QString    screenName;
         quintptr   nativeDisplayHandle = 0; // Win32 HMONITOR / macOS CGDirectDisplayID / X11 screen index
         QByteArray platformToken;           // Wayland output name / OHOS screenId
     };

     JANUS_CORE_API DisplayProfileInfo detectMonitorProfile(const DisplayScreenDescriptor& screen);
     JANUS_CORE_API DisplayProfileInfo detectMonitorProfile(const QString& screenName);
     ```
   - 在 `ui-kit`（或 `ui`）提供单行轻量适配器 `DisplayScreenBridge::fromQScreen(const QScreen* screen)`：利用 `QNativeInterface` 提取当前 OS 的 `nativeDisplayHandle`/`platformToken` 后交给 `core::detectMonitorProfile`。
   - **收益**：`core` 模块不再引用任何 `QScreen`/`QGuiApplication` 屏幕窗口对象，鸿蒙 ArkUI 壳层（`S11`）可直接传入鸿蒙 `display.getDefaultDisplaySync()` 的 `screenId` 与名称调用色彩管线。

### 3.2 `ShellServices` 外壳服务聚合契约（对齐 `02-UI与核心功能拆分设计.md` §4.4）

在 `platform-spi/include/janus/spi/UiShellPlatformSpi.h`（命名空间 `janus::spi`，不依赖 `QtWidgets`）中定义统一跨平台桌面外壳 SPI，由 `platform/<os>` 提供各端实现并在 `app` 组合根注入：

```cpp
namespace janus::spi {

struct ShellCapabilities {
    bool fileAssociation      = false;
    bool openWithChooser      = false;
    bool fileManagerReveal    = false;
    bool systemShare          = false;
    bool desktopWallpaper     = false;
    bool lockScreenWallpaper  = false;
    bool globalHotkey         = false;
    bool printerHardwareProbe = false;
    bool windowLevelCapture   = false;
};

} // namespace janus::spi
```

各子服务的抽象职责划分（与 `02-UI与核心功能拆分设计.md` §4.4 保持一对一对齐）如下：

1. **`IFileAssociationService`**（`FileAssociation`）：
   - 保留 `formatCatalog()`、`familyClosure()`、`computeAssocSummary()` 为纯跨平台 C++ 逻辑；
   - 将默认程序查询、系统注册/注销、跳转系统设置页面收敛至后端接口（`canMutateAtRuntime()`、`queryDefaultAppName()`、`isRegisteredDefault()`、`registerExtensions()`、`unregisterAll()`），Windows 保留 HKCU ProgID 与 COM `IApplicationAssociationRegistration`（100% 保留 `test-installer-lifecycle` 契约），macOS/Linux 在 `S09`/`S10` 分别对接 `LaunchServices` 与 `xdg-mime`。
2. **`IHostShellService` & `IShareService`**（聚合原 `WindowsFileExplorerController`、`WindowsOpenWithController`、`WindowsShareController`、`SettingsDialog:2851`）：
   - `IHostShellService` 提供 `revealInFileManager(filePath)`、`showOpenWithDialog(owner, filePath)`、`openDefaultAppsSettings()`、`openExternalUri(uri)`；
   - `IShareService` 提供 `isSupported()` + `shareFiles(owner, filePaths, outError)`；
   - 统一以跨平台值对象 `NativeWindowHandle`（`HWND` / `NSWindow*` / X11 `Window` / `wl_surface*` / `OH_NativeXComponent*`）与 UTF-8 路径作为边界参数，彻底消除 WinRT/COM 头文件向 `MainWindow` 与 `FileBrowserWindow` 泄漏。
3. **`IWallpaperService`**（壁纸 + 锁屏）：
   - 提供 `setDesktopWallpaper(imagePath, fit, outError)`、`supportsLockScreen()`、`setLockScreenWallpaper(imagePath, outError)`；先通过 `supportsLockScreen()` 控制 UI 菜单项显隐/置灰（不再在 macOS/Linux 上显示“设为锁屏”按钮点击后才报 `"Windows 个性化功能在此平台不可用"`）。
4. **`IWindowChromeBridge` & `ITrayHostAdapter`**（无边框窗口定制与托盘浮窗）：
   - `IWindowChromeBridge` 从 `MainWindow.cpp:1603-1715` 抽出 `applyFramelessChrome` / `beginSystemMove` / `beginSystemResize` / `usesNativeTrafficLights()`：
     - Windows：`DwmExtendFrameIntoClientArea` + `WM_NCCALCSIZE` + `WM_NCHITTEST`（保留 Win11 Snap Layout）；
     - macOS（`S09`）：`NSWindow` 透明标题栏融合 + 原生红绿灯（`usesNativeTrafficLights() == true`）；
     - Linux（`S10`）：Qt 标准 `QWindow::startSystemMove()` / `startSystemResize()`（兼容 X11 与 Wayland）。
   - `ITrayHostAdapter` 承接 `TrayFlyoutPanel.cpp:442` 的 `SetForegroundWindow` 与 Wayland/macOS 弹层定位适配（`supportsAnchoredFlyout()`、`preparePopupActivation()`）。
5. **`IScreenCaptureBackend`**（`ui-kit/src/ScreenshotCapture.cpp`）：
   - 抽出 `requiresUserPermissionGrant()`、`hasCapturePermission()`、`enumerateVisibleWindows(excludeSelf)`、`captureDisplayOrPortal(...)`：Windows 保留 `EnumWindows`+`DwmGetWindowAttribute`+`grabWindow`；macOS 预留 `ScreenCaptureKit`（`S09`）；Linux 预留 `xdg-desktop-portal`（`S10`）；鸿蒙预留屏幕截取能力（`S11`）。

### 3.3 无 UI 业务门面 `CoreFacade` 固化（面向鸿蒙 ArkUI `S11` 复用）

在重构 `ui/` 过程中，核查并梳理下列**纯状态机与业务编排类**，按 `02-UI与核心功能拆分设计.md` §5 收敛为无 `QtWidgets` 依赖的 **`CoreFacade`** 门面边界，确保 `S11` 通过 N-API 直接复用而无需重写核心业务：

- **已在 `core/` / `base/` / `plugin-sdk/`（可 100% 复用）**：`CoreContext`、`DocumentSession`、`DirectoryNavigator`、`ExactImageBacking*`、`ImagePyramid`、`LibraryIndexStore`、`ArchiveBrowseSession`、`EditorSession`、`EditRecord`、`DuplicateFinder`、`DisplayColor`、`SafeSaver`、`QuickSaver`、`PluginManager`、`CommandRegistry`、`EventBus`、`libs/imgkernel`、`libs/ai`。
- **当前位于 `ui/src/` 但纯逻辑可下沉/独立的部分**：
  - `TrayLifecycleCoordinator.h`（纯 C++ 状态真值表）
  - `ViewerTabModel.{h,cpp}`（仅依赖 `QAbstractListModel`/QtCore 数据结构）
  - `BrowseModel.{h,cpp}` & `SimilaritySort.{h,cpp}`（可抽离图标/Widget 依赖，保留纯数据模型）
  - `FileAssociation` 目录计算、`WallpaperSetter::prepareImageFile`、`PrintLayout` 计算
  - **边界保护**：严格遵守 `cmake/dependency-boundaries.json`，**不**让 `plugins/` 链接 `janus-ui`，所有对插件开放的宿主服务仍通过 `ui-kit` 的 `IHostUiService` 等接口暴露；新增内部共享模型（若抽取无 Widgets 的 `app-model` 层）必须更新 `dependency-boundaries.json` 并通过 `check-dependencies.py` 验证无环。

### 3.4 `app/src/main.cpp` 启动引导重构

1. **`AppPlatformBootstrap::beforeApplicationInit(int& argc, char** argv)`**：将 `QT_QPA_PLATFORM=windows:fontengine=gdi` 移入 `app/src/platform/win/`，保证 `main.cpp` 主流程无 `#ifdef Q_OS_WIN`。
2. **新增 `QEvent::FileOpen` 事件监听器**：在 `QApplication` 实例上安装全局过滤器，收到 `QFileOpenEvent` 时转发至 `MainWindow::openImageInNewTab(event->file())`（解决 macOS Finder 双击打开图片不走 `argv` 的已知缺口）。
3. **跨平台插件搜索路径 `PlatformPaths::pluginSearchDirectories()`**：
   - Windows：`<appDir>/plugins`
   - macOS（`S09` 对接）：`<appDir>/../PlugIns`（`.app/Contents/PlugIns`）+ 回退 `<appDir>/plugins`
   - Linux（`S10` 对接）：`<appDir>/plugins` + `<appDir>/../lib/januspic/plugins` + `/usr/lib/januspic/plugins`
   - OHOS（`S11` 对接）：HAP sandbox `libs/<abi>` 或注册内置插件表。

---

## 4. 验证方式

1. **静态边界与平台隔离审计**：
   - 运行 `python -B scripts/check-dependencies.py`（0 违规，0 例外）。
   - 静态扫描 `core/include/`、`core/src/*.cpp`（不含 `platform/`）：确认 `QScreen`、`QGuiApplication`、`QWindowsScreen` 计数为 **0**。
   - 静态扫描 `ui/src/*.cpp`（不含 `platform/`）与 `ui-kit/src/*.cpp`（不含 `platform/`）：确认 `dwmapi`、`winrt`、`shlobj`、`wintrust`、`winspool`、`EnumWindows`、`WM_NCHITTEST` 等直接系统调用计数为 **0**。
2. **Windows 全量回归验证**：
   ```powershell
   ./scripts/ci-windows.ps1 -Configuration Debug -Stage All
   ./scripts/ci-windows.ps1 -Configuration Release -Stage All
   ```
   预期：`tMainWindowSuite`、`tUiControllersSuite`、`tUiDialogs`、`tUiChromeWidgets`、`tFileBrowserSuite`、`tAppLauncherE2E`、26 个 `t*PluginTests`（25 个非 OCR 插件测试 + 1 个条件编排的 `tOcrPluginTests`）、`D3D11` 4 项原生 RHI 测试全部通过。
3. **非 Windows（Ubuntu `offscreen`）能力降级与烟雾验证**：
   - 编译并执行 `tUiControllersSuite`、`tUiDialogs`、`tMainWindowSuite`（非 Win32 专属子集）：
     - 验证 `IWallpaperService::supportsLockScreen()` 与 `IShareService::isSupported()` 在 Linux 上正确返回 `false` 且对应菜单/按钮受控隐藏或禁用；
     - 验证调用 `WindowsFileExplorerController::open` / `WindowsOpenWithController::show`（或其兼容门面）时无崩溃并走受控降级分支；
     - 构造模拟 `QFileOpenEvent` 投递给 `QApplication`，验证 `MainWindow` 成功接收打开路径请求。

---

## 5. 回滚方案

1. **向后兼容门面保留**：`WindowsFileExplorerController`、`WindowsOpenWithController`、`WindowsShareController`、`WindowsLockScreenController` 原头文件与类名在 M2 期间保留为薄门面（内部转发至新外壳服务 SPI），保证全部 34 个测试目标与旧调用点无需一次性重写即可编译通过。
2. **按服务逐项拆分提交**：将本步骤拆为 6 个独立子提交（① `DisplayColor` 去 `QScreen`；② `ScreenshotCapture` SPI；③ `MainWindow`/`TrayFlyoutPanel` 窗控抽象；④ `FileAssociation`+`WallpaperSetter`+`PrintPreviewDialog` 抽象；⑤ `UpdateInstaller`+`Windows*Controller` 抽象；⑥ `app/main.cpp` `AppPlatformBootstrap` 与 `QFileOpenEvent`）。任一项在 Windows 上引入行为回归，可单独回退该子提交。
