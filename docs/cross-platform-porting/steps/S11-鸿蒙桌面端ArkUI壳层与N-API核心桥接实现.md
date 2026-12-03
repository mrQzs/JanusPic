# S11：鸿蒙桌面端 ArkUI 壳层与 N-API 核心桥接实现

## 元信息
- **步骤编号**：`S11`
- **所属里程碑**：`Milestone M4：三端 UI 壳层与系统生态集成`
- **前置依赖**：`S05`、`S06`、`S07`、`S08`
- **后续依赖**：`S12`
- **预计影响范围**：
  - 鸿蒙 Stage 应用工程（新增目录 `harmony/`）：`harmony/AppScope/app.json5`、`harmony/entry/src/main/module.json5`、`harmony/entry/hvigorfile.ts`、`harmony/entry/oh-package.json5`、`harmony/entry/src/main/ets/`（`entryability/`、`pages/`、`components/`、`bridge/`）、`harmony/entry/src/main/resources/`
  - N-API C++ 桥接层（新增）：`harmony/entry/src/main/cpp/CMakeLists.txt`、`JanusNapiModule.cpp`、`NapiCoreHost.{h,cpp}`、`NapiCanvasRenderer.{h,cpp}`、`NapiPluginBridge.{h,cpp}`、`NapiAiBridge.{h,cpp}`
  - 原有核心层与构建系统适配：`CMakeLists.txt`（新增 `JANUS_HEADLESS_CORE_ONLY` 与 OHOS 工具链参数）、`cmake/toolchains/ohos.cmake`（新增）、`base/`、`plugin-sdk/`、`core/`、`libs/imgkernel/`、`libs/ai/`、`plugins/CMakeLists.txt`（`JANUS_PLUGINS_HEADLESS`）、`ui-kit/include/janus/uikit/ThemeTokens.h`（设计令牌导出供 ArkTS 复用）

---

## 1. 目标

1. **确定并落地鸿蒙桌面系统 UI 技术方案与分阶段核心演进路线**：正式采用 **ArkUI / ArkTS Stage 模型原生桌面壳层 + `<XComponent>` (`OH_NativeWindow`) Vulkan/GLES3 渲染画布 + N-API C++ 核心桥接**；底层核心采用**“阶段 A：无头 QtCore/QtGui（交叉编译至 OHOS NDK，禁用 `QtWidgets`）快速打通业务复用 → 阶段 B：中长期逐步剥离 Qt 依赖演进为纯标准 C++20 内核”**的双阶段演进架构。
2. **完成桌面级 Stage 多窗口与高还原度 UI 壳层构建**：按 `ui-kit/include/janus/uikit/ThemeTokens.h` 的双套主题令牌（绿白浅色 & 红黑深色）在 ArkTS 中实现主看图窗（`MainAbility`）、图库浏览器（`BrowserAbility`）、双页阅读（`DualPageAbility`）、图片对比、设置页及声明式插件参数面板（`PluginParamSheet`）。
3. **打通 `<XComponent>` 零拷贝原生画布与异步 N-API 桥接**：将 `S06` 产出的 `PyramidRenderer` 瓦片调度、`DisplayColor` HDR/ICC 管线与 `residency` 着色器直接对接至 `OH_NativeWindow*`（Vulkan / OpenGL ES 3.0，含 CPU Buffer 兜底），确保 ArkTS 主线程零解码阻塞。
4. **解决鸿蒙沙箱、URI 持久化授权与 W^X 签名合规问题**：适配 `PhotoViewPicker`/`DocumentViewPicker` URI 授权体系、沙箱内 SQLite/缓存/模型目录，并将 28 个内置插件与 `libonnxruntime.so`（NNRt EP）纳入 HAP 统一签名分发。

---

## 2. 改动范围

