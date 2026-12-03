# S10：Ubuntu-Linux 端 UI 壳层与 X11/Wayland 生态适配

## 元信息
- **步骤编号**：`S10`
- **所属里程碑**：`Milestone M4：三端 UI 壳层与系统生态集成`
- **前置依赖**：`S05`、`S06`、`S08`
- **后续依赖**：`S12`
- **预计影响范围**：
  - 应用入口与桌面元数据：`app/CMakeLists.txt`、`app/src/main.cpp`、`app/resources/com.janus.JanusPic.desktop.in`（新增）、`app/resources/januspic-mime.xml`（新增）
  - 宿主 UI 壳层：`ui/CMakeLists.txt`、`ui/src/{MainWindow.cpp,ApplicationTray.cpp,TrayController.cpp,TrayFlyoutPanel.cpp,FileAssociation.cpp,WallpaperSetter.cpp,UpdateInstaller.cpp,PrintPreviewDialog.cpp,ThemeService.cpp,WindowsFileExplorerController.cpp}`、新增 `ui/src/platform/linux/*.cpp`
  - UI-Kit：`ui-kit/CMakeLists.txt`、`ui-kit/src/ScreenshotCapture_linux.cpp`、`ui-kit/src/ThemeTokens.cpp`
  - 基础与核心平台桥接：`base/src/{SingleInstanceGuard.cpp,AutostartManager_linux.cpp,GlobalHotkeyManager_linux.cpp,CrashHandler_linux.cpp,PerfProcessSampler_linux.cpp}`、`core/src/{SystemThumbnailer_linux.cpp,VideoThumbnailer_linux.cpp}`
  - 构建基线：`CMakeLists.txt`、`CMakePresets.json`、`tests/CMakeLists.txt`

---

## 1. 目标

1. **落地 Ubuntu Linux 端 UI 技术选型与 X11/Wayland 双协议自适应方案**：基于 **Qt6 Widgets + QRhi Vulkan/OpenGL + X11/Wayland Portal & SNI 生态适配**，在 Ubuntu 24.04（默认 Wayland 会话）与传统 X11 / KDE / XFCE 桌面环境中实现完整、无撕裂、支持分数缩放的原生体验，同时保持与 Windows/macOS 共享同一套 `ui/` 和 `ui-kit/` 代码。
2. **攻克 Wayland 安全隔离导致的五大经典痛点**：解决 Wayland 下无边框窗口拖动缩放、单实例焦点激活 (`xdg-activation`)、系统托盘与浮窗定位 (`StatusNotifierItem`)、桌面截屏 (`xdg-desktop-portal` + PipeWire) 以及后台剪贴板权限限制。
3. **完成 `S05` 系统集成接口的 Linux FreeDesktop 落地**：覆盖 `.desktop` / `xdg-mime` 文件关联、`org.freedesktop.FileManager1` 文件管理器精准选中、GNOME/KDE 壁纸切换、XDG Autostart 三态管理、CUPS 打印状态探测、`libffmpeg`/`GStreamer` 视频缩略图与 `/proc` 性能采集。
4. **解决 Ubuntu 24.04 系统 Qt 6.4 与上游 Qt 6.10.1 (`GuiPrivate`) 的双基线兼容问题**。

---

## 2. 改动范围

