# S09：macOS 端 UI 壳层与 Cocoa 系统生态集成

## 元信息
- **步骤编号**：`S09`
- **所属里程碑**：`Milestone M4：三端 UI 壳层与系统生态集成`
- **前置依赖**：`S05`、`S06`、`S08`
- **后续依赖**：`S12`
- **预计影响范围**：
  - 应用入口与 Bundle 配置：`app/CMakeLists.txt`、`app/src/main.cpp`、`app/resources/Info.plist.in`（新增）、`app/resources/entitlements.plist`（新增）、`app/resources/JanusPic.icns`（新增）
  - 宿主 UI 壳层：`ui/CMakeLists.txt`、`ui/src/{MainWindow.h,MainWindow.cpp,MainWindowMenus.cpp,ApplicationTray.cpp,TrayController.cpp,TrayFlyoutPanel.cpp,FileAssociation.cpp,WallpaperSetter.cpp,UpdateInstaller.cpp,PrintPreviewDialog.cpp,ThemeService.cpp,WindowsFileExplorerController.cpp,WindowsShareController.cpp}`、新增 `ui/src/platform/macos/*.mm`
  - UI-Kit：`ui-kit/CMakeLists.txt`、`ui-kit/src/ScreenshotCapture.cpp`（`ScreenshotCapture_mac.mm`）、`ui-kit/src/ThemeTokens.cpp`
  - 基础与核心平台桥接：`base/src/AutostartManager_mac.mm`、`base/src/GlobalHotkeyManager_mac.mm`、`base/src/CrashHandler_mac.mm`、`base/src/PerfProcessSampler_mac.cpp`、`core/src/{SystemThumbnailer_mac.mm,VideoThumbnailer_mac.mm}`

---

## 1. 目标

1. **确定并落地 macOS 端 UI 技术选型与原生体验融合**：基于 **Qt6 Widgets + QRhi Metal + Objective-C++ Cocoa/AppKit 原生外壳桥接**，最大化复用 `ui/`（124 个源码文件）、`ui-kit/` 与 28 个插件对话框，同时实现符合 macOS 人机界面规范的原生红绿灯标题栏融合、全局顶部菜单栏、触控板手势与 `Cmd` 快捷键体系。
2. **补齐 macOS 关键应用生命周期与入口协议**：在 `app/src/main.cpp` 中实现对 Apple Events (`QFileOpenEvent`) 的处理以支持 Finder 双击与 Dock 拖放打开图片，打通 `.app` Bundle 标准目录布局与单实例切换激活。
3. **完成 `S05` 抽象接口在 macOS 生态的系统服务实现**：覆盖 LaunchServices 文件关联与 UTI 注册、NSWorkspace 壁纸与 Finder 精准选中、`NSSharingServicePicker` 系统分享、`ScreenCaptureKit` 高 DPI 截图、`QuickLook` / `AVFoundation` 缩略图、Carbon/CGEvent 全局热键、`SMAppService`/`LaunchAgents` 开机自启与 `Crashpad` 崩溃收集。
4. **明确 Hardened Runtime、TCC 权限与分发合规边界**：在保持自由文件系统浏览与完整插件能力的前提下，满足 Apple 公证（Notarization）安全要求。

---

## 2. 改动范围