| 模块 / 文件路径 | 关键符号 / 目标 | 改造类型 | 说明 |
|---|---|---|---|
| `CMakeLists.txt` & `cmake/toolchains/ohos.cmake` | `JANUS_HEADLESS_CORE_ONLY`、`JANUS_PLUGINS_HEADLESS` | 新增 / 修改 | 支持跳过 `ui/`、`app/`、`shell/` 与 `QtWidgets` 依赖，仅编出无头核心、AI 与纯算法插件库（`aarch64-linux-ohos` / `x86_64-linux-ohos`） |
| `base/`、`plugin-sdk/`、`core/`、`libs/imgkernel/`、`libs/ai/` | `janus-base`、`janus-plugin-sdk`、`janus-core`、`janus-imgkernel`、`janus-ai` | 适配 | 修复 musl libc / OHOS NDK 头文件兼容（`CrashHandler_ohos.cpp` 对接 HiLog/DFX、`PerfProcessSampler` 对接 `/proc`、AI 使用沙箱线程/NNRt） |
| `plugins/CMakeLists.txt` & 各纯算法引擎 | `JANUS_PLUGINS_HEADLESS` 目标 | 适配 | 将 28 个插件的纯算法引擎导出至 N-API 插件桥，跳过依赖 `QWidget`/`PluginDialogHost` 的弹窗文件 |
| `ui-kit/include/janus/uikit/ThemeTokens.h` | `ThemeTokens` 导出脚本/JSON | 扩展 | 增加构建期导出 `theme-tokens.json` 至 ArkTS 资源层，保证鸿蒙端配色、圆角、字号与 Windows/macOS/Linux 100% 同源 |
| `harmony/entry/src/main/cpp/`（新增） | `libjanus_napi.so`、`NapiCoreHost`、`NapiCanvasRenderer`、`NapiPluginBridge` | 新增 | 实现 N-API 模块初始化、`QCoreApplication` 后台事件泵、`OH_NativeWindow` Vulkan/GLES3 渲染、图片解码与插件参数 Schema 执行 |
| `harmony/entry/src/main/ets/`（新增） | `EntryAbility.ets`、`MainViewerPage.ets`、`BrowserPage.ets`、`DualPage.ets`、`PluginParamSheet.ets` | 新增 | ArkTS Stage 多Ability界面、`<XComponent>` 手势/键鼠交互、状态栏/缩略图虚拟列表、设置页与图库协同 |
| `harmony/entry/src/main/module.json5` | 权限、文件类型关联 `skills`、`abilities` | 新增 | 声明图像文件打开 `skills`（支持 15+ 格式）、`READ_IMAGEVIDEO` 等权限及多窗口能力配置 |

---

## 3. 实施细节

### 3.1 UI 技术选型与“双阶段核心演进”充分论证

| 评估维度 | 方案 A：ArkUI/ArkTS Stage + `<XComponent>` + N-API + 两阶段 Core（采用） | 方案 B：强行全量编译社区 Qt-for-OHOS QWidget QPA |
|---|---|---|
| **系统与生态融合** | 一等公民接入鸿蒙桌面多窗口胶囊栏、平行视界、HarmonyOS Sans 字体、System FilePicker 沙箱持久化 URI、分布式拖拽、`.hap` 分发规范 | 社区 QPA 缺少桌面标准窗口装饰、触控板/手势习惯、FilePicker URI 授权集成困难 |
| **图形与私有 ABI 风险** | `<XComponent>` 直接持有 `OH_NativeWindow*` 对接原生 Vulkan/GLES3，彻底摆脱对 `Qt6 6.10.1 EXACT GuiPrivate` (`QRhiWidget`) 在 OHOS 上的 ABI 依赖 | `GuiPrivate` / `QRhiWidget` 在非官方 Qt-for-OHOS 移植版上极易崩溃或缺失 Vulkan 交换链支持 |
| **研发周期与复用平衡** | `janus-core` / `janus-base` / `janus-plugin-sdk` / `libs/imgkernel` / `libs/ai` 经 `S04`–`S08` 已 100% 脱离 `QtWidgets`，仅需交叉编译无头 `QtCore`/`QtGui` 即可复用 95% 核心代码与全套解码器 | QSS 主题与自绘 `TitleBarHitTest` 在非标准 QPA 上仍需大量踩坑调优 |
| **长期架构健康度** | 先以无头 QtCore/QtGui 快速交付（阶段 A），再逐步将 `QImage`/`QString` 等替换为纯 C++20 抽象（阶段 B），平滑消减 HAP 安装包体积 | 永远强绑定非官方 Qt 移植版补丁维护 |

