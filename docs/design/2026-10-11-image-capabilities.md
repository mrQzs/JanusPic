# 图像能力分阶段实现

用户指定顺序：复杂背景和发丝级模型抠图 → 超分 → 消除 → 插件市场 → 金字塔瓦片渲染 → 配乐幻灯片。每阶段实现、验证后再进入下一阶段。

## 1. 模型抠图（已实现并验证）

保留纯色背景模式，新增 BiRefNet Lite 通用前景模式与 MODNet 人像 alpha 模式。前者是通用前景分割，后者针对人像发丝；两者都不承诺可靠恢复玻璃、烟雾或所有遮挡关系。

- 模型与 ONNX Runtime CPU 按需安装。可信资产清单固定在应用资源中，包含不可变下载地址、大小与 SHA-256。没有任意模型、自定义算子或第三方 URL 导入入口。
- 图片仅在本机处理。下载只是安装模型；每次处理不访问网络。模型不会进入默认便携包。
- `JanusAiWorker.exe` 独立运行推理，宿主和插件不加载 ONNX Runtime。父进程先设置 Windows Job 的内存、单进程与关闭即终止约束，再发送 GO 启动推理。MODNet 上限 4 GiB，BiRefNet Lite 上限 8 GiB；同一用户模型目录同时只允许一个模型进程。取消终止子进程，排队与单次处理分别上限 240 秒。
- 实测 BiRefNet Lite CPU 模式关闭 ORT arena 与 memory pattern 后峰值提交内存约 5,984 MiB（默认配置约 8,799 MiB），通用模式建议 16 GB 或更多系统内存。2/4 线程内存峰值基本相同，继续使用应用的嵌套线程预算。人像模式显著轻量；两者均按需启用，不影响普通看图启动。
- 模型计算使用有界代理；返回 16-bit 灰度蒙版。应用时重新推理，利用原分辨率亮度引导局部 alpha 系数，逐像素乘原有透明度，保留 16-bit RGB；不会将预览图作为最终输出。
- 保持 EditorSession 版本化提交、全局撤销和已有纯色批处理服务。此阶段模型模式是抠图工作台私有接口，未更改跨插件 `IMattingService::Options` ABI。
- 安装采用 HTTPS、流式大小与哈希校验、QSaveFile 原子提交及进程间安装锁；运行库 ZIP 仅提取固定清单内文件并再次检查各文件 SHA。模型/运行库哈希来自随应用签名发布的固定清单，而不是网络响应提供的哈希。
- 首次安装取消或中断可再次安装；已完成且通过哈希的文件复用。运行库压缩包仅在成功提取后删除，失败时作为已验证下载缓存保留。

2026-10-11 验证记录：

- Qt 基础配置完整 Release 构建成功；全量 CTest **209/209 通过**，128.30 秒。该配置不含本地可选第三方编解码 SDK，不能代替完整格式验收。
- Debug 的 worker、模型存储、经典/模型引擎与插件 UI 共 5 项相关测试通过；最终 Debug/Release 插件与 worker 均构建成功。
- 启用本地审计模型的测试验证真实 ZIP 提取、文件完整性及篡改拒绝、两个模型的 CPU 推理（22.46 秒）。真实插件 UI 完成通用/人像预览、人像原图尺寸应用及像素级撤销恢复（独立运行 18.89 秒；与构建并行时 24.07 秒）。默认 CI 不下载模型，这些模型测试须设置 `JANUS_AI_SMOKE_ASSETS` 启用。
- 纯后处理测试覆盖 8/16-bit RGB、原 alpha、透明/纯色背景、取消与单像素细发保留；UI 测试覆盖缺模型、安装失败恢复、模式切换、关闭与卸载；worker 测试覆盖无效请求与启动握手。
- 依赖边界检查通过（665 个 C/C++ 文件、6 条既有精确例外），检查器 29 项测试通过；1683 条英文翻译完整，lupdate 无新增条目。
- Qt 基础配置的测试便携包为 44.6 MB / ZIP 19.1 MB，包含 24 个插件、模型处理程序和第三方许可；在移除开发环境 PATH 后主程序和 worker 均能启动。未打包模型或 ONNX Runtime；此包只用于布局/启动冒烟，不作为完整编解码器的正式发布包。