| 模块 / 文件路径 | 关键符号 / 目标 | 改造类型 | 说明 |
|---|---|---|---|
| `app/CMakeLists.txt`、`app/resources/Info.plist.in` | `JanusPic` (`MACOSX_BUNDLE`)、`CFBundleDocumentTypes` | 修改 / 新增 | 开启 `MACOSX_BUNDLE`（保留控制台测试或独立包装兼容），配置 UTI、Bundle ID、隐私权限描述键 |
| `app/src/main.cpp` | `QApplication` 事件循环、`resolveBuiltinPluginsDir()` | 修改 | 拦截 `QEvent::FileOpen` (`QFileOpenEvent`) 路由 Finder/Dock 打开文件；禁用 `windows:fontengine=gdi`；对接 `Contents/PlugIns` |
| `ui/src/MainWindow.cpp` & `ui/src/platform/macos/MacWindowChrome.mm` | `MainWindow::Impl::setupFramelessWindow()`、`nativeEvent()` | 修改 / 新增 | 使用 `NSWindowStyleMaskFullSizeContentView` + 透明标题栏融合替代 Win32 DWM；左侧避让原生红绿灯，隐藏自绘 `WindowControls` |
| `ui/src/MainWindowMenus.cpp` & `plugins/keybindings/*` | `QMenuBar`、`QAction::MenuRole`、`KeybindingsStore` | 修改 | 将 `关于` / `设置` / `退出` 映射至 macOS 全局应用菜单；无主窗常驻托盘时保留全局菜单栏；统一 `Cmd` 修饰键映射 |
| `ui/src/ImageView.cpp` | `wheelEvent()` / `event(QEvent::NativeGesture)` | 扩展 | 接入 `QNativeGestureEvent`（双指缩放 `ZoomNativeGesture`、双指平滑平移、旋转手势），与 Metal RHI 画布协同（`S06`） |
| `ui/src/ApplicationTray.cpp`、`TrayController.cpp`、`TrayFlyoutPanel.cpp` | `SetForegroundWindow`、状态栏图标 | 修改 | 提供 Monochrome Template 托盘图标适配浅/深菜单栏；弹窗前调用 `[NSApp activateIgnoringOtherApps:YES]` 或桥接 `NSPopover` |
| `ui/src/{FileAssociation.cpp,WallpaperSetter.cpp,UpdateInstaller.cpp}` | `S05` 系统适配器 macOS 实现（`.mm`） | 新增 / 修改 | LaunchServices 默认看图注册与诊断、`NSWorkspace.setDesktopImageURL`、Finder `activateFileViewerSelectingURLs`、`NSSharingServicePicker` |
| `ui-kit/src/ScreenshotCapture_mac.mm` | `IScreenCaptureBackend` macOS 实现 | 新增 | 基于 macOS 12.3+ `ScreenCaptureKit` 实现多屏混合 DPI 捕获与窗口边界枚举，接入 `CGPreflightScreenCaptureAccess` TCC 引导 |
| `base/src/{AutostartManager_mac.mm,GlobalHotkeyManager_mac.mm,CrashHandler_mac.mm,PerfProcessSampler_mac.cpp}` | `AutostartManager`、`GlobalHotkeyManager`、`CrashHandler` | 新增 | `SMAppService` / `LaunchAgents` plist、Carbon `RegisterEventHotKey`、Crashpad/Mach `proc_pidinfo` |
| `core/src/{SystemThumbnailer_mac.mm,VideoThumbnailer_mac.mm}` | `SystemThumbnailer`、`VideoThumbnailer` | 新增 | `QLThumbnailGenerator` 与 `AVAssetImageGenerator` / `AVAsset` 时长与码率元数据读取 |
| `ui/CMakeLists.txt` & `core/CMakeLists.txt` | `if(APPLE)` 链接系统框架 | 修改 | 链接 `Cocoa`、`AppKit`、`CoreGraphics`、`ColorSync`、`QuickLookThumbnailing`、`AVFoundation`、`ScreenCaptureKit`（weak-link 兼容 macOS 11/12）、`Carbon`、`ServiceManagement` |

---

## 3. 实施细节

### 3.1 UI 技术选型论证：Qt6 Widgets + QRhi Metal + Cocoa/AppKit 桥接

| 评估维度 | 方案 A：Qt6 Widgets + QRhi Metal + Cocoa 桥接（采用） | 方案 B：SwiftUI / AppKit 全量重写 UI |
|---|---|---|
| **代码复用率** | 复用 >90%（`MainWindow`、`FileBrowserWindow`、`DualPageWindow`、`CompareWindow`、`PluginHubWindow`、28 个插件面板） | 需重写数万行 UI 与状态同步逻辑，工期成倍放大 |
| **图形与色彩能力** | 经 `S06` 直连 `QRhi::Metal` + `ColorSync` 硬件广色域 ICC，`PyramidRenderer` 瓦片管线零重构复用 | 需从零重做 MTKView 瓦片调度、缩放状态机与对比视图 |
| **原生质感** | 通过 `.mm` 桥接 `NSWindow` 标题栏融合、全局顶部 `NSMenuBar`、`NSStatusItem`、触控板手势，视觉与原生一致 | 原生度最高，但跨平台功能迭代必须双端同步开发 |
| **维护成本** | 与 Windows / Linux 共用同一套 `ui/` 和 `ui-kit/`，仅维护 `platform/macos/` 约 10 个 `.mm` 适配器 | 双套前端团队维护，特性极易分叉 |

