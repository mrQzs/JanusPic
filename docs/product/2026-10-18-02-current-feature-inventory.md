# JanusPic 当前功能清单

日期：2026-10-18。源码基线：`master @ d8a8030`。

本文记录当前源码中已经存在的用户能力、入口和边界，不把设计稿、测试数量或架构名称当作已交付的产品效果。
与本文配套：[功能路线图](2026-10-18-01-feature-roadmap.md) · [使用模式与界面布局](2026-10-18-03-usage-modes-and-layout.md)。
构建与运行概览见 [README](../../README.md)；README 中 RAW 能力描述与部分旧差距文档已经落后于源码，以下以当前实现为准。

## 1. 阅读口径

能力 ID 用于跨文档引用，后续新增能力继续追加，不因菜单改名而重排已有 ID。

| 前缀 | 分类 | 当前范围 |
| --- | --- | --- |
| V | 核心查看 | V01–V18 |
| B | 浏览与选片 | B01–B12 |
| E | 编辑与输出 | E01–E16 |
| A | 本地 AI | A01–A05 |
| T | 实用工具 | T01–T09 |
| S | 系统与交互 | S01–S13 |
| X | 插件与扩展 | X01–X06 |

状态含义：**已有**表示源码存在可操作入口；**条件可用**表示还需要编解码器、系统组件、模型或设置；**基础范围**表示已有明确可用子集；**未完成**只列在边界表，不计入现有功能。
“已有”不表示所有格式、硬件和大文件都通过真实环境验收，也不表示已经正式签名发布。

当前目标平台是 Windows 10/11 x64。Qt-only 和完整依赖构建均包含内置插件源码，但可用格式和系统能力并不完全相同。
内置插件可以被停用；对应命令是否出现或可点击，还取决于插件加载状态和当前图片是否可编辑。

## 2. 当前真实入口