日志位于忽略目录 `build/matting-full-release-build.log`、`build/matting-full-release-tests.log`、`build/matting-ctest-Release.xml` 与 `build/matting-package.log`。

参考样图仅存于忽略目录 `3rdparty/ai-assets/samples`，不随源码或发布包分发。没有 alpha 真值，样图结果只能说明实际推理和视觉检查，不代表定量质量基准。

## 2. 超分（已实现并验证）

独立 `com.janus.ai-upscale` 插件复用模型存储和受限进程，不更改经典缩放或 `IResizeService` ABI。采用约 4.87 MB 的 Real-ESRGAN General x4v3，全部 101 个权重参数已与官方发布逐项核验一致，固定转换版本与 SHA-256。

- 原生 4×神经模型，2×输出在每个带上下文的 4× tile 上做 Lanczos 下采样；不生成整张 4×中间图。
- 核心 tile 256 像素，4×上下文 34 像素、2×上下文 38 像素。真实模型实验验证所选上下文消除块边界差异；全图边缘由模型原有 zero padding 处理。
- 源 RGB 从 ARGB32/RGBA64 归一为 float32；透明度独立按几何关系重采样。2×过滤使用预乘 alpha；输出保持源位深与原图透明关系。
- 中心局部真实推理预览，2×/4×选择、预计输出尺寸、安装状态、分块进度和取消；应用重新处理全图并通过 EditorSession 版本化提交，支持撤销。
- 最大输出 32 Mi 像素，单边 32768 像素；宿主预估峰值不得超过 768 MiB，处理进程上限 4 GiB。与抠图共用推理锁，避免两个模型争抢内存。

2026-10-11 验证：完整 Release 构建及 **212/212 CTest 通过**（130.34 秒）；Debug 相关 5 项通过。启用本地审计资产的 11 项真实模型与旧功能回归通过（57.14 秒），包含 8/16-bit × 2×/4×整图参考比对、跨 256 像素块接缝、alpha、取消后再次运行、真实插件预览/应用/撤销及过期提交拒绝。参考来自独立 Python ORT 整图推理和 OpenCV Lanczos4。中文 UI 截图已检查。1713 条英文翻译完整，674 个 C/C++ 文件依赖边界检查通过。Qt 基础配置测试便携包 44.8 MB / ZIP 19.2 MB、25 个插件、6 份许可与 NOTICE，移除开发环境 PATH 后程序/worker 启动通过；仍不作为完整编解码器正式发布包。

日志：`build/upscale-full-release-build.log`、`build/upscale-full-release-tests.log`、`build/upscale-real-tests.log`、`build/upscale-debug-tests.log`、`build/upscale-package.log`。取消在等锁和子进程阶段按 50 ms 轮询，PNG 编解码在前后检查取消，不承诺整个调用 50 ms 内返回。

## 3. 消除（已实现并验证）

独立 `com.janus.ai-inpaint` 工作台使用 Apache-2.0 的 LaMa FP32 固定导出，208,044,816 字节。与抠图/超分复用按需安装、固定哈希、ORT CPU、Windows Job、取消终止和用户级推理互斥。LaMa 的傅里叶算子依赖整个输入上下文，不做彼此独立的输出瓦片。