**结论**：采用 **Qt6 Widgets + QRhi Metal + Objective-C++ Cocoa/AppKit 原生外壳桥接** 作为 macOS 正式方案，以最小重写成本达成接近原生 Cocoa 应用的交互体验与最高性能（Metal + CoreText + ColorSync）。

### 3.2 窗口外壳、菜单栏、字体与触控板原生化

1. **无边框融合与原生红绿灯窗控 (`MacWindowChrome.mm`)**：
   - Win32 端使用 `WM_NCCALCSIZE` + `WindowControls` 自绘最小化/最大化/关闭按钮；macOS 上必须尊重用户熟悉的左上角红绿灯习惯：
     - `MainWindow::Impl::setupFramelessWindow()` 在 `Q_OS_MACOS` 下获取 `[nsView window]`，设置 `NSWindowStyleMaskFullSizeContentView`、`titlebarAppearsTransparent = YES` 与 `titleVisibility = NSWindowTitleHidden`，保持系统原生阴影、圆角、双击缩放与绿色全屏按钮（支持独立 macOS Space 全屏）。
     - `WindowControls` 在 macOS 下隐藏（不绘制 Windows 三键），同时在 `MetalBar` / `MainWindowMenus` 左侧动态预留 72 pt 安全边距以避让原生红绿灯；右侧/中间空白菜单区域保持可拖动移动窗口。
     - 同步处理 `DualPageWindow`、`CompareWindow`、`FileBrowserWindow`、`DuplicateCleanerWindow` 的相同标题栏融合策略。
2. **全局顶部菜单栏与托盘驻留 (`MainWindowMenus.cpp` & `ApplicationTray.cpp`)**：
   - macOS 菜单栏位于屏幕顶部且关闭主窗口后应用常驻托盘时 Dock/菜单栏仍应响应激活：
     - 为“关于 JanusPic”、“设置（Preferences）”、“退出 JanusPic”设置标准 `QAction::AboutRole`、`QAction::PreferencesRole`、`QAction::QuitRole`，由 Qt 自动归位至系统应用菜单（对应 `Cmd+,` 与 `Cmd+Q`）。
     - 当 `closeToTray` 启用关闭所有窗口时，在 macOS 上同步切换 `[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory]`（可选隐藏 Dock 图标，点击 `NSStatusItem` 恢复主窗口时切回 `NSApplicationActivationPolicyRegular` 并在 `TrayFlyoutPanel` 弹出前调用 `[NSApp activateIgnoringOtherApps:YES]` 替代 `SetForegroundWindow`）。
   - `TrayController` 在 macOS 注入带 `@2x` 模板标志（`icon.setIsMask(true)`）的黑白轮廓图标，跟随系统菜单栏浅色/深色自动反色。
3. **触控板手势与快捷键映射**：
   - 在 `ImageView::event()` 中处理 `QEvent::NativeGesture`（`Qt::ZoomNativeGesture` 连续捏合无级缩放、`Qt::RotateNativeGesture` 旋转提示、双指平滑滚动区分浏览翻页与画布平移）。
   - 审查 `MainWindow` 与 `plugins/keybindings` 中的默认热键：`Ctrl` 在 Qt macOS 下自动映射到 `Cmd`（`⌘`）；屏蔽与系统保留冲突的绑定（如强制保留 `Cmd+Q` 退出、`Cmd+W` 关标签/窗口、`Cmd+H` 隐藏、`Cmd+M` 最小化），`KeybindingsStore` 持久化时存储跨平台抽象修饰键位而非 Win32 虚拟键码。
