# JanusPic macOS 端全量体验修复与原生 Cocoa UI 自动化测试 —— AI 深度执行提示词

> **使用方法**：可将下方 `=== 提示词正文开始 ===` 至 `=== 提示词正文结束 ===` 之间的全部内容直接投喂给开启了 `/boost` 或 `/teamwork` 的编码 Agent 执行。文档已预先完成全仓源码级取证，精确锁定了每一处缺陷的文件路径、行号与底层 Cocoa / ScreenCaptureKit / Gatekeeper 机理。

---

`=== 提示词正文开始 ===`

## 角色与核心使命

你是一名精通 **macOS AppKit / Cocoa 窗口系统、Qt 6.10 (`QCocoaWindow` / `QMacStyle` / `Fusion` / QSS)、ScreenCaptureKit 与 TCC 隐私权限体系、Apple Developer ID 代码签名与 `notarytool` 公证装订（Notarization & Stapling），以及 macOS 原生 UI 自动化测试（Qt Test Cocoa QPA + `AXUIElement` / `Quartz.CGEvent`）** 的首席跨平台桌面客户端架构师。

当前 **JanusPic (`v1.2.1`)** 在 Windows 端体验已高度成熟，但在 **macOS 真机实测**中暴露出 **4 类严重影响可用性与商业交付品质的系统性问题**，同时暴露出既有 CTest 因强制运行在 `QT_QPA_PLATFORM=offscreen` 下而完全漏检 Cocoa 真机缺陷的测试盲区：

1. **安装包（DMG）形态粗糙且签名后仍被系统拦截打不开**：
   - `.dmg` 挂载打开后没有商业级 macOS 安装引导界面，根目录散落文件像普通解压缩文件夹一样；
   - 虽然已用 `Developer ID Application` 签名，但因缺少 Apple 公证装订（Notarization + Stapling），从浏览器下载带 `com.apple.quarantine` 属性后双击显示“无法打开 / Apple 无法验证是否包含恶意软件”，必须手动去「系统设置 → 隐私与安全性」点“仍要打开”才能启动。
2. **主窗口及自绘标题栏弹窗完全无法鼠标拖动**：
   - 放行安全性打开软件后，鼠标按住主窗口顶部标题栏（以及自绘无边框对话框标题栏）无法拖动窗口位置。
3. **macOS 端 UI 布局视觉与 Windows 端不一致，且核心「截图」功能完全不可用**：
   - 界面控件尺寸、字号比例、分裂按钮（如「截图 ▾」）、顶部融合标题栏留白与弹窗控制按钮表现和 Windows 版明显割裂；
   - 点击「截图」或按截图快捷键在 macOS 上完全无法正常截图（不弹系统录屏权限申请、遮罩错位/自动消失或直接报错失败）。
4. **缺少真正的 macOS 原生 UI 自动化测试体系**：
   - 现有 `tests/CMakeLists.txt` 在 macOS 上将所有 UI 用例跑在 `QT_QPA_PLATFORM=offscreen` 下，`isCocoaPlatformActive()` 恒为 `false`，从未真正测试过 `NSWindow` 拖拽、`QMacStyle`/QSS 布局、`NSPanel` 截屏遮罩与打包后 `.dmg` / `.app` 的黑盒交互。

你的任务是：**在不破坏 Windows / Linux 既有功能与任何现有单测断言红线的前提下，彻底根治上述全部 macOS 问题，并落地一套可在双架构物理 Mac 真机及 GitHub Actions CI 上稳定运行的 macOS 原生 UI 自动化测试体系，最终产出全套可验证闭环。**

---

## 零、工程红线与执行环境约束（最高优先级，违反即判定失败）

1. **必须先读准则与历史教训**：
   - 开工前必读仓库根目录 `AGENTS.md` 与 `AGENT_LEARNINGS.md`（尤其重点研读 `#88`、`#99`、`#100`、`#105`、`#108`、`#109`、`#110`、`#111`、`#112`、`#113`、`#114`、`#115`）。
   - 修复过程中新发现的任何 Cocoa / ScreenCaptureKit / Notarization / 自动化测试陷阱，必须在收口时追加记录至 `AGENT_LEARNINGS.md`。
2. **测试完整性红线（`AGENTS.md` 铁律）**：
   - **严禁修改、注释、跳过或放宽 `tests/` 下任何既有测试断言预期值**；所有新增行为必须通过新增测试用例与平台回归断言验证，同时保证 Windows 本地 CTest 与双端 macOS CTest 全绿。
   - 若发现历史遗留且与本次修改无关的测试冲突（如 `VectorAnnotationJsonTest.cpp:1835`），按 `AGENTS.md` 第 3 条原样保留并如实报告，不得篡改断言。
3. **架构与静态门禁**：
   - 严格遵守 `cmake/dependency-boundaries.json` 单向依赖边界（`app → ui → ui-kit → core → plugin-sdk → base`，平台 ObjC++ 代码一律通过 `base/include/janus/spi/` SPI 接口下沉至各模块 `src/platform/macos/*.mm`，严禁在跨平台 `.cpp` 中散落裸 `#import <AppKit/...>`）。
   - 改动任何 `qtTrId(...)` 文案后必须同步更新 `translations/januspic_en_US.ts`，并跑通：
     - `python scripts/check-dependencies.py`（0 例外）
     - `python scripts/verify-translations.py`（0 缺失 / 0 unfinished）