**阶段划分说明**：
- **阶段 A（本次 `S11` 交付基线）**：使用鸿蒙 NDK (LLVM Clang + musl libc) 交叉编译静态/精简**无头 Qt 6（仅含 `QtCore`、`QtGui`（`-no-widgets -no-opengl` 或仅启用软件图像/字体/色彩空间核心 + `offscreen` 最小 QPA）、`QtSvg`、`QtSql`、`QtNetwork`、`QtConcurrent`）**，通过 `libjanus_napi.so` 完整挂载 `janus-core`、`libs/imgkernel`、`libs/ai` 与纯算法插件。
- **阶段 B（中长期渐进演进）**：在 `S11` 建立的 N-API 隔离边界内部，依次将 `base`（`QString`/`QSettings` → `std::string`/TOML-INI）、`core`（`QImage` → 轻量 `JanusPixelBuffer` + `liblcms2` 替换 `QColorSpace`）剥离 Qt，最终实现零 Qt 运行时的纯标准 C++20 鸿蒙核心（包体缩减 >25 MB），且 ArkTS UI 壳层与 N-API 契约无需推翻重写。

### 3.2 ArkTS Stage 模型与高还原度桌面界面架构

1. **Stage 模型 Ability 与多窗口组织 (`harmony/entry/src/main/ets/`)**：
   - `MainAbility`（`MainViewerPage.ets`）：主看图窗口，配置 `window.setWindowDecorVisible(false)` / `setWindowLayoutFullScreen(true)` 保留系统三键胶囊与自定义金属质感顶栏（`MetalBar` 对应组件），中央全尺寸承载 `<XComponent id="janusCanvas" type="surface" libraryname="janus_napi">`，底部叠加状态栏、悬浮全屏工具条与边缘翻页提示。
   - `BrowserAbility`（`BrowserPage.ets`）：文件浏览与图库管理窗，使用 ArkUI `WaterFlow` / `Grid` 懒加载虚拟化缩略图（`LazyForEach` + N-API 异步缩略图流水线）、左侧文件夹/库位置面板与右侧 EXIF 信息面板，复刻 `FileBrowserWindow` 全部筛选与多选批量操作。
   - `DualPageAbility` & `ComparePage`：使用双 `<XComponent>` 联动视口或单画布多视口着色器渲染，分别支持双页漫画阅读（含封面单页模式）与 2/4 图同步缩放对比。
   - **视觉一致性保障**：构建期从 `ui-kit/include/janus/uikit/ThemeTokens.h` 抽取生成 `theme-tokens.json`，ArkTS `ThemeManager` 直接读取绿白浅色与红黑深色两套色板、圆角与间距常量；遵循 `AGENTS.md` UI 极简与无障碍规范，不加多余次要文字，为图标按钮补充 `accessibilityText`。

2. **交互与手势路由**：
   - 在 `<XComponent>` 外层绑定 ArkUI `PinchGesture`（双指缩放）、`PanGesture`（画布拖拽）、`TapGesture`（双击适应/1:1）、`onMouse`（滚轮缩放/右键上下文菜单）与 `onKeyEvent`（方向键翻页、`Ctrl`/`Meta` 快捷键），将增量坐标与事件直接通过同步轻量化 N-API 接口（如 `viewportUpdateTransform(...)`）送入 `NapiCanvasRenderer`，保证 60/120 Hz 跟手帧率。

3. **声明式插件参数面板 (`PluginParamSheet.ets` + `NapiPluginBridge`)**：
   - 在鸿蒙端，28 个插件以纯逻辑模式编入 `libjanus_napi.so`（跳过 `QWidget` 弹窗）：
     - 面向无弹窗命令（如 `auto-enhance`、`redeye`、无损旋转）：ArkTS 菜单/工具栏直接调用 `executePluginCommand(commandId)`，通过 `ICoreContext` / `IEditOperation` 更新文档并刷新画布。
     - 面向带参数调节插件（如 `color-adjust`、`filters`、`frame`、`watermark`、`mosaic`、`resize`、`ai-matting`、`ai-upscale`、`ai-inpaint`、`ocr`）：插件向 `NapiPluginBridge` 注册结构化 **UI Descriptor Schema**（JSON 描述控件类型 `slider | toggle | enum | color | cropRect | point2d | file`、取值范围、默认值及实时预览标识），ArkTS `PluginParamSheet` 通用组件动态渲染原生滑块与预览对照，并将参数变更回传 C++ 触发 `imgkernel` / `ai` 异步预览及撤销栈入栈。

### 3.3 N-API 核心桥接与 `<XComponent>` 原生渲染管线 (`libjanus_napi.so`)