4. **CoreText 字体与 `ThemeTokens`**：
   - `app/src/main.cpp:84-89` 的 `windows:fontengine=gdi` 已在 `#ifdef Q_OS_WIN` 内；macOS 默认走 CoreText。更新 `ui-kit/src/ThemeTokens.cpp` 字体族回退链：优先 `"PingFang SC"`, `".AppleSystemUIFont"`, `"Helvetica Neue"`，避免 macOS 找不到 `"Microsoft YaHei"` / `"Segoe UI"` 回退到粗糙默认字体。

### 3.3 `QFileOpenEvent` 入口与 `.app` Bundle 路径策略 (`app/src/main.cpp`)

1. **处理 Finder / Dock 文件打开 (`QFileOpenEvent`)**：
   - macOS 通过 Finder 双击文件、“打开方式”或拖放到 Dock 图标启动/唤醒应用时，**不会**将路径塞进 `argv`，而是向主事件循环投递 `QFileOpenEvent`（Apple Event `odoc`）。
   - 在 `app/src/main.cpp` 中派生 `JanusApplication : public QApplication` 覆盖 `event(QEvent*)`：
     - 若启动初期（`MainWindow` 尚未构造完毕）收到 `QFileOpenEvent`，先将 `event->file()`（或 URL）入队缓存；`MainWindow` 就绪后立即打开，避免漏掉冷启动首次双击的文件！
     - 运行期收到 `QFileOpenEvent`，直接调用 `window.openImage(path)`（或按配置在新标签页打开）并激活窗口；同时配合 `SingleInstanceGuard`，当 CLI 二次唤起时也能正常响应。
2. **`.app` Bundle 标准目录分布**：
   ```text
   JanusPic.app/
   └── Contents/
       ├── Info.plist                 # CFBundleDocumentTypes, UTIs, 隐私使用说明
       ├── MacOS/JanusPic             # 主可执行文件
       ├── Helpers/JanusAiWorker      # S07 隔离 AI 推理进程（独立签名）
       ├── Frameworks/                # Qt6 Frameworks, janus-*.dylib, libonnxruntime.dylib, 3rdparty dylibs
       ├── PlugIns/plugins/<id>/      # 28 个内置插件 *.dylib + plugin.json（S08）
       └── Resources/JanusPic.icns    # 多分辨率应用图标与翻译资源
   ```

### 3.4 `S05` 外壳 SPI (`platform-spi`) 的 Cocoa 原生落地

以下实现统一注入 `S05` 定义的 `platform-spi/include/janus/spi/UiShellPlatformSpi.h` 各服务契约，并在 `ui/src/platform/macos/` 与 `base`/`core`/`ui-kit` 平台目录隔离编译：