4. **物理真机验证矩阵**：
   - **Windows 主工作区**：`d:\Code\JanusPic`（Shell 为 Windows PowerShell 5.1，禁止使用 `&&` / `||`，使用 `;` 并检查 `$LASTEXITCODE`）。
   - **macOS Apple Silicon 真机 (`arm64`)**：`ssh -i ~/.ssh/keyde mrqzs@192.168.1.7`（Apple M6，macOS 27.2.1，活跃 `console` GUI 会话；注意该机工具链位于用户目录：`export PATH="/Users/mrqzs/.ashterm-tools/bin:/Users/mrqzs/homebrew/bin:$PATH"`，`CMAKE_PREFIX_PATH="/Users/mrqzs/Qt/6.10.1/macos;/Users/mrqzs/janus-deps;/Users/mrqzs/homebrew"`；缺失的 `libavif`/`onnxruntime` 可按需由 `/Users/mrqzs/homebrew/bin/brew` 补齐；收尾必须清理 `/tmp` 临时文件保持远端干净）。
   - **macOS Intel 真机 (`x86_64`)**：`ssh -i ~/.ssh/keyde zhongshiqiu@192.168.1.6`（Intel Core i9，macOS 15.7.9，具备 `Developer ID Application: Felix Raymon Voss (BD39TQXG8W)` 签名环境，且已配置好 App Store Connect API 公证环境 `~/.januspic-notary/env.sh`：`source ~/.januspic-notary/env.sh` 即可加载 `APPLE_API_KEY`、`APPLE_API_KEY_ID`、`APPLE_API_ISSUER`、`APPLE_TEAM_ID`，免钥匙串锁直接调用 `xcrun notarytool`；注：当前 Apple 服务端对团队 `BD39TQXG8W` 尚返回账号级 `statusCode: 7000 ("Team is not yet configured for notarization", issues: null)`，待 Apple Support 后台开通后同一命令即自动返回 `Accepted`）。

---

## 一、已取证的源码级根因地图（请逐项核实并精准修复，禁止治标不治本）

### 根因域 A：为什么 DMG 打开像“解压缩文件夹”，且有签名仍“打不开”？

1. **DMG 根目录文件杂乱 + SSH/CI 下跳过 Finder 视觉布局（`packaging/macos/build-dmg.sh:569-630`）**：
   - `build-dmg.sh:571-583` 将 `LICENSE`、`LICENSING.md` 以及整个 `licenses/` 文件夹直接拷入 `DMG_STAGE` 根目录（其实 `JanusPic.app/Contents/Resources/` 内早已在 `L234-243` 完整打包了上述全部许可文件！）。导致用户双击 `.dmg` 后看到的不是纯净的 `JanusPic.app ➔ Applications` 拖拽界面，而是混杂一堆文本和子目录的“解压包式文件夹”。
   - `build-dmg.sh:593-618` 在检测到 `SSH_CONNECTION`、`CI` 或非 `Aqua` 会话时自动置 `USE_SKIP_JENKINS=1`，向 `create-dmg` 传入 `--skip-jenkins`（或回退裸 `hdiutil create -srcfolder`）。`--skip-jenkins` 会**完全跳过生成 `.DS_Store` 图标视图布局、窗口尺寸（`660×400`）、隐藏 Finder 工具栏/侧边栏/路径栏、自定义拖拽背景图与图标坐标**！
2. **仅 `codesign` 未执行 Apple 公证与票据装订（Notarization & Stapling）**：
   - 从官网 `https://januspic.com` 或 GitHub Releases 下载的 `.dmg` / `.app.zip` 会被浏览器打上 `com.apple.quarantine`。在 macOS 15 Sequoia / macOS 26 Tahoe 下，**只有 Developer ID 签名但没有通过 `xcrun notarytool submit --wait` 公证并执行 `xcrun stapler staple` 的应用会被 Gatekeeper 100% 拦截**（提示“无法打开 JanusPic，因为 Apple 无法验证其是否包含恶意软件”），迫使用户进系统设置手动放行。
   - 同时需核查 `build-dmg.sh:549-567` 的公证顺序：**必须在生成 `.app.zip`（用于后台无感升级 OTA！）之前先对 `JanusPic.app` 完成公证并 `xcrun stapler staple "${STAGED_APP}"`**，然后再打包 `.app.zip` 与 `.dmg`，并对最终签名后的 `.dmg` 再次执行公证与 `xcrun stapler staple "${DMG_PATH}"`——否则用户首次通过无感升级下载 `.app.zip` 解压后若残留隔离属性同样会遇到 Gatekeeper 校验问题。
   - 此外检查所有打包进 `Contents/Frameworks` 的 Homebrew 三方 `.dylib` 的 `LC_BUILD_VERSION (minos)`：确保不会因高版本 macOS 构建机的未约束 dylib 把 `Info.plist` 的 `LSMinimumSystemVersion` 抬高到 `15.0/26.0` 导致旧系统 Finder 图标出现禁止符号 `🚫`。

### 根因域 B：为什么主窗口和无边框弹窗“完全无法拖动”？

1. **`MacWindowChromeBridge::beginSystemMove()` 写好了却全仓 0 调用（`ui/src/platform/macos/MacWindowChrome.mm:68-105`）**：
   - `MacWindowChrome.mm:82` 显式设置了 `[nswin setMovableByWindowBackground:NO];`，且开启了 `NSWindowStyleMaskFullSizeContentView` 与 Qt 6.9+ `Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint`，导致顶部的 `QNSView`（承载 `36px` 高的 `m_macTitleBar` `QToolBar`）完全覆盖原生标题栏命中区，AppKit 不再自动处理标题栏拖拽。
   - `MacWindowChrome.mm:94-105` 专门实现了调用 `[nswin performWindowDragWithEvent:[NSApp currentEvent]]` 的 `beginSystemMove()`，**但全仓没有任何一处代码调用 `chrome->beginSystemMove(...)`**！
