![双鉴展示板](Logo/展示板.png)

# JanusPic | 双映

“一眸双映”——罗马门神雅努斯同时望向来路与去途；而在光影的世界里，“双映”一面如静水明镜，纯粹映照眼底的真实色彩；一面如炽热炉火，灵动辉映指尖的万千创造。

> Janus, two-visag'd warden of the dawn; And Pic, the fleeting vision caught and held. Conjoin'd as one, doth JanusPic awake: A glass for eyes that look, a forge for hands that make.
>
> 雅努斯，守望破晓的双面神祇； 刹那之影，将流光定格于方寸。 当二者交融，JanusPic 悄然初醒： 予凝望之眼一面澄镜，予创造之手一座熔炉。

一体两面的桌面图像软件 — 从极速纯粹看图到无限插件扩展的全场景图像工作台。

## 获取与下载

- **官方网站**：[https://januspic.com](https://januspic.com)（[下载中心](https://januspic.com/download/) · [更新纪要 / Changelog](https://januspic.com/changelog/) · [隐私与代码签名策略 / Privacy & Code Signing](https://januspic.com/privacy/)）
- **GitHub Releases**：[https://github.com/mrQzs/JanusPic/releases](https://github.com/mrQzs/JanusPic/releases)
- **Windows 10 / 11 (x64) 安装包 v1.2.1**：[`JanusPic-1.2.1-windows-x64-setup.exe`](https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-windows-x64-setup.exe)（51.9 MiB，免管理员提权安装、开机静默托盘常驻、无黄框 WGC 智能截屏与 M1–M3 无损 JXL 截屏工坊；SHA-256：`821ceaee1057385d17a272b27bbbf49b54bed2e2a64647aad106831f7042148d`）
- **Windows 10 / 11 (x64) 绿色便携版 v1.2.1**：[`JanusPic-1.2.1-portable-x64.zip`](https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-portable-x64.zip)（63.9 MiB，免安装解压即用，支持后台无感静默升级、SIMD 滚动长截图、离线 OCR 全文秒搜与 D3D11 RGBA16F 120Hz 调色；SHA-256：`cce05c25ec64b7c4d90e7eff31b7dfcade6ce9cbd66e85b8359781f3331ab08b`）
- **macOS Apple Silicon (arm64) 签名版 v1.2.1**：[`JanusPic-1.2.1-darwin-arm64.dmg`](https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-darwin-arm64.dmg)（55.6 MiB，Developer ID 签名 + 退出原子无感升级，支持 ScreenCaptureKit 无损截屏、Apple Vision 离线 OCR、Metal RGBA16F UMA 零拷贝与 CoreML ANE 推理；SHA-256：`c2566507b90512363c28fd0cdc0dae4d6031b22f7fc95d2876334ff34c002228`）
- **macOS Intel (x86_64) 签名版 v1.2.1**：[`JanusPic-1.2.1-darwin-x64.dmg`](https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-darwin-x64.dmg)（55.8 MiB，Developer ID 签名 + 退出原子无感升级，内置 Metal RGBA16F 120Hz 3D-LUT 与 AVX2+FMA 矢量加速；SHA-256：`36e4fc2be73cfc472dfd75793a2c852a2c9a40fe715c6871e90ca656d519ea23`）



## 功能特性

### 看图之面 · 内核

- **多格式解码**：JPEG / PNG / WebP / GIF / APNG / TIFF / HEIC / AVIF / JPEG XL / SVG / 相机 RAW；系统 WIC 编解码器作为兜底（详见[格式支持](#格式支持)）
- **异步解码与预读**：后台解码，字节封顶的 LRU 帧缓存，邻帧预读；翻页命中缓存时即时显示，并以代际令牌保证只显示最新请求
- **金字塔瓦片渲染**：分块 TIFF 走原生区域读取，按可视区和屏幕 DPR 选层，96 MiB 瓦片缓存；超大普通图片使用内存金字塔显示
- **色彩与精度**：在解码阶段把嵌入的 ICC 归一到 sRGB；16-bit 图像以 Grayscale16 / RGBA64 保留位深
- **多种看图方式**：缩略图条、鸟瞰图、多图对比选片（评分 / 采用 / 淘汰）、双页漫画阅读、带本地配乐的幻灯片、GIF / WebP / APNG 动图播放
- **文件浏览窗**：缩略图网格 / 详情列表 / 文件夹树 / 信息面板，支持分组、排序、搜索和相似图排序
- **压缩包直读**：ZIP / RAR / 7z / CBZ / CBR / CB7 免手动解压即可翻页，内容抽取到受管临时目录，路径安全命名
- **视频缩略图**：浏览窗中 MP4 / MOV / MKV 等视频与图片混排显示系统代表帧（只做缩略图，不播放视频）
- **Windows 集成**：托盘常驻与全局热键、单实例复用、右键菜单“使用 JanusPic 打开 / 浏览”、资源管理器缩略图扩展、文件关联、开机自启、设为壁纸
- **交互**：鼠标手势（可录制和自定义）、Ctrl+K 命令面板、浅色 / 深色主题、简体中文 / English
- **可靠性**：Breakpad 崩溃转储、安全保存、带签名校验的在线更新

### 工作台之面 · 插件

28 个内置插件按需装配：

| 分类 | 插件 |
|------|------|
| 编辑 | 几何变换（JPEG 无损旋转）· 缩放 · 调色 · 自动增强 · 滤镜 · 红眼消除 · 马赛克 · 水印 · 标注 · 边框 · 色卡 · 格式转换 |
| AI | 抠图（纯色背景 / BiRefNet Lite 通用 / MODNet 人像）· 超分（Real-ESRGAN 2× / 4×）· 消除（LaMa） |
| 工具 | 批处理 · 拼图 · 长图分割 · 图片转 PDF · 截图 · 二维码识别与生成 · 离线 OCR（Windows.Media.Ocr） |
| 体验 | 排序与筛选 · 收藏 · 快捷键管理 · 放大镜 |

- **版本化编辑**：所有编辑插件经 `EditorSession` 做版本化提交，共用一套全局撤销 / 重做；过期结果会被拒绝提交
- **本地 AI**：模型和 ONNX Runtime 首次使用时按需下载，按随应用签名发布的固定清单校验 SHA-256；推理只在本机 CPU 上进行，处理图片时不联网。BiRefNet 通用抠图建议 16 GB 以上内存
- **插件市场**：客户端支持 CMS 签名的插件目录与 `.jplug` 包，提供搜索、权限与兼容性详情、在线或本地导入、原子安装和升级。签名链绑定正式签名的应用，未签名的开发构建不会信任市场插件；公开目录尚未上线

## 快速开始

### 环境要求

- Windows 10 / 11 x64
- Visual Studio 2022（MSVC v143）、CMake 3.28+
- Qt 6.10.1 `msvc2022_64`，需包含 Svg、Multimedia、LinguistTools 等组件。默认路径为 `C:/Qt/6.10.1/msvc2022_64`，可用 `-DJANUS_QT_ROOT=...` 覆盖
- 可选：`3rdparty/` 预编译依赖（不在仓库内），包括 libtiff、libheif（含 libde265、dav1d）、libjxl、LibRaw、LibArchive、libexif、libjpeg-turbo、zlib、Breakpad。构建方法见 [libheif 构建说明](docs/2026-07-07-libheif-构建说明.md)、[libjxl 构建说明](docs/2026-07-12-libjxl-构建说明.md)

### 构建

```powershell
# 仅依赖 Qt（与 CI 相同，无需 3rdparty/）
# 缺少可选库提供的能力：多页 / 金字塔 TIFF、HEIC / AVIF / JXL 专用解码、RAW、压缩包、EXIF、JPEG 无损旋转、崩溃转储
cmake --preset ci-vs-x64
cmake --build build/ci-vs-x64 --config Release

# 完整编解码（需要 3rdparty/）
cmake --preset vs-x64
cmake --build --preset vs-x64-release
```

另有 `ninja-x64-debug` / `ninja-x64-release` 预设，需要在 VS 开发者命令行（vcvars）中使用。Release 构建默认开启 IPO/LTO，遇到问题时可用 `-DJANUS_ENABLE_LTO=OFF` 关闭。

### 启动

产物位于 `build/<preset>/bin/<配置>/`，插件在其下的 `plugins/` 子目录：

```powershell
.\build\vs-x64\bin\Release\JanusPic.exe [图片或文件夹路径]      # 完整编解码构建
.\build\ci-vs-x64\bin\Release\JanusPic.exe [图片或文件夹路径]   # 仅 Qt 构建
```

### 测试

```powershell
ctest --test-dir build/vs-x64 -C Release --output-on-failure   # 仅 Qt 构建换成 build/ci-vs-x64

# CI 同款流程：配置 + 构建 + 测试，输出 JUnit 报告
.\scripts\ci-windows.ps1 -Configuration Release
```

真实 AI 模型的冒烟测试默认跳过，设置环境变量 `JANUS_AI_SMOKE_ASSETS` 后启用。

### 打包与发布

- `scripts/make-portable.ps1`：生成绿色包
- `scripts/make-installer.ps1`：用 Inno Setup 生成安装包
- 推送 `vX.Y.Z` 标签后，`release` 工作流负责构建、测试、Authenticode 签名并发布 GitHub Release，详见[发布流程](docs/发布流程.md)

## 微内核与插件体系

JanusPic 的架构对应它的名字：内核这一面保持极简，插件那一面渐进生长。

### 内核七项能力

| 能力域 | 内容 |
|--------|------|
| 图像 I/O | `ImageSourceRegistry` 按 magic 头与扩展名分发到各 `IImageSource`，格式插件可用更高优先级接管 |
| 渲染 | `ImageView`（实现 `IPyramidViewer`）+ `PyramidRenderer` 后台按可视区读取瓦片 |
| 浏览 | `DirectoryNavigator` 异步扫描、排序、环绕翻页；最近文件 |
| 会话 | `DocumentSession` 作为当前文档的唯一事实源，异步解码，并发出 `document.*` 事件 |
| 可靠性 | 崩溃转储、解码失败优雅降级、进程级重任务许可（限制并发整图任务与内存峰值） |
| UI 基础 | 主窗口、主题令牌、设置、插件中心 |
| 插件框架 | 扫描、ABI 门禁、依赖排序、生命周期管理 |

产品二进制已不再链接 OpenCV。插件用到的缩放、CLAHE、Retinex、K-means、仿射变换等算法由自研的 `libs/imgkernel` 提供。

### 插件契约

插件是一个导出 C 工厂函数的 DLL，再加一份 `plugin.json` 清单：

```cpp
class QrCodePlugin : public janus::plugin::IPlugin {
public:
    janus::plugin::PluginMetadata metadata() const override;
    bool initialize(janus::core::ICoreContext* ctx) override;  // 内核对插件的唯一入口
    void shutdown() override;
};
JANUS_PLUGIN_EXPORT(QrCodePlugin)  // janus_plugin_create / _destroy / _abi
```

```json
{
  "manifest_version": 1,
  "id": "com.janus.qrcode",
  "name": "QR Code",
  "version": "1.0.0",
  "author": "JanusPic",
  "license": "Apache-2.0",
  "abi": "janus-plugin-2.3",
  "category": "tool",
  "tier": 1,
  "load_mode": "in-process",
  "lazy": false,
  "depends_on": [],
  "third_party": ["quirc (ISC)", "QR-Code-generator (MIT)"],
  "ui_anchors": ["main_menu/plugins"],
  "permissions": ["current-image-read", "clipboard-write", "external-url", "file-write"]
}
```

- **ABI 双重门禁**：清单中的 `abi` 和二进制导出的 `janus_plugin_abi()` 都必须与宿主一致才会加载；接口虚表只追加不修改
- **依赖排序**：按 `depends_on` 拓扑排序初始化，缺失依赖或循环依赖的插件会被拒绝
- **三种解耦机制**：`EventBus`（异步发布订阅）、`CommandRegistry`（命令注册与 UI 注入）、`ServiceLocator`（跨插件服务，例如 `IResizeService`、`IMattingService`）
- **依赖边界**：每次 CMake 配置都会按 `cmake/dependency-boundaries.json` 校验整张目标依赖图，越界依赖直接导致配置失败

### 进程隔离

AI 插件不在宿主进程内加载推理库。`libs/ai` 客户端启动 `JanusAiWorker.exe`，先用 Windows Job 对象限定内存上限、单进程和“关闭即终止”，再下发任务；取消即终止子进程。同一用户的模型目录同一时刻只允许一个推理进程，避免多个模型争抢内存。

## 格式支持

| 格式 | 解码 | 说明 |
|------|------|------|
| JPEG / PNG / BMP / GIF / WebP / ICO | Qt imageformats | GIF / WebP 动图播放 |
| APNG | 内置 APNG 解码器 | 逐帧播放 |
| TIFF | libtiff | 多页、8/16-bit 与浮点；分块 TIFF 走原生区域读取与金字塔，其余布局整图解码 |
| HEIC / HEIF | libheif + libde265 | ICC / nclx 色彩，高位深保留 |
| AVIF | libheif + dav1d | 同上 |
| JPEG XL | libjxl | ICC 色彩 |
| SVG / SVGZ | QtSvg | 载入前剥离外部引用与内嵌位图，按受控分辨率光栅化 |
| 相机 RAW | LibRaw | 目前只显示内嵌预览，尚未实现完整显影 |
| JPEG XR / DDS 等 | WIC 兜底 | 取决于系统已安装的 WIC 编解码器 |
| ZIP / RAR / 7z / CBZ / CBR / CB7 | LibArchive | 压缩包浏览 |
| MP4 / MOV / MKV / AVI / WebM 等 | Windows Shell | 仅浏览窗缩略图 |

资源管理器缩略图扩展 `JanusPicThumbnailProvider.dll` 只依赖 Win32 / WIC，不链接 Qt，也不加载插件，因此只能为系统 WIC 支持的格式生成缩略图。

## 架构

```
JanusPic/
├── base/          janus-base：日志、配置、单实例、全局热键、自启动、崩溃转储、性能追踪
├── plugin-sdk/    janus-plugin-sdk：IPlugin、PluginManager、事件 / 命令 / 服务总线、插件市场、跨插件服务接口
├── core/          janus-core：ICoreContext、文档会话、帧缓存、目录导航、各格式解码源、金字塔、编辑会话、压缩包
├── libs/
│   ├── imgkernel/ 自研图像算法核（重采样 / CLAHE / Retinex / K-means / Warp）
│   └── ai/        模型清单与按需安装、JanusAiWorker 推理子进程
├── ui/            janus-ui：主窗口、ImageView、浏览窗、对比 / 双页 / 幻灯片、托盘、手势、设置、插件中心
├── app/           JanusPic.exe 入口
├── plugins/       28 个内置插件
├── shell/         资源管理器缩略图扩展（in-proc COM）
├── tests/         Qt Test：单元、E2E、性能基准
├── translations/  英文翻译目录
├── packaging/     Inno Setup 安装脚本
├── scripts/       CI、打包、签名、发布复核、翻译校验、性能脚本
├── cmake/         第三方接线、模块辅助、依赖边界规则
└── docs/          PRD、技术架构、设计记录、性能审计
```

依赖方向自上而下单向：`app → ui → core → plugin-sdk → base`。插件可以使用 base / plugin-sdk / core / ui / imgkernel / ai，内核各层不能反向依赖插件；Shell 扩展不依赖任何内部模块。这些规则写在 `cmake/dependency-boundaries.json` 里，配置时自动强制执行。

## 技术栈

| 层级 | 技术 |
|------|------|
| 语言与构建 | C++20、CMake 3.28+、MSVC v143、Release IPO/LTO |
| 界面 | Qt 6.10.1 Widgets |
| 图像解码 | Qt imageformats、WIC、libtiff、libheif（libde265 / dav1d）、libjxl、LibRaw、libjpeg-turbo |
| 元数据与压缩包 | libexif、LibArchive |
| 图像算法 | imgkernel（自研） |
| AI 推理 | ONNX Runtime CPU（独立进程，按需下载） |
| 多媒体 | Qt Multimedia（幻灯片配乐） |
| 系统集成 | Win32、COM、WIC、Windows.Media.Ocr |
| 崩溃转储 | Breakpad |
| 测试 | Qt Test + CTest |
| 发布 | Inno Setup、Authenticode / CMS 签名、GitHub Actions |

## 致谢

- [Qt](https://www.qt.io/)（LGPL-3.0）：界面框架；多媒体后端含 [FFmpeg](https://ffmpeg.org/)（LGPL-2.1-or-later）
- [libtiff](https://libtiff.gitlab.io/libtiff/)、[libheif](https://github.com/strukturag/libheif)、[libde265](https://github.com/strukturag/libde265)、[dav1d](https://code.videolan.org/videolan/dav1d)、[libjxl](https://github.com/libjxl/libjxl)、[LibRaw](https://www.libraw.org/)、[libjpeg-turbo](https://libjpeg-turbo.org/)、[LibArchive](https://www.libarchive.org/)、[libexif](https://libexif.github.io/)、[zlib](https://zlib.net/)、[Breakpad](https://chromium.googlesource.com/breakpad/breakpad)
- [ONNX Runtime](https://github.com/microsoft/onnxruntime)（MIT）：Microsoft
- [BiRefNet](https://github.com/ZhengPeng7/BiRefNet)（MIT）：ZhengPeng, 2024
- [MODNet](https://github.com/ZHKKKe/MODNet)（Apache-2.0）
- [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN)（BSD-3-Clause）：Xintao Wang, 2021
- [LaMa](https://github.com/advimman/lama)（Apache-2.0）
- [miniz](https://github.com/richgel999/miniz)（MIT）、[quirc](https://github.com/dlbeer/quirc)（ISC）、[QR-Code-generator](https://github.com/nayuki/QR-Code-generator)（MIT）

## 代码签名与隐私策略 (Code Signing & Privacy Policy)

Free code signing on Windows provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

- **Code Signing Policy**：详见 [CODE_SIGNING_POLICY.md](CODE_SIGNING_POLICY.md) 与 [https://januspic.com/privacy/](https://januspic.com/privacy/)。
- **Privacy Policy**：JanusPic 为 100% 本地优先的开源桌面软件，无任何遥测或用户行为追踪；图片浏览、截图、离线 OCR 与本地 AI 推理均在本地离线执行。详见 [PRIVACY.md](PRIVACY.md) 与 [https://januspic.com/privacy/](https://januspic.com/privacy/)。

## 许可证

原有 JanusPic 代码使用 [Apache License 2.0](LICENSE)。移植的 Snow 设置搜索和编码产物代码使用 GPL-3.0-or-later；包含这些代码的组合版本按 GPL v3 条件分发，详见 [许可与分发说明](LICENSING.md) 和 [Snow 来源声明](licenses/snow-apps/NOTICE.md)。

第三方组件遵循各自的许可证。随发行包分发的第三方许可与声明见 [`licenses/multimedia/`](licenses/multimedia/NOTICE.md)（Qt Multimedia / FFmpeg）和 [`libs/ai/licenses/`](libs/ai/licenses/NOTICE.md)（AI 模型与运行库）。