1. **线程模型与 `QtCore` 事件循环桥接 (`NapiCoreHost`)**：
   - **严禁阻塞 ArkTS JS 主线程**：N-API 初始化时创建一个专用的 C++ **Janus Host Thread**（运行 `QCoreApplication` 最小事件循环，承载 `CoreContext`、`DocumentSession`、`DirectoryNavigator`、`FrameCache`、`QTimer` 与信号槽）。
   - ArkTS 通过 Promise 调用 N-API 方法（`openFile`, `navigateNext`, `loadThumb`, `applyEdit`, `runAiInference`）时，`NapiCoreHost` 通过 `QMetaObject::invokeMethod(..., Qt::QueuedConnection)` 将请求投递到 Host Thread（重度解码/AI 则再派发至 `QThreadPool`），完成后通过 `napi_threadsafe_function` 回调至 ArkTS UI 线程更新状态。

2. **`<XComponent>` (`OH_NativeWindow`) 零拷贝渲染管线 (`NapiCanvasRenderer`)**：
   - 监听 `OH_NativeXComponent_Callback` 的 `OnSurfaceCreated` / `OnSurfaceChanged` / `OnSurfaceDestroyed` 生命周期：
     - **首选 Vulkan / OpenGL ES 3.0 路径**：从 `OH_NativeWindow*` 创建 Vulkan `VkSurfaceKHR`（`VK_OHOS_surface`）或 EGL `EGLSurface`（GLES 3.0）；直接复用 `S06` 产出的 `PyramidRenderer` 瓦片四叉树调度结果、`DisplayColor` 单次 ICC/HDR 转换（含零拷贝 COW 保护）以及 `ui/resources/shaders/residency.{vert,frag}` 对应的 SPIR-V / ESSL 3.00 着色器完成瓦片纹理上传与多级合成渲染，渲染帧在独立 Render Thread 驱动，满足 60/120 Hz 流畅缩放和平移。
     - **CPU Buffer 兜底路径**：当虚拟机或特殊显卡不支持 Vulkan/GLES3 时，通过 `OH_NativeWindow_NativeWindowRequestBuffer` + `NativeWindowFlushBuffer` 将 `PyramidRenderer` 合成的 RGBA8888 帧缓冲直接拷贝提交至系统合成器，确保 100% 可用。

### 3.4 鸿蒙系统生态、沙箱文件访问与安全合规适配

| 能力领域 | 鸿蒙原生 API / NDK 方案 | 关键约束与工程处理 |
|---|---|---|
| **沙箱文件访问与 URI** | `@ohos.file.picker` (`PhotoViewPicker` / `DocumentViewPicker`) + `fileUri` + `ohos.file.fs`；`OH_FileUri_GetPathFromUri` | 鸿蒙沙箱禁止直接遍历用户任意未授权系统目录；用户打开单图或文件夹（通过 `DocumentViewPicker.select({ selectMode: FOLDER })`）后，持久化授权 URI（`persistPermission`），供 `DirectoryNavigator` 浏览同目录与 `LibraryIndexStore` 索引；内部缓存/数据库映射至 `context.filesDir` / `context.cacheDir` |
| **文件关联与打开入口** | `module.json5` `skills` 声明 `ohos.want.action.viewData` 与 `uris` (`image/*`, `general.image`, `.jxl`, `.heic`, `.avif`, `.raw`, `.psd`, `.exr`) | `MainAbility.onCreate(want)` / `onNewWant(want)` 解析传入 `want.uri`（等价 macOS `QFileOpenEvent`），经 N-API 打开文档并激活前台窗口 |
| **色彩管理** | `@ohos.display` + OHOS ColorManager NDK 获取屏幕色域（sRGB / Display P3 / BT.2020） | 构造 `S05` 定义的 `DisplayScreenDescriptor`（填入 `screenId`），注入 `S06` 的 `core/src/platform/harmony/DisplayColor_ohos.cpp` 驱动实时 ICC/广色域对齐 |
| **壁纸 / 分享 / 回收站** | `@ohos.wallpaper`、`@ohos.app.ability.want` / 系统分享、`@ohos.file.fs` / 媒体库删除接口 | 对接 `S05` 系统能力契约，不支持的能力项（如旧版无全局锁屏壁纸接口）在菜单优雅隐藏 |
| **系统缩略图与截屏** | `@ohos.multimedia.mediaLibrary` / ImageKit（视频首帧）；`@ohos.screenshot` / 屏幕捕获权限申请 | 截图能力受 `ohos.permission.CUSTOM_SCREEN_CAPTURE` / 系统安全提示制约，无权限时展示引导提示 |
| **28 个插件与 AI 安全合规** | 全部纯算法插件及 `libonnxruntime.so`（含 NNRt EP）随 HAP `libs/arm64-v8a/` 打包并随主包统一签名 | **严禁**运行时从可写沙箱下载可执行 `.so` 或任意 `fork/exec`（规避 W^X 拦截）；`ModelStore` 仅允许下载 SHA-256 校验的 `.onnx` 纯数据模型；AI 推理优先走鸿蒙受限独立子进程能力或沙箱内带内存配额保护的隔离推理线程（`S07`） |
| **崩溃与日志** | `HiLog`（`OH_LOG_Print` 接入 `janus::base::Logger`）+ 鸿蒙 DFX `hiAppEvent` 崩溃事件订阅 | 替代 Breakpad，应用再次启动时自动导出最近一次原生崩溃堆栈至诊断页 |

