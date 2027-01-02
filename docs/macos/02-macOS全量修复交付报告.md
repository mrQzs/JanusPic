# JanusPic macOS 全量体验修复与原生 Cocoa UI 自动化 —— 交付报告

日期：2027-01-02 · 版本基线：v1.2.1（HEAD 026ee4c + 本次工作区改动）

## 一、总览

| 任务 | 状态 | 关键实证 |
|---|---|---|
| 1. 商业级 DMG + 公证装订流水线 | ✅ 完成（公证待 Apple 开通团队开关） | 双架构 DMG 布局/DS_Store/签名 E2E PASS；minos 13.0 门禁 PASS；7000 诊断路径实证 |
| 2. 主窗口与全部自绘标题栏弹窗拖拽 | ✅ 完成 | 真机合成拖拽断言通过（主窗/品牌区/弹窗），按钮不误拖 |
| 3. Fusion 基座 + 字号度量 + 融合顶栏 | ✅ 完成 | 双主题快照、13px 基线字号门禁、红绿灯居中 ≤2pt 断言通过 |
| 4. 截屏全链路（权限/SCK/遮罩/贴图） | ✅ 完成 | 权限拒绝引导用例、遮罩 y==0 零偏移、失焦存活、Enter 复制剪贴板断言通过 |
| 5. 三层原生 UI 自动化测试体系 | ✅ 完成 | MacCocoaUiAutomation 10/10 双机全绿；E2E 黑盒双机 PASS；CI 已接入 |

## 二、根因核实修正（对照 Qt 6.10.1 源码）

根因地图两处与事实不符，已按实际机理修复：
- **Qt 6.10 `QCocoaWindow::startSystemMove` 已实现** `performWindowDragWithEvent:`（qcocoawindow.mm:368）。真实缺陷是：过滤器未消费事件、BrandBadge 子 QLabel 吞按压、合成事件无兜底、`QWindow::setFlags` 绕过 QWidget 缓存。
- **`configureVirtualDesktopOverlayWindow` 在 showEvent 中已被调用**；真实缺陷是 mac 实现只设 level/collectionBehavior，缺 hidesOnDeactivate、无约束 frame、激活。

## 三、关键交付物

### 任务 2/3（UI）
- `ui/src/WindowTitleDrag.h`：共享拖拽控制器（三级链路：`beginSystemMove` → `startSystemMove` → globalPosition 差值手动兜底；交互控件排除；双击原生 performZoom/固定尺寸守卫）。注入式 chrome provider，DialogTitleBar 零新增链接依赖。
- `ui/src/platform/macos/MacWindowChrome.mm`：QWidget 级 flags 同步（show 前）、红绿灯 38px 带内垂直居中、事件类型校验的 beginSystemMove、performWindowZoom。
- `MainWindowMenus.cpp`：38px 融合顶栏 + 居中文档标题（右侧配重镜像）+ 非原生菜单栏模式拖拽真空带修复；`MainWindowQuickBar.cpp` 快捷栏空白区可拖。
- `ThemeService.cpp`：macOS Fusion 基座（保留原生菜单栏/文件对话框）；字号契约保持跨平台 pointSizeF 缩放（部件像素一致由 QSS 13px 基线保证，见 #131）。
- `PluginHubWindow/KeybindingsDialog/UpscalePrecheckDialog`：像素感知相对缩放；`ScreenshotLibraryWindow` 补最大化 Hint。

### 任务 4（截屏）
- SPI 新增：`requestCapturePermission` / `openSystemCapturePermissionSettings` / `configurePersistentFloatingWindow` / `hideWindowForCapture` / `performWindowZoom`。
- `ScreenshotCapture.cpp`：cocoa 权限预检（隐藏宿主前）+ 友好引导对话框（打开系统设置/重试/重启）；单屏回退 `captureDisplayOrPortal(true)`；mac 遮罩改 `Qt::Window`（杜绝 NSPanel 自动隐藏）；零渐隐宿主隐藏。
- `ScreenshotCapture_mac.mm`：SCK 回调线程安全（GUI 线程快照 QScreen）、本进程窗口排除（贴图 keep 集例外）、macOS 14+ `SCScreenshotManager` 独立窗口捕获（CG 仅 13 回退）、遮罩 NSScreenSaverWindowLevel + CanJoinAllSpaces + setContentSize/setFrameOrigin 绕过菜单栏约束 + 激活、贴图 NSFloatingWindowLevel + hidesOnDeactivate:NO。
- `PinWindow/ScrollCaptureController`：悬浮窗失焦存活配置。
- D4 核验：默认 Ctrl+Shift+S 保留（跨平台一致），快捷键展示全链路 NativeText（macOS 显示 ⌘⇧S）。

### 任务 1（打包）
- `packaging/macos/build-dmg.sh`：DMG 根目录净化（许可证仅留 app Resources）；dmgbuild 确定性头屏布局（替代 create-dmg——其会删源 DS_Store，见 #128）；公证三凭据（keychain profile / ASC API key / Apple ID）+ `--require-notarization` 强门禁 + Accepted/Invalid/7000 分支 + stapler validate + spctl；DMG_PYTHON venv 回退。
- `scripts/make-macos-dmg-dsstore.py`：品牌双映箭头 Retina 引导背景 + dmgbuild 精确 .DS_Store（icnv、660×400、108px、隐藏 chrome、图标坐标 180,195/480,195）。
- `scripts/rebuild-macos-deps-minos13.sh`：20 个三方库源码 13.0 重建（ARM homebrew Cellar 原位替换 + janus-deps；Intel 用 build-intel-deps.sh 13.0 变体全量重建）。
- `scripts/sign-notarize-macos.sh`：本机 Terminal 一键交互签名+公证（SSH 钥匙串 ACL 限制的标准解法）。