- 画笔与擦除生成原图坐标的 Gray8 蒙版；0 保留、255 消除、灰阶作为合成覆盖率。蒙版局部撤销与文档撤销分开。
- 单次处理蒙版包围盒与 64–256 像素上下文。大区域等比缩至最长边 512，小区域不放大；采用包含边缘像素的对称镜像（与上游 `symmetric` 一致）填充至固定 512×512。缩小蒙版采用覆盖区域最大值，避免细笔消失。模型看到二值蒙版，最终仍使用原始软边覆盖率。
- 模型接收直通 RGB float32 [0,1]，输出 RGB float32 [0,255]；512 输入的 alpha 不参与颜色缩放，原 alpha 在最终合成逐值恢复。未选择像素完全保留，8/16-bit 走对应工作格式；不会声称模型可恢复原始细节或保证复杂图案无痕。
- 源图最多 24 Mi 像素、单边 32768；估算宿主内存不超过 768 MiB，worker 上限 4 GiB。单轮排队/子进程上限 240 秒；空选区和没有已知背景的全选拒绝处理。
- 显式预览生成原图尺寸的最终成品，蒙版变化使旧结果失效；仅在蒙版代次和原图版本均匹配时复用结果应用，支持宿主撤销。大区域应分次消除，512 模型上下文意味着被修补区域的细节有限。

2026-10-11 验证：完整 Release 构建及 **216/216 CTest 通过**（129.55 秒），Debug 5 项相关测试通过。真实资产回归分两组共 8 项通过（87.41 + 55.97 秒）：LaMa 8/16-bit 与独立 FP32 参考匹配、原 alpha/未选像素逐值保持、进程启动后取消并重跑；已有抠图/超分真实模型和抠图 UI 继续通过。消除 UI 真实预览/应用/像素级撤销、过期版本拒绝、取消全链通过；蒙版测试覆盖落点、释放末点、擦除与历史限制、缩放/平移、焦点/抓取中断和 DPR=2。中文截图已检查。1751 条英文完整、lupdate 0 新条目；689 个 C/C++ 文件边界检查通过。Qt 基础配置测试便携包 45.1 MB / ZIP 19.3 MB、26 个插件、7 份许可与 NOTICE，独立 PATH 启动通过。

日志：`build/inpaint-full-release-build.log`、`build/inpaint-full-release-tests.log`、`build/inpaint-real-model-tests.log`、`build/inpaint-real-ui-tests.log`、`build/inpaint-debug-tests.log`、`build/inpaint-debug-ui-tests.log`、`build/inpaint-package.log`。

## 4. 插件市场（已实现并验证）

官方 CMS 签名目录与 `.jplug` 包、搜索/权限/兼容详情、在线或本地签名导入、安装/升级/用户版本移除已接入插件中心。每次加载前验证签名和文件，版本目录按宿主指纹隔离，安装选择原子提交且下次启动生效；移除后保留缓存以免破坏其他实例。签名链绑定当前已签名应用的证书，未签名开发构建不授予正式市场执行信任。协议与正式发布操作见 [plugin-market.md](plugin-market.md)；没有声称远端目录和包已上线。

2026-10-11 验证：完整 Release 构建及 **219/219 CTest 通过**（135.06 秒）；Debug 专项 **5/5 通过**（9.34 秒）。实际 CMS 测试覆盖签名/链/证书、篡改、多签名者和 SHA-1 拒绝；Store 覆盖目录授权/过期、包边界/路径、内容篡改、原子提交、取消、目录替换、宿主切换及版本不可变性；加载器验证真实插件依赖、加载前复验和运行快照；UI 覆盖后台状态与取消，中文截图已检查。1840 条英文完整，698 个 C/C++ 文件边界检查通过。测试证书仅在临时内存根中使用，不写系统证书库。正式发布证书和外网资产发布仍由发布环境完成。

日志：`build/market-full-release-build.log`、`build/market-full-release-tests.log`、`build/market-debug-tests.log`、`build/market-ctest-Release.xml`。

## 5. 金字塔瓦片渲染（已实现并验证）

- 新增独立的区域读取、瓦片流和文档金字塔能力接口，保留现有插件 ABI。预览最长边不超过 2048，实际分配不超过 16 MiB；每次区域读取单边不超过 512。
- 支持 tiled TIFF 的 8/16-bit 灰度、RGB 和非预乘 RGBA，处理八种 TIFF 朝向、ICC、主目录及 SubIFD 的缩略层。每次读取独立文件句柄，检查文件变化并响应取消；不支持的 TIFF 布局沿用整图解码。
- 画布按实际层级尺寸与屏幕 DPR 选择细节层，后台读取可视区，瓦片带插值边缘；缓存默认 96 MiB，对比模式分为两份 48 MiB。切图时取消旧请求，旧结果不进入新图缓存。
- 原尺寸坐标贯通缩放、旋转、翻转、鸟瞰、取色和放大镜。原生区域读取的预览不能用于编辑或导出；这些操作仍要求完整原图并遵循现有解码预算。
- 普通已解码图片达到 16 Mi 像素时采用内存金字塔显示，仍持有完整 QImage。这减少显示端的大块分配，不代表 PNG/JPEG 已支持文件区域解码。没有原生缩略层的 TIFF 首次生成预览仍可能读取大量数据，后台执行并支持取消。