---

## 4. 验证方式

1. **OHOS NDK 交叉编译与符号检查**：
   - 使用 OHOS SDK 工具链（`aarch64-linux-ohos`）执行 `cmake -DJANUS_HEADLESS_CORE_ONLY=ON -DJANUS_PLUGINS_HEADLESS=ON` 编译 `janus-base`、`janus-plugin-sdk`、`janus-core`、`janus-imgkernel`、`janus-ai`、纯算法插件与 `libjanus_napi.so`。
   - 运行 `readelf -d libjanus_napi.so` 验证无 `libQt6Widgets.so`、无 X11/Wayland 库依赖；运行 `python -B scripts/check-dependencies.py` 验证层边界未破坏。
2. **核心单测与 N-API 桥接自动化测试**：
   - 将无 UI 依赖的核心测试子集（`tBaseSuite` 核心、`tCoreSuite` 解码/色彩/金字塔、`tImgKernel`、`tAiSuite` 夹具、纯算法插件引擎测试）推送至鸿蒙桌面真机或模拟器 via `hdc shell` 运行，确保全部解码器（TIFF/HEIF/JXL/RAW/EXR/PSD）与 `DisplayColor` 零拷贝断言通过。
   - 在 DevEco Studio / `hvigorw` 测试套（Hypium XTS / ArkTS Unit Test）中验证 `NapiCoreHost` 异步并发打开/切换图片、URI 持久化权限校验、`PluginParamSheet` Schema 往返及 `<XComponent>` Surface 创建/销毁生命周期无内存泄漏（连续切换 200 次高清图片 RSS 稳定）。
3. **真机桌面体验与安全审计**：
   - 在鸿蒙 PC 真机上验证双窗缩放、触控板捏合缩放、双套主题色彩还原、`.onnx` 模型下载校验与 NNRt/CPU 抠图推理、沙箱外未授权路径拒绝行为符合安全审计要求。

---

## 5. 回滚方案

1. **阶段 A 内部渲染路径回退**：
   - 若 `<XComponent>` Vulkan/GLES3 驱动在特定鸿蒙硬件/模拟器版本出现渲染异常，可通过配置项或编译开关一键切换至 `OH_NativeWindow_NativeWindowRequestBuffer` CPU 内存直写合成路径，保证图像显示正确性。
2. **AI 推理隔离降级**：
   - 若目标设备 NNRt EP 驱动不兼容或系统子进程能力受限，自动按 `S07` 策略回退至沙箱内隔离线程 + ARM64 NEON CPU EP（并限制大图输入分辨率防 OOM）。
3. **双阶段解耦可逆性**：
   - 阶段 B 向纯 C++20 内核替换 QtCore/QtGui 类型时按模块逐个推进，并通过接口适配层保持阶段 A N-API 导出面稳定；任何单个模块重构出现回归时可立即回退至阶段 A 对应目标。
4. **Windows / macOS / Linux 零干扰**：
   - 鸿蒙新增工程全部隔离在 `harmony/` 目录及 `if(OHOS)` / `#ifdef Q_OS_OHOS` 分支内，对现有三端代码零污染。