2. **`MacTitleBarDragFilter` 与 `DialogTitleBar` 存在四重事件吞没与失步缺陷（`ui/src/MainWindowMenus.cpp:236-283`、`ui/src/MainWindow.cpp:1495-1519`、`ui/src/DialogTitleBar.cpp:68-75`）**：
   - **缺陷 B1**：`MainWindowMenus.cpp:261-269` 在 `QEvent::MouseButtonPress` 中仅调 `wh->startSystemMove()`，**既未调用 `chrome->beginSystemMove(...)`，也未 `return true` 消费事件**，事件继续冒泡进 `QToolBar` 被其内部鼠标状态机吞掉，在 Qt 6.10 Cocoa 下无法稳定拉起系统窗口拖拽。
   - **缺陷 B2**：`BrandBadge`（`ui/src/BrandBadge.cpp`）内部包含多个子 `QLabel`（图标、名称、分隔符、副标题），既未设 `Qt::WA_TransparentForMouseEvents` 也未递归挂载 `dragFilter`，用户按在左上角品牌区时 `obj` 命中子 `QLabel` 直接漏过拖拽过滤器；同时紧邻标题栏下方的 `m_quickBar` 大片空白区也无法像原生 macOS 工具栏窗口那样按住空白处拖动。
   - **缺陷 B3**：`MacWindowChrome.mm:69-74` 在 `winId()` 创建后直接对底层 `QWindow*` 调 `qwin->setFlags(desired)`，绕过了 `QWidget::setWindowFlags`，导致 `QWidget` 内部缓存的 `windowFlags` 与 `QWindow` 失步，后续 `show()` / 状态切换时易重置 `NSWindow` `styleMask`。
   - **缺陷 B4**：`MainWindowMenus.cpp:239` 判定 `nativeTitleFusion` 要求 `q->menuBar()->isNativeMenuBar() == true`，而 `MainWindow.cpp:1502` 仅判定 `if (!chrome->usesNativeTrafficLights())`——一旦处于非原生菜单栏模式，既不建 `m_macTitleBar` 也不装 CSD `eventFilter`，形成**零拖拽处理器真空带**；且所有使用 `DialogTitleBar` 的无边框对话框（`AboutDialog`、`BrandDialog`、`UpdateDialog` 等）在 macOS 上同样因裸调 `handle->startSystemMove()` 无 `performWindowDragWithEvent:` 及坐标差值兜底而无法拖动！

### 根因域 C：为什么 macOS 的 UI 布局看起来和 Windows 不一样？

1. **未启用跨平台一致的 `Fusion` 基础 `QStyle`，受 `QMacStyle` 原生 Aqua 度量干扰（`ui/src/ThemeService.cpp:62-70`）**：
   - 全仓 1,164 行精细 QSS（`ui-kit/src/ThemeStyleSheet.cpp`）是基于 Windows / 标准 Box-Model 度量调校的；但在 macOS 上 Qt 默认使用 `QMacStyle`！
   - `QMacStyle` 会强行给 `QToolButton`、`QPushButton`、`QComboBox`、`QSpinBox`、`QTabBar`、`QToolBar` 注入 Aqua 原生外边距、焦点光环与特殊子控件绘制逻辑——尤其是 `QToolButton::MenuButtonPopup`（如快捷栏核心的 **「截图 ▾」分体按钮**）在 `QMacStyle` + 自定义 QSS 混用下会出现下拉箭头命中区错位、按钮高度不一、文字挤压变形。
2. **macOS 72 DPI vs Windows 96 DPI 的 `pointSize` 字号缩水 25% 问题**：
   - Windows 逻辑 DPI 为 `96`（`9pt = 12px`），而 macOS 逻辑 DPI 固定为 `72`（`9pt = 9px`）！
   - 任何在 C++ 代码或自绘 `paintEvent` 中使用 `QFont::setPointSize / setPointSizeF`（如 `MainWindowEditAndFileOps.cpp:585` `applyFontScale`、`BrandBadge.cpp`、`ScreenshotCapture.cpp` 选区尺寸胶囊与窗口标题浮标、`InlineAnnotationBar.cpp`、`PinWindow.cpp`）以及依赖初始化前默认字体 `fontMetrics().height()` 计算边距/图标尺寸的布局，在 macOS 上都会出现比例失衡或文字偏小/偏大。
3. **顶部融合标题栏 `m_macTitleBar` 空旷割裂 & 红绿灯未垂直居中（`ui/src/MainWindowMenus.cpp:244-283`）**：
   - Windows 端顶部是一条紧凑饱满的 `38px` 品牌金属栏（左徽标 + 菜单 + 居中文档名 + 右窗控）；而 macOS 端菜单移入系统顶栏后，`m_macTitleBar` 变成了一条 `36px` 高、左边空 `78px` 放个徽标、右边整条全空的突兀色带，既没有居中显示当前图片标题/状态信息，也没有通过调整 `NSWindowCloseButton / MiniaturizeButton / ZoomButton` 约束让红绿灯在标题栏高度内精确垂直居中。
4. **弹窗最大化/缩放与无边框窗控风格分裂（`ui-kit/include/janus/uikit/PluginDialogHost.h:122-125`、`DialogTitleBar.cpp`）**：
   - 部分无边框弹窗（`AboutDialog`、`BrandDialog`、`UpdateDialog`）在 macOS 上画着 Windows 风格的右上角 `46×36` 关闭叉号，而插件工具弹窗走原生标题栏，且在 `PluginDialogHost::open()` 中事后调 `setWindowFlag(Qt::WindowMaximizeButtonHint, true)` 在 Cocoa 带父窗口 `QDialog` 上行为不一致。

### 根因域 D：为什么 macOS 上「截图」功能不可用？（5 处致命阻断）

1. **致命阻断 D1 —— 首次使用永不触发系统录屏权限弹窗，直接静默报错死胡同（`ui-kit/src/ScreenshotCapture.cpp:157,177` + `ui-kit/src/platform/macos/ScreenshotCapture_mac.mm:456-487`）**：
   - 用户点击「截图」→ `grabDesktop()` 调 `backend->captureAllDisplays()` → `ScreenshotCapture_mac.mm:472` 检查 `!hasCapturePermission()`（`CGPreflightScreenCaptureAccess() == false`）直接返回空 `{}`（**未请求权限**）！
   - 紧接着 `grabDesktop()` 第 `177` 行回退调用 `backend->captureDisplayOrPortal(false)` —— **硬编码传入了 `interactivePortalPreferred = false`**！
   - 导致 `ScreenshotCapture_mac.mm:458` 的 `if (isCocoaPlatformActive() && interactivePortalPreferred ...)` 分支**永远不会进入**！`CGRequestScreenCaptureAccess()` 从未被调用，macOS 从不弹出录屏授权提示，`JanusPic` 甚至不会出现在「系统设置 → 隐私与安全性 → 录屏与系统录音」列表里，用户永远只看到一句冰冷的 `"没有可捕获的屏幕"`！