2026-10-11 验证：Qt 基础配置完整 Release 构建及 **224/224 CTest 通过**（152.70 秒）；最后的取消/页失败修复经 **9/9 相关回归通过**（17.58 秒），Debug 专项 **5/5 通过**（4.35 秒）。带本地 libtiff 的完整配置中，TIFF 旧解码、新区域读取与主窗口三组测试 **3/3 通过**（1.89 秒）。测试覆盖全部八种朝向与 8/16-bit 灰度/RGB/RGBA、ICC、原生与虚拟层接缝、SubIFD 数组/链及循环拒绝、前置缩略目录、并发、等待资源名额时取消、文件改写和页切换。

真实主窗口读取 32768×32768 RGBA16 的原生金字塔 TIFF（1073.7 MP，逻辑展开 8 GiB）：打开、1:1 缩放及原像素取色约 125 ms，测试进程峰值工作集约 87.6 MiB。该夹具通过常色物理瓦片共享将文件大小压至约 684 KiB，仅验证内存边界与读取路径，不代表真实扫描件的磁盘吞吐。中文界面截图已检查。1840 条英文完整、710 个 C/C++ 文件依赖边界检查通过。

日志：`build/pyramid-full-release-tests.log`、`build/pyramid-final-regression-tests.log`、`build/pyramid-native-final-tests.log`、`build/pyramid-native-ui.log`、`build/pyramid-native-ui-memory.log`。可复现夹具生成：设置 `JANUS_TIFF_SMOKE_DIR` 后执行 `tTiffPyramid gigabyteNativePyramidStaysBounded`；真实窗口验证执行 `tMainWindowPyramid nativeGigabyteFixtureThroughMainWindow`。

## 6. 配乐幻灯片（已实现并完成本地验收）

本地音频歌单最多 64 首，支持添加、移除、排序、独立循环、音量与静音，并随幻灯片暂停/续播。每次加载采用独立播放器和代次，旧回调不能影响新曲目；坏文件在一轮内有界跳过，全坏列表停止并等待显式重试，关闭窗口立即停止音乐。实际格式支持取决于所部署的 FFmpeg 解码器，不包含在线音乐服务。

幻灯片画面采用受控显示代理：有 `ITiledImageStream` 的源直接走可取消 `pyramidPreview`，最长边 2048、最多 16 MiB；普通源按物理屏幕尺寸请求 `readFrameScaled`，最长边 4096。因此 4K 屏上原生金字塔幻灯片可能放大 2K 预览，不承诺原像素显示；这不改变源文件精度或主窗口的可视瓦片细节。关闭会取消正在执行的区域读取，避免为了显示代理选择巨大中间层；等待资源额度和正在读取区域时的关闭取消回归均已通过。

2026-10-11 已完成专项：`SlideshowController`、`SlideshowMusic`、`SlideshowMusicRuntime` 三个测试目标 **3/3 通过**（6.17 秒）。状态机 **16/16**，启用 `JANUS_MUSIC_SMOKE=1` 的真实后端 **6/6、零跳过**（4 项功能用例及初始化/清理）：自产 PCM WAV 的非零样本与播放时钟、暂停续播、自然曲终切换/循环、坏文件跳过与有界终止、关闭停止，以及真实 QAudioOutput 静音解码。测试全程静音，日志为 `build/music-core-tests.log` 和 `build/music-core-tests-detail.log`。这里的 `QMediaPlayer` 仅连接音频输出，没有新增视频画面。

