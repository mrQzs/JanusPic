# F12 SVG 矢量图预览 实现设计(P37)

> 状态:设计定稿(2gate 阶段 B 已过审并采纳修订)。落地方式:QtSvg 模块(`QSvgRenderer`)专用图像源。
> 阶段 B Codex 审设计采纳记录见 §8。

## 1. 背景与目标

JanusPic 目前经 `IImageSourceRegistry` 分发多种图像源(`QtImageSource`/`TiffImageSource`/`RawImageSource`/`OpenCvImageSource`/`HeifImageSource`),但 **SVG 矢量图无专用通道**。若部署带 Qt 的 `qsvg` imageformat 插件,`QtImageSource` 会经 `QImageReader` 以 SVG 的 intrinsic 尺寸(常缺失或很小)光栅化,得到模糊预览且无尺寸/安全控制;若不带该插件,`.svg` 干脆打不开。

**目标**:新增专用 `SvgImageSource`,用 `QSvgRenderer`(Qt6::Svg,项目已依赖)将 SVG/SVGZ 光栅化到**受控的预览分辨率**,接入现有打开/浏览/缩略图链路,给出清晰、安全、可回退的静态预览。

**关键卖点(呼应规划担忧)**:QtSvg 是静态 SVG(SVG Tiny 子集)渲染器,**无 JavaScript 引擎**、`<script>` 不执行、`<foreignObject>`(HTML)被忽略 —— 规划中担心的「SVG 内嵌脚本 XSS」在此天然规避。

### 非目标(明确不做)

- **不做 SVG 编辑或导出 SVG**:只读预览,导出仍走既有位图管线。
- **不做 SVG 动画**(SMIL / CSS animation):只呈现静态首帧。
- **不做无限矢量缩放画布**:输出是**固定分辨率光栅**预览;放大超出该分辨率会插值模糊(见风险 §6.3)。真正的按 zoom 实时重渲需改查看器/接口,列为后续独立增强。
- **不支持外部网络资源 / `<foreignObject>` HTML / 脚本**:既是安全考量,也是 QtSvg 本身不支持。
- **不渲染 SVG 内嵌位图(`data:` 图片)**:阶段 D 高3 采纳——内嵌 `data:` 位图会在 `load()` 期被 QtSvg 解码,绕过输出像素上限造成内存 DoS;净化只放行 `#` 内部片段引用,`data:`/外部引用一并剥离。矢量预览只呈现矢量内容;内嵌位图显示为空白(安全换保真的取舍,后续可加「限维解码」再放开)。
- **不改动 `IImageSource`/`IImageStream` 接口**:复用现状,不引入按缩放级别重渲的矢量视图 hook。

## 2. 方案与取舍

| 备选 | 做法 | 取舍 | 结论 |
|---|---|---|---|
| **A 复用 qsvg imageformat 插件** | 让 `QtImageSource` 经 `QImageReader` 解 SVG | ① 光栅在 SVG intrinsic 尺寸(常缺失/很小)→ 模糊;② 无渲染尺寸/DPI 控制;③ 依赖 `qsvg` 插件部署;④ 无处插安全护栏(尺寸钳制/输入上限) | ❌ 淘汰:defeats「清晰矢量预览」目的,且安全不可控 |
| **B 专用 `SvgImageSource` + `QSvgRenderer`**(推荐) | 载入前**净化**(剥外部引用)→ 用 `QSvgRenderer` 直接光栅到**选定尺寸**,priority 高于 `QtImageSource` | 渲染尺寸可控(小图上采样保清晰、大图钳上限)、安全护栏可插(净化/限界解压/关动画/尺寸钳)、部署零新增(`Qt6::Svg` 已在)、与现有源架构无缝、可回退 | ✅ **推荐** |
| **C 真·矢量视图(按 zoom 实时重渲)** | 引入 `IPyramidViewer` 式矢量画布,缩放时重光栅 | 需改查看器/接口、跨层大改,远超「预览」范围;首版收益有限 | ❌ 淘汰(列入非目标,留后续独立增强) |