2. **致命阻断 D2 —— `ScreenCaptureKit` 阻塞 Qt GUI 主线程 + 后台 GCD 线程违规并发读写 `QGuiApplication::screenAt` + 未排除自身进程窗口 + 旧 CG 截图 API 在 macOS 15/26 废弃（`ScreenshotCapture_mac.mm:143-277, 379-403`）**：
   - `captureWithScreenCaptureKit()` 在 Qt 主线程同步 `cv.wait_for(4s)` 阻塞等待，同时在其 GCD 异步回调线程里直接调用非线程安全的 `QGuiApplication::screenAt(...)` 与 `QScreen::devicePixelRatio() / name()`（`L181, 183, 200`），存在主线程阻塞/死锁与跨线程访问 Qt GUI 对象的数据竞争。
   - `captureWithScreenCaptureKit()` 在 `L154-160` 仅排除了 `m_excludedWindowIds`（默认为空！），**没有像 `enumerateVisibleWindows` (`L329`) 那样排除 `selfPid`（`w.owningApplication.processID == getpid()`）的窗口**！且 macOS 隐藏主窗口与收起「截图 ▾」下拉菜单存在 ~150ms Cocoa 渐隐动画，25ms 后抓屏会把尚未淡出的菜单残影或自身主窗口直接截进图里。
   - `captureWindow()` (`L385`) 仍用 `dlsym("CGWindowListCreateImage")`（该 API 在 macOS 15 Sequoia / macOS 26 SDK 中已正式标记 `obsoleted / unavailable`），在 macOS 14+ 上未优先使用 `SCScreenshotManager` + `[[SCContentFilter alloc] initWithDesktopIndependentWindow:scWindow]`（配合 `cfg.ignoreShadowsSingleWindow = !includeShadow`）。
3. **致命阻断 D3 —— `ScreenshotOverlay` / `PinWindow` / `ScrollCaptureController` 使用 `Qt::Tool` 在 Cocoa 下退化为 `hidesOnDeactivate = YES` 的 `NSPanel`，且被 macOS 顶部菜单栏强行下推偏移 25~37pt（`ScreenshotCapture.cpp:616`、`PinWindow.cpp:187`、`ScrollCaptureController.cpp:229`）**：
   - 在 macOS Cocoa 中，`Qt::Tool` 会创建 `NSPanel`，其默认属性为 **`hidesOnDeactivate = YES`**！当截图开始执行 `m_owner->hide()` 隐藏唯一的 `MainWindow`（或应用正处于菜单栏常驻 `NSApplicationActivationPolicyAccessory` 后台态且未调 `[NSApp activateIgnoringOtherApps:YES]`）时，应用失去前台激活态，`NSPanel` 截屏遮罩会**瞬间被系统自动隐藏消失**或无法接收 `Esc` / `Enter` 键盘焦点！
   - 更严重的是：`ScreenshotCapture_mac.mm:499` 的 `configureVirtualDesktopOverlayWindow` **从未被调用**（因为 `ScreenshotCapture.cpp` 仅在 `m_usePhysicalCanvas == true` 即 Windows 物理画布模式下才调用它，而 macOS 后端未填 `hasPhysicalBounds`）！结果 `ScreenshotOverlay` 普通 `show()` 时被 Cocoa `-[NSWindow constrainFrameRect:toScreen:]` **强行限制在 macOS 顶部系统菜单栏（25pt，刘海屏 37pt）下方**，而截屏原图是从屏幕 `(0, 0)` 含菜单栏抓起的，导致整个截屏画面向下错位跳动、底部被裁切、跨多显示器（`Displays have separate Spaces`）无法铺满副屏！
4. **致命阻断 D4 —— 全局截图默认快捷键与菜单栏常驻唤醒交互冲突**：
   - `Ctrl+Shift+S` 在 macOS Qt 下映射为 `⌘+Shift+S`（macOS 全系统通用的“另存为/复制文档”快捷键，极易与前台软件冲突，需核验默认预设与快捷键录制提示文案在 macOS 上清晰展示 `⌘ / ⌃ / ⌥ / ⇧`）；
   - 当主窗口关闭退居顶部菜单栏常驻（`TrayHostAdapter_mac.mm` 切换为 `NSApplicationActivationPolicyAccessory`）后触发截图、置顶贴图或「在看图器中打开」时，必须确保激活策略、窗口层级（`NSScreenSaverWindowLevel` / `NSFloatingWindowLevel`）与焦点切换严丝合缝。

---

## 二、五大工程交付任务（按序闭环实施）

### 任务 1：重塑 macOS 商业级 DMG 安装器与公证装订（Notarization & Stapling）流水线
1. **净化 DMG 根目录布局（`packaging/macos/build-dmg.sh`）**：
   - 保持所有开源许可证完整内置于 `JanusPic.app/Contents/Resources/`（`LICENSE`、`LICENSING.md`、`licenses/`），**停止向 `DMG_STAGE` 根目录堆放散落的 `LICENSE`、`LICENSING.md` 和 `licenses/` 文件夹**，确保用户打开 `.dmg` 时窗口内仅呈现清爽对称的 **`JanusPic.app`**（左，`x=180, y=195`）与 **`Applications`** 快捷方式（右，`x=480, y=195`）。
2. **无头确定性 `.DS_Store` 与 Retina 安装引导背景生成（不依赖 Finder AppleScript）**：
   - 新增纯 Python 脚本（如 `scripts/make-macos-dmg-dsstore.py` 或内置于打包脚本），生成含品牌视觉质感（优雅双映箭头引导背景 `.background/background@2x.png` + `background.png`，带 `Drag JanusPic to Applications / 将 JanusPic 拖入应用程序文件夹` 引导）及精确二进制 `.DS_Store`（强制 Finder 使用 `icnv` 图标视图、`660×400` 窗口大小、`108px` 图标、隐藏工具栏/侧边栏/路径栏/状态栏、锁定背景图与两个图标坐标）。
   - 确保**即使在 SSH 无头终端或 GitHub Actions CI（`--skip-jenkins`）下构建出的 `.dmg`，在真机双击挂载时也是 100% 标准商业软件拖拽安装界面**，彻底告别“像解压文件夹”。