| 模块 / 文件路径 | 关键符号 / 目标 | 改造类型 | 说明 |
|---|---|---|---|
| `app/resources/com.janus.JanusPic.desktop.in` & `januspic-mime.xml` | Desktop Entry & MIME 注册 | 新增 | 注册 `image/*` 及 `image/jxl`、`image/avif`、`image/heic`、`image/x-exr`、`image/vnd.adobe.photoshop` 等 MIME 类型与 `--browse` 动作 |
| `app/src/main.cpp` | 单实例激活、`XDG_RUNTIME_DIR`、`resolveBuiltinPluginsDir()` | 修改 | 支持 Wayland `xdg-activation` token 透传激活主窗口；定位 `<exeDir>/plugins` 及 `/usr/lib/januspic/plugins` |
| `base/src/SingleInstanceGuard.cpp` | `QLockFile`、`QLocalServer` 路径 | 修改 | Linux 下优先使用 `QStandardPaths::RuntimeLocation` (`$XDG_RUNTIME_DIR`) 替代共享 `/tmp`，消除多用户抢占隐患 |
| `ui/src/MainWindow.cpp` | `setupFramelessWindow()`、标题栏拖动与边缘缩放 | 修改 | 接入 `QWindow::startSystemMove()` 与 `QWindow::startSystemResize(edges)`，同步兼容 X11 与 Wayland CSD 无边框窗口 |
| `ui/src/{ApplicationTray.cpp,TrayFlyoutPanel.cpp}` | `TrayFlyoutPanel::popup()`、`SetForegroundWindow` | 修改 | Wayland 下检测 `trayIconGeometry` 无效时不强行坐标定位浮窗，改用标准 SNI 右键 `QMenu` 或安全屏幕边缘锚定 |
| `ui/src/platform/linux/`（新增） | `FileAssociation_linux.cpp`、`WallpaperSetter_linux.cpp`、`FileReveal_linux.cpp`、`PrintStatus_linux.cpp` | 新增 | `xdg-mime` / `mimeapps.list`、`gsettings`/KDE D-Bus、`org.freedesktop.FileManager1.ShowItems`、CUPS IPP 状态 |
| `ui-kit/src/ScreenshotCapture_linux.cpp` | `IScreenCaptureBackend` Linux 实现 | 新增 | X11（`xcb` 窗口栈枚举 + `grabWindow`）与 Wayland（`org.freedesktop.portal.Screenshot` / `ScreenCast` + PipeWire）双模截屏 |
| `base/src/{AutostartManager_linux.cpp,GlobalHotkeyManager_linux.cpp,CrashHandler_linux.cpp,PerfProcessSampler_linux.cpp}` | XDG Autostart、XGrabKey/Portal、`Crashpad`、`/proc` | 新增 | `~/.config/autostart/*.desktop`、X11 `xcb_grab_key` + Wayland Portal `GlobalShortcuts`、`/proc/self/{statm,io}` |
| `core/src/{SystemThumbnailer_linux.cpp,VideoThumbnailer_linux.cpp}` | FreeDesktop 缩略图、FFmpeg/QtMultimedia 视频封面 | 新增 | 遵循 XDG Thumbnail Spec (`~/.cache/thumbnails`)，使用 `libavformat`/`libavcodec` 或 `QMediaPlayer`/`QVideoSink` 提取视频帧与元信息 |
| `ui/CMakeLists.txt` & `CMakeLists.txt` | `Qt6::DBus`、Wayland/X11 条件探测 | 修改 | 在 Linux 上按需链接 `Qt6::DBus`、`XCB::XCB` / `X11`、`PkgConfig::PipeWire`（可选）与 `JANUS_ENABLE_QRHI_WIDGET` 策略 |

---

## 3. 实施细节

### 3.1 UI 技术选型论证：Qt6 Widgets + QRhi Vulkan/OpenGL + Portal/SNI 适配

| 评估维度 | 方案 A：Qt6 Widgets + QRhi Vulkan/OpenGL + Portal/SNI（采用） | 方案 B：GTK4 / libadwaita 重写 | 方案 C：强制回退 `QT_QPA_PLATFORM=xcb` |
|---|---|---|---|
| **复用度与成本** | 直接复用全部 `ui/`、`ui-kit/` 与 28 个插件 UI，仅补齐 Linux 系统适配器 | 需全量重写所有界面与 `ImageView` | 短期省事，但丧失 Wayland 原生分数缩放（125%/150% 模糊）、触控与未来 Ubuntu 移除 XWayland 兼容性 |
| **图形渲染** | 经 `S06` 在 X11/Wayland 统一走 `QRhi::Vulkan` / `OpenGL` + `PyramidRenderer` | 需用 GTK GSK / Vulkan 从零重构 | XWayland 下混合 DPI 渲染存在模糊和同步开销 |
| **安全合规** | 原生接入 `xdg-desktop-portal`（支持 Ubuntu AppArmor / Flatpak / Snap 沙箱） | 原生支持 Portal | X11 截屏与全局监听在纯 Wayland 会话下直接失效 |

**Qt 版本基线策略（解决 Ubuntu 24.04 系统 Qt 6.4 差异）**：
- Ubuntu 24.04 官方源默认 Qt 为 `6.4.2`（不含 Qt 6.7+ 才正式稳定的 `QRhiWidget`）。
- 采取**双发行基线**：
  1. **官方主力构建（AppImage / CI / 便携包）**：使用 Qt 6.10.1+（Linux `gcc_64` 官方安装或自编包）随 AppImage 捆绑完整闭环，启用 `JANUS_ENABLE_QRHI_WIDGET=ON`（Vulkan/OpenGL RHI）。
  2. **系统包兼容构建（`.deb` 若强制依赖系统 Qt 6.4）**：由 `S01`/`S06` 提供 `-DJANUS_ENABLE_QRHI_WIDGET=OFF -DJANUS_REQUIRE_EXACT_QT_PATCH=OFF` 与 CMake 放宽版本下限（`find_package(Qt6 6.4 REQUIRED ...)`），自动跳过 `QRhiWidget`/`GuiPrivate` 而运行在 `QOpenGLWidget` + `PyramidRenderer` 路径上，保障两条路径均能编译且行为完整。