| 系统功能 & SPI | 对应源码模块 | macOS 原生实现方案 | 权限与边界说明 |
|---|---|---|---|
| **文件关联 (`IFileAssociationService`)** | `FileAssociation.cpp` / `platform/macos/` | `Info.plist` 静态声明 15+ 图像格式 `CFBundleDocumentTypes` 与 `UTImportedTypeDeclarations`（含 `public.heic`, `org.webmproject.webp`, `public.jxl`, RAW 等）；运行时调用 `LSCopyDefaultRoleHandlerForContentType` 探测默认看图器，调用 `LSSetDefaultRoleHandlerForContentType` 设为默认 | macOS 12+ 后 `LSSetDefaultRoleHandlerForContentType` 对部分 UTI 可能受用户安全确认提示约束，失败时在设置页引导至“Finder → 显示简介 → 全部更改” |
| **壁纸与锁屏 (`IWallpaperService`)** | `WallpaperSetter.cpp` / `platform/macos/` | `[[NSWorkspace sharedWorkspace] setDesktopImageURL:url forScreen:nsScreen options:@{...} error:&err]`；`supportsLockScreen()` 返回 `false`（UI 隐藏锁屏项） | 支持按当前窗口所在 `QScreen` 对应 `NSScreen` 独立设置；保留 `NSWorkspaceDesktopImageScalingKey` 填充方式映射 |
| **在 Finder 中显示 (`IHostShellService`)** | `WindowsFileExplorerController.cpp` / `platform/macos/` | `[[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[fileUrl]]` | 直接唤起 Finder 并高亮选中目标文件，功能与 Windows `SHOpenFolderAndSelectItems` 完全对齐 |
| **系统分享 (`IShareService`)** | `WindowsShareController.cpp` / `platform/macos/` | `NSSharingServicePicker` 锚定到主窗口当前按钮/视图坐标系弹出，分享文件 URL 与 `NSImage` | 零权限弹窗，支持 AirDrop、备忘录、预览、邮件等 |
| **窗口装饰与托盘 (`IWindowChromeBridge` / `ITrayHostAdapter`)** | `ui/src/platform/macos/MacWindowChrome.mm`、`TrayFlyoutPanel.cpp` | `NSWindowStyleMaskFullSizeContentView` + `usesNativeTrafficLights() == true`；`ITrayHostAdapter::preparePopupActivation()` 调用 `[NSApp activateIgnoringOtherApps:YES]` | 消除 Win32 DWM 与 `SetForegroundWindow` 依赖 |
| **桌面截图 (`IScreenCaptureBackend`)** | `ui-kit/src/platform/macos/ScreenshotCapture_mac.mm` | macOS 12.3+ 使用 `ScreenCaptureKit`（`SCShareableContent` 枚举桌面与第三方窗口列表 + `SCScreenshotManager` 捕获高 DPI 原生帧）；低于 12.3 回退 `CGWindowListCreateImage` | 首次触发前检查 `CGPreflightScreenCaptureAccess()`；未授权时调用 `CGRequestScreenCaptureAccess()` 并展示系统“隐私与安全性 → 屏幕录制”直达引导（`x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture`） |
| **缩略图与视频 (`ISystemThumbnailProvider` / `IVideoThumbnailProvider`)** | `core/src/platform/macos/{System,Video}Thumbnailer_mac.mm` | `QLThumbnailGenerator`（生成系统缩略图）+ `AVURLAsset` / `AVAssetImageGenerator`（读取视频封面帧、时长、宽高、帧率、码率） | 全异步回调，配合 `QPixmap` / `QImage` 无阻塞转存 |
| **全局热键 (`IGlobalHotkeyService`)** | `base/src/platform/macos/GlobalHotkeyManager_mac.mm` | 首选 Carbon `RegisterEventHotKey`（全局组合键 `Cmd+Shift+...` / `Ctrl+Opt+J`，**无需辅助功能权限**即可稳定响应）；冲突时返回 `false` 降级 | 严格遵守析构注销 `UnregisterEventHotKey` 契约 |
| **开机自启 (`IAutostartService`)** | `base/src/platform/macos/AutostartManager_mac.mm` | macOS 13+ 优先 `SMAppService.mainAppService()`（配合 `--tray-start` 登录项检测）；或写入 `~/Library/LaunchAgents/com.janus.JanusPic.plist` 维持与 Win32 一致的 `Absent / EnabledHere / StaleOrForeign` 三态校验 | 禁用时彻底 `bootout` 并删除 plist |
| **崩溃收集 (`ICrashReporter`)** | `base/src/platform/macos/CrashHandler_mac.mm` | 接入 `Crashpad`（支持 Apple Silicon ARM64 + x86_64，写 `.dmp` 至 `~/Library/Application Support/JanusPic/crashes`） | 替代仅支持 Windows 的旧 Breakpad 分支 |
| **打印状态诊断 (`IPrinterStatusService`)** | `PrintPreviewDialog.cpp` / `platform/macos/` | 使用 `PMGetPrinterState` / `cupsGetDests` 查询 CUPS 队列脱机/缺纸状态替代 Win32 `OpenPrinterW` | 零退化兼容 `QPrinter` PDF 导出与预览 |

### 3.5 Hardened Runtime、沙箱策略与公证 Entitlements

