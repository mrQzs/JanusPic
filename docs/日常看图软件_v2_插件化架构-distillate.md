---
type: bmad-distillate
sources:
  - "日常看图软件_v2_插件化架构.md"
downstream_consumer: "PRD creation"
created: "2026-04-25"
token_estimate: 4900
parts: 1
---

## 产品定位与核心理念
- 现状说明（2026-10-11）：下文是 2026-04 目标蓝图的历史提炼，候选模型、vcpkg、沙箱与性能描述不应当作当前交付状态。模型抠图、超分、消除、官方市场客户端、TIFF 瓦片和本地配乐均已实现；音乐最终门禁状态见分阶段记录。模型需按需下载，市场正式资产未发布，无原生 overview 巨图首次读取仍有 I/O 成本。当前证据见 [分阶段记录](design/2026-10-11-image-capabilities.md)。
- 产品名称: 日常看图软件 (JanusPic Viewer); 版本 v2.0 架构重构稿; 编写日期 2026-04-25; 重构基线 v1.2 (2026-04-25)
- 核心思路: 极简看图内核 + 渐进式插件生态 (微内核 + 插件化)
- 技术栈锁定: Qt 6.7 LTS + Visual Studio 2022 (MSVC v143, C++20) + OpenCV 4.12 + CMake + vcpkg
- 重构目标对照: 内核职责 30+ 能力 → 仅 7 项 (I/O+渲染+浏览+框架); 模块名为插件实为静态编译 → 二进制+静态双模运行时发现; 全功能启动 → 内核启动后插件懒加载; qmake 散落依赖 → 统一 vcpkg + CMake find_package; MSVC 2019/2022 混用 → VS 2022 v143; OpenCV 4.8.1 → 4.12; AI/危险插件无隔离 → 子进程沙箱 + 共享内存 IPC
- v1.2 列出 112 项扩展能力在 v2.0 映射为 100 个插件 + 内核 7 项; 功能零丢失

## 架构原则
- 微内核: 内核仅做 "打开任意图、流畅看图、不崩"; 其他一律插件
- 插件优先: 任何功能性代码必须先评估能否做成插件; 无法插件化才进内核且必须有 ADR 记录
- 进程隔离可选: 轻量插件同进程加载; 重量级/危险插件 (AI、Lua、网络) 子进程沙箱执行通过 IPC 通信
- ABI 稳定接口: 插件接口加版本号 (IPlugin_v1); 老插件在新内核可降级运行
- 零成本抽象: 插件接口走纯虚函数; 关键热路径 (渲染、解码) 避免虚函数, 改用 Concept/模板特化
- 配置即数据: plugin.json + theme.json 全 JSON, 运行时切换

