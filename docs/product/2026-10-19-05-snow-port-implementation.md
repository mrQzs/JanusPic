# Snow 借鉴与源码移植阶段记录

日期：2026-10-19。基于用户确认“移植源码后修改”，在现有 Qt 架构中落实本批功能。上游固定版本：[`mg-chao/snow-apps@4079db7`](https://github.com/mg-chao/snow-apps/tree/4079db7160efcf9dff2c4ba413131dbe74659bb2)。

## 本批实现

| 位置 | 用户可见变化 | 实现来源 |
| --- | --- | --- |
| 编辑 → 标注 | 底部增加“复制图片”；按原尺寸复制可见标注与底图，保留透明度，复制后继续编辑。文字输入中的 Ctrl+C 仍复制文字。 | 借鉴完成作品复制的流程，使用 JanusPic `Document::flatten` 独立实现。 |
| 编辑 → 调整尺寸 | 参数停顿后后台生成完整导出产物，显示准确字节数及相对原文件的变化；保存直接使用同一份字节，避免重复编码。参数变化立即使旧结果失效。 | 移植 Snow `encoded_artifact` 的所有权与分块复制核心，改用 Qt 临时文件及 QSaveFile 原子提交。 |
| 编辑 → 提取文字 | 明确显示缺少语言包、可用、识别中和错误状态；增加 Windows 语言组件入口与“重新检测语言包”。重新检测或失败保留编辑过的文字。 | 借鉴可用状态／恢复流程，在既有 Windows OCR 后端上独立实现；无模型下载或新联网识别。 |
| 设置 → 搜索 | 支持全角英文、忽略大小写、多词跨字段查找、下拉选项查找；按相关性定位页面和设置行，回车不关闭设置。 | 直接改编 Snow 的规范化、字段评分与多词匹配，接到现有设置组件。 |

## 第二阶段：日常工具栏布局

在第一阶段的固定日常工具栏上增加了一个可持久化的布局编辑器。用户从“日常看图”菜单进入“自定义工具栏…”，可以在可见工具和隐藏工具之间移动项目、调整顺序，或恢复默认布局。打开、浏览、上一张、下一张、缩放和编辑等日常入口仍由模型保证可达；未知项目、重复项目、旧配置中的模式／编辑／更多项目会在读取时被过滤或规范化，缺失的已知工具按稳定默认顺序补回。

布局只保存工具 ID，不保存窗口尺寸或插件参数，存储键为 `ui/dailyToolbarLayout`。恢复默认会立即重建工具栏并保留图片、编辑历史、主题、语言和其他面板偏好。实现直接改编 Snow 的布局模型，界面和 JanusPic 的 QAction 状态复用现有主窗口，不引入 Snow 的 Rust 服务或停靠框架。

第二阶段增加了 `DailyToolbarLayout` 模型测试和主窗口交互测试，覆盖默认顺序、未知／重复／旧配置迁移、可见与隐藏列表移动、必达入口、变体往返，以及编辑器打开、显示隐藏工具、排序、确认保存和重启配置读取。

## 第三阶段：右键与工具栏动作一致

画布右键菜单中的适应窗口、实际大小、放大和缩小现在直接挂载日常看图的共享 QAction。它们与视图菜单、工具栏使用同一启用状态、快捷键和触发连接；无图时右键不会留下可执行的孤立副本。保存、壁纸和属性仍按文件输出或当前图片状态单独判断。

第三阶段补充了主窗口回归用例，打开无图画布右键菜单并确认四个动作对象就是 `daily.fit`、`daily.actual`、`daily.zoomIn` 和 `daily.zoomOut`，且全部保持禁用。

## 第四阶段：剪贴板图片导出缓存

剪贴板图片粘贴现在使用带锁的 `JanusPic/clipboard/export-<时间戳>-XXXXXX` 导出目录。保存 PNG 前目录仍属于 RAII staging，写入失败或窗口流程中止会自动清理；写入成功后显式保留目录，使当前文档在粘贴函数返回后仍能读取文件。缓存每小时最多做一次清理，删除超过 7 天且没有其他进程持有锁的导出目录，正在使用的目录会跳过。

第四阶段没有改变 `Ctrl+V` 对文件 URL、位图、目录和网络图片的优先顺序，也没有把剪贴板内容直接写入用户图片目录。新增缓存模型测试覆盖保留生命周期和过期回收，主窗口测试覆盖真实位图粘贴、PNG 内容和新缓存路径。

## 第五阶段：快捷键规范化

Keybindings 插件现在把用户输入和命令声明统一转换为 Qt PortableText：`Control`／`Ctrl`、`Command`／`Cmd`、`Option`／`Alt`、`Win`／`Meta` 等别名归一，空绑定仍表示显式解绑，多键序列和孤立修饰键不会作为单个命令绑定。覆盖写入、读取、导入和冲突检测都使用同一规范化结果，因此跨平台显示文本不会绕过重复键检查。

本阶段只移植 Snow 的可移植文本核心，保留 JanusPic 现有 QAction、事件总线和 KeybindingsStore；Snow 面向 macOS 的物理键映射没有引入。Keybindings 插件和独立插件产物同步标记 GPL-3.0-or-later 并携带 Snow 来源及许可证文件。

## 第六阶段：Windows 系统分享

Windows 构建的日常看图“更多”、文件菜单和画布右键菜单现在共享一个“分享”动作。打开图片后动作启用；加载、关闭、失败或无图时保持禁用。动作通过 WinRT `DataTransferManager` 打开系统分享面板，并在数据请求回调中异步提供当前文件，同时提供文件和位图表示，兼容只接受其中一种格式的目标应用。请求队列和 deferral 会保持文件路径与异步回调存活，失败时从队列移除并向主窗口返回本地化错误；非 Windows 构建不显示没有对应系统 API 的菜单动作。

实现直接改编 Snow `windows_share` 控制器，改用 JanusPic 主窗口句柄、当前文档路径和 Qt 生命周期。新增失败安全测试覆盖无效窗口句柄、缺失文件和非抛异常路径；主窗口日常模式测试覆盖“更多”菜单入口、无图禁用和打开图片后的启用状态。分享的是当前盘上文件，尚未把未保存编辑结果编码成临时分享副本；需要分享编辑结果时仍可使用复制图像或安全另存为。

## 第七阶段：系统缩略图回退

普通图片源打不开文件或解码失败时，`ThumbnailLoader` 现在在同一后台任务中尝试 Windows Shell 的 `IShellItemImageFactory`。调用使用 `THUMBNAILONLY | BIGGERSIZEOK`，因此只接受系统真实缩略图，不会把文件类型图标当成图片；DIB 转换会处理 Shell 常见的全零 alpha，并把结果限制在 32 至 1024 像素的最长边，最后再按缩略列请求尺寸缩放。Windows 以外的平台保留空图 stub，普通解码成功时不触发 Shell 回退。

该实现移植 Snow `system_thumbnail` 的系统缩略图流程，改为 JanusPic core 的 `SystemThumbnailer` API，并复用现有 `WicRuntime::ComCallGuard`。新增 API 失败安全测试、Windows Shell 环境门和 `ThumbnailLoader` 解码失败回退测试；它不替代视频缩略图管线，也不承诺系统未安装处理器时生成缩略图。

## 第八阶段：Windows Shell 日常操作

日常看图的文件菜单、更多菜单和画布右键菜单现在共享两个 Windows Shell 动作：“用其他程序打开…”和“在资源管理器中显示”。打开图片后动作启用；加载、关闭、失败或无图时保持禁用。状态视图的“打开方式”和属性面板的“在资源管理器中显示”也走相同控制器，因此不会再从主窗口直接拼接 `rundll32` 或 `explorer.exe /select` 命令。Windows 以外的构建保留安全的 `QDesktopServices` 回退，不显示 Windows 专属菜单项。

“用其他程序打开…”调用 `SHOpenWithDialog` 并使用 `OAIF_EXEC` 让用户选择的程序立即打开当前磁盘文件；“在资源管理器中显示”在后台线程建立 STA COM，解析 Shell PIDL 后调用 `SHOpenFolderAndSelectItems`。路径不存在、COM 初始化、Shell 路径解析和资源管理器启动失败都会返回本地化错误，不阻塞 UI 线程。动作只针对当前已保存文件，未保存编辑结果仍需使用复制图像或另存为后再交给其他程序。

第八阶段新增 `WindowsShellActions` 失败路径测试（空路径、缺失文件、异步 worker 不抛异常）和主窗口动作状态测试（文件菜单、更多菜单、画布右键、打开前后启用状态及非 Windows 隐藏）。上游来源、固定提交和 JanusPic 的适配范围见 [Snow NOTICE](../../licenses/snow-apps/NOTICE.md)。

## 第九阶段：Windows 锁屏背景

Windows 构建的“设为壁纸”子菜单新增“设置为锁屏背景”，并在日常看图的更多菜单和画布右键菜单提供同一动作。动作沿用当前显示帧的完整像素保证和旋转／翻转结果；没有打开图片、图片正在加载或操作已在后台执行时保持禁用。设置过程在工作线程运行，完成后回到主窗口更新状态栏；失败会显示本地化错误，不阻塞看图操作。非 Windows 构建不显示这个系统专属入口，并由控制器返回明确的不可用结果。

控制器改编 Snow `windows_background` 的锁屏分支，去除桌面壁纸目标并使用 JanusPic 的 Qt 图像管线：将图像转换为 sRGB 的不透明 `RGBX8888`，通过 `QSaveFile` 原子写入 `QStandardPaths::AppLocalDataLocation/backgrounds/janus-lock-screen-<uuid>.png`，再在后台初始化 Windows Runtime 并调用 `LockScreen::SetImageFileAsync`。成功源文件会保留，因为 Windows 个性化设置仍引用该路径；保存或 WinRT 调用失败会删除本次产物。不会在自动化测试中调用成功分支或修改测试机锁屏。

新增 `WindowsLockScreenController` 测试只覆盖空图失败 future，以及非 Windows 的明确不可用 future；Windows 测试不会实际设置锁屏背景。上游来源、固定提交和 JanusPic 的适配范围见 [Snow NOTICE](../../licenses/snow-apps/NOTICE.md)。

## 第十阶段：大图 GPU 常驻能力边界

Snow 的 `rhi_image_window` 会在适合的完整大图上保留 GPU 纹理，并在复制、打印、壁纸和锁屏等像素外流操作需要时异步回读。JanusPic 当前仍使用 `QGraphicsView` 加分层 CPU tile 缓存，没有 QRhi 纹理生命周期、设备丢失恢复或异步回读通道，因此本阶段先建立不改变现有画布行为的能力边界：`PyramidRenderer` 公开 `GpuResidencyState`、`ReadbackSource` 和 `ReadbackResult`，当前有源图明确报告 `CpuFallback`，无源报告 `Unavailable`；回读优先从完整的 512 像素以内 CPU tile 缓存组装，缓存不完整时返回可诊断失败，调用方继续使用现有完整源图／编码路径。

新增 `PyramidRenderer` 回读测试覆盖无源、缓存不完整、完整 tile 精确回读及原始色彩空间／高位深像素。真正的 GPU 常驻需要后续单独接入 QRhi 视口、纹理驻留、异步 readback、请求代际和设备丢失回退，不能把当前 QGraphicsView 的 CPU 缓存误报为 GPU 常驻。

调整尺寸保留小图“粗略估算”，完整编码完成后另显示“实际体积”。编码尚未完成或失败时，导出按钮不可用并显示原因。工作预算上限为 6400 万目标像素、估算 768 MiB 工作内存，超限明确提示减小尺寸。该限制作用于导出准备，不是整套看图器的解码上限；工作内存是保守估算，不是操作系统强制配额。

临时产物由共享所有者清理；关闭对话框会取消任务并丢弃后续结果，插件卸载时等待工作线程退出。保存使用原子提交，失败不会先清空已有目标；不允许把导出副本写回当前源文件。PNG 保留透明度；JPEG/WebP 沿用原来的白底合成行为。缩放后恢复源色彩空间，再按选项转换为 sRGB。

## 第十一阶段：独立 QRhi 常驻实验宿主

为后续把大图画布接入 QRhi 保留一个可验证的实验边界，新增内部 `RhiResidencyWidget`，但暂不接入 `ImageView` 或 `MainWindow`。宿主默认使用 Qt 的 Null backend，因此可以在离屏测试中验证 tile 上传、代际、纹理回读和 CPU 保留副本；没有可用 GPU 资源时，回读明确报告 `CpuFallback`，不会把 CPU 缓存误报成 GPU 常驻。

宿主保留 RGBA8 CPU tile，覆盖 `releaseResources()` 和设备丢失时的回退；OpenGL、Metal、Vulkan、Direct3D 11/12 后端只建立显式选择和回退边界，硬件异步回读仍待真正接入画布时实现。QRhi 类型隐藏在实现文件中，`Qt6::GuiPrivate` 固定到项目使用的 Qt 6.10.1，并只作为 `janus-ui` 的私有链接依赖。

新增 `RhiResidencyWidget` 测试覆盖无 tile、代际递增、CPU 回读、Null backend 上传／回读和切换硬件后端的 CPU 回退。该阶段验证了接口和生命周期，不宣称 CI 已覆盖真实 GPU 驱动或设备丢失。

## 第十二阶段：跨屏幕窗口恢复

移植 Snow `persistedwindowgeometry` 的逻辑坐标序列化、尺寸限制和主屏兜底，接入主窗口会话。新增 `ui/windowGeometryPolicy` JSON 保存普通窗口位置、尺寸、最大化和全屏状态，继续写入 Qt 的 `ui/windowGeometry` 二进制快照；JSON 缺失或损坏时读取旧快照，Qt 快照中的全屏状态也继续保留。窗口首次显示时才施加最大化／全屏，并再次检查当时的屏幕布局；静默托盘启动后直接退出不会覆盖尚未恢复的会话。命令行显式全屏优先于已保存的普通状态，全屏恢复同时隐藏菜单、工具栏和状态栏。普通窗口的实际移动／缩放尺寸单独记忆，避免 Windows 自绘非客户区在最大化后让 Qt 的普通尺寸扣减边框、反复保存后发生缩小。

尺寸先满足最小值再受可用屏幕上限约束；完全离屏的窗口按轴移动到主屏，保留仍在范围内的坐标。Janus 比上游的“任意相交就保持”多做一层标题栏可达性检查，避免只剩一像素边缘或底部可见时无法拖回窗口。无有效屏幕时只进行基本尺寸保护；非整数、越界尺寸、非法最大化标记和会产生整数溢出的坐标均拒绝读取。

新增纯策略测试覆盖多屏保留、四个方向离屏、标题栏不可达、尺寸上限／最小值冲突、空屏幕、异常 JSON 和极端坐标扩展。主窗口测试覆盖旧快照回退、最大化普通尺寸保存、全屏恢复与 chrome、命令行全屏优先以及未显示托盘会话保护。Qt 6.10.1 离屏平台在退出最大化时会使用自身的旧平台矩形，因此离屏测试检查 QWidget 的普通尺寸快照，实际还原后的窗口尺寸另用 Windows 原生平台验证；不能用离屏通过替代真实多显示器／混合 DPI 验收。

上一阶段提交 `15b17d4` 的 [远端 CI](https://github.com/mrQzs/JanusPic/actions/runs/39188398489) 已完成，Debug、Release 和依赖边界三个任务全部通过。

## 第十三阶段：真实纹理绘制与异步源像素读回

独立 `RhiResidencyWidget` 现在用 QRhi 图形管线、顶点／片段着色器绘制图像，按视口比例居中适配。保留一份直通 alpha 的 RGBA8 源纹理；片段着色器先对各采样点预乘 alpha，再进行双线性插值，避免透明像素中隐藏的 RGB 在缩放边缘产生色边，也避免为显示再常驻第二份完整纹理。Qt ShaderTools 在构建时把着色器编译为资源，CI 同步安装该模块；OpenGL 着色器目标为 GLSL ES 300／桌面 330。

源图读回通过带请求 ID、源代际和完成状态的异步接口交付，返回完整源纹理像素并恢复色彩空间、DPI 和 DPR。此处的异步指调用与结果通过事件循环分离；Qt 6.10.1 的 `QRhiWidget` 在帧结束时仍可能等待 GPU，尚未实现完整的大图后台传输。截图接口只接受已显示并初始化的控件，用于验证实际绘制结果，不能替代源图输出；这也避开该 Qt 版本重复隐藏截图时的设备／资源不一致问题。取消、换图和销毁会使旧请求失效；隐藏／未初始化时明确返回 CPU 保留副本；请求数、读回字节数和等待时间均有限制。Qt 驱动未回调的结果对象必须保留到设备销毁之后，不能在取消或超时时直接释放仍可能被驱动引用的地址。

状态名改为 `TextureResident`／`RhiTexture`，另行报告实际后端、适配器和是否物理 GPU，避免把 Null 或 D3D11 WARP 软件纹理标成硬件加速。Windows CI 另设原生 D3D11 WARP 测试，检查真实绘制和读回；本机物理显卡验证单独记录。默认离屏测试仍覆盖不依赖真实显卡的生命周期边界。

本阶段仍是独立宿主，没有切换主窗口的生产画布，也没有释放文档、编辑历史或缓存中的 CPU 源像素。下一步先统一复制／打印／壁纸的完整编辑源输出，再把纹理绘制接入 `ImageView` 的缩放、平移、朝向和浮层；大图瓦片、跨所有者的 CPU 释放以及真实设备丢失恢复仍不能因本阶段通过而宣称完成。

## 许可和分发

直接移植文件保留 mg-chao 版权、固定来源提交、GPL-3.0-or-later 标记及修改说明。JanusPic 原有 Apache 许可保持原文，包含 GPL 代码的组合版本按 GPL v3 条件分发。来源清单和原文见 [Snow NOTICE](../../licenses/snow-apps/NOTICE.md) 及 [组合许可说明](../../LICENSING.md)。Resize 插件的运行时元数据和 manifest 同步标明 GPL-3.0-or-later。

便携包脚本会校验并复制 Apache 许可、组合说明、Snow GPL 与版权文件；安装包继承这些文件。Resize 和 Keybindings 插件构建目录也携带这些文件，供后续独立 `.jplug` 打包收集。对外发布时仍须提供与二进制对应的完整源码和必要构建脚本。本轮不构成对外发布或正式安装／升级验收。

## 首批回归验证范围

- 标注：复制像素、透明度、隐藏层、撤销重做、文字 Ctrl+C、空图禁用；真实插件连续 24 次开关、绘制、复制与取消，检查宿主和源文件不变。
- OCR：10 个可重复的后端注入场景，包含缺包、重检、移除／重新安装、失败重试、处理中保护和 Windows 设置 URI；真实 OCR 引擎测试保留环境条件，不用模拟结果冒充识别精度验证。
- 导出：8 个产物／工作线程场景，包含短写、模拟写入失败、原子保存失败时保留目标、实际字节一致、PNG alpha/DPI、JPEG 白底/DPI、P3 转换、预算、过期请求与已销毁接收者；另有真实插件场景验证参数变化失效、快速关窗及重新打开。
- 设置：3 个新搜索场景、2 条全角语言查询数据；覆盖跨字段多词、非当前下拉选项、最佳页及滚动、手动换页与清空、回车不关闭。

首批最终验证结果（`5e2a651`）：

- 完整第三方依赖配置 `build/vs-x64` 的 Release 全量构建成功。
- 全量 CTest **253/253 个目标通过**，耗时 105.38 秒。随后仅补充插件随包许可证的 CMake 拷贝规则，重新构建 Resize 并复验 `ResizePluginUi` 通过；运行时代码没有在全量测试后修改。
- QtTest 内部共有 **31 条 SKIP**：Windows 原生窗口专项 5、巨幅 TIFF fixture 1、真实 AI 模型及取消场景 15、视频 Shell 缩略图 4、真实英文 OCR 1、真实 RAW 2、AV1/JXL 显式能力门 2、真实音频解码 1。OCR 缺包／恢复的 10 个注入场景全部执行通过，但不能替代真实识别精度验收。
- 1909 条英文消息完整性检查通过；依赖边界检查扫描 792 个 C/C++ 文件，0 例外。`git diff --check` 和打包脚本语法解析通过。
- 已生成本地便携包，82.1 MiB 解压内容、35.6 MiB ZIP、171 个文件，确认主包及 Resize 插件目录中的 GPL／Apache／版权说明被收集。未生成正式签名安装器或市场 `.jplug`，未上传发布。
- 检查了标注复制、OCR 缺包说明、Resize 实际体积的离屏截图，新增入口与状态可见。此检查不替代 Windows 原生窗口或混合 DPI 验收。

未生成代码行／分支覆盖率；测试目标全部通过不等于所有功能和设备条件完整覆盖。日志：`build/snow-full-build.log`、`build/snow-full-tests.log`、`build/snow-full-tests-detail.log`、`build/snow-notices-build.log`、`build/snow-notices-final-tests.log`、`build/snow-portable-smoke.log`。截图：`build/snow-captures/`。

本地程序：`build/vs-x64/bin/Release/JanusPic.exe`。便携包：`build/snow-portable-smoke/JanusPic-2.0.0-portable-x64.zip`。这些是首批本地开发产物；首批记录当时尚未提交／推送，也未执行远端 CI 或 release 发布。

## 阶段二至十一累计验证

截至本阶段提交前，重新执行的 Release 验证为：

- 全量 CTest **260/260 个目标通过**，耗时 204.12 秒；新增覆盖工具栏布局、剪贴板缓存、快捷键规范化、Windows 系统分享、系统缩略图回退、Windows Shell 日常操作、Windows 锁屏背景失败边界、`PyramidRenderer` CPU 回读边界和独立 `RhiResidencyWidget` QRhi 常驻边界的目标均通过。OCR 的离屏测试在本机需要 `QT_QPA_FONTDIR=C:\Windows\Fonts` 才能发现系统 Arial 字体，这只是测试环境前置条件，不是分享实现的运行时依赖。
- 英文翻译完整性为 **1955** 条；依赖边界检查扫描 **816 个 C/C++ 文件，0 例外**；`git diff --check` 通过。
- Release 构建产物已通过便携包烟测，包大小 82.3 MiB、177 个文件；Resize 和 Keybindings 两个 GPL 插件目录以及系统分享、Windows Shell、Windows 锁屏背景相关文件都包含必要的 Snow GPL、版权、NOTICE、Apache 组合许可和 `LICENSING.md`。
- 本阶段仍需在提交后等待远端 Debug、Release 和依赖边界 CI 全部完成；此前各功能阶段均已独立 commit 并推送到 `master`。未宣称真实 GPU 驱动／设备丢失、真实 OCR 精度、跨显示器 DPI、磁盘耗尽、正式安装／升级／卸载或完整 Snow 仓库模块已完成移植。

## 第十二阶段验证

- Release 全量构建成功；完整 CTest **261/261 通过**，并行 6 个目标，耗时 **36.29 秒**，测试环境设置 `QT_QPA_FONTDIR=C:/Windows/Fonts`。
- Windows 原生平台另行运行窗口恢复的 8 个场景，连同初始化／清理共 **10 项通过，0 跳过**，涵盖离屏恢复、最大化尺寸往返、全屏往返、3 种旧配置回退、显式全屏和托盘启动保护。
- 构建／依赖检查脚本 **68 项通过**；依赖边界扫描 **819 个 C/C++ 文件，0 例外**；英文翻译 **1955 条完整**，本阶段目录修改仅更新源码行号；`git diff --check` 通过。
- 源码复核已处理标题栏不可达、坐标溢出、屏幕上限与最小尺寸冲突、全屏与启动参数兼容、未显示托盘会话被覆盖等问题。仍未执行真实拔插多显示器和混合 DPI 切换验收，也未生成行／分支覆盖率。
- 日志：`build/snow-geometry-full-build.log`、`build/snow-geometry-full-tests.log`、`build/snow-geometry-native.txt`、`build/snow-geometry-script-tests.log`。本阶段提交后的远端 Debug／Release CI 需独立确认。

## 第十三阶段验证

- 完整第三方依赖配置的 Release 全量构建成功；全量 CTest **262/262 通过**，并行 6 个目标，耗时 **44.11 秒**。其中新增的原生 D3D11 WARP 目标单独串行执行，验证真实纹理与读回，不能把软件适配器结果称为物理显卡验证。
- 本机另用 **NVIDIA GeForce RTX 4090** 执行原生测试，**14 项通过、0 跳过**，覆盖真实绘制／窗口缩放、透明边缘、源像素和元数据读回、取消／换图／销毁以及隐藏后的超时和 CPU 回退。截图见 `build/snow-rhi-stage13/build/rhi-captures/d3d11-landscape.png`。
- 构建／依赖脚本 **68 项通过**，依赖边界扫描 **819 个 C/C++ 文件、0 例外**；英文翻译 **1955 条完整**；差异空白检查通过。新便携包含 **177 个文件**，解压内容约 **82.3 MiB**，ZIP 约 **35.7 MiB**，许可证随包收集。
- 日志：`build/snow-rhi-full-build.log`、`build/snow-rhi-full-tests.log`、`build/snow-rhi-native.txt`、`build/snow-rhi-script-tests.log`、`build/snow-rhi-portable-smoke.log`。
- 未注入真实设备丢失或驱动 staging 分配失败，OpenGL／Metal／Vulkan／D3D12 未实机验证；未生成行／分支覆盖率。远端 CI 仍需在提交后独立确认。本阶段不构成完整 GPU 画布、后台读回或 CPU 源内存释放验收。

下一阶段先统一完整编辑源输出，再接入生产画布及资源回收。独立 QRhi 宿主通过不代表这些工作已完成。

## 尚未纳入本批

跨模式工具栏分组模型、其他使用模式、独立 OCR 模型后端、联网表格识别和 Snow 的原生安装升级自动化均未移植。真实跨显示器 DPI、Windows 剪贴板跨应用粘贴、磁盘耗尽及正式安装／升级／卸载仍需独立环境验证。日常看图此前的剩余项见 [日常看图实现记录](2026-10-18-04-daily-viewing-implementation.md)。