3. **打通 Apple Notarization + Ticket Stapling 强门禁**：
   - 在 `packaging/macos/build-dmg.sh` 中支持 `--notarize`（兼容 `--notarize-profile <keychain_profile>` 默认 `JANUSPIC_NOTARY`、`APPLE_API_KEY` / `APPLE_API_KEY_ID` / `APPLE_API_ISSUER` App Store Connect `.p8` 密钥、以及 `APPLE_ID` / `APPLE_APP_SPECIFIC_PASSWORD` / `APPLE_TEAM_ID` 三种凭据注入，并增加 `--require-notarization` 发布强门禁选项）：
     1) 自底向上使用 `Developer ID Application` + `--options runtime --timestamp` + `entitlements.plist` 签名 `JanusPic.app` 内全部 Mach-O（`.dylib`、`JanusAiWorker`、`plugins/*.dylib`、`*.framework`、主程序）；
     2) 若启用公证：先将 `JanusPic.app` 打包为临时 zip 提交 `xcrun notarytool submit --wait`，通过后立即对 `JanusPic.app` 执行 **`xcrun stapler staple "${STAGED_APP}"`**，再由已装订票据的 `STAGED_APP` 生成无感升级包 `JanusPic-<ver>-darwin-<arch>.app.zip`；
     3) 生成并签名 `.dmg` 后，对 `.dmg` 提交 `xcrun notarytool submit --wait` 并执行 **`xcrun stapler staple "${DMG_PATH}"`**；
     4) 自动拉取 `xcrun notarytool log <submission_id>` 解析 JSON：
        - 若 `status == "Accepted"`：立即执行 `xcrun stapler staple`、`xcrun stapler validate` 与 `spctl -a -vvv -t exec` 校验；
        - 若 `status == "Invalid"` 或 `issues != null`（代表我们打包存在未签名 Mach-O、缺 Hardened Runtime 或缺安全时间戳等工程缺陷）：**无论是否开启 `--require-notarization`，必须打印完整 `issues` 明细并以非零退出码硬失败阻断构建**；
        - 若 `status == "Rejected"` 且 `statusCode == 7000`（Apple 账号后台尚未为该 Team 激活公证开关，`issues == null`）：清晰打印账号级 `statusCode 7000` 诊断提示；在 `--require-notarization` 下返回专用退出码阻断，在默认 `--notarize` 下保留已完成严格 `Developer ID` 签名的 `.app.zip` 与 `.dmg` 产物（一旦 Apple Support 开通该团队公证开关，零改代码重跑即自动完成装订）。
   - 核查并锁死 Mach-O `minos`（确保三方库重定位与构建均遵循 `CMAKE_OSX_DEPLOYMENT_TARGET=13.0` 或显式校验无越界）。

### 任务 2：彻底修复 macOS 主窗口与全部自绘标题栏弹窗的拖拽与双击缩放
1. **接通 `IWindowChromeBridge::beginSystemMove()` 并消除 `QWidget`/`QWindow` flags 失步（`MacWindowChrome.mm`、`MainWindow.cpp`、`MainWindowMenus.cpp`、`DialogTitleBar.cpp`）**：
   - 在 `MacWindowChrome.mm` 中：
     - 检查 `applyFramelessChrome`：避免在 `QWidget` 已创建后绕过 `QWidget` 裸改 `qwin->setFlags(...)` 导致状态失步；通过稳健的 `NSWindowStyleMaskFullSizeContentView` + `titlebarAppearsTransparent = YES` + `titleVisibility = NSWindowTitleHidden` 配置融合顶栏，并校核红绿灯按钮在顶栏高度内的垂直居中偏移。
     - 完善 `beginSystemMove`：优先取 `[NSApp currentEvent]`，当事件类型为 `NSEventTypeLeftMouseDown` 或 `NSEventTypeLeftMouseDragged` 时调用 `[nswin performWindowDragWithEvent:event]` 并返回 `true`；若在合成事件或定时器下 `currentEvent` 不满足条件，返回 `false` 交由上层平滑坐标拖拽兜底。
   - 在 `MainWindowMenus.cpp` / `MainWindow.cpp` 中：
     - 将 `BrandBadge` 内部纯展示子控件全部标记 `Qt::WA_TransparentForMouseEvents`；
     - 统一提取跨组件可复用的标题栏拖拽控制器（覆盖 `m_macTitleBar`、其内部容器、`m_brand`、非原生菜单栏模式下的 `menuBar()` 空白区，以及 `m_quickBar` 快捷工具栏的非交互空白区域！）：
       - 命中判定严格排除任何交互控件（`QAbstractButton`、`QToolButton`、`QLineEdit`、`QComboBox`、`QSlider`、`QTabBar` 标签项及菜单项）；
       - 左键按下非交互空白区时：优先调 `chrome->beginSystemMove(...)`，若未接管则调 `wh->startSystemMove()`，并同时准备基于 `globalPosition()` 的平滑手动 `window->move(...)` 兜底（当系统原生拖拽未启动而在后续 `MouseMove` 移动超过阈值时无缝拖动窗口！这既保证真机 100% 永不失灵，又让 Qt Test 自动化鼠标拖拽能确定性驱动窗口位移！）；
       - 左键双击标题栏空白区时：遵循 macOS 原生习惯调用 `[nswin performZoom:nil]`（或 `showMaximized()/showNormal()` 切换）。
   - **同步修复所有使用 `DialogTitleBar` 的无边框弹窗**（`DialogTitleBar.cpp`、`AboutDialog`、`BrandDialog`、`UpdateDialog` 等）：统一接入同一套 `beginSystemMove` + 坐标差值拖拽兜底机制，确保每一个弹窗都能顺畅拖动。