### 3.2 X11 与 Wayland 双协议适配核心设计

1. **无边框窗口与自定义窗控 (`MainWindow.cpp`)**：
   - Wayland 协议禁止应用读取或设置自身全局屏幕坐标，且不存在 Win32 `WM_NCHITTEST`。
   - 保留 `Qt::FramelessWindowHint`（或通过配置可选启用系统标题栏），并在 `MainWindow` 鼠标事件过滤器中复用 `TitleBarHitTest` 纯几何判定结果：
     - 命中 `TitleHit::Caption` 按下拖动时，调用 `windowHandle()->startSystemMove()`，交由 Mutter/KWin 合成器接管拖拽（自动获得边缘吸附与多屏分数缩放过渡！）。
     - 命中窗口边缘（`Left`/`Right`/`Top`/`Bottom` 及四角）按下时，映射为 `Qt::Edges` 并调用 `windowHandle()->startSystemResize(edges)`。
     - 同步检查 `WindowGeometryPolicy`：在 Wayland 下忽略无意义的绝对位置恢复（`restoreGeometry` 仅安全恢复窗口宽高与最大化状态，防止坐标偏移告警）。

2. **单实例激活与 `$XDG_RUNTIME_DIR` 安全 IPC (`SingleInstanceGuard.cpp` & `main.cpp`)**：
   - 将 Linux 默认 `QLockFile` 与 `QLocalServer` Socket 路径从共享 `/tmp` 迁至 `QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation)`（即 `$XDG_RUNTIME_DIR/JanusPic/`，权限 `0700` 归属当前用户，无 `/tmp` 占坑安全风险；无 `XDG_RUNTIME_DIR` 时回退当前逻辑）。
   - **Wayland 窗口激活 (`xdg-activation`)**：当副实例唤起已运行主实例时，主实例单独调用 `raise()`/`activateWindow()` 会被 GNOME Mutter 拦截并仅弹出“窗口已就绪”通知。在副实例通过 `QLocalSocket` 发送 `LaunchRequest` 前，若处于 Wayland 环境且具备有效 `QWindow` 或由桌面启动注入了 `XDG_ACTIVATION_TOKEN` 环境变量，则将该 Token 随 `JPS4` 协议透传给主实例，主实例调用 `qputenv("XDG_ACTIVATION_TOKEN", token)` 后执行 `window.requestActivate()` / `raise()`，实现合法焦点切换。

3. **系统托盘与浮窗面板 (`ApplicationTray.cpp` & `TrayFlyoutPanel.cpp`)**：
   - Ubuntu GNOME 默认不内置传统托盘图标（需用户安装 AppIndicator 扩展或依赖 Ubuntu 自带的 `ubuntu-appindicators`），KDE Plasma 原生支持 `StatusNotifierItem` (SNI)。
   - `TrayController` 检测 `QSystemTrayIcon::isSystemTrayAvailable()`：在不支持托盘或无图标几何信息的 Wayland 会话中，`TrayLifecycleCoordinator` 禁止把关闭窗口直接隐藏成“找不到入口的幽灵进程”（即 `effectiveResidencyCapable()` 正确返回 `false` 而执行正常退出并给出状态提示）。
   - 当 SNI 可用但 `QSystemTrayIcon::geometry()` 返回空矩形时（Wayland 标准行为），`TrayFlyoutPanel` 避免基于 `QCursor::pos()` 错位弹出 `Qt::Popup` 抢占失败，改为在设置中支持切换“标准原生 SNI 上下文菜单（`QMenu` 经 D-BusMenu 由系统面板稳定定位弹出）”。