**推荐 B 的理由**:项目已把 `Qt6::Svg` 列为顶层 `find_package` 必需组件(`CMakeLists.txt:43`),UI 的 `IconRepository` 已在用 `QSvgRenderer`,故该模块**常驻、DLL 已随 app 部署**,无需 HEIF/TIFF 那样的 `JANUS_HAS_*` 条件编译与运行时 DLL 拷贝 —— 比可选源更简单。

## 3. 关键接口 / 类边界

### 3.1 可测核心(纯逻辑,离线单测)

**新增 `core/src/SvgImageSource.{h,cpp}`**(`janus::core` 内部,不进公共头,与 `QtImageSource`/`HeifImageSource` 同级):

```cpp
class SvgImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;   // {"svg", "svgz"}
    int         priority() const override { return 20; } // 高于 QtImageSource(0),抢在 qsvg 插件之前
    QString     name() const override { return QStringLiteral("SvgImageSource"); }
};
```

**核心纯函数(匿名 namespace,首要测试对象)**:

```cpp
// [尺寸决策] 由 QSvgRenderer::defaultSize() 决定光栅尺寸。
// 注意 defaultSize() 语义(阶段B实测 Qt 6.10):width/height 有值→取之;
// 仅 viewBox→取 viewBox 尺寸;百分比+viewBox→按百分比×viewBox;无任何尺寸
// 但有内容→内容 bounds;真正空 SVG→(0,0)。故「兜底」只在 isEmpty() 时触发。
//  - intrinsic.isEmpty()(某维<=0)→ 兜底方形 kFallbackSide;
//  - 长边 < kTargetLongSide → 等比上采样到 kTargetLongSide(小图放大保清晰);
//  - 单边 > kMaxSide → 等比钳到 kMaxSide;
//  - 像素总量 > kMaxPixels → 等比钳到 kMaxPixels(防超大 viewBox/width DoS);
//  - 结果每维至少 1。
QSize chooseRasterSize(QSize intrinsic);

// [安全净化] 剥离外部资源引用,返回净化后的 SVG 字节(阶段B 高1 采纳)。
// 用 QXmlStreamReader 流式读、QXmlStreamWriter 重写;对任意元素的
// href / xlink:href 属性:值以 '#'(内部片段,如 <use href="#id">)或
// 'data:'(内联 URI)开头→保留;其余(绝对/相对本地路径、http(s)://、
// file:// 等外部引用)→丢弃该属性(元素其余照写)。版本无关的确定阻断,
// 不依赖 QtSvg options 行为。解析失败→返回空(open 据此回退)。
QByteArray sanitizeSvg(const QByteArray& svgUtf8);

// [限界解压] .svgz(gzip)专用:zlib 流式 inflate,累计输出超
// kMaxDecompressedBytes 立即 abort 返回空(阶段B 高2 采纳,防解压炸弹)。
// 无 gzip 魔数(1f 8b)的输入视作已是明文 SVG,直通。
QByteArray boundedGunzip(const QByteArray& maybeGz, qint64 maxOut);
```

拟定常量(实现时可微调,测试钉边界):
`kTargetLongSide=1536`(阶段B 中5:降低以缓解缩略图上采样开销)、`kMaxSide=4096`、
`kMaxPixels=16'777'216`(16 MP ≈ 64MB ARGB32;阶段B 高3:直渲 ARGB32、不再二次 convert,峰值即此值)、
`kFallbackSide=512`、原始文件上限 `kMaxInputBytes=32 MiB`、解压态上限 `kMaxDecompressedBytes=64 MiB`。

**`SvgImageStream`**(仿 `QtImageStream`):`open()` 内一次性光栅并**缓存 `QImage`**,`readFrame(0)` 仅返回缓存,`size()` 返回精确光栅尺寸,`frameCount()==1`。

**渲染**:直接 `QImage(target, Format_ARGB32)` → `fill(Qt::transparent)` → `QPainter`(Antialiasing + SmoothPixmapTransform)→ `renderer.render(&p, QRectF(...))` → 直接返回。**不再**先 `ARGB32_Premultiplied` 再 `convertToFormat` —— 阶段B 高3:省去二次分配,峰值内存减半(QPainter 可直接绘 ARGB32,轻微性能差可忽略)。