### 任务 3：统一 macOS 与 Windows 的 UI 布局、字号度量与融合顶栏视觉品质
1. **在 macOS 上启用 `Fusion` 基础样式，根除 `QMacStyle` 对自定义 QSS 的几何破坏（`ThemeService.cpp` / `main.cpp`）**：
   - 在应用初始化加载主题前（macOS 平台），设置 `QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")))`（同时保留 macOS 原生顶部屏幕菜单栏 `Qt::AA_DontUseNativeMenuBar = false` 与原生文件对话框，仅将窗口内部 Qt Widgets 绘制基座统一为与 QSS 100% 正交兼容的 `Fusion`）。
   - 逐一核对启用 `Fusion` 后的 `QToolButton`（特别是「截图 ▾」`MenuButtonPopup` 分体按钮的主按钮区与右侧下拉箭头区）、`QComboBox`、`QSpinBox`、`QTabWidget`、`QScrollBar`、`QMenu` 弹出菜单圆角与阴影，确保明镜（青白）与熔炉（红黑）双主题下与 Windows 端视觉 1:1 对齐，零文字截断、零重影。
2. **修复 72 DPI vs 96 DPI 字号与布局比例漂移**：
   - 全仓扫描所有 `setPointSize` / `setPointSizeF`（包括但不限于 `MainWindowEditAndFileOps.cpp:applyFontScale`、`BrandBadge.cpp`、`ScreenshotCapture.cpp`、`InlineAnnotationBar.cpp`、`PinWindow.cpp`、`ScrollCaptureController.cpp`、各类自定义画布浮层）：
     - 统一改为与 `ThemeStyleSheet.cpp`（基准 `13px`）一致的 **`setPixelSize` 按 `fontScalePercent` 缩放**，消除 macOS 72 DPI 下 `pointSize` 缩小 25% 的缺陷；
     - 确保 `ThemeService::apply()` 在构造 `MainWindow` 之前就已完成全局样式表与基准像素字号注入，使所有 `const int fh = fontMetrics().height();` 在 macOS 与 Windows 上算出一致的像素高度（`±1px` 以内）。
3. **打磨 macOS 融合顶栏与弹窗标题栏体验**：
   - 优化 `m_macTitleBar`（高度建议 `38px`，与红绿灯中心线精确对齐）：左侧预留原生红绿灯安全区 + `BrandBadge`，中央优雅展示当前打开文档标题（与当前缩放比例/序号，无文档时显示简洁工作台副标），消除原先“整条空荡荡”的割裂感；
   - 审查所有插件对话框（`PluginDialogHost.h`、`SettingsDialog`、`ScreenshotLibraryWindow`、`AnnotationDialog` 等）在 macOS 上的绿色全屏/缩放按钮（Zoom/+）与最大化体验，以及 `AboutDialog`/`BrandDialog`/`UpdateDialog` 无边框弹窗的窗控协调性。

### 任务 4：彻底打通 macOS 截屏工坊全链路（权限引导 + ScreenCaptureKit + 全屏无偏移遮罩 + 贴图 + 长截图）
1. **建立友好的 macOS 录屏权限预检与一键跳转引导闭环（`IScreenCaptureBackend`、`ScreenshotCapture_mac.mm`、`ScreenshotCapture.cpp`、`ScreenshotPlugin.cpp`）**：
   - 在 `IScreenCaptureBackend`（`UiShellPlatformSpi.h`）中补齐清晰的权限请求接口（如 `virtual bool requestCapturePermission() { return hasCapturePermission(); }` 与 `virtual void openSystemCapturePermissionSettings() {}`）。
   - 在 `ScreenshotCapture::beginWithOptions` **隐藏主窗口（`m_owner->hide()`）之前**先检查：若 `backend->requiresUserPermissionGrant() && !backend->hasCapturePermission()`：
     1) 先主动调用一次 `backend->requestCapturePermission()`（内部在真实 Cocoa 环境下调用 `CGRequestScreenCaptureAccess()`，首次调用会立即唤醒 macOS 系统原生录屏授权弹窗并将 `JanusPic` 注册进系统录屏权限列表！）；
     2) 若仍无权限（用户此前点过“不允许”，或 macOS 要求授权后重开应用）：**不要隐藏主窗口，也不要只弹一句不知所措的“没有可捕获的屏幕”**，而是弹出清晰友好的权限引导对话框，说明“macOS 需要开启「录屏与系统录音」权限才能截取屏幕与窗口”，并提供 **「打开系统设置 → 录屏权限」** 主按钮（调用 `[[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"]]`）与 **「已开启，立即重试 / 重启软件」** 按钮！
2. **重写 `ScreenshotCapture_mac.mm` 的 `ScreenCaptureKit` 抓屏与独立窗口捕获引擎**：
   - **严禁在后台 GCD 回调线程调用 `QGuiApplication` / `QScreen`**：在进入 `ScreenCaptureKit` 前，先在 Qt 主线程把所有 `QScreen` 的 `geometry()`、`devicePixelRatio()`、`name()` 快照为纯 C++ 结构体列表传入。
   - **彻底排除自身进程残影**：
     - 隐藏宿主窗口与弹出菜单时，在 macOS 上通过 `[NSAnimationContext beginGrouping]; [[NSAnimationContext currentContext] setDuration:0.0]; [nsWin orderOut:nil]; [NSAnimationContext endGrouping]; [CATransaction flush];` 立即无动画撤下窗口；
     - 在 `captureWithScreenCaptureKit` 过滤窗口时，**自动将所有 `w.owningApplication.processID == getpid()` 的本进程窗口（除明确标记无需排除的置顶贴图外，或叠加 `m_excludedWindowIds`）加入 `excludingWindows`**，确保 0 菜单残影、0 主窗白影！
   - **消除主线程死锁隐患**：确保等待 `SCShareableContent` / `SCScreenshotManager` 完成回调时不阻塞其所需队列（在专用高优先级并发 `dispatch_queue_t` 上驱动或在必要时适度泵送 RunLoop，超时保护清晰报错）。
   - **macOS 14/15/26 原生 `captureWindow()` 升级**：在 `@available(macOS 14.0, *)` 下优先使用 `SCShareableContent` 定位目标 `windowID` 对应的 `SCWindow*`，通过 `[[SCContentFilter alloc] initWithDesktopIndependentWindow:targetWindow]` + `SCScreenshotManager captureImageWithFilter:configuration:` 捕获高清独立窗口 RGBA 图像（精确支持 `cfg.ignoreShadowsSingleWindow = !includeShadow` 与 Retina 2x 物理分辨率），仅在 macOS 13 回退 `CGWindowListCreateImage`！