## 系统分层
- 应用层 JanusPicApp: 启动器、单例守卫、Breakpad 注册、IoC 容器
- 内核层 janus-core.dll: ImageReader + IImageSource (TiffSource/RawSource/QtSource/PluginSource); PyramidRenderer + LRU TileCache; DocumentSession + DirectoryNavigator + RecentFiles; PrecisionImageBuffer (cv::Mat 16/32-bit); ICoreContext
- 插件框架层 janus-plugin-sdk.dll: IPlugin / PluginManager / PluginHost / PluginLoader; EventBus / CommandRegistry / ServiceLocator; PluginIPC (共享内存 + 命名管道)
- 插件层 plugins/*.dll, plugins/*.host.exe: Tier0~Tier7 八档
- UI 层 janus-ui.dll: MainWindow / FloatingToolbar / ThumbnailPanel / AerialView / SettingsCenter / PluginManagerUI
- 基础设施 janus-base.dll: spdlog 日志 / QSettings+JSON 配置 / Breakpad 或 Crashpad / ThreadPool / Profiler

## 内核必备能力 (7 域)
- 图像 I/O: 常规位图 PNG/JPG/BMP (Qt 内置 + OpenCV imdecode 双通道兜底); 大尺寸 TIFF 多页/瓦片/Strip/金字塔 (libtiff 直驱); 相机 RAW 10+ 格式 (LibRaw, 默认 embedded preview); 动画 GIF/WebP (Qt QMovie + libwebp)
- 渲染引擎: 金字塔分块 + LRU 瓦片缓存 (GB 级全景图无卡顿); ROI/Thumbnail 双模 DisplayModeController; 鼠标滚轮缩放/拖拽平移平滑插值; 适应窗口/实际大小 (Ctrl+0 / Ctrl+1); 全屏沉浸式 (F11/Esc)
- 浏览: 文件夹自动扫描 + 文件监控 (异步 QFileSystemWatcher); 左右键翻页缓存预读相邻帧; 缩略图面板底部停靠可隐藏; 鸟瞰图大图全局定位; 最近文件菜单上限 5
- 会话: 自动恢复 (重开还原缩放/旋转/窗口布局); 配置持久化 QSettings + JSON 双轨
- 可靠性: 崩溃转储 Breakpad 生成 .dmp; Undo/Redo 栈 QUndoStack 对插件开放接入
- UI 基础: 主窗口 + 菜单/工具栏由 CommandRegistry 装配, 插件可注入; 悬浮快捷工具栏空闲自动隐藏; JSON 主题 (深/浅/自定义) 运行时切换; i18n 框架 zh_CN/en, 语言文件可由插件追加
- 插件框架: PluginManager 加载/生命周期/依赖解析; EventBus + CommandRegistry + ServiceLocator

## 内核禁止包含的能力 (出核硬性边界)
- 几何变换 (旋转/翻转/裁剪)、缩放算法选择
- 任何调色 (亮度/对比度/Gamma/饱和度/自动色彩)
- 任何画笔类操作 (马赛克/水印/标注)
- EXIF 显示与擦除
- 批量处理任意类型
- 系统集成 (右键菜单/默认查看器/Shell 扩展)
- 分享 (打印/转 PDF/壁纸/邮件/云)
- 素材管理 (标签/星级/搜索/相似图)
- AI 任意能力
- 网络/云存储
- 判定规则: 某能力 "禁用后看图体验完全不受影响" 即属于内核禁止范畴

## 内核接口契约 (对插件)
- ICoreContext 暴露: document/viewer/undoStack; services (IServiceLocator)/eventBus/commands (ICommandRegistry)/config/logger; UI 装配点 mainMenuAnchor/contextMenuAnchor/floatingToolbarAnchor/dockArea; imageSources (IImageSourceRegistry)
- IImageSource: canHandle (magicHeader+filePath); open (filePath+OpenOptions); supportedExtensions; priority (同后缀多源时优先级)
- IPlugin 状态机: Unloaded → Loaded → Initialized → Active → Error
- IPlugin 钩子: metadata / initialize(ctx) / activate / deactivate / shutdown / createConfigWidget / provides
- 导出宏 JANUS_PLUGIN_EXPORT 提供 janus_plugin_create/janus_plugin_destroy 两个 extern C 入口

## 插件元数据规范 (plugin.json)
- 字段: manifest_version, id, name, version, author, license, abi (兼容版本如 janus-plugin-2.0), category, tier (0-7), load_mode (in-process | sub-process), lazy (布尔), depends_on (插件 ID 数组), third_party (库版本约束), ui_anchors, permissions (沙箱权限声明)

## 插件通信机制
- CommandRegistry: 插件注册命令到菜单/工具栏/快捷键; 同步、低开销
- EventBus: 跨插件事件订阅/发布 (如 ImageLoaded、ZoomChanged); 异步、解耦
- ServiceLocator: 插件互相调用接口 (ctx->services()->get<IExifReader>()); 同步 O(1)
- PluginIPC: 共享内存 (图像帧) + 命名管道 (控制流), 用于子进程 AI/Lua; 微秒级 (100µs IPC 延迟可接受)

## 插件加载与崩溃保护
- 启动: 扫描 ./plugins/*.json → 校验 ABI → 拓扑排序 depends_on → lazy=false 加载+initialize → lazy=true 仅注册菜单占位, 用户首次触发时再 dlopen
- in-process: LoadLibrary 直接装载
- sub-process: fork plugin-host.exe + plugin-id; 子进程加载 .dll; 创建 1MB 共享内存 + 命名管道; 主进程用 PluginIPCProxy 调用, 与 in-process 接口一致
- 子进程 SEH 崩溃 → 主进程不退出, 标记插件 Error 状态
- in-process 插件崩溃 → Breakpad 生成 dmp, 主进程退出

## 安全沙箱 (子进程插件)
- 权限声明驱动: filesystem.read/filesystem.write/network.outbound/gpu.cuda/system.shell
- Windows Job Object + AppContainer 限制
- 文件系统: 仅声明目录可访问
- 网络: 仅声明域名可访问
- GPU: 仅声明 gpu.cuda 才挂载 CUDA 库
- 进程创建: 默认禁止

## 插件分级路线 (Tier 0~7, 共 100 个)
- Tier 0 体验微调 (10 项, 0.5~1 天/项): P01 排序与筛选; P02 收藏与点赞 (SQLite, sha1+绝对路径双索引); P03 缩略图尺寸调节 (32~256px); P04 文件名搜索 (通配符+正则); P05 颜色拾取器 (RGB/HEX/HSL/CMYK); P06 HUD 信息覆盖; P07 EXIF 查看与擦除 (exiv2, 替代 v1.2 libexif 字段更全); P08 快捷键自定义 (含 Photoshop/IrfanView 预设); P09 最近浏览历史 (100 张, 超出 v1.2 的 5 个); P10 右键快速另存为 (PNG/JPG q=92/WebP q=85/TIFF)
- Tier 1 编辑基础 (23 项, 1~3 天/项): P11 几何变换 (含无损 JPEG 旋转 jpegtran); P12 缩放尺寸; P13 调色 (16-bit 源精度 LUTManager, 200ms 防抖); P14 自动色彩增强 (灰世界/Retinex/CLAHE); P15 马赛克涂抹; P16 水印; P17 画笔标注 (矢量对象+图层 z-order); P18 边框相框; P19 滤镜库 (.cube LUT); P20 红眼消除; P21 全屏放大镜; P22 画中画放大; P23 双页模式; P24 Before/After 对比滑块; P25 多图同屏对比 (2/3/4 图, 像素级 diff 高亮); P26 长图分割; P27 图片拼接; P28 二维码识别与生成 (ZXing-cpp); P29 调色板色卡 (K-Means); P30 剪贴板互通 (CF_DIB+PNG+文件路径); P31 设为壁纸; P32 图片转 PDF (PoDoFo/QPdfWriter); P33 打印 (含证件照拼版)
- Tier 2 格式扩展 (11 项, 2~5 天/项): P34 HEIC/HEIF (P0; libheif+libde265, 可切 Windows HEIF 系统组件; HEVC 专利约束); P35 AVIF (libavif+dav1d); P36 JPEG XL (libjxl); P37 SVG (Qt SvgRenderer, 关闭 script 防 XSS); P38 PSD 扁平预览 (psd_sdk 或 libpsd, 仅合成图层); P39 ICO/ICNS; P40 EXR (OpenEXR, Tone Mapping Reinhard/ACES/Hable); P41 DDS/TGA/KTX2 游戏纹理 (DirectXTex/nv_dds); P42 视频首帧缩略图 (FFmpeg, 仅解码 I-frame, 不播放); P43 网络 URL 直接打开; P44 压缩包直读 (P0; LibArchive; 单文件 ≤500MB / 总解包 ≤5GB / 文件数 ≤5000 防 zip-bomb; 不递归嵌套)
- Tier 3 批处理流水线 (9 项, 3~7 天/项): P45 批量重命名; P46 批量格式转换 (QtConcurrent 线程数=CPU 核心数); P47 批量调尺寸 (复用 P12 IResizeService); P48 批量加水印 (复用 P16); P49 批量压缩到目标体积 (JPG 二分 quality 30~95 最多 6 次±5% 容差; PNG pngquant 量化; WebP 二分); P50 宏命令录制回放 (基于 CommandRegistry, 支持宏链); P51 监控文件夹自动处理 (QFileSystemWatcher); P52 操作预设管理 (.janus-preset.json); P53 计划任务 (Windows Task Scheduler API)
- Tier 4 系统集成 (10 项, 5~10 天/项): P54 右键菜单 Shell 扩展 (P0; IShellExtInit+IContextMenu COM, Win11 需 IExplorerCommand, 必须 64-bit 独立 .dll); P55 默认查看器设置 (Win11 限制下打开 ms-settings:defaultapps; Win10 IApplicationAssociationRegistration); P56 文件关联注册 (HKCU\Software\Classes); P57 缩略图预览处理程序 (IThumbnailProvider COM, 独立 .dll, 写 thumbcache); P58 Jump List (ICustomDestinationList); P59 多显示器与高 DPI (Per-Monitor V2 manifest, 125%~300%); P60 命令行 CLI (cxxopts, 子命令 view/convert/resize/batch); P61 系统托盘驻留 (内存 <50MB); P62 自动更新 (HTTPS+Ed25519 签名, BSDIFF 增量, Sparkle 风格); P63 截图工具 (区域/窗口/全屏/定时/滚动)
- Tier 5 素材管理 (11 项, 7~15 天/项): P64 标签系统 (SQLite, 嵌套标签); P65 智能文件夹 (规则引擎); P66 相似图片检测 (pHash/dHash/aHash/wHash + Hamming Distance); P67 重复图片清理 (SHA-256 精确 + pHash 视觉); P68 按颜色搜图; P69 星级评分 (写 EXIF Rating 兼容 Adobe Bridge/Lightroom); P70 备注 (XMP dc:description + SQLite); P71 批量打标; P72 GPS 地图视图 (QtLocation+OpenStreetMap); P73 文件夹树形侧栏; P74 瀑布流模式
- Tier 6 网络与云 (6 项, 7~15 天/项): P75 WebDAV/SMB/FTP (libsmbclient GPLv3 风险); P76 云存储 (OneDrive/Dropbox/坚果云 OAuth 2.0); P77 跨设备配置同步 (端到端加密); P78 网络图片缓存 (QNetworkDiskCache, LRU 7 日); P79 局域网 HTTP 分享 (cpp-httplib); P80 邮件发送 (mailto: 或内置 SMTP+STARTTLS/SSL)
- Tier 7 AI 与高级 (20 项, 15~30 天/项, 全部子进程沙箱, 模型按需下载不随安装包): P81 OCR (P1; Tesseract 5/PaddleOCR ONNX 双引擎); P82 AI 抠图 (RMBG-1.4/U²-Net/MODNet, ONNX Runtime); P83 AI 超分辨率 (Real-ESRGAN/SwinIR/GFPGAN, CUDA/OpenVINO); P84 AI 去噪锐化 (NAFNet/Restormer); P85 AI 老照片修复+上色 (Bringing-Old-Photos-Back-to-Life + DeOldify); P86 AI 风格迁移; P87 AI 语义搜图 (CLIP ViT-B/32 量化 300MB + Faiss); P88 AI 自动命名/打标 (CLIP+WordNet+BLIP); P89 AI 自动分类 (MobileViT ~10MB); P90 AI 智能裁剪 (Salient Object Detection); P91 AI 人脸聚类 (RetinaFace+ArcFace+DBSCAN, 本地处理); P92 AI 去水印 (LaMa Inpainting, 显著合规提示); P93 屏幕录制 GIF (DXGI Desktop Duplication, 最大 30fps); P94 GIF 合成/逐帧编辑 (giflib); P95 EXIF 编辑 (exiv2); P96 证件照处理 (1寸/2寸/小2寸/护照/签证); P97 图标提取 (LoadLibraryEx+EnumResourceNames); P98 损坏图片修复 (libjpeg-turbo 容错模式); P99 脚本扩展引擎 (Lua 5.4 + sol2, 子进程沙箱); P100 插件市场 (官方仓库 JSON 索引, 数字签名验证)
- P0 优先级插件: P34 HEIC, P44 压缩包直读, P54 Shell 扩展
- P1 优先级插件: P81 OCR

## 架构关键决策 (ADR)
- ADR-001 锁定 Qt 6.7 LTS: Qt 6 已迁移完成, 决定锁哪个 6.x; 6.7 是当前 LTS, QML+Widgets 并存, 生态库 (QtAdvancedDocking/KDE Frameworks/Qt-Advanced-Stylesheets) 适配最完整; 拒绝 6.8/6.9 (商业 LTS, 社区版仅短期补丁); 对齐 vcpkg qtbase 6.7.x; 商业 ESM 触达后再评估升 6.8
- ADR-002 强制 vcpkg 而非 Conan: vcpkg 与 VS+MSVC 集成最深 (Microsoft.VcpkgTriplet MSBuild + CMake toolchain 一行接入); 图像/AI 库端口质量优于 Conan; 拒绝 Conan 跨平台优势 (本产品锁 Windows, 无需为跨平台妥协)
- ADR-003 LibRaw/libtiff 留在内核: P0 必备格式; 与 PrecisionImageBuffer 的 16/32-bit 源精度管线深度耦合; 单图打开链路不允许 "插件还没加载就拒绝打开 RAW"; 但通过 IImageSource 暴露, 高 priority 插件源可接管
- ADR-004 HEIC 不进核心: HEVC 专利, libheif 静态链接 + 商业发行需 MPEG-LA 授权; 插件化便于免费版/商业版按渠道裁剪; 未来可优先调用 Windows 系统 HEIF 组件
- ADR-005 AI 必须子进程: ONNX Runtime+CUDA 初始化即占数百 MB; 模型推理偶发崩溃; 主进程加载导致显存泄漏+崩溃放大; 代价是 IPC 延迟 100µs 级 (UI 体验可接受)
- ADR-006 Shell 扩展必须独立 .dll: Windows 资源管理器加载 Shell Ext 后不会卸载直到资源管理器重启; 必须极小、无副作用、不依赖主程序运行时; 作为独立 ATL .dll 项目, 仅做 "启动 JanusPic.exe + 命令行参数"
- ADR-007 放弃 qmake: qmake 已停止演进 (Qt 6 仍兼容但官方推荐 CMake); CMake+vcpkg 更适合 50+ 第三方依赖管理; CMake 多目标/接口库/Generator Expression 更适合 SDK+主程序+插件多产物结构

## 第三方依赖 — 核心必备 (进入 janus-core)
- Qt 6 6.7.x LTS (vcpkg qt5-base 实为 Qt6): UI/I18n/Concurrent/Network/SvgWidgets/PrintSupport; LGPLv3 / Commercial; 必须动态链接
- OpenCV 4.12.x (opencv4[contrib]): 图像处理/算法/解码兜底; Apache-2.0
- libtiff 4.6.x (tiff): TIFF 大图金字塔/多页/瓦片; BSD-3
- LibRaw 0.21.x: 相机 RAW 解码 10+ 格式; LGPLv2.1/CDDL-1.0 双协议
- libjpeg-turbo 3.0.x: BSD-3/IJG/zlib
- libpng 1.6.x; libwebp 1.3.x (BSD-3); giflib 5.2.x (MIT); zlib 1.3.x; zstd 1.5.x (BSD-3)
- exiv2 0.28.x: EXIF/IPTC/XMP; GPLv2 — 自身需开源或购商业版
- Little CMS 2 (lcms) 2.16.x: ICC 色彩管理转 sRGB; MIT
- Breakpad 或 Crashpad: 崩溃转储 .dmp; BSD-3
- spdlog 1.14.x (MIT); fmt 10.x (MIT, spdlog 依赖); nlohmann/json 3.11.x (MIT)
- OpenSSL 3.x: TLS/SHA/Crypto; Apache-2.0

## 第三方依赖 — 格式扩展 (按需)
- libheif 1.17.x (含 [hevc] 启用 HEVC, HEVC 专利问题); libde265 1.0.15 (libheif 后端)
- libavif 1.0.x; dav1d 1.4.x (AV1 解码器)
- libjxl 0.10.x (JPEG XL)
- OpenEXR 3.2.x; Imath 3.1.x (HDR 工业标准)
- DirectXTex (DDS BC1~BC7)
- psd_sdk 或 libpsd (PSD 扁平图层预览, 自集成不进 vcpkg)
- LibArchive 3.7.x [bzip2,libxml2,lz4,lzma,lzo,zstd] (P44 压缩包)
- FFmpeg 6.x [avcodec,avformat,swscale] (P42 视频缩略图; LGPL)

## 第三方依赖 — AI 推理 (子进程)
- ONNX Runtime 1.17.x (含 CUDA / DirectML EP)
- TensorRT 10.x (NVIDIA SDK, GPU 加速可选)
- OpenVINO 2024.x (Intel iGPU/NPU; Apache-2.0)
- NCNN 1.0.x (轻量 ARM/CPU; BSD-3)
- Tesseract OCR 5.3.x (Apache-2.0); Leptonica 1.84.x (BSD)
- PaddleOCR (仅 ONNX 模型文件, 中文优势)
- Faiss 1.7.x (向量索引, MIT)

## 第三方依赖 — 工具与扩展
- ZXing-cpp 2.2.x (P28 二维码, Apache-2.0); PoDoFo 0.10.x (P32 PDF, LGPL)
- cxxopts 3.x (P60 CLI, MIT); cpp-httplib 0.15.x (P79 LAN, MIT)
- sol2 3.3.x (Lua 绑定); Lua 5.4.x (P99 脚本)
- bsdiff/bspatch (P62 增量更新, BSD-2, 自集成)
- libsmbclient 4.x (P75 SMB, GPLv3 仅链接库谨慎)
- pngquant/libimagequant 2.18.x (P49, GPLv3)

## 第三方依赖 — 测试与开发
- GoogleTest 1.14.x (单元测试, BSD-3)
- benchmark 1.8.x (性能基准, Apache-2.0)
- doctest 2.4.x (轻量测试可选, MIT)
- Catch2 3.x (行为测试可选, BSL-1.0)

## Windows 系统 API (无需 vcpkg)
- WTL/ATL: COM 模板库 (P54 Shell Ext, P57 Thumb Provider)
- Windows Imaging Component (WIC): 系统 HEIF/图像组件回退 (P34 HEIC 后端选项)
- Direct3D 11 + DXGI: 屏幕捕获 (P93)
- Windows Credential Manager: 凭证存储 (P75/P76/P80)
- Windows Task Scheduler API: 定时任务 (P53)

## License 风险与合规
- 安全 (商业友好): OpenCV/libpng/libwebp/nlohmann-json/spdlog/fmt/cxxopts/cpp-httplib/sol2/ZXing/OpenEXR (BSD/MIT/Apache-2.0)
- 注意: Qt 6 LGPLv3 必须动态链接否则需购商业版; FFmpeg LGPL 同; LibRaw LGPL/CDDL 双协议; exiv2 GPLv2 自身需开源或购商业; PoDoFo LGPL
- 高风险: HEVC 专利 (libheif 解码 HEVC 商业发行需 MPEG-LA 授权); AVC/HEVC 编码; pngquant GPLv3; libsmbclient GPLv3
- 合规策略: 商业版默认不内置 HEIC 编码 + GPLv3 系列库; 由 P100 插件市场按需安装, 合规风险下沉到用户

## 构建工具链
- IDE: Visual Studio 2022 17.10+; 编译器 MSVC v143 (toolset 14.40+); C++20
- 构建系统: CMake 3.28+ (取代 qmake)
- 包管理: vcpkg manifest mode
- Qt: 6.7 LTS (qtbase/qttools/qtsvg/qtimageformats)
- 静态分析: clang-tidy + Visual Studio Code Analysis
- 单元测试: GoogleTest
- CI/CD: GitHub Actions / Azure Pipelines
- 安装包: WiX 4 / Inno Setup
- vcpkg.json 含 builtin-baseline, 平台限定 platform=windows (libheif/libde265/libavif/dav1d/libjxl), overrides 锁定 qtbase 6.7.2 / opencv4 4.12.0
- CMakePresets 含 msvc-x64-release: Ninja 生成器, vcpkg toolchain, MultiThreadedDLL 运行时, JANUS_ENABLE_HEIC=ON, JANUS_ENABLE_AI=ON
- 项目目录: core/ (janus-core.dll); plugin-sdk/; ui/; base/; app/ (JanusPic.exe); plugins/{heic-decoder, archive-reader, shell-ext (独立 ATL), ai-matting (含 host.exe 子进程)…}; third_party/ (psd_sdk 等不进 vcpkg); docs/; tests/

## 迁移路径 v1.2 → v2.0
- 总原则: 先升地基, 再拆插件, 再补功能; 不要边重构边加功能
- Phase A 基础设施对齐 (1.5~2 周): qmake → CMake+vcpkg manifest (5 天); Qt 6 子模块拉齐 qttools/qtsvg/qtimageformats + 清理 QT_DISABLE_DEPRECATED_BEFORE (2 天); OpenCV 4.8 → 4.12 API 检查 + cv::Mat 浮点精度链路 (2 天); libexif → exiv2 迁移 (2 天); 单元测试基线 GoogleTest 接入核心覆盖率 ≥50% (3 天)
- Phase B 内核瘦身 (2~3 周): 抽取 IPlugin/ICoreContext/EventBus/CommandRegistry 到 plugin-sdk (5 天); 拆 P11~P14, P07 插件 (5 天); 缩略图面板/鸟瞰图保留 UI 但走 ServiceLocator 解耦 (2 天); 拆 P45/P46 (3 天); 拆 P15/P16 顺便完成 v1.2 进行中状态 (5 天)
- Phase C 渐进补能力 (持续): 按 Tier 0~7 顺序滚动开发, 每个 Tier 完成一档发布一次小版本
- Phase D AI 子进程沙箱 (里程碑): Tier 7 启动前先完成 PluginIPC 基建 (共享内存+命名管道+子进程崩溃保护); 否则 AI 插件直接进主进程 = 内存爆炸+崩溃放大

## 范围边界 (in/out/deferred)
- 内核范围 (in): I/O + 渲染 + 浏览 + 会话 + 可靠性 + UI 基础 + 插件框架 (7 域)
- 内核范围外 (out, 必须出核): 几何变换/调色/画笔类/EXIF 显示与擦除/批处理/系统集成/分享/素材管理/AI/网络云存储
- v2.0 总产物范围 (in): 内核 + 100 个插件分 8 档 + 统一 vcpkg+CMake + 子进程沙箱+IPC
- 优先发布 (P0): P34 HEIC 解码、P44 压缩包直读、P54 Shell 扩展
- 优先发布 (P1): P81 OCR
- 商业版默认排除 (deferred 至 P100 市场按需): HEIC 编码、GPLv3 系列库 (pngquant/libsmbclient)
- AI 插件模型按需下载, 不随安装包分发

## 风险与合规要点
- HEVC/AVC 专利: 商业发行 libheif 需 MPEG-LA 授权; 通过插件化 + 系统 HEIF 组件回退降低暴露
- exiv2 GPLv2: 直接静态链接将传染主程序, 需法务审查或动态链接隔离
- libsmbclient/pngquant GPLv3: 建议外置为可选下载组件
- Qt LGPLv3: 必须动态链接, 否则触发商业版购买
- AI 子进程崩溃放大: PluginIPC 必须先于 Tier 7 完成
- Shell Ext 资源管理器不卸载: 必须极小、独立 .dll、零副作用
- P92 AI 去水印: 显著合规提示, 仅限本人版权或已授权图片
- P44 压缩包: zip-bomb 防护 (单文件 ≤500MB / 总解包 ≤5GB / 文件数 ≤5000 / 不递归嵌套)
- P37 SVG: 关闭 <script> 防 XSS

## 成功标准 (隐式)
- 内核可单独运行, 无任何插件也能打开图片
- 任何不属于看图本身的能力必须出核 (硬性边界判定: 禁用后看图体验完全不受影响)
- v1.2 的 112 项扩展能力在 v2.0 全部映射, 功能零丢失
- GB 级全景图金字塔分块+LRU 瓦片缓存无卡顿
- 子进程插件崩溃不导致主程序退出
- 插件 ABI 版本化, 老插件在新内核可降级运行
- 核心模块单元测试覆盖率 ≥ 50% (Phase A 基线)

## 用户场景 (隐式 — 来自插件功能描述)
- 普通看图用户: 流畅打开任意格式 + 浏览翻页 + 缩略图
- 摄影师/选片: P25 多图同屏对比、P69 星级评分 (兼容 Adobe Bridge/Lightroom)、P66 相似图聚类、RAW 解码
- 漫画阅读: P23 双页 + P44 压缩包直读 = Honeyview 模式
- 设计师/博主: P29 调色板色卡 (导出 ASE/Procreate .swatches)、P19 滤镜 LUT、P38 PSD 预览
- 电商/朋友圈: P26 长图分割、P27 图片拼接 (九宫格)
- 文档处理: P81 OCR、P32 图片转 PDF、P38 PSD
- 老照片用户: P85 修复+上色、P14 自动色彩、P83 超分
- 系统集成用户: P54 右键菜单、P57 缩略图预览、P55 默认查看器
- 命令行/CI 用户: P60 CLI、P53 计划任务
- 隐私敏感用户: P07 EXIF 擦除 (GPS/序列号/Maker Note)、P91 人脸聚类本地处理

## 开放问题 (隐式)
- Qt 6.8 商业 LTS 触达后是否升级 (ADR-001 留待评估)
- libheif 系统组件 vs 自带库的优先级 (Windows 版本差异)
- psd_sdk 与 libpsd 二选一 (PSD 后端)
- PoDoFo 与 QPdfWriter 二选一 (PDF 输出)
- Breakpad 与 Crashpad 二选一 (崩溃转储)
- 插件签名机制具体实现 (P100 市场)
- 插件市场仓库托管与审核流程