**打开(中文路径安全 + 全护栏)**:
```
QFile f(path); if (!f.open(ReadOnly)) return nullptr;
if (f.size() > kMaxInputBytes) return nullptr;                 // ① 原始文件上限(含 svgz 压缩态)
QByteArray raw = f.readAll();
QByteArray plain = boundedGunzip(raw, kMaxDecompressedBytes);  // ② svgz 限界解压(明文直通)
if (plain.isEmpty()) return nullptr;                          // 超限/坏 gzip → 回退
QByteArray clean = sanitizeSvg(plain);                        // ③ 剥离外部引用
if (clean.isEmpty()) return nullptr;                          // 解析失败 → 回退
QSvgRenderer r;
r.setOptions({});                                             // ④ 不含 AssumeTrustedSource(不继承环境默认)
r.setAnimationEnabled(false);                                 // ⑤ 关动画(worker 线程无需 timer/QObject 动画)
if (!r.load(clean)) return nullptr;
if (!r.isValid()) return nullptr;                            // 非 SVG → registry 回退
QImage img = renderSvg(r, chooseRasterSize(r.defaultSize()));
if (img.isNull()) return nullptr;
return make_unique<SvgImageStream>(std::move(img));
```
用 `QFile`+`load(QByteArray)` 而非 `QSvgRenderer(QString filename)`:① UTF-16 路径安全(与 `HeifImageSource` 同思路);② 顺带拿到原始文件大小做上限;③ 拿到明文字节才能做净化。
API 说明:`setOptions(QtSvg::Options)` 与 `setAnimationEnabled(bool)` 均须在 `load()` **之前**调用;`QtSvg::Option::AssumeTrustedSource`/`DisableAnimations` 为 Qt 6.7+/6.9+ 引入,项目 Qt 6.10 具备。净化(③)是外链阻断**主防线**,options(④)为版本收口的额外保险。

**`canHandle`**:扩展名 `svg`/`svgz`(大小写不敏感)为主;非该扩展名不认领(避免误抢其他 XML/文本)。最终合法性由 `open()` 的 `isValid()` 兜底,不合法即返回 nullptr 让 registry 回退。

**注册**:`CoreContext::registerBuiltinImageSources()` 无条件注册(紧随 `QtImageSource`),`core/CMakeLists.txt` 给 `janus-core` `PRIVATE` 链 `Qt6::Svg` 并把源文件加入 `_sources`。

**svgz 与 ZLIB 门控**:`boundedGunzip` 需 zlib(gzip inflate;`qUncompress` 只认 Qt 私有 zlib 头、非 gzip,不可用)。项目 3rdparty 已打包 `libzlib`(`zlib.dll` 已随 TIFF/HEIF 部署)。片1 用 `find_package(ZLIB)`(带 3rdparty HINTS)接 `ZLIB::ZLIB`:得到则 `supportedExtensions()` 含 `svgz`、启用限界解压;**不可得则优雅降级**为仅 `svg`(`supportedExtensions()` 去掉 `svgz`,与项目 `JANUS_HAS_*` 条件源哲学一致)。`.svg` 明文路径不依赖 zlib。

### 3.2 UI 胶水(几乎为零 —— 架构红利)

**无需改动 MainWindow / 浏览 / 缩略图**:
- 打开对话框过滤器由 `reg->supportedExtensions()` 拼装(`ui/src/MainWindow.cpp:1739-1743`)→ 注册后 `*.svg *.svgz` 自动出现;
- 目录浏览 `DirectoryNavigator` 以 `supportedExtensions()` 为过滤器 → svg/svgz 自动纳入列表;
- 缩略图/解码经 `IImageSourceRegistry::open()` → 自动走新源。

「接通」因此退化为 **E2E 验证 + 断言过滤器含 svg/svgz**,而非改 UI 代码。