3. **根治 macOS `ScreenshotOverlay` / `PinWindow` / `ScrollCaptureController` 的 `NSPanel` 自动消失与菜单栏 25~37pt 下推错位**：
   - 在 macOS 上（无论是否开启 `hasPhysicalLayout`），`ScreenshotOverlay` 显示时**必须调用原生窗口配置桥接**：
     1) 若底层是 `NSPanel`（由 `Qt::Tool` 创建），**显式设置 `[(NSPanel*)nsWin setHidesOnDeactivate:NO]`**（或对全屏截屏遮罩在 `Q_OS_MACOS` 下改用 `Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint` 配合自定义无约束 `NSWindow` 配置），彻底杜绝 `m_owner->hide()` 或菜单栏 `Accessory` 常驻态下遮罩瞬间自动隐藏！
     2) **必须在 `overlay->show()` 之后**设置：
        - `[nsWin setLevel:NSScreenSaverWindowLevel]`（高于 macOS 顶部菜单栏 `NSMainMenuWindowLevel = 24` 与 Dock！）；
        - `[nsWin setCollectionBehavior:(NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorStationary | NSWindowCollectionBehaviorIgnoresCycle)]`；
        - **绕过 Cocoa 菜单栏位置约束**：显式计算目标屏幕完整物理/逻辑 `NSScreen.frame`（含顶部菜单栏与刘海区，`origin` 精确对齐，注意 Cocoa 左下原点 `y` 与 Qt 左上原点 `y` 的精确换算：`cocoaY = primaryScreenHeight - qtY - qtHeight`！），直接调用 `[nsWin setFrame:unconstrainedCocoaFrame display:YES]`，确保截屏冻结画面与真实屏幕像素 **1:1 零偏移严丝合缝重合（`0px` 跳动）**！
        - 调用 `[NSApp activateIgnoringOtherApps:YES]` + `[nsWin makeKeyAndOrderFront:nil]` + `overlay->activateWindow()` + `overlay->setFocus()`，确保无论是从主窗点击、顶部菜单栏点击还是后台全局热键呼出，`Esc` 取消、`Enter` 复制、拖拽选区、11 种矢量标注、`PinWindow` 置顶贴图（同样必须 `setHidesOnDeactivate:NO` + `NSFloatingWindowLevel`，确保主窗关到菜单栏常驻以及切换到其他软件时贴图始终悬浮可见！）全部丝滑响应！
   - 同步验证 macOS 多显示器（内置 Retina `2x` + 外接 `1x/2x` 屏幕，以及 macOS 默认 `Displays have separate Spaces` 模式）、Apple Vision 内联 OCR 与截屏专栏 FTS5 后台索引、以及 `ScrollCaptureController` 的 `CGEventCreateScrollWheelEvent` 滚动长截图拼接。

### 任务 5：构建三层 macOS 原生 UI 自动化测试体系（终结 `offscreen` 盲区）
1. **第一层：CTest 原生 Cocoa QPA 自动化测试套件（`MACOS_NATIVE_QPA` + `tests/MacCocoaUiAutomationTest.cpp`）**
   - 修改 `tests/CMakeLists.txt` 的 `janus_configure_test_env`：新增 `MACOS_NATIVE_QPA` 选项——在 `APPLE` 平台上显式注入 `QT_QPA_PLATFORM=set:cocoa`（测试启动时检测当前会话是否连接 Aqua WindowServer，若处于纯无头无 GUI 登录环境则优雅 `QSKIP` 并给出明确日志，在真机桌面会话与 GitHub Actions `macos-15` GUI Runner 上 100% 实跑！）。
   - 新建 `tests/MacCocoaUiAutomationTest.cpp`（标记 `MACOS_NATIVE_QPA RUN_SERIAL`），至少覆盖以下 **8 大硬核真机 UI 自动化断言**：
     1. **主窗口融合顶栏真实拖拽测试**：在 `cocoa` QPA 下显示 `MainWindow`，分别在 `m_macTitleBar` 空白处、`BrandBadge` 子标签上、`m_quickBar` 空白处合成鼠标按下拖拽，断言 `window.pos()` 与底层 `[nswin frame].origin` 发生精确预期的 `(Δx, Δy)` 位移，而在工具按钮上按下绝不误触发窗口移动；
     2. **无边框弹窗真实拖拽测试**：打开 `AboutDialog`、`BrandDialog`、`UpdateDialog`，在 `DialogTitleBar` 上合成鼠标拖拽，断言对话框坐标精确移动；
     3. **跨平台样式与字号一致性门禁**：断言 `qApp->style()->objectName()` 为 `"fusion"`（消除 `QMacStyle` 畸变），断言 `MainWindow` / `DialogTitleBar` / `InlineAnnotationBar` 的 `fontMetrics().height()` 在 `100%` 缩放下处于标准像素区间（`15px..20px`，绝不因 72 DPI 缩水至 `11px`），断言原生红绿灯三颗按钮均可见且其中心 `Y` 坐标与 `m_macTitleBar` 中心偏差 `≤ 2.0 pt`；
     4. **工具栏「截图 ▾」分体按钮与「截屏专栏」快捷按钮几何与交互测试**：断言「截图 ▾」主触发区与右侧下拉菜单箭头区矩形互不重叠、无伪态重影，点击右侧箭头能正常弹出含「全屏截图 / 滚动长截图 / 延时截图」的菜单，点击「截屏专栏」按钮能打开可最大化/缩放的 `ScreenshotLibraryWindow`；
     5. **所有插件工具对话框可缩放/最大化与双主题渲染快照审计**：遍历打开关键工具对话框（调色、批处理、标注、OCR、设置、截屏专栏），断言均具备缩放/最大化能力且双主题（明镜/熔炉）离屏抓图无 `0×0` 空控件或越界裁切；
     6. **录屏权限被拒时的友好引导弹窗自动化测试**：设置 `JANUS_TEST_SCREEN_CAPTURE_DENIED=1` 触发截图，断言 `MainWindow` 不会被错误隐藏丢失、不会静默无响应，而是准确触发单次权限请求钩子并弹出含「打开系统设置」动作的权限引导窗；
     7. **全屏截屏遮罩 `y == 0` 菜单栏零偏移覆盖与防失焦自动隐藏测试**：向 `ScreenshotSession` 注入与当前 `QScreen` 尺寸一致的合成棋盘格桌面帧启动 `ScreenshotOverlay`，断言底层 `NSWindow` 的 `level >= NSScreenSaverWindowLevel`、`hidesOnDeactivate == NO`、遮罩顶边精确覆盖屏幕 `(0, 0)`（**未被 macOS 25~37pt 菜单栏下推哪怕 1pt！**），且在 `MainWindow` 隐藏后遮罩依然 `isVisible() && isActiveWindow()`，合成拖拽选区 + 绘制矢量矩形标注 + 按 `Key_Return` 能无损写入系统剪贴板并归档 JXL；
     8. **托盘（菜单栏 `Accessory` 常驻模式）联动与 `PinWindow` 跨驻留存活测试**：点击主窗关闭退居 macOS 菜单栏常驻（`residentForTest() == true`），触发后台截图生成 `PinWindow` 置顶贴图，断言 `PinWindow` 的 `hidesOnDeactivate == NO`、在应用失焦及主窗驻留期间持续可见，显式 `requestQuit()` 时干净回收。