| 入口 | 当前可以做什么 | 说明与证据 |
| --- | --- | --- |
| 顶部主题色“编辑”按钮 | 裁剪、调整尺寸、标注、马赛克、提取文字 | 是五项常用操作的聚合入口，不是所有编辑工具的完整面板。[定义](../../ui/src/MainWindow.cpp#L169) |
| 图片右键菜单 | 同样的五项快捷操作及已有查看/文件操作 | 复用已注册插件命令，未打开可用图片时禁用相应操作。[实现](../../ui/src/MainWindow.cpp) |
| “插件”菜单 | 插件中心、插件管理、调整增强、修饰叠加、变换尺寸、工具 | 大多数高级功能仍在这些分类内；色卡提取当前留在插件顶层。[菜单与分类](../../ui/src/MainWindow.cpp#L1596) |
| “文件 / 编辑 / 视图”菜单 | 打开保存、剪贴板、撤销重做、查看模式、对比与放映 | 收藏也注入“文件”菜单；排序控件注入缩略图条。[主菜单](../../ui/src/MainWindow.cpp#L1534) |
| `Ctrl+K` 命令面板 | 搜索并执行已注册命令 | 支持名称、关键词和插件别名；不是全系统命令行。[模型](../../ui/src/CommandPaletteModel.cpp) |
| 设置 `Ctrl+,` | 语言、外观、手势、文件关联、性能、打印、托盘等 | 搜索跨页面匹配；语言关键词可以定位界面语言，回车不再关闭设置。[设置](../../ui/src/SettingsDialog.cpp#L498) |

下表以菜单位置为主，不承诺所有声明快捷键都无冲突。当前部分插件声明重复组合键，例如水印和快捷键管理均声明 `Ctrl+Alt+K`，格式转换和垂直翻转均声明 `Ctrl+Alt+V`；应优先使用菜单或命令面板，并在后续统一快捷键。

## 3. 核心查看能力 V

| ID | 用户能力 | 入口 | 状态、默认值与限制 | 源码证据 |
| --- | --- | --- | --- | --- |
| V01 | 打开本地图片、文件夹、拖放文件 | 文件菜单、顶部打开、拖放、系统打开方式 | 已有；格式按当前构建能力识别 | [MainWindow](../../ui/src/MainWindow.cpp#L1618) |
| V02 | 上一张/下一张、首尾和循环浏览 | 方向键、工具栏、缩略图条 | 已有；浏览目录异步扫描，循环行为可设置 | [DirectoryNavigator](../../core/src/DirectoryNavigator.cpp) |
| V03 | 适应窗口、实际大小、连续缩放与平移 | 工具栏、滚轮、视图菜单 | 已有；滚轮出厂默认为缩放，小图默认不强制放大 | [ImageView](../../ui/src/ImageView.cpp)、[设置](../../ui/src/SettingsDialog.cpp#L1343) |
| V04 | 查看时旋转、翻转、保持视图状态 | 工具栏、视图菜单、设置 | 已有；不会立即改写源文件，复制图像/打印/壁纸可采用显示朝向；可记住会话内每图视图 | [MainWindow](../../ui/src/MainWindow.cpp#L3948)、[设置](../../ui/src/SettingsDialog.cpp#L1374) |
| V05 | 全屏看图、隐藏/显示界面辅助区域 | `F11`、视图、外观设置 | 已有；可控制缩略图条、HUD、状态栏等 | [MainWindow](../../ui/src/MainWindow.cpp#L1985) |
| V06 | 缩略图条、图片信息与 EXIF 查看 | 主窗口缩略图条、信息/HUD | 已有；详细 EXIF 依赖 libexif 和源文件元数据 | [ImageMetadata](../../core/src/ImageMetadata.cpp) |
| V07 | 鸟瞰导航、像素定位和取色 | 视图菜单、画布辅助控件 | 已有；原生 TIFF 金字塔按原图坐标取样 | [ImageView](../../ui/src/ImageView.cpp)、[PyramidRenderer](../../ui/src/PyramidRenderer.cpp) |
| V08 | 画中画放大、固定取样点、像素网格 | 视图 → 画中画放大 | 已有；与独立放大镜插件并存，不应视为同一入口 | [MainWindow](../../ui/src/MainWindow.cpp#L1924) |
| V09 | GIF/WebP/APNG 播放与当前帧导出 | 打开动图后的播放控件 | 已有；不等于动画编辑器；AVIF/JXL 动画不在当前播放承诺内 | [AnimationProbe](../../ui/src/AnimationProbe.cpp)、[ApngDecoder](../../core/src/ApngDecoder.cpp) |
| V10 | 多页 TIFF 翻页 | 多页图片的页码控件 | 条件可用：专用多页能力依赖 libtiff | [TiffImageSource](../../core/src/TiffImageSource.cpp) |
| V11 | 压缩包内图片浏览 | 打开 ZIP/RAR/7z/CBZ/CBR/CB7 | 条件可用：LibArchive；内容抽取到受管临时目录，并非零落盘 | [ArchiveBrowseSession](../../core/src/ArchiveBrowseSession.cpp)、[ArchiveSession](../../core/src/ArchiveSession.cpp#L10) |
| V12 | 双页漫画阅读 | 视图 → 双页阅读 | 已有；用于分页图片阅读，不等于连续长条漫画模式 | [DualPageWindow](../../ui/src/DualPageWindow.cpp) |
| V13 | 幻灯片放映与本地配乐 | 视图 → 幻灯片放映 / `F5` | 已有；配乐依赖 Qt Multimedia 后端，支持本地歌单、循环、音量和暂停 | [SlideshowWindow](../../ui/src/SlideshowWindow.cpp)、[音乐控制](../../ui/src/SlideshowMusicController.cpp) |
| V14 | 邻图预读、帧缓存与缓存清理 | 默认浏览行为；设置 → 性能与缓存 | 已有；相邻预读默认值为 1，可调为 0；速度受文件、解码器和缓存命中影响 | [DocumentSession](../../core/src/DocumentSession.cpp#L684)、[设置](../../ui/src/SettingsDialog.cpp#L836) |
| V15 | 巨图按可见区域显示、金字塔瓦片缓存 | 打开符合条件的大图时自动使用 | 条件可用：原生区域读取首批为 tiled TIFF；普通大图仍保留完整 QImage | [TiffPyramid](../../core/src/TiffPyramid.cpp)、[PyramidRenderer](../../ui/src/PyramidRenderer.cpp) |
| V16 | 可选 GPU 画布合成 | 设置 → 性能与缓存 → GPU 加速渲染 | 默认关闭、重启生效；Windows 常规静态图使用 Direct3D 11 纹理，大图按预算上传可见瓦片，原始精度保留在源中；不支持的图片或失败回到原画布，非 Windows 沿用 OpenGL | [MainWindow](../../ui/src/MainWindow.cpp)、[接入范围](2026-10-19-05-snow-port-implementation.md#第十六阶段有预算的大图-gpu-瓦片) |
| V17 | 嵌入 ICC 色彩处理和高位深图像保留 | 解码与编辑路径自动处理 | 基础范围：工作图归一到 sRGB；16-bit 不等于 HDR 显示或显示器 ICC 全链路 | [DocumentSession](../../core/src/DocumentSession.cpp#L40)、[Precision](../../core/include/janus/core/Precision.h) |
| V18 | RAW 嵌入预览及完整解码选择 | 设置 → 性能与缓存 → RAW 解码方式 | 条件可用：LibRaw；默认嵌入预览，完整解码重启生效，失败可回退预览 | [RawImageSource](../../core/src/RawImageSource.cpp#L161)、[设置](../../ui/src/SettingsDialog.cpp#L900) |

### 格式支持口径

| 格式族 | 当前读取路径 | 必须说明的边界 |
| --- | --- | --- |
| JPEG、PNG、BMP、GIF、WebP、ICO | Qt 图片编解码插件 | 动图范围见 V09；写入格式另由编码器查询决定 |
| APNG | 内置解析与逐帧合成 | 有画布和输入预算，非任意尺寸无限制播放 |
| TIFF | libtiff 专用路径；无库时可能由 Qt/WIC 兜底 | 多页、原生金字塔和高位深不能用兜底路径代替承诺 |
| HEIC/HEIF、AVIF | libheif 配合 libde265/dav1d | 库的运行时解码能力会影响格式是否可用；AVIF 动画当前取静态主图 |
| JPEG XL | libjxl | 有 ICC 与整数高位深；浮点 HDR 超范围值存在钳位，不是 HDR 输出链 |
| SVG/SVGZ | QtSvg 受控光栅化 | 会剥离外部引用和内嵌位图；不是完整网页/SVG 编辑环境 |
| RAW | LibRaw | 已有全尺寸 `unpack + dcraw_process`，但缺专业显影参数与相机样本验收体系 |
| JPEG XR、DDS 等额外格式 | Windows WIC 兜底 | 取决于该电脑已安装的系统 codec，不保证跨机器一致 |
| MP4/MOV/MKV 等视频 | 浏览窗中的 Windows Shell 代表帧 | 仅缩略图，不支持视频播放 |
| PDF、PSD、CLIP、EXR/HDR | 没有本项目完整专用支持承诺 | 图片转 PDF 不等于 PDF 阅读/编辑；系统偶然可读不计作专用能力 |

格式证据：[注册与能力判定](../../core/src/CoreContext.cpp) · [HEIF](../../core/src/HeifImageSource.cpp) · [JXL](../../core/src/JxlImageSource.cpp#L103) · [SVG](../../core/src/SvgImageSource.cpp) · [WIC](../../core/src/WicImageSource.cpp)。

## 4. 浏览与选片能力 B

| ID | 用户能力 | 入口 | 状态与限制 | 源码证据 |
| --- | --- | --- | --- | --- |
| B01 | 独立文件浏览窗 | 文件 → 浏览、文件夹系统入口 | 已有；按文件系统浏览，不要求先导入图库 | [FileBrowserWindow](../../ui/src/FileBrowserWindow.cpp) |
| B02 | 缩略图网格、详情列表、文件夹树 | 浏览窗视图控件 | 已有；文件夹树和信息面板服务于当前目录 | [FileBrowserWindow](../../ui/src/FileBrowserWindow.cpp) |
| B03 | 排序、分组与文件名搜索 | 浏览窗工具栏；主窗 `Ctrl+F` | 已有；主窗支持子串、通配符和正则，不是跨图库内容搜索 | [MainWindow](../../ui/src/MainWindow.cpp#L2687) |
| B04 | 缩略图条名称/时间/大小排序与筛选 | 缩略图条插件控件 | 已有；需要 sorting 插件启用 | [SortingPlugin](../../plugins/sorting/src/SortingPlugin.cpp#L90) |
| B05 | 相似图排序 | 对比选片顶部“相似排序” | 基础范围；按感知哈希聚拢候选图片，不等于自动去重或人物聚类图库 | [CompareWindow](../../ui/src/CompareWindow.cpp#L121)、[SimilaritySort](../../ui/src/SimilaritySort.cpp) |
| B06 | 多选、重命名、复制到、移动到、删除 | 浏览窗网格/详情右键和文件菜单 | 已有；批量任务可取消，有冲突策略；文件操作不进入像素撤销栈 | [FileBrowserWindow](../../ui/src/FileBrowserWindow.cpp) |
| B07 | 多图对比、同步观察与选片 | 视图 → 对比选片 | 已有；适合当前候选集合，不是多标签文档编辑 | [CompareWindow](../../ui/src/CompareWindow.cpp) |
| B08 | 星级、采用/淘汰、最佳标记 | 对比选片底栏、浏览信息面板 | 已有；按路径保存到本应用配置 JSON，不写入 XMP/IPTC | [CullStore](../../ui/src/CullStore.h#L13) |
| B09 | 导出采用、移走淘汰 | 对比选片底栏 | 已有；前者复制文件，后者移动到 `_rejected`，操作前有确认 | [CompareWindow](../../ui/src/CompareWindow.cpp#L493) |
| B10 | 收藏与收藏集 | 文件菜单、收藏面板、`F` | 已有；favorites 插件使用 SQLite；不是层级关键词或通用照片目录库 | [FavoritesStore](../../plugins/favorites/src/FavoritesStore.cpp#L54) |
| B11 | 最近文件、浏览历史与启动恢复 | 文件菜单、设置 → 常规 | 已有；旧路径重命名后的历史迁移不作完整保证 | [MainWindow](../../ui/src/MainWindow.cpp)、[设置](../../ui/src/SettingsDialog.cpp#L1267) |
| B12 | 视频与图片混排显示代表帧 | 文件浏览窗 | 条件可用：Windows Shell；打开视频转交系统播放器，JanusPic 不内置播放/剪辑 | [FileBrowserWindow](../../ui/src/FileBrowserWindow.cpp#L491) |

管理边界：当前有“文件浏览 + 收藏 + 选片状态”，没有可与 XnView/ACDSee 同等描述的层级标签、XMP 同步、人物库或智能相册系统。
评分与采用结果保存在 JanusPic 自己的配置中；移动、重命名、跨软件流转时不能承诺这些信息随图片自动迁移。

## 5. 编辑与输出能力 E

| ID | 用户能力 | 当前入口 | 状态与限制 | 源码证据 |
| --- | --- | --- | --- | --- |
| E01 | 全局撤销/重做、编辑前后滑动对比 | 编辑菜单、`Ctrl+Z/Y`、视图 → 前后对比 | 已有；像素历史有内存预算，关闭后不是可重放参数工程；撤销历史不等于未保存保护 | [EditorSession](../../core/src/EditorSession.cpp)、[设计契约](../EditorSession设计.md) |
| E02 | 裁剪、比例裁剪、旋转校正、水平/垂直翻转 | 编辑按钮/右键“裁剪”；插件 → 变换尺寸 | 已有；几何工作台一次合成应用 | [GeometryPlugin](../../plugins/geometry/src/GeometryPlugin.cpp#L110) |
| E03 | JPEG 文件无损旋转 | 插件 → 变换尺寸 | 条件可用：部署 jpegtran 后才注册命令；文件级操作与像素历史不同 | [GeometryPlugin](../../plugins/geometry/src/GeometryPlugin.cpp#L170) |
| E04 | 调整像素尺寸、百分比与重采样算法 | 编辑按钮/右键“调整尺寸”；插件 → 变换尺寸 | 已有；最近邻、双线性、双三次、Lanczos 都使用现有算法核 | [ResizeEngine](../../plugins/resize/src/ResizeEngine.h) |
| E05 | 曝光/明暗、白平衡、曲线、HSL、清晰度、锐化与基础降噪 | 插件 → 调整增强 → 调色 | 已有；支持 8/16-bit 处理，基础降噪不是神经模型降噪 | [ColorAdjustEngine](../../plugins/color-adjust/src/ColorAdjustEngine.h#L10) |
| E06 | 一键白平衡与自动增强 | 插件 → 调整增强 | 已有；灰世界、Retinex、CLAHE，当前不依赖 OpenCV | [AutoEnhanceEngine](../../plugins/auto-enhance/src/AutoEnhanceEngine.cpp) |
| E07 | 预设滤镜与 `.cube` 3D LUT 导入 | 插件 → 调整增强 → 滤镜 | 已有；滤镜结果为当前像素编辑，不保留跨会话参数栈 | [FiltersPlugin](../../plugins/filters/src/FiltersPlugin.cpp)、[Lut3D](../../plugins/filters/src/Lut3D.cpp) |
| E08 | 红眼消除 | 插件 → 调整增强 | 已有；用户选区修复，不等于人脸自动检测或美颜 | [RedEyePlugin](../../plugins/redeye/src/RedEyePlugin.cpp) |
| E09 | 马赛克、模糊/纯色遮挡、多选区与笔刷 | 编辑按钮/右键“马赛克”；插件 → 修饰叠加 | 已有；支持矩形、椭圆、画笔与羽化；不含自动人脸打码 | [MosaicModel](../../plugins/mosaic/src/MosaicModel.h) |
| E10 | 矩形、椭圆、箭头、直线、画笔和文字标注 | 编辑按钮/右键“标注”；插件 → 修饰叠加 | 已有；应用到图片后是像素结果，不是持久化矢量工程 | [AnnotationPlugin](../../plugins/annotation/src/AnnotationPlugin.cpp#L42) |
| E11 | 文字/图片水印、九宫格定位、平铺、描边和阴影 | 插件 → 修饰叠加 → 水印 | 已有；批处理复用其中的水印服务子集 | [WatermarkEngine](../../plugins/watermark/src/WatermarkEngine.h) |
| E12 | 边框、拍立得/胶片样式、EXIF 铭牌 | 插件 → 修饰叠加 → 边框 | 已有；EXIF 铭牌取决于原图元数据与 libexif | [FrameEngine](../../plugins/frame/src/FrameEngine.h) |
| E13 | 格式转换、质量、位深和输出色彩空间 | 插件 → 变换尺寸 → 格式转换 | 条件可用：输出格式取决于编码器；有 RAW 全尺寸加载，不是专业 RAW 显影器 | [ConvertEngine](../../plugins/convert/src/ConvertEngine.cpp#L413) |
| E14 | 多文件流水线处理、命名模板、冲突处理 | 插件 → 工具 → 批量处理 | 已有；可排序/启停步骤，会话内任务队列可取消并显示逐文件状态；缺完整流水线预设保存、跨重启恢复、目录监控/定时宏 | [BatchEngine](../../plugins/batch/src/BatchEngine.h#L25)、[BatchDialog](../../plugins/batch/src/BatchDialog.cpp#L744) |
| E15 | 安全另存、覆盖确认与元数据选择 | 文件保存入口、设置 → 常规 | 已有；JPEG 可保留白名单拍摄信息或清理，非所有格式元数据完整透传 | [SafeSaver](../../core/src/SafeSaver.cpp#L98)、[QuickSaver](../../core/src/QuickSaver.cpp) |
| E16 | 输出前确认完整图像，拒绝把大图预览冒充原图保存 | 各编辑应用/保存路径自动检查 | 已有；原生巨图预览不具备完整编辑像素时，操作会拒绝或要求完整解码 | [MainWindow](../../ui/src/MainWindow.cpp#L2544)、[EditorSession 契约](../EditorSession设计.md) |

编辑能力共用宿主的版本化提交和撤销栈；切图后返回的旧任务不能应用到新图片。
当前未发现“最近保存结果”的 dirty 基线及切图/关闭时统一的“保存／放弃／取消”保护；这些是需要新增的能力，不能因当前会话可撤销就认定未保存编辑会受到保护。
已有的版本化提交和撤销机制改善当前应用的正确性，但不构成“比竞品更稳定”的实测结论。

## 6. 本地 AI 能力 A

| ID | 用户能力 | 当前入口 | 状态、依赖与边界 | 源码证据 |
| --- | --- | --- | --- | --- |
| A01 | 纯色/简单背景去除 | 插件 → 调整增强 → 抠图/移除背景 | 已有；经典边界连通模式无需下载模型；批处理抠图目前使用此模式 | [MattingEngine](../../plugins/matting/src/MattingEngine.cpp) |
| A02 | 通用复杂背景抠图、人像发丝抠图 | 同一抠图工作台的模型模式 | 条件可用：BiRefNet Lite / MODNet 首次下载；通用模式建议 16 GB 内存 | [MattingModelEngine](../../plugins/matting/src/MattingModelEngine.cpp)、[实测边界](../design/2026-10-11-image-capabilities.md) |
| A03 | 2×/4× AI 超分辨率 | 插件 → 调整增强 → AI 超分辨率 | 条件可用：Real-ESRGAN；CPU 分块推理，输出上限 32 Mi 像素；不是无损细节恢复 | [SuperResolutionClient](../../libs/ai/src/SuperResolutionClient.cpp#L36) |
| A04 | 选区 AI 消除与背景补全 | 插件 → 调整增强 → AI 消除 | 条件可用：LaMa 模型；由用户涂选区域，结果质量取决于图像和遮挡范围 | [InpaintPlugin](../../plugins/ai-inpaint/src/InpaintPlugin.cpp)、[InpaintEngine](../../plugins/ai-inpaint/src/InpaintEngine.cpp) |
| A05 | 模型按需安装、校验、本地推理和取消 | AI 工作台首次使用引导及进度控件 | 已有；固定资产清单/SHA-256；独立进程 CPU 推理，同一模型目录串行；没有 GPU AI 或任意模型导入 | [ModelStore](../../libs/ai/src/ModelStore.cpp#L112)、[WorkerClient](../../libs/ai/src/WorkerClient.cpp#L30) |

本地 AI 的含义是处理图片时不上传图片；首次下载模型和运行库仍需联网。
模型不会随普通看图启动自动运行。通用抠图已记录约 6 GiB 峰值提交内存，不能把“按需加载”宣传成 AI 本身低内存。
当前没有专门的人脸修复、老照片上色、神经降噪、语义搜索或模型批量抠图工作流。

## 7. 实用工具能力 T

| ID | 用户能力 | 当前入口 | 状态与限制 | 源码证据 |
| --- | --- | --- | --- | --- |
| T01 | 区域、窗口、全屏截图 | 顶部截图、插件 → 工具 | 已有；支持多显示器和混合 DPI，完成后复制/打开并可标注；无滚动/定时截图 | [ScreenshotPlugin](../../plugins/screenshot/src/ScreenshotPlugin.cpp) |
| T02 | 离线提取图片文字 | 编辑按钮/右键“提取文字”；插件 → 工具 | 条件可用：Windows.Media.Ocr 和已安装 OCR 语言；可编辑、复制、保存 TXT | [OcrEngine](../../plugins/ocr/src/OcrEngine.cpp#L77)、[OcrDialog](../../plugins/ocr/src/OcrDialog.cpp) |
| T03 | 识别多个二维码、生成标准二维码 | 插件 → 工具 → 二维码命令 | 已有；本地 quirc/Nayuki，支持纠错级别与 PNG；无相机实时扫码 | [QrCodeEngine](../../plugins/qrcode/src/QrCodeEngine.cpp) |
| T04 | 横向、纵向、网格拼图 | 插件 → 工具 → 图片拼接 | 已有；间距、列数、背景可调；不是任意图层排版工具 | [CollageEngine](../../plugins/collage/src/CollageEngine.h) |
| T05 | 长图等分、按高度切片并导出 | 插件 → 工具 → 长图分割 | 已有；纵向全宽分割，不含自动内容断点分析 | [SliceEngine](../../plugins/long-image-split/src/SliceEngine.h) |
| T06 | 多图片转 PDF | 插件 → 工具 → 图片转 PDF | 已有；每图一页，可调纸张、方向、边距、适应方式；输入走 Qt 图片读取链 | [PdfBuilder](../../plugins/image-to-pdf/src/PdfBuilder.h) |
| T07 | 主色提取、HEX 与色卡导出 | 插件菜单顶层 → 调色板提取 | 已有；K-means 主色，不是颜色资产库 | [PaletteEngine](../../plugins/palette/src/PaletteEngine.h) |
| T08 | 独立放大镜 | 插件 → 工具 → 放大镜 | 已有；与 V08 画中画入口并存，后续布局应统一呈现 | [MagnifierPlugin](../../plugins/magnifier/src/MagnifierPlugin.cpp#L171) |
| T09 | 打印预览与页面布局 | 文件 → 打印；设置 → 打印 | 已有；纸张/方向/布局由 Qt 打印链处理，打印 ICC 与渲染意图交给驱动 | [PrintPreviewDialog](../../ui/src/PrintPreviewDialog.cpp)、[PrintLayout](../../ui/src/PrintLayout.cpp) |

OCR 当前不是表格还原、版面分析、可搜索 PDF 或批量文档识别系统。
工具对源格式的支持需分别看读取链；不能因为主看图器能读 HEIC/RAW，就推定每个独立输出工具都自动复用同样的专用解码器。

## 8. 系统与交互能力 S

| ID | 用户能力 | 当前入口 | 状态与限制 | 源码证据 |
| --- | --- | --- | --- | --- |
| S01 | 默认应用与图片关联设置 | 帮助 → 设为默认看图器；设置 → 文件关联 | 已有；接入 Windows 默认应用机制，实际启动路径仍需安装/升级流程保持一致 | [FileAssociation](../../ui/src/FileAssociation.cpp) |
| S02 | Explorer 右键“使用 JanusPic 打开/浏览” | 安装器注册的图片/文件夹右键 | 基础范围；静态 verb 在 Windows 11 通常位于“显示更多选项” | [安装器](../../packaging/JanusPic.iss) |
| S03 | Explorer 缩略图提供器 | 安装器可选组件 | 条件可用、默认不勾选；独立 x64 WIC COM，不能借用主程序 HEIC/RAW/JXL 解码链 | [Shell 实现](../../shell)、[集成设计](../design/Windows-Shell-Integration.md) |
| S04 | 托盘常驻、全局热键、开机启动 | 设置 → 托盘与后台 | 已有、按用户设置启用；关闭到托盘默认关闭 | [ApplicationTray](../../ui/src/ApplicationTray.cpp)、[GlobalHotkeyManager](../../base/src/GlobalHotkeyManager.cpp) |
| S05 | 单实例复用与启动内容选择 | 设置 → 常规 | 已有；可选空白、恢复、指定文件夹，相关启动设置在重启后生效 | [main](../../app/src/main.cpp)、[SingleInstanceGuard](../../base/src/SingleInstanceGuard.cpp) |
| S06 | 简体中文/English、浅深主题与界面字号 | 设置、顶部主题按钮 | 已有；语言切换重启生效；不承诺所有系统原生对话框都受应用翻译控制 | [SettingsDialog](../../ui/src/SettingsDialog.cpp#L1143) |
| S07 | 自定义鼠标手势与录制 | 设置 → 鼠标手势 | 已有；右/中键手势映射内置动作，尚无任意插件命令绑定 | [GestureMap](../../ui/src/GestureMap.cpp)、[GestureRecordDialog](../../ui/src/GestureRecordDialog.cpp) |
| S08 | 快捷键管理、命令搜索 | 插件 → 工具 → 快捷键管理；`Ctrl+K` | 已有；插件命令可重绑，仍需统一重复默认键与核心动作覆盖范围 | [KeybindingsPlugin](../../plugins/keybindings/src/KeybindingsPlugin.cpp)、[CommandPaletteModel](../../ui/src/CommandPaletteModel.cpp) |
| S09 | 复制图像、复制文件、粘贴图像/文件/文件夹 | 编辑菜单、`Ctrl+C/V`、`Ctrl+Shift+C` | 已有；复制图像含已应用编辑，复制文件取磁盘原文件 | [MainWindow](../../ui/src/MainWindow.cpp#L1558) |
| S10 | 从网址打开图片 | 文件 → 打开网络图片、`Ctrl+U`、粘贴网址 | 已有；下载到临时区再打开，不是云相册同步 | [MainWindow](../../ui/src/MainWindow.cpp#L1628) |
| S11 | 设为桌面壁纸 | 文件菜单中的壁纸入口 | 已有；取当前显示结果并使用现有壁纸样式，不是桌面轮播服务 | [MainWindow](../../ui/src/MainWindow.cpp#L1727) |
| S12 | 回收站删除、覆盖确认、安全写出 | 删除入口、文件保存、设置 → 常规 | 已有；可选择永久删除；文件级操作不由 Ctrl+Z 像素历史恢复 | [SettingsDialog](../../ui/src/SettingsDialog.cpp#L1112)、[SafeSaver](../../core/src/SafeSaver.cpp) |
| S13 | 在线更新检查、安装器校验、绿色包/安装包 | 设置 → 常规 → 检查更新；发布脚本 | 客户端/脚本已有；自动检查默认关闭，正式签名发布和线上资产需单独验收 | [UpdateChecker](../../ui/src/UpdateChecker.cpp#L26)、[UpdateInstaller](../../ui/src/UpdateInstaller.cpp#L474)、[发布流程](../发布流程.md) |

## 9. 插件与扩展能力 X

| ID | 用户能力 | 当前入口 | 状态与限制 | 源码证据 |
| --- | --- | --- | --- | --- |
| X01 | 内置插件查看、分类和管理 | 插件 → 插件中心/插件管理 | 已有；当前构建清单为 26 个插件，不等于 26 个外部生态插件 | [插件清单](../../plugins/CMakeLists.txt)、[主菜单](../../ui/src/MainWindow.cpp#L1596) |
| X02 | 插件停用与生命周期管理 | 插件管理 | 已有；停用可能让相关入口/跨插件服务不可用，运行任务需安全退出 | [PluginManager](../../plugin-sdk/src/PluginManager.cpp) |
| X03 | 通过命令、界面锚点和服务扩展宿主 | 插件 SDK；用户可见结果为菜单/控件 | 已有；ABI 匹配和依赖检查是加载条件，不是任意 DLL 均可直接安装 | [IPlugin](../../plugin-sdk/include/janus/plugin/IPlugin.h)、[PluginManager](../../plugin-sdk/src/PluginManager.cpp) |
| X04 | 签名插件目录搜索、权限/兼容性详情 | 插件中心的市场页面 | 客户端已有；公开目录尚未上线，不能宣称已有可浏览的公开商店 | [PluginMarketWidget](../../ui/src/PluginMarketWidget.cpp)、[目录地址](../../plugin-sdk/src/PluginMarketplace.cpp#L114) |
| X05 | `.jplug` 在线/本地签名安装与升级 | 市场/导入入口 | 条件可用：信任链绑定正式签名宿主；安装选择下次启动生效，开发未签名构建不授予市场信任 | [PluginMarketplace](../../plugin-sdk/src/PluginMarketplace.cpp)、[MarketSignature](../../plugin-sdk/src/MarketSignature.cpp) |
| X06 | 崩溃转储与诊断支持 | 异常时记录；开发/支持流程使用 | 条件可用：Breakpad 为可选依赖；不代表崩溃自动修复或已建立用户反馈平台 | [CrashHandler](../../base/src/CrashHandler.cpp) |

### 26 个内置插件逐项对应

此表按构建清单核对，每个目录只计一次；同一插件可以同时服务多个用户能力。

| # | 插件目录 | 对应能力 | 主要用户入口 |
| --- | --- | --- | --- |
| 1 | `sorting` | B04 | 缩略图条排序/筛选控件 |
| 2 | `favorites` | B10 | 文件 → 收藏/收藏面板 |
| 3 | `keybindings` | S08 | 插件 → 工具 → 快捷键管理 |
| 4 | `geometry` | E02、E03 | 编辑/右键裁剪；插件 → 变换尺寸 |
| 5 | `resize` | E04 | 编辑/右键调整尺寸；插件 → 变换尺寸 |
| 6 | `color-adjust` | E05 | 插件 → 调整增强 |
| 7 | `auto-enhance` | E06 | 插件 → 调整增强 |
| 8 | `matting`（插件 ID 为 `com.janus.ai-matting`） | A01、A02 | 插件 → 调整增强 |
| 9 | `ai-upscale` | A03 | 插件 → 调整增强 |
| 10 | `ai-inpaint` | A04 | 插件 → 调整增强 |
| 11 | `mosaic` | E09 | 编辑/右键马赛克；插件 → 修饰叠加 |
| 12 | `watermark` | E11 | 插件 → 修饰叠加 |
| 13 | `annotation` | E10 | 编辑/右键标注；插件 → 修饰叠加 |
| 14 | `frame` | E12 | 插件 → 修饰叠加 |
| 15 | `filters` | E07 | 插件 → 调整增强 |
| 16 | `redeye` | E08 | 插件 → 调整增强 |
| 17 | `magnifier` | T08 | 插件 → 工具 |
| 18 | `convert` | E13 | 插件 → 变换尺寸 |
| 19 | `batch` | E14 | 插件 → 工具 |
| 20 | `palette` | T07 | 插件菜单顶层 |
| 21 | `image-to-pdf` | T06 | 插件 → 工具 |
| 22 | `long-image-split` | T05 | 插件 → 工具 |
| 23 | `collage` | T04 | 插件 → 工具 |
| 24 | `screenshot` | T01 | 顶部截图；插件 → 工具 |
| 25 | `ocr` | T02 | 编辑/右键提取文字；插件 → 工具 |
| 26 | `qrcode` | T03 | 插件 → 工具 |

构建证据：[plugins/CMakeLists.txt](../../plugins/CMakeLists.txt)；菜单分组证据：[groupedPluginAnchor](../../ui/src/MainWindow.cpp#L4546)。

## 10. 默认设置、构建差别与交付边界

| 项目 | 当前默认/条件 | 对用户意味着什么 |
| --- | --- | --- |
| 透明棋盘格 | 默认关闭 | 透明 PNG 不默认显示棋盘，可在外观设置打开；透明度本身未被改成白色 |
| RAW 看图 | 默认嵌入预览 | 完整解码需设置并重启；两者都需要 LibRaw 专用路径 |
| GPU 画布 | 默认关闭 | 可手动开启：Windows 常规静态图及分层大图走 Direct3D 11，瓦片缓存和每帧上传有独立预算；其他图片保留原画布，非 Windows 沿用 OpenGL。该开关不控制 AI GPU 推理 |
| 自动检查更新 | 默认关闭 | 手动检查会联网；开启自动检查后才在启动时检查 |
| 关闭到托盘 | 默认关闭 | 可按需开启，相关后台行为应在设置中可见 |
| 模型 AI | 模型/运行库按需下载 | 普通看图不需要先安装全部模型；无模型时经典抠图仍可用 |
| Qt-only CI 构建 | `JANUS_ENABLE_THIRDPARTY=OFF` | 不含本地可选 SDK 能力；不能把 CI 基础包等同完整编解码发行包 |
| 完整依赖构建 | Qt + 本地 `3rdparty` 库 | 才具备专用 HEIF/AVIF/JXL、RAW、LibArchive、多页/金字塔 TIFF、EXIF、jpegtran、Breakpad 等能力 |
| 系统组件 | WIC、Windows OCR、Shell 代表帧、打印驱动 | 同一个安装包在不同电脑上的部分能力仍可能不同 |
| 绿色包/安装包 | 已有生成与复核脚本 | 生成本地包、CI 通过、正式签名发布和用户收到升级是四个不同验收阶段 |

上述默认值以 [SettingsDialog](../../ui/src/SettingsDialog.cpp)、[MainWindow](../../ui/src/MainWindow.cpp) 为准；构建差别见 [CMakePresets](../../CMakePresets.json) 和 [CoreContext](../../core/src/CoreContext.cpp)。
完整依赖构建也不是“任何格式必然支持”：库版本、实际 codec、部署文件与运行时能力检查共同决定可用范围。

## 11. 不计入已有能力的明确缺口

| 领域 | 当前已有基础 | 尚未完成/不能对外承诺 | 相关 ID |
| --- | --- | --- | --- |
| 专业色彩 | 嵌入 ICC、sRGB 归一、整数 16-bit | 按显示器 ICC 的完整显示链、每屏转换、HDR 输出、完整 EXR/HDR 工作流 | V17 |
| 摄影显影 | RAW 预览、全尺寸解码、通用调色 | 成熟相机参数化显影、镜头档案校正、完善真实 RAW 样本验证 | V18、E05、E13 |
| 图库管理 | 文件浏览、收藏集、评分与采用/淘汰 | 层级标签、智能相册、人物识别、跨图库搜索、XMP/IPTC 互通 | B01–B10 |
| 非破坏编辑 | 当前会话全局撤销、前后对比 | 可持久保存并重开的编辑参数 sidecar、图层工程、跨会话历史 | E01 |
| 未保存编辑保护 | 当前会话像素历史、安全写出与覆盖确认 | 保存后 dirty 基线、切图/关闭统一的保存／放弃／取消流程；不由现有撤销历史替代 | E01、E15 |
| 批处理自动化 | 可排序流水线、会话内可取消任务队列、逐文件状态、命名与冲突处理 | 完整流水线预设保存、跨重启恢复队列、文件夹监控、计划任务、完整宏系统、模型批量抠图 | E14、A02 |
| AI 扩展 | 本地抠图、超分、消除 | GPU AI、专用人脸修复、老照片上色、任意模型导入 | A02–A05 |
| 工具深度 | 基础截图、系统 OCR、图片转 PDF | 滚动/定时截图、表格/版面 OCR、批量 OCR、PDF 阅读编辑 | T01、T02、T06 |
| 浏览形态 | 单文档看图、多窗口/独立工作台、双页阅读 | 完整多标签文档管理、连续长条漫画阅读模式 | V12、B07 |
| Windows 深度集成 | 静态右键 verb、可选 WIC 缩略图 | Windows 11 一级现代右键命令、Explorer 预览窗格、ARM64 缩略图扩展 | S02、S03 |
| 插件生态 | 26 内置插件、签名市场客户端 | 已上线公开市场、成熟第三方插件供给、公开发布闭环的持续运营 | X01、X04、X05、S13 |

## 12. 后续维护规则

能力状态改变时同时更新本表对应 ID、[路线图](2026-10-18-01-feature-roadmap.md) 和 [模式布局](2026-10-18-03-usage-modes-and-layout.md)。
新增插件需在“26 个内置插件”表与构建清单同时核对；修改菜单时更新真实入口，而不是只改功能名称。
对外宣传应分别写清功能存在、依赖可用、真实样本验证、正式发布四层证据；本清单不提供竞品速度排名。