集成验证：Qt 基础配置完整 Release **226/226 CTest 通过**（178.90 秒），最后的集成专项 **7/7 通过**（12.48 秒）；Debug 配乐/放映四组 **4/4 通过**（9.63 秒）。随后小屏布局修正经 `SlideshowWindow` Release / Debug 再验证通过（2.27 / 3.79 秒），常规尺寸、640×480 大字号及滚动到顶部三张中文截图已目检：设置面板不透明、可滚动，且不遮挡控制条。关闭后立即 F5 重开、退出保存设置、自然结束重播和旧音乐回调隔离均有回归。日志为 `build/music-full-release-tests.log`、`build/music-final-integration-tests.log`、`build/music-debug-tests.log`、`build/music-layout-*-tests.log`。

最终完整第三方解码器配置 Release 构建成功，**240/240 CTest 通过**（189.54 秒），含启用真实音乐解码及 8 GiB 逻辑 TIFF 的主窗口用例。日志为 `build/music-native-full-build.log`、`build/music-native-full-tests.log` 和 `build/music-native-ctest-Release.xml`。最终依赖边界检查覆盖 **715 个 C/C++ 文件**，英文翻译 **1863 条完整**，`git diff --check` 通过。

运行时部署与许可核验：

- 使用本地 Qt 6.10.1 MSVC x64 安装提供的 Qt Multimedia / FFmpeg 后端。已检查实际 DLL 的导出信息：FFmpeg 为 **7.1.2**，五个 FFmpeg 库均报告 **LGPL 2.1 or later**，构建参数为 MSVC 动态库，未启用 `--enable-gpl` 或 `--enable-nonfree`。对应本地官方源码 `Qt/6.10.1/Src/qtmultimedia/src/3rdparty/ffmpeg/qt_attribution.json` 独立记录相同版本、源地址及在线安装器的许可范围。
- 便携包必须包含 `Qt6Multimedia.dll`、`multimedia/ffmpegmediaplugin.dll`、`avcodec-61.dll`、`avformat-61.dll`、`avutil-59.dll`、`swresample-5.dll`、`swscale-8.dll`。实际 PE 导入表已核对，五个 FFmpeg DLL 的其他依赖为 Windows 系统库，无额外 zlib DLL。
- [运行时清单](../../licenses/multimedia/runtime-manifest.json) 固定这 **7 个 DLL** 的大小和 SHA-256。[make-portable.ps1](../../scripts/make-portable.ps1) 在改动已有输出前校验全部文件，缺失或不匹配立即报错；复制后再次确认包内存在，`multimedia` 已进入插件目录白名单。**升级 Qt / FFmpeg 或替换二进制时，必须重新核验来源、许可与部署依赖，并更新清单；不能沿用旧哈希或仅跳过检查。** 此约束用于发布打包，不限制运行时替换兼容 DLL。
- [许可目录](../../licenses/multimedia/NOTICE.md) 保存从本地官方源复制的 Qt LGPL/GPL、FFmpeg 及关联音频组件许可、原 attribution 和构建来源；打包时一并进入 `licenses/multimedia/`。目录不包含完整 Qt / FFmpeg 源码，正式分发仍须按所附许可提供对应库源码和构建信息。
- 已实际验证 **7 种缺文件 + 1 种 DLL 篡改** 场景均拒绝打包，且失败不触碰输出目录；PowerShell 语法检查通过。完整解码器便携包已生成：26 个插件、159 个文件，展开约 **81.4 MiB**、ZIP 约 **35.4 MiB**，不含模型权重或 ONNX Runtime。
- 便携包独立运行验证通过：PATH 只保留 Windows 系统目录，`qt.conf` 限定包内插件路径，记录的 Qt / Janus / FFmpeg 模块均从包目录加载。主程序 `--version` 返回 2.0.0；配乐真实后端 **6/6**、放映窗口 **22/22**、设置与生命周期 E2E **7/7**、巨图主窗口 **5/5**，均零失败、零跳过。测试使用同源码、同 Qt/MSVC ABI 的测试程序，额外加入的 QtTest 与 offscreen 平台插件只存在 QA 副本，未进入交付 ZIP。真实 8 GiB 逻辑 TIFF 在该环境完成打开、1:1 和原像素取色约 132 ms。日志为 `build/music-packaged-qa.log`、`build/music-packaged-modules.log` 及 `build/music-packaged-*.log`。