## 4. 分片计划(每片可独立提交)

- **片 1 — 核心 + 注册 + CMake + 单测**(纯逻辑/内核,无 UI):
  新增 `SvgImageSource.{h,cpp}`,含三个可测纯函数(`chooseRasterSize`、`sanitizeSvg`、`boundedGunzip`)+ 光栅渲染 + `canHandle`/`supportedExtensions`;安全护栏:限界解压→外链净化→关动画→setOptions→尺寸钳;`CoreContext` 注册(priority 20);`core/CMakeLists.txt` 链 `Qt6::Svg`、条件链 `ZLIB::ZLIB`;测试 `tests/SvgImageSourceTest.cpp`。**风险全集中于此片**(安全护栏、优先级、渲染),Codex 重点审这片。
- **片 2 — 接通 E2E + 文档**:
  E2E 经 `IImageSourceRegistry::open()` 打开真实 svg/svgz → `readFrame(0)` 非空、尺寸符合、含透明;断言 `supportedExtensions()` 含 `svg`/`svgz`(驱动打开对话框与浏览);标注差距文档 F12 完成 + 局限说明。

## 5. 测试计划(离线化测试缝)

**全部离线**:程序在临时目录生成 SVG 文本文件;svgz 用 zlib 在测试内即时 gzip 压缩明文 SVG 得到(deterministic;svgz 测试用例链 `ZLIB::ZLIB`)。测试 exe 链 `Qt6::Svg`(现有多测已链,如 `tIconRepository`)、`ZLIB::ZLIB`,GUI 系走 offscreen 三件套。无网络、无对话框。

用例(片 1 除 E2E 外):
1. **注册与优先级**:`sourceNames()` 含 `"SvgImageSource"`,且 `indexOf("SvgImageSource") < indexOf("QtImageSource")`。
2. **扩展名**:`supportedExtensions()` 含 `"svg"`;启用 zlib 时含 `"svgz"`。
3. **canHandle**:`.svg`/`.SVG`/`.svgz` 命中;`.png` 不命中。
4. **合法 SVG(带 width/height)**:`open→readFrame(0)` 非空;尺寸 == `chooseRasterSize(defaultSize)`;`format()==ARGB32`;角落像素 `alpha==0`(透明背景)。
5. **上采样**:32×32 SVG → 长边达 `kTargetLongSide`。
6. **defaultSize 语义(按阶段B实测钉死)**:仅 `viewBox="0 0 300 150"`→按 300×150 比例;**真正空 SVG(`<svg/>`,defaultSize 为 0)→ 兜底 `kFallbackSide` 方形并按常规上采样(结果 `kTargetLongSide` 方形)**(不再用「无尺寸但有内容」误当 fallback)。
7. **超大尺寸**:`width="100000"` → 钳进 `kMaxSide`/`kMaxPixels`,`QImage` 非空且不 OOM。
8. **非法输入**:空/非 SVG 文本/坏 XML → `open` 返回 `nullptr`(registry 回退)。
9. **svgz(gzip)**:zlib 压出的 svgz → 正确解码为非空图。
10. **中文路径**:`临时/中文名.svg` 可打开(`QFile` 读取)。
11. **`chooseRasterSize` 纯函数边界**:`0×0`(→fallback)、`1×1`、极端宽高比(如 10000×1)、正好等阈值。
12. **【安全】外链本地图片不渲染(阶段D 高1)**:SVG 内 `<image href="<临时目录里一张纯红 PNG>">` 覆盖全画布 → 渲染结果**不含红色**(净化剥外链,画布透明)。
    - **12b 超限拒绝不回退(阶段D 高1 关键)**:> `kMaxInputBytes` 的合法 SVG → `open` 返回空,且因 QtImageSource 已排除 svg 而**不回退**无护栏通道 → 仍为空。
