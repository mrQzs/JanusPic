# JanusPic 产品需求文档（PRD）

> **产品名称**：日常看图软件（JanusPic Viewer）
> **文档版本**：v2.0（汇总稿）
> **编写日期**：2026-05-22
> **需求基线**：`日常看图软件_v2_插件化架构.md`（v2.0，2026-04-25）
> **基准口径**：**混合** —— 以 v2.0 目标蓝图为主线，标注当前代码已落地情况与偏差
> **配套文档**：[技术架构文档](./技术架构文档.md)

---

## 状态标记约定

本文档贯穿使用以下标记，区分"蓝图规划"与"当前已落地"：

| 标记 | 含义 |
|------|------|
| ✅ 已实现 | 已在当前代码库落地并有测试覆盖 |
| 🚧 进行中 | 部分实现 / 接口已就位但功能未完整 |
| 📋 规划中 | 蓝图已定义，尚未开始 |
| ⚠️ 偏差 | 当前实现与蓝图规划存在差异（已在正文说明） |

---

## 目录

1. [产品概述](#1-产品概述)
2. [目标用户与场景](#2-目标用户与场景)
3. [产品范围](#3-产品范围)
4. [内核功能需求](#4-内核功能需求)
5. [插件功能需求](#5-插件功能需求)
6. [非功能需求](#6-非功能需求)
7. [发布路线图与当前进度](#7-发布路线图与当前进度)
8. [成功标准与验收口径](#8-成功标准与验收口径)
9. [开放问题](#9-开放问题)
10. [附录](#10-附录)

---

## 1. 产品概述

### 1.1 产品定位

JanusPic 是一款 **Windows 桌面看图软件**，核心理念为 **"极简看图内核 + 渐进式插件生态"**：

- **内核只做三件事**：打开任意图、流畅看图、不崩。
- **其余一切皆插件**：编辑、批处理、格式扩展、系统集成、素材管理、网络云、AI —— 全部以插件形态渐进式交付。

产品名 "Janus"（双面神）寓意一体两面：对普通用户是开箱即用的轻量看图器；对进阶用户是可无限扩展的图像工作台。

### 1.2 核心理念

| 理念 | 说明 |
|------|------|
| 微内核 | 内核职责从 v1.2 的 30+ 能力收敛为 **7 项**（I/O + 渲染 + 浏览 + 会话 + 可靠性 + UI 基础 + 插件框架） |
| 插件优先 | 任何"功能性"代码必须先评估能否做成插件；无法插件化才进内核，且必须有 ADR 记录 |
| 功能零丢失 | v1.2 列出的 112 项扩展能力，在 v2.0 全部映射为 **100 个插件 + 内核 7 项** |
| 渐进式交付 | 插件分 Tier 0~7 八档，由易到难滚动开发，每档完成发布一次小版本 |
| 进程隔离可选 | 轻量插件同进程加载；重量级 / 危险插件（AI、Lua、网络）子进程沙箱执行 |

### 1.3 与上一代（v1.2）的关系

v2.0 是 v1.2 的**架构重构版**，目标是把"名义插件、实为静态编译的单体"重构为"微内核 + 真插件"。重构核心目标对照：

| 目标 | v1.2 现状 | v2.0 目标 |
|------|-----------|-----------|
| 内核职责 | 含旋转/调色/批处理等 30+ 能力 | 仅 7 项 |
| 扩展机制 | 模块名义插件，实为静态编译 | 二进制 + 静态双模，运行时发现 |
| 启动开销 | 全功能启动 | 内核启动后按需懒加载 |
| 危险插件隔离 | 无方案 | 子进程沙箱 + 共享内存 IPC |

> ✅ **技术栈决策**：v2.0 汇总稿确认技术栈为 **Qt 6.10.1 + 本地 `3rdparty/` 预编译库 + Qt Test + OpenCV（CUDA 12.8）**，正式取代原蓝图的 Qt 6.7 LTS / vcpkg / GoogleTest 设定。详见[技术架构文档](./技术架构文档.md) §9 ADR 与本文 §7.3。

### 1.4 衍生产品线（远期）

`docs/后续/医学科研图像查看器_v2_插件化架构.md` 定义了基于同一微内核的两条衍生线 —— **JanusPic Medical Suite** 与 **Research Suite**，通过"共享成像基础域 + 医学域 + 科研域"三层插件实现，**不是代码分支，而是同一内核之上的插件定制**。本 PRD 范围聚焦日常看图主线，衍生线作为架构延展性的验证目标。

---

## 2. 目标用户与场景

### 2.1 用户画像

| 用户类型 | 核心诉求 | 关键能力依赖 |
|----------|----------|-------------|
| 普通看图用户 | 流畅打开任意格式、翻页、缩略图 | 内核 |
| 摄影师 / 选片 | 多图对比、星级评分、相似图聚类、RAW | P25 / P69 / P66 + 内核 RAW |
| 漫画阅读 | 压缩包直读 + 双页 | P44 + P23（= Honeyview 模式） |
| 设计师 / 博主 | 色卡提取、滤镜 LUT、PSD 预览 | P29 / P19 / P38 |
| 电商 / 朋友圈 | 长图分割、九宫格拼接 | P26 / P27 |
| 文档处理 | OCR、图片转 PDF、PSD | P81 / P32 / P38 |
| 老照片用户 | 修复上色、自动色彩、超分 | P85 / P14 / P83 |
| 系统集成用户 | 右键菜单、缩略图预览、默认查看器 | P54 / P57 / P55 |
| 命令行 / CI 用户 | CLI、计划任务 | P60 / P53 |
| 隐私敏感用户 | EXIF 擦除、人脸聚类本地处理 | P07 / P91 |

### 2.2 典型使用场景

1. **秒开看图**：双击任意图片，内核在无任何插件时也能立即打开并流畅浏览整个文件夹。✅
2. **漫画连看**：拖入一个 `.cbz`/`.zip`，免解压直接翻页，双页对开。📋（P44 + P23）
3. **摄影选片**：同屏对比 2~4 张连拍，打星级（写入 EXIF，兼容 Lightroom），相似图自动聚类后一键留优。📋
4. **隐私清理**：发图前一键"安全另存为"，擦除 GPS / 设备序列号 / Maker Note。📋（P07）
5. **AI 增强**：对老照片一键去噪、超分、上色 —— 全部在子进程沙箱运行，失败不拖垮主程序。📋（Tier 7）

---

## 3. 产品范围

### 3.1 内核范围（IN —— 必须内置）

内核必备 **7 项能力域**（详见 §4）：图像 I/O、渲染引擎、浏览、会话、可靠性、UI 基础、插件框架。

> **底线**：内核可单独跑起来打开图片，即使没有任何插件。

### 3.2 内核禁止范围（OUT —— 必须出核）

以下能力**禁止进入内核**，一律插件化：

- 几何变换（旋转/翻转/裁剪）、缩放算法选择
- 任何调色（亮度/对比度/Gamma/饱和度/自动色彩）
- 任何"画笔类"操作（马赛克/水印/标注）
- EXIF 显示与擦除
- 批量处理任意类型
- 系统集成（右键菜单/默认查看器/Shell 扩展）
- 分享（打印/转 PDF/壁纸/邮件/云）
- 素材管理（标签/星级/搜索/相似图）
- AI 任意能力
- 网络 / 云存储

> **判定规则**：某能力如果"**禁用后看图体验完全不受影响**"，就属于内核禁止范畴。

### 3.3 总产物范围

v2.0 总产物 = **内核 7 项 + 100 个插件（分 8 档）+ 统一构建工具链 + 子进程沙箱 + IPC**。

### 3.4 优先级

| 优先级 | 插件 | 理由 |
|--------|------|------|
| 🔴 P0 | P34 HEIC 解码 | iPhone 默认格式，刚需 |
| 🔴 P0 | P44 压缩包直读 | 漫画阅读立身之本（对标 Honeyview） |
| 🔴 P0 | P54 右键菜单 Shell 集成（✅ 静态 verb 基础范围） | 系统集成入口；Win11 位于“显示更多选项” |
| 🟠 P1 | P81 OCR（✅ Windows 系统 API 基础范围） | 高频文档场景；完整双引擎仍待补 |

### 3.5 商业版默认排除（合规下沉）

商业版默认**不内置** HEIC 编码 + GPLv3 系列库（pngquant / libsmbclient），由 P100 插件市场按需安装，合规风险下沉到用户。AI 模型按需下载，不随安装包分发。

---

## 4. 内核功能需求

> 标注每项的当前落地状态。内核接口契约详见[技术架构文档 §5](./技术架构文档.md)。

### 4.1 图像 I/O

| 编号 | 需求 | 实现方式 | 状态 |
|------|------|----------|------|
| FR-IO-1 | 常规位图 PNG/JPG/BMP | Qt 内置 + OpenCV `imdecode` 双通道兜底 | ✅ `QtImageSource` 默认通道；✅ `OpenCvImageSource` 可选兜底（`JANUS_USE_OPENCV=ON`） |
| FR-IO-2 | 大尺寸 TIFF（多页/瓦片/Strip/金字塔） | libtiff 直驱 | 🚧 `TiffImageSource` 已实现显示级解码与多页帧访问；瓦片/金字塔/源精度保留待后续切片 |
| FR-IO-3 | 相机 RAW（10+ 主流） | LibRaw，默认 embedded preview | 🚧 `RawImageSource` 已实现 LibRaw embedded thumbnail 显示路径；完整 demosaic/色彩管理/真实相机样本验收待后续切片 |
| FR-IO-4 | 动画 GIF/WebP | Qt QMovie + libwebp | 📋 |
| FR-IO-5 | 格式可扩展 | 插件经 `IImageSource` 注册新格式 | ✅ `IImageSourceRegistry` 已就位 |

> 📌 **当前 I/O 现状**：`QtImageSource`（Qt 内置格式）为默认通道；`TiffImageSource` 已通过 libtiff 接入显示级 TIFF 解码和多页 `IImageStream`；`RawImageSource` 已通过 LibRaw 接入 embedded thumbnail 显示路径；启用 `JANUS_USE_OPENCV=ON` 时，`OpenCvImageSource` 作为低优先级 `imdecode` 兜底通道注册。RAW 完整 demosaic/色彩管理/真实相机样本验收、TIFF 瓦片/金字塔和高精度 `PrecisionImageBuffer` 管线仍待后续切片落地。

### 4.2 渲染引擎

| 编号 | 需求 | 状态 |
|------|------|------|
| FR-RD-1 | 金字塔分块 + LRU 瓦片缓存（GB 级全景无卡顿） | 📋 `IPyramidViewer` 为骨架接口；当前为 `QGraphicsView` 实现，非金字塔/瓦片 |
| FR-RD-2 | ROI / Thumbnail 双模决策（DisplayModeController） | 📋 |
| FR-RD-3 | 鼠标滚轮缩放 / 拖拽平移（平滑插值） | ✅ 指针锚定缩放 + 拖拽平移 |
| FR-RD-4 | 适应窗口 / 实际大小（Ctrl+0 / Ctrl+1） | ✅ Fit / Actual / Free 三模 |
| FR-RD-5 | 全屏沉浸式（F11 / Esc） | ✅ |

### 4.3 浏览

| 编号 | 需求 | 状态 |
|------|------|------|
| FR-BR-1 | 文件夹自动扫描 + 文件监控 | ✅ `DirectoryNavigator` 扫描 + `refresh()`；UI 以 `QFileSystemWatcher` + 200ms 防抖同步外部增删 |
| FR-BR-2 | 左右键翻页 + 相邻帧缓存预读 | ✅ 翻页（环绕）+ 异步预读相邻帧 |
| FR-BR-3 | 缩略图面板（底部停靠，可隐藏） | ✅ 底部 QDockWidget + 双向高亮同步 + 可见状态持久化 |
| FR-BR-4 | 鸟瞰图导航（大图全局定位） | 📋 |
| FR-BR-5 | 最近文件菜单（上限 5） | ✅ `RecentFiles`（MRU，持久化） |

### 4.4 会话

| 编号 | 需求 | 状态 |
|------|------|------|
| FR-SS-1 | 会话自动恢复（重开还原缩放/旋转/窗口布局） | 🚧 已恢复窗口几何、停靠布局、最后打开文件；缩放/旋转仍待后续 |
| FR-SS-2 | 配置持久化（QSettings + JSON 双轨） | 🚧 `ConfigStore`（QSettings）已实现；JSON 轨待补 |

### 4.5 可靠性

| 编号 | 需求 | 状态 |
|------|------|------|
| FR-RB-1 | 崩溃转储（Breakpad 生成 `.dmp`） | ✅ `CrashHandler` 已在启动时安装；Release 生成 `.dmp`，Debug 因本地 Breakpad 仅有 Release 静态库而走 no-op |
| FR-RB-2 | Undo/Redo 栈（QUndoStack，对插件开放） | 📋 |

### 4.6 UI 基础

| 编号 | 需求 | 状态 |
|------|------|------|
| FR-UI-1 | 主窗口 + 菜单/工具栏（由 CommandRegistry 装配，插件可注入） | ✅ MainWindow + 文件/视图菜单；插件经 CommandRegistry 注入 |
| FR-UI-2 | 悬浮快捷工具栏（空闲自动隐藏） | 📋 |
| FR-UI-3 | JSON 主题系统（深/浅/自定义，运行时切换） | 📋 |
| FR-UI-4 | i18n 框架（zh_CN / en，宿主与内置插件统一目录） | ✅ |

### 4.7 插件框架

| 编号 | 需求 | 状态 |
|------|------|------|
| FR-PF-1 | PluginManager（加载、生命周期、依赖解析） | 🚧 `PluginManager`（scan/loadAll/unloadAll）已实现，加载时校验 manifest 与二进制 `janus_plugin_abi()`，并按 `depends_on` 拓扑排序；懒加载待补 |
| FR-PF-2 | EventBus（异步事件订阅/发布） | ✅ |
| FR-PF-3 | CommandRegistry（命令注册到菜单/工具栏/快捷键） | ✅ |
| FR-PF-4 | ServiceLocator（插件间接口调用） | ✅ |
| FR-PF-5 | PluginIPC（子进程共享内存 + 命名管道） | 📋 Tier 7 前置基建 |

---

## 5. 插件功能需求

100 个插件分 **Tier 0~7** 八档，由易到难。本节按档位概述；完整逐项清单见[附录 A.1](#a1-插件完整清单p01p100)。各插件详细功能描述见需求基线文档 `日常看图软件_v2_插件化架构.md` §4。

> **当前状态**：示例插件 `sample-hello` 已被首个真实插件 **P01 排序与筛选**（`plugins/sorting`）取代。**Tier 0 全部 10 项（P01–P10）已完成**（✅）；Tier 1 已落地 **P11–P21**，并补齐 P28 二维码识别/生成；Tier 4 已完成 P54 静态右键基础入口、P57 受限 WIC 缩略图、P63 基础截图；Tier 7 已完成 P81 Windows 系统 OCR 基础范围和 P82 无模型本地抠图基础范围。各项受限边界见 §7.2 与附录 A.1，不能据此视为对应 Tier 全部完成。

| Tier | 主题 | 项数 | 单项工作量 | 代表插件 | 优先项 |
|------|------|------|-----------|----------|--------|
| **0** | 体验微调 | 10（P01–P10） | 0.5~1 天 | 排序筛选、收藏、颜色拾取、EXIF 查看擦除、快捷键自定义 | —— |
| **1** | 编辑基础 | 23（P11–P33） | 1~3 天 | 几何变换、调色、马赛克、水印、标注、滤镜、多图对比、拼接、转 PDF、打印 | —— |
| **2** | 格式扩展 | 11（P34–P44） | 2~5 天 | **HEIC**、AVIF、JXL、SVG、PSD、EXR、视频缩略图、**压缩包直读** | 🔴 P34 / P44 |
| **3** | 批处理流水线 | 9（P45–P53） | 3~7 天 | 批量重命名/转换/调尺寸/加水印/压缩、宏录制回放、监控文件夹、计划任务 | —— |
| **4** | 系统集成 | 10（P54–P63） | 5~10 天 | **右键 Shell 扩展**、默认查看器、缩略图预览处理、Jump List、高 DPI、CLI、托盘、自动更新、截图 | 🔴 P54 |
| **5** | 素材管理 | 11（P64–P74） | 7~15 天 | 标签、智能文件夹、相似图检测、重复清理、星级评分、GPS 地图、文件夹树、瀑布流 | —— |
| **6** | 网络与云 | 6（P75–P80） | 7~15 天 | WebDAV/SMB/FTP、云存储、配置同步、网络缓存、局域网分享、邮件 | —— |
| **7** | AI 与高级 | 20（P81–P100） | 15~30 天 | **OCR**、抠图、超分、去噪、修复上色、语义搜图、人脸聚类、去水印、脚本引擎、插件市场 | 🟠 P81 |

> ⚠️ **Tier 7 硬约束**：自带模型或第三方推理运行时的高级插件**必须走子进程沙箱**，模型按需下载、不随安装包分发。P81 当前交付的是无自带模型的 Windows.Media.Ocr 系统能力适配器；P82 当前交付的是纯 Qt、无模型的边界连通实现，两者的本地基础版均可留在进程内。未来 Tesseract/PaddleOCR 双引擎及 P82 模型 AI 后端仍须先完成 PluginIPC 基建（见 §7 Phase D）。

---

## 6. 非功能需求

### 6.1 性能

| 编号 | 需求 | 指标 | 状态 |
|------|------|------|------|
| NFR-P-1 | GB 级全景图浏览无卡顿 | 金字塔分块 + LRU 瓦片缓存 | 📋 |
| NFR-P-2 | 打开/翻页无阻塞 | 后台异步解码，UI 线程不阻塞 | ✅ `DocumentSession` 异步 + 加载占位 |
| NFR-P-3 | 相邻帧预读 | 翻页命中缓存即时显示 | ✅ `FrameCache`（线程安全 LRU，默认 512MB）+ 邻居预读 |
| NFR-P-4 | 子进程 IPC 延迟 | 微秒级（~100µs 可接受） | 📋 |
| NFR-P-5 | 托盘驻留内存 | < 50MB | 📋（P61） |

### 6.2 可靠性

| 编号 | 需求 | 状态 |
|------|------|------|
| NFR-R-1 | 子进程插件崩溃**不导致主程序退出**，标记 `Error` 状态 | 📋 |
| NFR-R-2 | in-process 插件崩溃 → Breakpad 生成 dmp | ✅ Release 已安装 Breakpad handler；写 dump 后不吞真实异常，主进程继续按未处理崩溃退出 |
| NFR-R-3 | 解码失败优雅降级（清除加载占位、提示错误） | ✅ `document.error` 事件 + UI 处理 |

### 6.3 兼容性与 ABI 稳定

| 编号 | 需求 | 状态 |
|------|------|------|
| NFR-C-1 | 插件接口版本化（`abi: janus-plugin-2.0`），老插件在新内核可降级运行 | 🚧 接口 append-only 虚表约定就位；加载器已校验 manifest `abi` 与二进制 `janus_plugin_abi()` 均为 `janus-plugin-2.0`，不兼容/缺失入口会拒载；版本协商或降级逻辑待补 |
| NFR-C-2 | 二进制插件 + 静态插件双模 | 🚧 二进制（QLibrary 动态加载）已实现；静态插件模式待补 |

### 6.4 安全（子进程沙箱）

| 编号 | 需求 | 状态 |
|------|------|------|
| NFR-S-1 | 权限声明驱动（`filesystem.read/write`、`network.outbound`、`gpu.cuda`、`system.shell`） | 🚧 `PluginMetadata.permissions` 字段已就位；执行未落地 |
| NFR-S-2 | Windows Job Object + AppContainer 限制文件/网络/GPU/进程创建 | 📋 |
| NFR-S-3 | P37 SVG 关闭 `<script>` 防 XSS；P44 压缩包 zip-bomb 防护（单文件 ≤500MB / 总解包 ≤5GB / ≤5000 文件 / 不递归） | 📋 |

### 6.5 可维护性与可测试性

| 编号 | 需求 | 状态 |
|------|------|------|
| NFR-M-1 | 核心模块单元测试覆盖率 ≥ 50%（Phase A 基线） | 🚧 已建立测试基线；测试框架确认采用 **Qt Test**（见架构 ADR-008） |
| NFR-M-2 | 静态分析（clang-tidy + VS Code Analysis） | 📋 ⚠️ 当前启用 `/W4 /permissive-` |

### 6.6 国际化与可定制

- i18n：zh_CN / en，宿主与内置插件统一目录，设置/命令行可选。✅
- 主题：JSON 驱动深/浅/自定义，运行时切换。📋
- 配置即数据：`plugin.json` + `theme.json` 全 JSON。🚧（plugin.json 已支持）

### 6.7 合规

| 风险 | 应对策略 |
|------|----------|
| HEVC/AVC 专利（libheif 解码 HEVC，商业发行需 MPEG-LA 授权） | 插件化 + 系统 HEIF 组件回退；商业版默认不内置 HEIC 编码 |
| Qt LGPLv3 | 必须**动态链接** |
| libexif LGPL-2.1 / FFmpeg LGPL / LibRaw LGPL-CDDL / PoDoFo LGPL | 动态链接隔离或法务审查（libexif 为 LGPL，动态链接即合规） |
| pngquant / libsmbclient GPLv3 | 外置为可选下载组件，下沉到 P100 市场 |

> 完整 License 风险逐库清单见[技术架构文档](./技术架构文档.md)依赖章节。

---

## 7. 发布路线图与当前进度

### 7.1 迁移路线（蓝图）

> 总原则：**先升地基，再拆插件，再补功能**。不要边重构边加功能。

| 阶段 | 内容 | 工作量 | 状态 |
|------|------|--------|------|
| **Phase A** 基础设施对齐 | 构建系统迁移、Qt 子模块拉齐、OpenCV 升级、EXIF 读取（libexif，已定为正式选型）、测试基线 ≥50% | 1.5~2 周 | 🚧 部分（见下偏差） |
| **Phase B** 内核瘦身 | 抽取 IPlugin/ICoreContext/EventBus/CommandRegistry 到 SDK；拆 P11~P14/P07/P45/P46/P15/P16 | 2~3 周 | 🚧 SDK 抽取✅；插件拆分未开始 |
| **Phase C** 渐进补能力 | 按 Tier 0~7 顺序滚动开发，每档发布小版本 | 持续 | 📋 |
| **Phase D** AI 子进程沙箱 | Tier 7 前完成 PluginIPC 基建（共享内存 + 命名管道 + 崩溃保护） | 里程碑 | 📋 |

### 7.2 当前实际进度（已落地切片）

当前项目处于 **Phase A/B 早期**，已按"内核浏览闭环 + I/O 地基 + 可靠性地基"路线交付十一个地基切片，并在其上滚动开发 Tier 0 体验功能与若干增强：

| 切片 | 内容 | 状态 |
|------|------|------|
| 切片 1 — 内核浏览闭环 | DirectoryNavigator、RecentFiles、ImageView(QGraphicsView)、MainWindow 菜单、拖放、状态栏 | ✅ |
| 切片 2 — 缩略图条 | 底部 QDockWidget、ThumbnailLoader/ThumbnailModel、双向高亮同步、可见状态持久化、`entries()` | ✅ |
| 切片 3a — 异步打开 + 预读 | 异步 DocumentSession、FrameCache、`document.loading` 事件、加载占位、邻居预读 | ✅ |
| 切片 3b — 内存优化设置 | FrameCache 运行时预算、`IDocumentSession::setCacheBudget`、设置菜单与持久化 | ✅ |
| 切片 3c — 鸟瞰图浮层 | `AerialOverlay`、视口矩形、点击/拖动定位、Ctrl+B 持久化 | ✅ |
| 切片 4 — 目录文件监控 | `DirectoryNavigator::refresh()`、`QFileSystemWatcher`、缩略图/状态栏实时同步、删除当前图自动跳邻居 | ✅ |
| 切片 5 — OpenCV `imdecode` 兜底 | `OpenCvImageSource`、手动最小 OpenCV 导入、额外运行时 DLL 目录、PNG/JPG 解码测试 | ✅ |
| 切片 6 — TIFF 显示级解码 | `TiffImageSource`、libtiff 运行时复制、单页/多页 TIFF 解码测试 | ✅ |
| 切片 7 — RAW embedded preview source | `RawImageSource`、LibRaw 运行时复制、RAW 扩展名注册与损坏文件失败测试；真实相机样本验收待补 | ✅ |
| 切片 8 — Breakpad handler 注册 | `CrashHandler`、启动时安装崩溃处理、Release diagnostic minidump 测试；Debug no-op 规避本地 Release-only 静态库冲突 | ✅ |
| 切片 9 — 窗口与会话恢复 | `MainWindow` 保存/恢复窗口几何、dock 布局与最后打开文件；缩放/旋转恢复待补 | ✅ |
| 切片 10 — 插件 ABI 加载门禁 | `PluginManager` 加载前校验 manifest ABI，加载 DLL 后校验 `janus_plugin_abi()`；缺失/不匹配入口拒载并记录错误；新增真实测试插件覆盖 | ✅ |
| 切片 11 — 插件依赖拓扑排序 | `PluginManager` 按 `depends_on` 先加载依赖；缺失依赖、循环依赖、依赖初始化失败会阻止 dependent 初始化并记录错误 | ✅ |
| 切片 12 — Tier 0 体验功能（滚动） | P01 排序与筛选（首个真实插件 `plugins/sorting`，取代 sample-hello）、P03 缩略图尺寸调节（菜单预设 + Ctrl+滚轮）、P04 文件名搜索（Ctrl+F 子串/通配符/正则）、P05 颜色拾取器、P06 HUD 信息覆盖、P09 最近浏览历史（最近 100 条 + 按时间分组对话框 Ctrl+Shift+H） | ✅ |
| 切片 12b — Tier 0 部分项 | P07 EXIF 分组属性面板（基本/相机/镜头/GPS/杂项）+ 安全另存策略可配置（擦除全部/保留拍摄参数仅 JPEG）+ 原子写盘（✅；IPTC/XMP 超出 libexif 能力，按 ADR-010 缩限）、P10 右键"快速另存为 PNG/JPG/WebP/TIFF"免对话框 + 输出目录配置 + 冲突让位（✅） | ✅ |
| 切片 13 — 其它增强 | 插件管理器 UI、动图 GIF/WebP（FR-IO-4）、显示级旋转/翻转（P11 部分）、会话缩放/旋转恢复（补齐切片 9 遗留） | ✅ |
| 切片 14 — P02 收藏 | FavoritesStore 存储层（SQLite 路径+sha1 双 key、防移动识别、m3u/JSON 导出）+ favorites 插件（第二个真实插件：F 键收藏、收藏夹面板双击/回车打开、导出入口、Qt6Sql 随插件部署） | ✅ |
| 切片 15 — P08 快捷键自定义 | 内核接线（keybindings/overrides 配置覆盖 + keybindings.changed 总线重绑）+ keybindings 插件（第三个真实插件：管理器对话框、QKeySequenceEdit 捕获、生效键冲突检测、JSON 导入导出、default/photoshop/irfanview 预设） | ✅ |
| 切片 16 — P11 几何变换 (Tier 1) | 切片 1：GeometryEngine 纯函数引擎（90°系/翻转/裁剪/OpenCV Lanczos 任意角，无 OpenCV 降级）✅；切片 2：IImageEditUiService + geometry 插件（第四个真实插件：6 变换命令 + QUndoStack 撤销/重做，编辑后保存链路自动生效）✅；切片 3：交互式裁剪（Rubber Band 圈选 + 自由/1:1/4:3/16:9 比例锁定 + Esc 取消 + 旋转态逆映射）✅；切片 4：jpegtran 无损 JPEG 旋转（ADR-011：libjpeg-turbo 3.1.4.1 可选工具依赖，3rdparty 本机放置 + CMake 探测 + QSKIP 降级；文件级原子替换 + 文档缓存代际失效）✅ | ✅ |
| 切片 17 — P12 缩放尺寸 (Tier 1) | ResizeEngine（最近邻/双线性/双三次/Lanczos4，预乘 alpha 防透明边晕染，无 OpenCV 降级；Mitchell 核 OpenCV 无内置实现暂缓）+ resize 插件（第五个真实插件：缩放对话框 像素宽高/纵横比锁定/算法选择/DPI/实时预览 + 防陈旧应用守卫；SDK 新增 IResizeService 供批量插件调用） | ✅ |
| 切片 18 — P13 调色 (Tier 1) | ColorAdjustEngine（LUT 管线：亮度/对比度/Gamma/色温/色调/阴影高光 + Rec.601 饱和度混合；⚠️ 16-bit 源精度缓冲依赖内核 PrecisionImageBuffer 暂为 8-bit 路径）+ color-adjust 插件（第六个真实插件：8 滑杆面板 + 200ms 防抖缩略预览 + 一键复位 + 预设保存/应用 + 分通道直方图实时刷新） | ✅ |
| 切片 19 — P14 自动色彩增强 (Tier 1) | AutoEnhanceEngine（灰世界白平衡纯 Qt 恒可用 / Retinex 单尺度 log 域 / CLAHE LAB-L 限制对比度均衡，后两者依赖 OpenCV）+ auto-enhance 插件（第七个真实插件：三策略命令按可用性注册）+ SDK IAutoEnhanceService 供批处理调用 | ✅ |
| 切片 20 — P15 马赛克涂抹 (Tier 1) | MosaicEngine（像素块/高斯模糊/黑块，strength 钳制防溢出）+ mosaic 插件（第八个真实插件：矩形框选一次性应用三风格 + QUndoStack）+ IImageEditUiService 圈选原语泛化为 beginRegionSelection（裁剪/马赛克共用）；⚠️ 画笔涂抹/人脸自动定位为后续 | ✅ |
| 切片 21 — P16 文字/图片水印 (Tier 1) | WatermarkEngine（九宫格定位 + 偏移/不透明度/平铺相位 + 文字描边阴影）+ watermark 插件（第九个真实插件：文字水印对话框 + 实时预览）+ SDK IWatermarkService（图片/文字，批处理复用）；SDK 公开链接 Qt6::Gui 补齐服务头依赖；⚠️ 图片水印源/模板保存为后续 | ✅ |
| 切片 22 — P17 画笔标注 (Tier 1) | AnnotationDoc 矢量模型（6 类标注 + 增删改/平移/z-order/形状感知命中/扁平化渲染）+ annotation 插件（第十个真实插件：框选添加矩形/椭圆/箭头/直线/文字，非破坏式重扁平化 + 整文档快照撤销）；⚠️ 画布内交互选移删 + 颜色线宽面板为后续 | ✅ |
| 切片 23 — P18 加边框相框 (Tier 1) | FrameEngine（四边独立宽度/纯色/竖向渐变/Polaroid 厚底/底边 EXIF 文字）+ frame 插件（第十一个真实插件：边框对话框 + 4 预设 + EXIF 摘要嵌入 + 实时预览）+ SDK IFrameService 批处理复用 | ✅ |
| 切片 24 — P19 滤镜库 (Tier 1) | Lut3D 3D LUT 引擎（.cube 解析 + 三线性插值 + 强度混合，溢出/零强度守卫）+ 6 内置过程化预设 + filters 插件（第十二个真实插件：滤镜库对话框 + 侧栏小预览 + .cube 导入）+ SDK IFilterService 批处理复用 | ✅ |
| 切片 25 — P20 红眼消除 (Tier 1) | RedEyeEngine（HSV 红相检测 + 圆形区域去饱和压暗 + 强度可调）+ redeye 插件（第十三个真实插件：框选眼睛去红 + QUndoStack 撤销）；⚠️ 全自动红眼定位/圆形拟合为后续 | ✅ |
| 切片 26 — P21 全屏放大镜 (Tier 1) | MagnifierEngine（逆向采样 + 圆/方 + 1.5x~8x）+ MagnifierWidget 浮窗 + magnifier 插件（第十四个真实插件：M 键开关 + 按住左键弹放大镜跟随鼠标，采样显示图随旋转/翻转一致、拖动缓存防卡顿、卸载无残留） | ✅ |
| 高频入口 — P28 二维码 | `com.janus.qrcode` 离线多码识别、结果复制/受限协议 URL 打开；L/M/Q/H 纠错生成、复制和 PNG 保存（quirc + Nayuki） | ✅ |
| 高频入口 — P63 截图 | `com.janus.screenshot` 区域/窗口/全屏捕获，多显示器与混合 DPI，剪贴板、异步临时 PNG 及标注衔接；滚动/定时截图待补 | ✅ 基础范围 |
| 高频入口 — P81 OCR | `com.janus.ocr` 基于 Windows.Media.Ocr 离线识别、语言选择、编辑/复制/TXT；依赖 Windows 10+ 与系统已安装 OCR 语言包，双引擎/批量/区域框选待补 | ✅ 基础范围 |
| 本地编辑 — P82 抠图 | `com.janus.ai-matting` 以纯 Qt 边界连通实现自动边缘/手动取样、容差/羽化/净边/反相、透明或证件色背景；预览与全尺寸应用异步执行，接入宿主撤销，并通过 `IMattingService` 供批处理复用。复杂背景、发丝真 alpha、修补笔刷和模型 AI 后端仍待补 | ✅ 本地基础范围 |
| 系统集成 — P54 | 安装器按用户注册图片/文件夹静态打开与浏览 verb，不向 Explorer 加载应用 DLL；Win11 位于“显示更多选项”，一级菜单与批量 verb 待补 | ✅ 基础范围 |
| 系统集成 — P57 | 独立 x64、仅 Win32/WIC 的 opt-in `IThumbnailProvider`；保留格式专用 handler，可替换通用 image fallback，格式能力取决于系统 WIC codec，未实现预览窗格 handler | ✅ 受限范围 |

### 7.3 已确认的技术决策与待补能力

以下技术栈选型已在 v2.0 汇总稿正式确认，取代原蓝图设定（详见架构 ADR）：

| 维度 | 原蓝图 | **确认决策** | 说明 |
|------|--------|-------------|------|
| Qt 版本 | 6.7 LTS | **6.10.1** | 锁定实际安装版本，向前兼容（ADR-001） |
| 依赖管理 | vcpkg manifest | **本地 `3rdparty/`** | 预编译库 + JanusThirdParty.cmake（ADR-002） |
| 单元测试 | GoogleTest | **Qt Test** | 与 Qt 类型零摩擦（ADR-008） |
| OpenCV | 进内核必备 | **启用（CUDA 12.8）** | `JANUS_USE_OPENCV=ON`，`imdecode` 兜底已接入；精度管线待后续切片（ADR-009） |

以下能力仍属待补（与蓝图一致，尚未落地）：

| 维度 | 蓝图 | 现状 | 影响 |
|------|------|------|------|
| 渲染 | 金字塔 + 瓦片缓存 | QGraphicsView | 大图性能待补 |
| 插件 | 100 个 | 已滚动落地多批插件；本轮另补 P28、P63、P81 基础范围，P54/P57 为 Windows 安装与 Shell 组件 | 其余条目继续按 Phase C/D 推进 |

---

## 8. 成功标准与验收口径

1. **内核独立可用**：无任何插件也能打开图片并流畅浏览。✅
2. **出核硬边界**：任何不属于看图本身的能力，禁用后看图体验完全不受影响。
3. **功能零丢失**：v1.2 的 112 项扩展能力在 v2.0 全部映射（见[附录 A.2](#a2-v12--v20-能力映射)）。
4. **大图无卡顿**：GB 级全景图金字塔分块 + LRU 瓦片缓存无卡顿。📋
5. **崩溃隔离**：in-process 崩溃转储已落地；子进程插件崩溃不导致主程序退出仍待 PluginIPC。🚧
6. **ABI 向后兼容**：接口虚表 append-only 约定已就位；加载器已消费 manifest `abi` 与 `janus_plugin_abi()` 并拒绝缺失/不匹配插件；插件版本协商 / 降级**尚未实现**。🚧
7. **测试基线**：核心模块单元测试覆盖率 ≥ 50%。🚧

---

## 9. 开放问题

> ✅ **已决策**（v2.0 汇总稿）：Qt 锁定 6.10.1；依赖采用本地 `3rdparty/`（非 vcpkg）；测试框架采用 Qt Test；OpenCV 启用（CUDA 12.8 已具备）；**EXIF 库定为 libexif**（LGPL-2.1，动态链接，不再迁移 exiv2）。详见架构 ADR-001 / 002 / 008 / 009 / 010。

| 编号 | 问题 | 现状 |
|------|------|------|
| OQ-1 | libheif 系统组件 vs 自带库优先级（Windows 版本差异） | 待决 |
| OQ-2 | psd_sdk vs libpsd / PoDoFo vs QPdfWriter / Breakpad vs Crashpad 三组二选一 | 待决 |
| OQ-3 | 插件签名机制与插件市场仓库托管/审核流程（P100） | 待决 |
| OQ-4 | 日志/JSON 库：自研 Logger·Qt JSON vs 蓝图 spdlog·nlohmann 是否统一 | 部分决策（EXIF 已定 libexif，见 ADR-010；Logger/JSON 暂沿用现状，待决） |
| ~~OQ-5~~ | ~~jpegtran 无损 JPEG 旋转依赖选型~~ | 已决（ADR-011：libjpeg-turbo jpegtran 可选工具依赖，见 §7.2 切片 16） |

---

## 10. 附录

### A.1 插件完整清单（P01–P100）

> 状态：本附录保留 P01–P100 蓝图目标；当前至少 P28、P54、P57、P63 与 P81 基础范围已在代码库落地，行内明确标注完成边界。详细功能见基线文档 §4，实际进度以 §7.2 为准。

#### Tier 0 — 体验微调（P01–P10）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P01 | 排序与筛选 | 按名称/时间/大小/分辨率排序，按格式/尺寸/EXIF 过滤 |
| P02 | 收藏与点赞 | F 键收藏，SQLite（路径+sha1 双索引）存储 |
| P03 | 缩略图尺寸调节 | 运行时 32~256px 调节 |
| P04 | 文件名搜索 | Ctrl+F 通配符/正则搜索 |
| P05 | 颜色拾取器 | 取像素 RGB/HEX/HSL/CMYK |
| P06 | HUD 信息覆盖 | 图上叠加文件名/尺寸/EXIF |
| P07 | EXIF 查看与擦除 | 查看元数据 + 安全另存擦除 GPS/序列号（libexif） |
| P08 | 快捷键自定义 | 自定义所有命令快捷键 + 预设 |
| P09 | 最近浏览历史 | 最近 100 张，按时间分组 |
| P10 | 右键快速另存为 | 免对话框另存 PNG/JPG/WebP/TIFF |

#### Tier 1 — 编辑基础（P11–P33）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P11 | 几何变换 | 旋转/翻转/裁剪（含无损 JPEG 旋转） |
| P12 | 缩放尺寸 | 像素/比例缩放，多插值算法 |
| P13 | 调色 | 亮度/对比度/Gamma/饱和度（16-bit 精度，200ms 防抖） |
| P14 | 自动色彩增强 | 灰世界/Retinex/CLAHE 一键增强 |
| P15 | 马赛克涂抹 | 涂抹敏感区，像素/高斯/黑块 |
| P16 | 水印 | 文字/图片水印，九宫格定位 |
| P17 | 画笔标注 | 箭头/矩形/文字/自由画笔（矢量对象） |
| P18 | 边框相框 | 纯色/渐变/阴影/Polaroid |
| P19 | 滤镜库 | 黑白/复古/胶片（.cube LUT） |
| P20 | 红眼消除 | 点击自动定位修正 |
| P21 | 全屏放大镜 | 按住弹放大镜 |
| P22 | 画中画放大 | 右下角常驻放大窗 |
| P23 | 双页模式 | 横屏对开两图（漫画/扫描） |
| P24 | Before/After 对比 | 滑块对比前后 |
| P25 | 多图同屏对比 | 2/3/4 图同屏 + 像素 diff |
| P26 | 长图分割 | 长截图按高度切分 |
| P27 | 图片拼接 | 横向/纵向/九宫格 |
| P28 ✅ | 二维码识别生成 | quirc 离线多码识别 + Nayuki 标准二维码生成；复制、URL 打开、四档纠错和 PNG 保存已落地 |
| P29 | 调色板色卡 | K-Means 提取主色生成色卡 |
| P30 | 剪贴板互通 | Ctrl+C/V 多格式 + 拖拽 |
| P31 | 设为壁纸 | 右键设壁纸，多显示器 |
| P32 | 图片转 PDF | 多图合并 PDF |
| P33 | 打印 | 单图/拼版/证件照排版 |

#### Tier 2 — 格式扩展（P34–P44）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P34 🔴 | HEIC/HEIF 解码 | iPhone 默认格式（libheif+libde265） |
| P35 | AVIF 解码 | libavif+dav1d |
| P36 | JPEG XL | libjxl 编解码 |
| P37 | SVG 矢量图 | Qt SvgRenderer（关 script 防 XSS） |
| P38 | PSD 扁平预览 | 合成图层预览（libpsd） |
| P39 | ICO/ICNS 图标 | 多尺寸图标 |
| P40 | EXR/HDR | OpenEXR + Tone Mapping |
| P41 | DDS/TGA 游戏纹理 | BC1~BC7 解压 |
| P42 | 视频首帧缩略图 | FFmpeg 取 I-frame |
| P43 | 网络 URL 打开 | 粘贴 URL 直接打开 |
| P44 🔴 | 压缩包直读 | 免解压浏览 zip/rar/cbz（LibArchive） |

#### Tier 3 — 批处理流水线（P45–P53）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P45 | 批量重命名 | 规则引擎（序号/日期/元数据） |
| P46 | 批量格式转换 | 互转主流格式（QtConcurrent） |
| P47 | 批量修改尺寸 | 复用 P12 IResizeService |
| P48 | 批量加水印 | 复用 P16，EXIF 动态文本 |
| P49 | 批量压缩到目标体积 | JPG/WebP 二分 quality，PNG pngquant |
| P50 | 宏命令录制回放 | 录制操作序列批量回放 |
| P51 | 监控文件夹自动处理 | 新图自动应用宏 |
| P52 | 操作预设管理 | 调色/滤镜/水印预设统一管理 |
| P53 | 计划任务 | cron 触发批处理 |

#### Tier 4 — 系统集成（P54–P63）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P54 🔴 ✅ 基础 | 右键 Shell 集成 | per-user 静态打开/浏览 verb；不加载 DLL 进 Explorer，Win11 位于“显示更多选项”，一级 `IExplorerCommand` 待补 |
| P55 | 默认查看器设置 | 引导设为默认 |
| P56 | 文件关联注册 | 注册 ProgID |
| P57 ✅ 受限 | 缩略图预览处理 | opt-in x64 WIC `IThumbnailProvider`；保留扩展、`SystemFileAssociations.<ext>` 与 ProgID 的格式专用 handler，但可替换通用 `SystemFileAssociations\image` fallback；仅系统 codec 可解格式，预览窗格 handler 待补 |
| P58 | Jump List | 任务栏最近文件 |
| P59 | 多显示器与高 DPI | Per-Monitor V2 |
| P60 | 命令行 CLI | view/convert/resize/batch 子命令 |
| P61 | 系统托盘驻留 | 关窗驻留加速启动 |
| P62 | 自动更新 | HTTPS+Ed25519 签名，BSDIFF 增量 |
| P63 ✅ 基础 | 截图工具 | 区域/窗口/全屏已完成；滚动截图与定时截图待补 |

#### Tier 5 — 素材管理（P64–P74）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P64 | 标签系统 | 多标签，SQLite，嵌套标签 |
| P65 | 智能文件夹 | 规则虚拟文件夹 |
| P66 | 相似图片检测 | pHash/dHash + Hamming |
| P67 | 重复图片清理 | SHA-256 + pHash 双层去重 |
| P68 | 按颜色搜图 | 主色调匹配 |
| P69 | 星级评分 | 写 EXIF Rating（兼容 Lightroom） |
| P70 | 备注说明 | XMP dc:description + SQLite |
| P71 | 批量加标签/评分 | 多选统一打标 |
| P72 | GPS 地图视图 | QtLocation + OSM |
| P73 | 文件夹树形侧栏 | QTreeView 文件夹树 |
| P74 | 瀑布流模式 | Pinterest 风格展示 |

#### Tier 6 — 网络与云（P75–P80）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P75 | WebDAV/SMB/FTP | 直接浏览 NAS/网盘 |
| P76 | 云存储集成 | OneDrive/Dropbox/坚果云 OAuth |
| P77 | 跨设备配置同步 | 端到端加密增量同步 |
| P78 | 网络图片缓存 | QNetworkDiskCache LRU 7 日 |
| P79 | 局域网 HTTP 分享 | 手机扫码访问（cpp-httplib） |
| P80 | 邮件发送 | mailto: 或内置 SMTP |

#### Tier 7 — AI 与高级（P81–P100，模型/危险后端走子进程沙箱）
| 编号 | 名称 | 一句话目标 |
|------|------|-----------|
| P81 🟠 ✅ 基础 | OCR 文字提取 | Windows.Media.Ocr 离线基础版已完成，依赖系统语言包；Tesseract/PaddleOCR 双引擎、区域/批量仍待补 |
| P82 ✅ 本地基础范围 | 本地抠图（AI 后端待补） | 纯 Qt 边界连通、自动边缘/手动取样、容差/羽化/净边/反相、透明或证件色背景、异步预览/全尺寸应用、宿主撤销及 `IMattingService` 批处理已完成；复杂背景、发丝真 alpha、修补笔刷与 RMBG/U²-Net/MODNet 等模型后端待补 |
| P83 | AI 超分辨率 | Real-ESRGAN/SwinIR/GFPGAN |
| P84 | AI 去噪锐化 | NAFNet/Restormer |
| P85 | AI 老照片修复上色 | Old-Photos + DeOldify |
| P86 | AI 风格迁移 | Fast Neural Style |
| P87 | AI 语义搜图 | CLIP + Faiss |
| P88 | AI 自动命名打标 | CLIP+WordNet+BLIP |
| P89 | AI 自动分类 | MobileViT 风景/人像/文档/截图 |
| P90 | AI 智能裁剪 | 显著性检测裁剪建议 |
| P91 | AI 人脸聚类 | RetinaFace+ArcFace+DBSCAN（本地） |
| P92 | AI 去水印 | LaMa Inpainting（合规提示） |
| P93 | 屏幕录制 GIF | DXGI Desktop Duplication |
| P94 | GIF 合成/逐帧编辑 | giflib |
| P95 | EXIF 编辑 | 修正拍摄时间/型号（libexif） |
| P96 | 证件照处理 | 国标尺寸 + 换底色 |
| P97 | 图标提取 | 从 exe/dll 提取图标 |
| P98 | 损坏图片修复 | libjpeg-turbo 容错模式 |
| P99 | 脚本扩展引擎 | Lua 5.4 + sol2（子进程沙箱） |
| P100 | 插件市场 | 可视化安装/卸载/升级 + 签名验证 |

### A.2 v1.2 → v2.0 能力映射

| v1.2 编号 | v2.0 归属 |
|-----------|----------|
| V1~V16 浏览能力 | 内核 §4 |
| E1~E4 几何变换 | P11 |
| E5~E9 调色 | P13 / P14 |
| E10~E11 马赛克/水印 | P15 / P16 |
| E12~E13 EXIF | P07 |
| B1~B5 批处理 | P45~P49 |
| N1~N14 体验增强 | P01~P10 / P21~P24 / P30 |
| G1~G12 格式扩展 | P34~P44 |
| ED1~ED15 高级编辑 | P17~P20 / P26~P29 / P82~P98 |
| MG1~MG12 素材管理 | P64~P74 |
| SH1~SH10 分享 | P31~P33 / P79~P80 |
| SI1~SI10 系统集成 | P54~P63 |
| NW1~NW6 网络 | P75~P79 |
| AU1~AU6 自动化 | P50~P53 / P99 |
| AI1~AI10 AI | P81~P92 |
| BT1~BT5 内置工具 | P63 / P93 / P97 / P29 |
| UX1~UX9 软件体验 | 内核 §4（主题/语言/设置）+ P100 |

> **结论**：v1.2 列出的 112 项扩展能力，在 v2.0 全部映射为 100 个插件 + 内核 7 项。**功能零丢失，架构清晰化**。

### A.3 版本变更记录

| 版本 | 日期 | 变更 |
|------|------|------|
| v1.0 | 2026-04-24 | 初版 PRD（看图模式） |
| v1.2 | 2026-04-25 | 一致性修订 + 验收口径细化 |
| v2.0 | 2026-04-25 | 微内核 + 插件化重构稿 |
| **v2.0 汇总稿** | **2026-05-22** | 拆分为 PRD + 技术架构两份文档；结合当前代码标注落地状态与偏差；**确认技术栈决策：Qt 6.10.1 / 本地 3rdparty / Qt Test / 启用 OpenCV（CUDA 12.8）** |
| **v2.0 状态校正** | **2026-09-04** | 更新 P28/P54/P57/P63/P81 高频入口的实际交付状态，并明确 Windows 11 静态 verb、opt-in WIC、系统 OCR 语言包及滚动/定时截图边界 |