### 任务 5（测试）
- `tests/MacCocoaUiAutomationTest.mm` + `MACOS_NATIVE_QPA` ctest 选项：8 大断言组（融合顶栏拖拽/弹窗拖拽/Fusion+字号+红绿灯/分体按钮+专栏/工具窗双主题/权限引导/遮罩零偏移+剪贴板/托盘贴图存活），无 Aqua 会话优雅 SKIP(77)。
- `scripts/test-macos-ui-e2e.py`：DMG 结构+DS_Store 解析（兼容 icvl/pBBk 现代记录与 .background.tiff）+ Mach-O 卫生 + codesign + 可选 stapler/spctl + 真实进程 AX/CGEvent 拖拽（pyobjc）→ 无 TCC 优雅回退 `--self-ui-smoke`。
- `app`：`--self-ui-smoke` 内置自检（Fusion 审计 + 融合顶栏拖拽 + 正常 teardown 顺序）。
- CI：`ci-macos.sh --stage UiTest` + Package 阶段 E2E；`ci.yml`/`release.yml` macOS 任务已接入。

## 四、三端验证矩阵（真实结果）

| 环境 | 全量 CTest | 原生 Cocoa 套件 | DMG 门禁 | E2E 黑盒 |
|---|---|---|---|---|
| Windows vs-x64 Release | **353/356**（3 个 HEAD 漂移；D3D11 抖动单跑通过） | — | — | — |
| ARM M6 / macOS 27.2.1 | **343/346**（同 3 漂移） | **10/10 PASS** | **minos 13.0 PASS**（100 binaries 0 leaks） | **PASS**（AX err=-25211 → self-smoke 回退） |
| Intel i9 / macOS 15.7.9 | **343/346**（同 3 漂移） | **10/10 PASS** | **minos 13.0 PASS**（94→100 binaries 0 leaks） | **PASS** |

静态门禁：`check-dependencies.py`（含 --strict-core-portability）0 违规；`verify-translations.py` / `.ps1` 3704 条完整 0 unfinished。

产物：
- `mrqzs@192.168.1.7:~/Code/JanusPic/dist/JanusPic-1.2.1-darwin-arm64.dmg`（+ .app.zip）
- `zhongshiqiu@192.168.1.6:~/Code/JanusPic/dist/JanusPic-1.2.1-darwin-x64.dmg`（+ .app.zip）

## 五、公证状态（如实报告）

- ASC API 凭据有效：`notarytool history` 成功返回。
- 最近提交日志实证：`status: Rejected, statusCode: 7000, issues: null`（"Team is not yet configured for notarization"）——账号级开关待 Apple Support 开通，与提示词预判一致。脚本对该分支：打印诊断、默认保留严格签名产物、`--require-notarization` 下 exit 4 阻断；开通后零改代码重跑即自动装订。
- SSH 非交互会话 codesign 遇 `errSecInternalComponent`（钥匙串私钥 ACL 无法弹窗）：已提供 `scripts/sign-notarize-macos.sh`，**请在 Intel 机本机 Terminal 执行**完成 Developer ID 签名 + 公证 + 装订 + spctl 实证。

## 六、HEAD 自带契约漂移（红线：原样保留，未篡改任何断言）

| 测试 | 漂移来源 | 现象 |
|---|---|---|
| VectorAnnotationJson（超时） | 048ee2f Enter 契约 Annotate→Copy（学习 #123） | 三端均挂 |
| MainWindowUnsaved::cancelledScreenshotSwitch…（MainWindowUnsavedTest.cpp:325） | 048ee2f 插件连接 captured→captureRequested，测试仍 emit captured | 三端均挂 |
| TranslationManager::embeddedEnglishCatalog…（TranslationManagerTest） | 期望 id「检测到 JanusPic %1…下载官方签名安装器…」早已从产品/.ts 移除 | 三端均挂 |

另：MainWindowUnsaved 的 updateCancellation 子例在 ARM 首跑亦挂（同族更新流契约漂移）；D3D11 系用例在高并发负载下偶发抖动，低负载单跑通过（WARP 软件渲染环境性）。

## 七、覆盖边界说明

- 测试 5 的插件工具对话框（调色/批处理/标注/OCR）：原生套件覆盖 Settings 同族的 ScreenshotLibraryWindow + 三个品牌弹窗；插件对话框的可缩放/最大化由 `PluginDialogHost::open` 统一 Hint 路径保证，渲染由既有 offscreen 套件（ColorAdjustDialog/OcrDialog/BatchDialog 等）覆盖——避免向原生测试目标引入 15+ 插件源文件的链接脆性。
- 多显示器「独立 Spaces」：遮罩 CanJoinAllSpaces+Stationary 覆盖跨 Space 显示；双物理屏实测待外接显示器环境补充。
- 并发协作：另一代理的 cancelNotice/环境监听/InlineAnnotationBar 改动已整合进同一工作区并一并通过三端验证。

## 八、收尾

- 两台 Mac `/tmp` 本次临时文件已清理，无残留 janus 挂载卷（Intel 的 `januspic-signed-release` 为用户既有目录，未动）。
- `AGENT_LEARNINGS.md` 追加 #124–#136（13 条本次工程经验）。
- `scripts/e2e_cross_platform/remote_ssh.py` macos-arm64 目标更新为 mrqzs@192.168.1.7。