13. **【安全】内部片段引用保留(净化不误伤)**:`<use href="#id">`(内部片段)**照常渲染**(如复用红 rect → 中心红)。
14. **【安全】svgz 解压炸弹被拒(阶段D 高2)**:构造解压态 > `kMaxDecompressedBytes` 的小 svgz(高度可压缩的重复字节)→ `open` 返回 `nullptr` 且**不耗尽内存**(boundedGunzip 中途 abort)。
15. **【安全】`sanitizeSvg` 纯函数**:混合 href(外链/`#`/`data:`)→ 仅保留 `#`,剥离外链**与 `data:` 内嵌位图**(阶段D 高3);`<?xml-stylesheet href=...?>` PI **被剥离**(阶段D 高2);非法 XML → 返回空。
16. **【安全】`boundedGunzip` 纯函数**:合法 gzip 明文往返一致;超限返回空;非 gzip 明文直通(原样返回)。
17. **E2E(片 2)**:经 `IImageSourceRegistry::open()` 打开真实 svg/svgz → `readFrame(0)` 非空。

**离线化关键**:三个纯函数(`chooseRasterSize`/`sanitizeSvg`/`boundedGunzip`)无需真实渲染即可全边界覆盖(尤其安全逻辑);源行为与外链阻断经临时文件 + registry 端到端测,无对话框/无网络。动画禁用属实现内一行(`setAnimationEnabled(false)`),无独立可观测缝,靠代码审查保证。**并发内存峰值**为定性风险(见 §6.7),不做硬断言测试。

## 6. 风险与安全

SVG 是**解析不可信输入**的文本格式,安全面是本功能双门的主因。

### 6.1 脚本执行 / XSS —— 天然免疫(核心卖点)
QtSvg 无 JS 引擎:`<script>` 不执行,`<foreignObject>` 的 HTML 被忽略,事件属性(`onload` 等)无效。规划担心的脚本型 XSS 不成立。

### 6.2 外部资源引用 / SSRF / 本地文件读取 —— **已缓解(阶段B 高1 采纳)**
SVG 可经 `<image xlink:href>`、`<use href>`、外部 CSS/字体引用外部资源。阶段 B Codex 实测 Qt 6.10:`http://` 引用**不触发网络请求**、`file://` **不渲染**,但裸绝对/相对本地路径的 `<image href="D:/...png">` **会被读取并渲染**(信息披露;且可借大图绕过 SVG 侧尺寸/输入钳制)。

**缓解(主防线,版本无关)**:`open()` 在 `load()` 前经 `sanitizeSvg` 用 `QXmlStreamReader/Writer`:
- 剥离 `href`/`xlink:href` 中**非 `#`(内部片段)** 的一切引用 —— 外部本地路径 / `http(s)` / `file://` **及 `data:` 内嵌位图**全部丢弃(阶段 D 高3:`data:` 位图 load 期解码绕过像素上限);
- **丢弃全部 Processing Instruction**(阶段 D 高2:`<?xml-stylesheet href=...?>` 会被 QtSvg 读取外部 CSS 文件,含 UNC 网络访问);
- 丢弃 DTD(实体膨胀面)。

不依赖 QtSvg options 的版本行为。额外收口:`setOptions({})` 不含 `AssumeTrustedSource`。

**回退闭环(阶段 D 高1,关键)**:护栏的「拒绝」必须是**终止**而非回退。`SvgImageSource` 因超限/净化/坏档返回 `nullptr` 后,registry 会继续尝试低优先级源;若 `QtImageSource`(经 qsvg imageformat 插件)认领 `svg/svgz`,便会用**原始文件无护栏重开**,架空全部护栏。故 `QtImageSource::supportedExtensions()` **显式排除 `svg`/`svgz`**,使 `SvgImageSource` 成为唯一权威处理者(`OpenCvImageSource` 扩展名/魔数均不含 SVG,无此问题)。**验收由测试钉死**:外链本地图片不进画布(§5.12)、内部片段不误伤(§5.13)、`data:`/PI 被剥(§5.15)、超限 SVG 拒绝后不回退(§5.12b)。

### 6.3 固定分辨率光栅(功能局限,非安全)
输出是选定分辨率的光栅图,放大超出该分辨率会插值模糊 —— 与「矢量无限清晰」的直觉有落差。文档明确标注:这是**预览**,非矢量画布。