- **分发定位**：结合 `LICENSING.md` 中包含 GPL-3.0-or-later 组件的现状及看图软件必须自由浏览本地任意磁盘目录、外接移动硬盘与隐藏目录的刚性需求，macOS 主通道定位为**独立签名公证的 `.dmg` 直发安装包（启用 Hardened Runtime，不开启受限 Mac App Store App Sandbox）**。
- **`entitlements.plist` 最小权限集**：
  - 主进程 `JanusPic`：仅按需声明 `com.apple.security.cs.allow-unsigned-executable-memory`（若 Qt QML/PCRE2 JIT 需要）及 `Info.plist` 中的 `NSScreenCaptureUsageDescription`、`NSAppleEventsUsageDescription`；保持完整 `Library Validation`，确保所有插件 `.dylib` 与 `libonnxruntime.dylib` 均由同一发布者证书签名。
  - 若未来需要开辟 Mac App Store 精简版（需先由 `S08` 关闭 `JANUS_ENABLE_GPL_PLUGINS=OFF` 剥离 GPL 代码），再通过 `NSOpenPanel` + Security-Scoped Bookmarks 持久化用户授权目录。

---

## 4. 验证方式

1. **本地与 CI 构建烟测（arm64 & x64）**：
   - 在 macOS 上配置构建 `JanusPic.app`，验证 `otool -L` 检查主程序、28 个插件 `.dylib` 与 `Helpers/JanusAiWorker` 中零绝对开发机路径（全为 `@rpath` / `@loader_path` / `/System/Library`）。
   - 运行 `codesign --verify --deep --strict --verbose=2 JanusPic.app` 与 `spctl -a -t exec -vv JanusPic.app` 验证签名及 Hardened Runtime 完整性。
2. **Qt 与系统集成测试**：
   - 运行全量跨平台 `ctest`（`QT_QPA_PLATFORM=offscreen`）及原生图形/Cocoa 测试（`QT_QPA_PLATFORM=cocoa`）：
     - 验证 `QFileOpenEvent` 模拟测试（冷启动与热运行向 `QApplication` 发送 `QFileOpenEvent` 均能打开指定图像至正确标签页）。
     - 验证 `MainWindow` 标题栏融合后红绿灯区域不与 `MetalBar` 按钮重叠、全屏切换后 `FullScreenBar` 位置准确、双指捏合缩放响应连续无跳变。
     - 验证 `LSCopyDefaultRoleHandlerForContentType`、`NSWorkspace` Finder 选中、`QLThumbnailGenerator`、`AVAssetImageGenerator`、`RegisterEventHotKey` 与 `LaunchAgents` 三态往返测试。
3. **两套主题与 HiDPI 实机视觉复核**：
   - 在 Retina（DPR=2.0）与外接普通屏（DPR=1.0）混合多屏的 Display P3 环境下切换绿白浅色与红黑深色主题，核对无原生白框、托盘模板图标清晰反色、窗口跨屏拖动实时触发 `ColorSync` ICC 重绘。

---

## 5. 回滚方案

1. **窗口外壳与绘图降级**：
   - 若 Cocoa 透明标题栏融合在特定 macOS 版本（如 Sequoia/Tahoe 测试版）出现布局异常，可通过配置项 `ui/macos/nativeTitleBarFusion=false` 回退为标准系统标题栏（仍保留全功能主界面）。
   - 若 Metal RHI 出现异常，按 `S06` 回滚开关 `JANUS_RHI_BACKEND=software` 或 `opengl` 即刻退回软件画布。
2. **独立系统适配器开关**：
   - `ScreenCaptureKit`、`QuickLook` 缩略图与 `RegisterEventHotKey` 均独立实现在 `ui/src/platform/macos/*.mm` 且支持运行期探测失败自动静默回落（例如无屏幕录制权限时不崩溃，改为引导弹窗；无 `AVFoundation` 时视频缩略图返回空），任何单一系统框架异常不会波及看图/编辑主流程。
3. **Windows / Linux 零干扰**：
   - 所有 `.mm` 文件、`.plist` 配置与 Cocoa 链接均严格包裹在 `if(APPLE)` 与 `#ifdef Q_OS_MACOS` 内，对 Windows 与 Linux 产物零影响。