2. **第二层：打包产物（`.dmg` + `JanusPic.app`）进程外黑盒 OS 级 UI 自动化验收脚本（`scripts/test-macos-ui-e2e.py`）**
   - 编写自动化验收脚本 `scripts/test-macos-ui-e2e.py`，针对打包产出的真实 `JanusPic-<ver>-darwin-<arch>.dmg` 执行端到端黑盒检验：
     1. **DMG 结构与 `.DS_Store` 视觉布局检验**：只读挂载 `.dmg`，断言卷根目录仅暴露 `JanusPic.app` 与 `Applications` 软链（无散落 `LICENSE` / `licenses/` 杂物），解析 `.DS_Store` 验证存在 `icnv` 图标视图配置、背景图 `.background/` 及图标坐标；
     2. **签名、Mach-O 卫生与 Gatekeeper 检验**：自动校验 `otool -L` 零外部路径泄漏、`LC_BUILD_VERSION` `minos` 合规、`codesign --verify --deep --strict` 通过，以及在 `--expect-notarized` 下校验 `xcrun stapler validate` 与 `spctl -a -vvv -t exec` 100% 放行；
     3. **真实进程启动与 OS 级鼠标/键盘黑盒驱动**：将 `JanusPic.app` 拷入临时目录并以隔离 `JANUS_CONFIG_DIR` 启动真实子进程，通过 macOS `ApplicationServices` (`AXUIElement`) / `Quartz.CGEvent`（若当前终端无辅助功能 TCC 权限则自动回退内置 `--self-ui-smoke` 诊断模式并输出清晰提示）读取进程窗口 `kAXPositionAttribute`，发送真实系统级鼠标按住标题栏拖拽事件，断言窗口屏幕坐标真实移动，测试快捷键与正常退出码 `0`，失败时自动保存现场截图与崩溃日志。
3. **第三层：接入 `scripts/ci-macos.sh` 与 GitHub Actions CI 流水线**
   - 在 `scripts/ci-macos.sh` 中新增 `--stage UiTest`（或整合进 `Test` / `PackageVerify` 阶段），并在 `.github/workflows/ci.yml` 与 `.github/workflows/release.yml` 的 macOS 任务中接入执行，确保今后任何破坏 macOS 窗口拖拽、UI 布局、截屏遮罩或 DMG 布局的改动在 CI 阶段即被一票否决拦截。

---

## 三、双物理 Mac 真机与本地 Windows 最终交付验收清单

在向用户汇报完成前，你**必须**依次完成以下全部实证步骤并在总结报告中给出真实命令输出摘要：

1. **Windows 本机回归零破坏**：
   - `python scripts/check-dependencies.py` → `0` 违规；
   - `python scripts/verify-translations.py` → `0` 缺失；
   - 编译 `vs-x64` Release 并跑通全部相关 CTest（`MainWindow*`、`ScreenshotCaptureTest`、`PinWindowTest`、`BrandBadgeTest`、`SettingsDialogTest`、`AppLauncherE2ETest` 等）。
2. **双端物理 macOS 真机（`mrqzs@192.168.1.7` Apple M6 `arm64` + `zhongshiqiu@192.168.1.6` Intel `x64`）全量构建与原生 Cocoa UI 自动化实跑**：
   - 两台真机 Release 完整编译 `0 error`；
   - 两台真机运行新增的 `MacCocoaUiAutomationTest`（`QT_QPA_PLATFORM=cocoa`）及全量 CTest 套件 100% 通过；
   - 运行 `scripts/test-macos-ui-e2e.py` 验证新打包的双架构 `.dmg`（含 `.DS_Store` 商业级拖拽背景布局校验、签名校验、黑盒进程启动与拖拽验证）；
   - 如 `192.168.1.6` 已配置 Apple 公证凭据（`JANUSPIC_NOTARY` Keychain Profile 或 App Store Connect API Key / Apple ID App-Specific Password），直接完成双架构 `.app` + `.dmg` 的 `Developer ID` 签名 + `notarytool` 公证 + `stapler staple` + `spctl` 零拦截实证；若走非交互 SSH 遇 Keychain 锁或尚未存入凭据，生成一键式交互签名+公证脚本并明确提示用户执行。
3. **远端与本地零垃圾残留**：清理两台 Mac `/tmp` 下所有测试临时目录与挂载卷（`hdiutil detach`），更新 `AGENT_LEARNINGS.md` 记录本次全部 macOS 工程经验。

`=== 提示词正文结束 ===`