### 6.4 解压炸弹(svgz)—— **已缓解(阶段B 高2 采纳)**
小 svgz 可解压成巨大 SVG → 解析期内存 DoS。**不再依赖 QtSvg 内部无界 inflate**:`open()` 先经 `boundedGunzip` 自行 zlib 流式解压,累计输出超 `kMaxDecompressedBytes`(64 MiB)立即 abort 返回空 → `open` 回退。原始文件上限 `kMaxInputBytes`(32 MiB)为第一道拦截。验收由测试 §5.14/§5.16 钉死。zlib 不可得的构建降级为仅 `svg`(不接受 svgz),不留无界解压路径。

### 6.5 超大尺寸 / 像素 DoS / 并发内存(阶段B 高3、中5)
`width="1e9"` 或巨大 viewBox → 巨型 `QImage`。缓解:`chooseRasterSize` 的 `kMaxSide=4096`/`kMaxPixels=16MP` 硬钳 + `QImage::isNull()` 检查(分配失败即回退)。**单张峰值**:直渲 `ARGB32`(不再二次 convert),16MP 上限即 ~64MB/张。**并发峰值**:`ThumbnailLoader` 用 `QThreadPool` 并发解码,N 线程同时打开大 SVG 时峰值 ~N×单张;`kMaxPixels` 已从 40MP 降到 16MP 压低该乘数。**缩略图上采样债(中5)**:接口 `IImageSource::open` 不带目标尺寸,无法区分主预览 vs 缩略图入口,故 32×32 图标也会先渲到 `kTargetLongSide`(已从 2048 降到 1536 折中)再由上层缩略。此为已知性能债,接口所限首版接受,后续若加「目标尺寸 hint」再优化。

### 6.6 XML 实体膨胀(billion laughs)/ XXE
QtSvg 用 `QXmlStreamReader`,默认不解析外部实体、对内部实体扩展有防护 → XXE/外部实体基本免疫。列为阶段 D 需确认项。

### 6.7 线程安全
`open`/`readFrame` 在解码工作线程被调用(`ThumbnailLoader` `QThreadPool` / `DocumentSession` 异步打开)。`QSvgRenderer`/`QPainter`/`QImage` **每次 open 独立创建、不跨线程共享**,raster paint engine 支持非主线程渲染 —— 与 TIFF/HEIF 现状一致。渲染在 `open()` 内一次完成并缓存 `QImage`,`readFrame` 仅返回缓存,无重入/竞态。

### 6.8 路径穿越
打开的是 registry 传入的本地路径,无额外穿越;`<image href="../..">` 的本地读取归入 §6.2。

### 6.9 动画与渲染选项(阶段B 中6、低7)
`QSvgRenderer` 默认支持 SMIL/CSS 动画(带 timer/信号,worker 线程无谓开销、渲染时点不确定)。`open()` 在 `load()` 前 `setAnimationEnabled(false)`(或 `setOptions` 含 `QtSvg::Option::DisableAnimations`,6.9+)钉死静态首帧。渲染选项显式 `setOptions({})` 收口,不继承 `QT_SVG_DEFAULT_OPTIONS` 环境默认(见 §6.2)。

## 7. 部署与构建

- `Qt6::Svg` 已是顶层必需组件且 UI 已链、`Qt6Svg.dll` 已随 app 部署 → **无新增部署风险**;`janus-core` 加 `PRIVATE Qt6::Svg` 即可。
- `ZLIB::ZLIB`:svgz 限界解压所需。`find_package(ZLIB)`(带 3rdparty `libzlib/bin` HINTS)得到则 `target_compile_definitions(janus-core PRIVATE JANUS_SVG_HAS_ZLIB=1)` + 链 `ZLIB::ZLIB`,`supportedExtensions()` 含 svgz;不可得则不定义、仅支持 svg(优雅降级)。`zlib.dll` 已随 TIFF/HEIF 部署,无新增拷贝。
- 其余无自定义 DLL 拷贝命令(区别于 HEIF/TIFF/RAW 的第三方 runtime)。
- **质量门**:片间不改导出头(仅内部源 + CMake 链接),但收尾仍全量 `cmake --build` + 全量 `ctest` 判回归。