交付包：`build/final-portable/JanusPic-2.0.0-portable-x64.zip`；SHA-256 `5f94164ae0f7154adbb49c6d78a28fee6bd1ff0a44204e6242e4c7f343515f91`。构建结束后复核包内 **115 个程序、库和资源文件**，全部与最终构建 SHA-256 一致，记录为 `build/music-package-final-hash-audit.log`。该本地构建未作正式签名发布；官方市场目录和包仍需后续使用正式证书发布。

## 7. 结构审核与职责提取

本轮在六阶段功能基础上收敛模块边界，保留公开插件接口、模型协议、处理精度和安装事务约束，针对实际重复和跨层引用提取组件。

| 审核发现 | 实施后的责任边界 |
| --- | --- |
| 抠图、超分、消除重复管理进程、资源限额、取消和响应 | `libs/ai` 私有 `WorkerProcess` 管理子进程，`WorkerProtocol` 解析协议，`WorkerClient` 共用推理锁、请求和 RGBA 验收；三个业务入口各自保留输入与输出约束 |
| 幻灯片窗口同时持有线程池、缓存、代次和解码结果 | `SlideshowImageLoader` 独占解码、预取、有界缓存、取消与排空；窗口负责视口、邻图、呈现和音乐协调 |
| 插件市场将 JSON 校验、网络、文件和安装事务写在同一实现中 | `MarketManifest` 校验格式、身份和兼容性，时间与宿主由调用方传入；`MarketIo` 共用有界下载、文件读取和原子写入；`Store` 保留签名、授权及事务提交顺序 |
| 截图插件重复编译 UI 私有实现，主程序直接引用托盘私有头 | 公共 `ScreenshotSession` 和 `ApplicationTray` 提供稳定入口，内部实现仍归 UI 所有；六条生产依赖例外全部移除 |
| 超分、消除和金字塔重复复制图片属性 | `core::copyImageAttributes` 共用 ICC、物理分辨率、DPR 和文本复制；金字塔在调用后显式设 DPR=1，并自行保留索引色表 |

新增测试覆盖公共 AI 协议解析、共享锁和输出验收，独立幻灯片加载器的代次/预取/缓存/关闭，以及截图和托盘公共组件的销毁生命周期。市场拆分已与提取前源码对照复核；AI 和幻灯片拆分经交叉只读审查。

边界检查覆盖 **736 个 C/C++ 文件、0 条例外**，检查器 **30 项测试通过**，英文翻译仍为 **1863 条完整**。本节记录源码重构；上一节 ZIP 对应重构前的功能验收构建。

重构验证：Debug 重点回归 **8/8 CTest 通过**（24.13 秒），包含 AI 公共调用层、加载器、截图会话、托盘生命周期、放映窗口、市场安装、消除合成和图片金字塔。真实模型专项启用 `JANUS_AI_SMOKE_ASSETS`：抠图 **7/7**（30.80 秒）、超分 **18/18**（6.49 秒）、消除 **19/19**（82.12 秒），三组均零失败、零跳过，覆盖实际模型输出及取消回收。日志分别为 `build/refactor-debug-tests.log`、`build/refactor-real-matting-detail.log`、`build/refactor-real-upscale-detail.log`、`build/refactor-real-inpainting-detail.log`。

完整第三方配置 Release 构建成功，**242/242 CTest 通过**（196.14 秒），包含启用真实音乐解码和原生 8 GiB 逻辑 TIFF 的主窗口验证。最终构建与测试日志为 `build/refactor-native-final-build.log`、`build/refactor-release-tests.log`、`build/refactor-release-tests-detail.log`，JUnit 记录为 `build/refactor-release-tests.xml`。最终 `git diff --check` 通过。