4. **双模截屏实现 (`ui-kit/src/ScreenshotCapture_linux.cpp`)**：
   - 运行时通过 `QGuiApplication::platformName()` 判断会话协议：
     - **`xcb` (X11)**：保留 `QScreen::grabWindow(0)` 多屏合并逻辑；使用 `xcb_query_tree` + `_NET_CLIENT_LIST_STACKING` + `_NET_WM_NAME` + `_NET_FRAME_EXTENTS` 实现与 Win32 `nativeWindowAtCursor()` 等价的外部窗口自动吸附高亮。
     - **`wayland`**：由于 Wayland 合成器禁止客户端截屏，`grabDesktop()` 调用 **XDG Desktop Portal `org.freedesktop.portal.Screenshot`** D-Bus 接口（`Screenshot` 方法，设置 `interactive = false` 直接抓取全屏或 `interactive = true` 交由系统确认授权后返回临时 PNG URI），拿到图像后立即进入 JanusPic 自研的高 DPI 区域选区与标注流程（`ScreenshotCapture` + `plugins/screenshot`），兼顾隐私授权与标注体验；若用户选择连续区域/窗口捕获模式，预留 `org.freedesktop.portal.ScreenCast` + PipeWire 流接入点。

5. **Wayland 剪贴板后台限制处理**：
   - 在 `MainWindowEditAndFileOps.cpp` 与 `TrayController.cpp` 中，针对 Wayland 仅允许焦点窗口访问剪贴板数据的特性，增加 `QGuiApplication::platformName() == "wayland"` 探测：失焦时不强行轮询读取剪贴板内容，避免合成器拒绝日志刷屏；用户触发“粘贴图片”时若主窗口刚获焦，通过短暂事件循环刷新读取最新 `QMimeData`。

### 3.3 `S05` 外壳 SPI (`platform-spi`) 的 Linux FreeDesktop 落地

以下实现注入 `S05` 定义的 `platform-spi/include/janus/spi/UiShellPlatformSpi.h` 契约，并与 `S04` 的 `base`/`core` SPI 配合，统一放在各模块 `src/platform/linux/` 目录：

| 系统功能 & SPI | 对应源码模块 | Linux 原生实现方案 | 降级与边界处理 |
|---|---|---|---|
| **文件关联 (`IFileAssociationService`)** | `ui/src/platform/linux/FileAssociation_linux.cpp` | 安装期部署 `com.janus.JanusPic.desktop` 与 `januspic-mime.xml`；运行时读取 `~/.config/mimeapps.list`（优先）并调用 `xdg-mime query default <mime>` 探测当前默认应用，调用 `xdg-mime default com.janus.JanusPic.desktop <mime>` 设为默认 | 诊断页按 `image/jpeg`, `image/png`, `image/jxl`, `image/avif` 等 MIME 类型逐项展示真实关联应用名（从 `.desktop` 的 `Name[zh_CN]` / `Name` 字段解析） |
| **壁纸与锁屏 (`IWallpaperService`)** | `ui/src/platform/linux/WallpaperSetter_linux.cpp` | 探测 `$XDG_CURRENT_DESKTOP`：GNOME/Ubuntu 调用 `gsettings set org.gnome.desktop.background picture-uri` 与 `picture-uri-dark`；KDE Plasma 调用 D-Bus `org.kde.PlasmaShell.evaluateScript`；XFCE 调用 `xfconf-query`；`supportsLockScreen()` 返回 `false` | 未知桌面环境提示并打开系统外观设置或返回明确错误码 |
| **文件管理器定位 (`IHostShellService`)** | `ui/src/platform/linux/FileReveal_linux.cpp` | 调用 D-Bus `org.freedesktop.FileManager1` 的 `ShowItems([uri], "")`（Nautilus、Dolphin、Nemo、Thunar 均支持打开目录并精准高亮文件） | D-Bus 服务不可用时回退 `QDesktopServices::openUrl(parentDir)` |
| **系统分享 (`IShareService`)** | `ui/src/platform/linux/ShareService_linux.cpp` | `isSupported()` 依据桌面 Portal 能力或返回 `false`，无原生系统级 ShareSheet 时隐去 Windows 专属分享项 | 保持 UI 极简无无效报错 |
| **全局热键 (`IGlobalHotkeyService`)** | `base/src/platform/linux/GlobalHotkeyManager_linux.cpp` | X11 下通过 `xcb_grab_key` 监听特定修饰键组合（处理 `NumLock`/`CapsLock` 掩码变体）；Wayland 下探测 `org.freedesktop.portal.GlobalShortcuts` (v1) 并异步注册，老版本 Portal 不可用时返回 `false` 并在设置页清晰提示原因 | 不静默伪装成功 |
| **开机自启 (`IAutostartService`)** | `base/src/platform/linux/AutostartManager_linux.cpp` | 遵循 XDG Autostart 规范管理 `~/.config/autostart/com.janus.JanusPic.desktop`，解析 `Exec=` 与 `Hidden=`/`X-GNOME-Autostart-enabled=`，精确映射 `Absent / EnabledHere / StaleOrForeign` 三态 | 写后回读校验，权限受限时返回 `false` |
| **缩略图与视频 (`ISystemThumbnailProvider` / `IVideoThumbnailProvider`)** | `core/src/platform/linux/{System,Video}Thumbnailer_linux.cpp` | 读取并按规范写入 `~/.cache/thumbnails/{normal,large}/<md5>.png`；视频缩略图与元信息优先通过 `libavformat`/`libavcodec`（或 `QMediaPlayer` + `QVideoSink` 离屏抓取首帧 + `QMediaMetaData` 读取时长/分辨率/码率）实现 | 损坏文件返回空并安全释放 |
| **打印与字体 (`IPrinterStatusService`)** | `ui/src/platform/linux/PrintStatus_linux.cpp` & `ThemeTokens.cpp` | 打印状态通过 `libcups` (`cupsGetDests` + `printer-state-reasons`) 识别 `media-empty`/`offline`/`jam`；字体族优先 `"Noto Sans CJK SC"`, `"Source Han Sans SC"`, `"Ubuntu"`, `"DejaVu Sans"`，依赖 Fontconfig 渲染 | 无 CUPS 时静默回退 `QPrinterInfo` 基础检查 |
| **崩溃与性能 (`ICrashReporter` / `IProcessPerfSampler`)** | `base/src/platform/linux/{CrashHandler,PerfProcessSampler}_linux.cpp` | Crashpad Linux ELF 转储至 `~/.local/share/JanusPic/crashes`；`PerfProcessSampler` 读取 `/proc/self/statm`、`getrusage` 与 `/proc/self/io` | `/proc/<pid>/io` 无权限时优雅降级仅报内存与 CPU |