## 8. 阶段 B Codex 审设计采纳记录

Codex(high effort,grounded 读文档+对照既有源)按五维给 8 条(高3 中3 低2),三审后**全部采纳**(部分以文档化/测试钉死形式),无噪声:

| 级别 | 问题 | 采纳处置 |
|---|---|---|
| 高1 | 外部本地图片 `<image href>` 会被读取渲染(实测 http 不请求、file:// 不渲染,但裸路径会) | 加 `sanitizeSvg` 纯函数剥外链(§3.1/§6.2),测试 §5.12/13/15 钉死 |
| 高2 | svgz 解压态无界(原设计只限压缩态 32MiB) | 加 `boundedGunzip` zlib 限界解压(§3.1/§6.4),测试 §5.14/16 |
| 高3 | ARGB32_Premultiplied→convert 峰值近 320MB/张 | 改直渲 ARGB32(省二次分配)+ `kMaxPixels` 40MP→16MP(§3.1/§6.5) |
| 中4 | `defaultSize()` 语义:仅空 SVG 才 0×0,有内容返回 bounds | 修正 §5.6 测试假设与 fallback 触发条件(`isEmpty()`) |
| 中5 | 固定 2048 长边使小图标缩略路径浪费 | `kTargetLongSide` 2048→1536 + 文档化性能债(§6.5) |
| 中6 | 未钉住关动画 | `setAnimationEnabled(false)`(§3.1/§6.9) |
| 低7 | 未显式设 renderer options,继承环境默认 | `setOptions({})` 收口(§3.1/§6.2/§6.9) |
| 低8 | 测试漏安全缝 | 补 §5.12–16 安全用例 |

结论(Codex):方案主体可落地(回退契约匹配、priority 无歧义、gzip 可识别、worker 线程渲染 reentrant),安全边界经上述修订后合格。

## 9. 阶段 D 片1 审实现采纳记录

Codex(high effort,**直接读 Qt 6.10.1 QtSvg 源码 `C:/Qt/6.10.1/Src/qtsvg/...` 佐证**)审片1 代码,给高3 中0 低1,三审后高危全采纳并补回归用例:

| 级别 | 问题 | 采纳修法 | 回归用例 |
|---|---|---|---|
| 高1 | 护栏拒绝(返回 null)后 registry 回退到 `QtImageSource`,经 qsvg 插件用原始文件无护栏重开,架空全部护栏 | `QtImageSource::supportedExtensions()` 排除 `svg`/`svgz`,令 SvgImageSource 成唯一权威处理者(OpenCv 不认领 SVG) | `rejectsOversizeInputNoFallback` |
| 高2 | `<?xml-stylesheet href=...?>` PI 未净化,QtSvg 会读外部 CSS 文件(含 UNC 网络) | `sanitizeSvg` 丢弃全部 Processing Instruction | `sanitizePureFunction`(PI 段) |
| 高3 | `data:` 内嵌位图在 `load()` 期被 QtSvg 解码,绕过 16MP 输出上限 → 内存 DoS | 净化只放行 `#` 内部片段,`data:` 一并剥离(内嵌位图不渲染,入非目标) | `sanitizePureFunction`、`stripsExternalImageReference` |
| 低1 | `svgBoundedGunzip` 不处理多成员 gzip(只返回第一 member) | 接受(单成员为 svgz 实际形态;多成员拼接后非合法 SVG,isValid 兜底拒绝),提交答复 | — |

Codex 同时**排除**了若干疑似向量(读源码确认非缺陷):`style`/`<style>` 中 `fill/stroke/filter/mask/marker` 的 `url(...)` 在 QtSvg 只按 `#id` paint server 解析;`<feImage>` unsupported;`@font-face src` SVG font URI 解析为空操作 —— 故 `sanitizeSvg` 只需覆盖 `href`/`xlink:href` + PI。