---

## 4. 验证方式

1. **X11 与 Wayland 双会话自动化测试**：
   - 在 Ubuntu 24.04 构建环境下运行全量 `ctest`（`QT_QPA_PLATFORM=offscreen`）。
   - 在 CI / 本地同时启动 `Xvfb`（X11）与 `weston --backend=headless-backend.so` / `cage`（无头 Wayland 合成器）运行 GUI 核心测试：
     - 验证 `MainWindow` 无边框启动、`startSystemMove`/`startSystemResize` 路径不崩溃、Vulkan/OpenGL RHI 画布或软件画布首帧正常呈现。
     - 验证 `SingleInstanceGuard` 在 `$XDG_RUNTIME_DIR` 创建唯一 Socket 锁，副实例携带路径唤醒主实例并验证退出码与标签页打开结果。
2. **D-Bus 与桌面集成测试**：
   - 借助 `dbus-run-session` 测试 `AutostartManager` 三态生成与清理、`FileAssociation` `mimeapps.list` 读写往返、`org.freedesktop.FileManager1` 请求格式与 `ScreenshotCapture` Portal 调用错误码边界（拒绝授权/取消截图场景）。
   - 在实体 Ubuntu 24.04 GNOME Wayland 桌面手测验证：托盘 SNI 图标显示、150% 分数缩放下图像锐利无模糊、截图 Portal 授权后标注流程、视频文件夹缩略图加载以及图片设壁纸即时生效。

---

## 5. 回滚方案

1. **显示协议运行时兜底**：
   - 若用户遇到极少数老旧显卡驱动或 Wayland 合成器兼容故障，可通过环境变量或设置项“兼容模式（X11/XWayland）”提示或以 `QT_QPA_PLATFORM=xcb` 启动回退至 X11 路径，无需重新编译。
2. **RHI 与 Qt6.4 编译期兜底**：
   - 提供 `-DJANUS_ENABLE_QRHI_WIDGET=OFF` 与 `-DJANUS_ENABLE_PORTAL_SCREENSHOT=OFF` 开关，当目标发行版缺少 `libpipewire` 或新版本 `Qt6::GuiPrivate` 时，可无缝降级为 `QOpenGLWidget`/软件画布与传统截屏路径。
3. **系统集成可插拔隔离**：
   - `FileAssociation` / `WallpaperSetter` / `GlobalHotkeyManager` 的 Linux 实现均具备独立探测失败返回（`false` / `{}`），任一桌面环境 D-Bus 接口缺失均不会影响看图、浏览、AI 与编辑核心功能。
