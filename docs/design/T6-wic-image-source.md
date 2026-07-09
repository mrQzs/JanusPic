# T6:WicImageSource 兜底源 + OpenCV 退 core

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T6 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(WIC 设计要点节)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。
> **修订记录**:v2(2026-07-10)——设计门一审 4 条(1高2中1低)全采纳:
> ①(高)32F TIFF 在 registry 真实路径永远到不了 WIC(TiffImageSource
> priority 20 读头即返流、解码失败不回退;且回退链中 QtImageSource 同样
> 拦 TIFF 魔数)→ float TIFF 承接**迁入 TiffImageSource**(新片 T6.4),
> WIC float 分支保留管非 TIFF float(BC6H HDR DDS 等),归一纯函数共享;
> ②(中)readFrameScaled 三分支契约(空/不小于/保比例缩小)写成验收项;
> ③(中)tests 15 处 `3rdparty/opencv/bin` PATH 注入会掩盖 DLL 迁移验证
> → 退 core 片一并收敛;④(低)DDS 补 BC1 手拼 E2E。分片 4→5。
> **v3(2026-07-10)**——二审 2 条中级采纳:①readFrameScaled 三分支契约
> 同时约束既有 `QtImageSource` override(现直喂 setScaledSize 不保比例
> 不禁放大,靠调用方自觉掩盖——T6.2 顺手对齐 + 两回归用例);②float
> 归一统计**仅颜色通道**,alpha 不参与 min/max(synthetic alpha=1 会把
> HDR 值域 min 拉偏),alpha 单独 [0,1] clamp 映射,输出格式按通道/透明
> 支持分流。二审确认其余修订闭合、分片与并行判断成立。**三审过门。**
>
> **实施终态(2026-07-10,5 片全绿)**:各片实现门修正——T6.1(中2)
> 弃 thread_local 改调用级 ComCallGuard(DLL TLS 析构 loader lock 禁忌
> /借用 STA late release),工厂即建即弃(v3.1 的 thread_local 工厂
> 方案随之废弃);T6.2(中2低1)EXIF 90/270 源 bounded 需转回原始轴向
> 喂 setScaledSize(autoTransform 在 read 末尾)、64bppPRGBAHalf 补
> float 白名单、BC1 linearSize 头字段;T6.3(中1低1)HeifImageSource
> open 阶段即拒超限(否则超限 HEIF 被流吃住不回退,WIC ftyp 护栏不可
> 达)、无 WIC 环境加载期依赖记已知限制;T6.4(高1)TIFFTileSize 按
> tag 声明计算,巨型 tile 声明可绕像素护栏触发 GB 级分配——四遍历器
> 统一块级上限 512MB(RowsPerStrip 巨值 libtiff 自身钳到 height,实测
> 无害;deep 分支同型同修);T6.5 验证三重:DLL 删净重建回位/dumpbin
> 零依赖/166 全绿。

## 1. 背景与目标

**现状(2026-07-10)**:

- R1/T4.2 门禁执行后 **OpenCvImageSource 已不注册**(`CoreContext.cpp:85-94`):
  `OPENCV_IO_MAX_IMAGE_PIXELS` 在本 OpenCV 4.12 构建实测不生效,imdecode 无
  分配前像素校验,按「不允许无保护方案过门」禁用。当前 registry 兜底缺位,
  损失「Qt 失败后的二次机会」;注释承诺根治在 T6。
- OpenCvImageSource 类保留编译 = core 的死代码,却让 janus-core 继续链
  `janus::opencv` 三模块 DLL(`core/CMakeLists.txt:96-104`),且 core 的
  POST_BUILD 是 **OpenCV 运行时 DLL(含 tbb12 等依赖)进输出目录的唯一拷贝点**
  ——palette/auto-enhance/geometry 等插件的 Release 运行时依赖搭的是这趟车。
- OpenCV 兜底只在 Release 可用(Debug 门控禁用);兜底能力存在配置空洞。

**目标**:

- G1 恢复带护栏的兜底解码:新增 `WicImageSource`(Windows Imaging Component,
  系统组件,零第三方 DLL),priority −10 接 registry 回退,**GetSize 读头后、
  像素分配前拒绝超限图**——这正是 OpenCV imdecode 做不到而被禁用的点。
- G2 Debug/Release 双配置可用(WIC 无 Release-only 限制),兜底覆盖反超
  OpenCV 时代;顺带免费获得 JXR/DDS 内建解码与系统 codec 盲区补位
  (HEIC/AVIF 扩展装了就能开)。
- G3 兜底具备原生降采样:`readFrameScaled` 走 `IWICBitmapScaler`,对齐 T2
  降采样管线(OpenCV 兜底从未支持)。
- G4 OpenCV 退出 core:删 OpenCvImageSource 与其测试,core/CMakeLists 去
  OpenCV 链接;G 批次已锁的 32F 科研值域归一契约由 **TiffImageSource 直读
  分支承接**(E2E 级,强于 OpenCV 时代——那时 TIFF 被专用源抢先,32F 实际
  只在直接实例化测试可达),16U 直通契约 TiffImageSource 已有(16b 片)。

**非目标**(防蔓延):

- 不做 WIC 接管主力格式(qjpeg/qpng 主通道不动,审核报告已论证「不做」)。
- 不动 4 个 OpenCV 算法插件(palette/auto-enhance/geometry/mosaic 的
  delay-load 或换实现是独立 P2 项);**因此 T6 不缩安装包体积**——OpenCV DLL
  仍随插件部署,体积收益在后续插件项,验收勿错位。
- 不做 ICC 色彩管理(T7)、多页 TIFF 翻页 UI(T8)——但 `frameCount()`
  如实上报 WIC 帧数,为 T8 留缝。
- 不做 AVIF 支持决策(独立项):仅 canHandle 魔数认领,系统有 AV1 扩展则
  解出、没有则回退失败走既有错误态;`supportedExtensions()` 不报 avif/heic
  (防「文件对话框可选但打不开」的假可用)。
- 不做 EXIF 朝向自动旋转:与被替换的 OpenCV 兜底行为一致(它也不转),
  Qt 主力源有 autoTransform;兜底主场景(JXR/DDS/科研 TIFF)无朝向惯例。
  记已知限制。
- 不做 JPEG 专用 `IWICBitmapSourceTransform`(DCT 缩放):JPEG 由 Qt 主力
  接,落到兜底的 JPEG 是 Qt 读头失败的损坏档,DCT 优化无暴露面。淘汰。

## 2. 方案与取舍

### 2.1 COM 纪律(thread_local RAII)

decode 在 `QThreadPool` worker 线程跑,COM 状态不保证。方案:

- `WicRuntime`(core 内部件):`thread_local` RAII 守卫,首次使用时
  `CoInitializeEx(nullptr, COINIT_MULTITHREADED)`,线程退出析构时按初始化
  结果决定是否 `CoUninitialize`。
- 返回值三态处理:`S_OK`(记账,负责配对反初始化)/ `S_FALSE`(已初始化,
  同样配对)/ `RPC_E_CHANGED_MODE`(线程已是 STA——例如 GUI 主线程
  QApplication 已 `OleInitialize`)——**不记账、不 CoUninit,直接可用**:
  COM 已在该线程可用,WIC 工厂对象线程安全,STA 下调用合法。
- 工厂:**thread_local** `ComPtr<IWICImagingFactory>`(`CLSID_WICImagingFactory`,
  基础版即可——Factory2 只是加 D2D 用的 CreateImageEncoder,无需求;基础
  CLSID 兼容面最大)。T6.1 实现修订(v3.1):弃「进程单例+call_once」——
  QThreadPool 线程空闲过期退出(expiryTimeout 默认 30s)会触发 thread_local
  析构 CoUninitialize,最后一个 MTA 线程退出即拆公寓,**跨公寓复用旧工厂
  指针是理论 UB**;thread_local 工厂 + 守卫先构造(逆序析构 ⇒ Release 先
  于 CoUninitialize)每线程自洽,解码线程 ≤16,每线程一次 CoCreateInstance
  开销可忽略。
- 所有 `IWIC*` 指针一律 `Microsoft::WRL::ComPtr`,HRESULT 全检。

**备选淘汰**:
- 每次解码调用 CoInit/CoUninit 配对——反复初始化开销,且 CoUninitialize
  在深层调用栈里触发 COM 库卸载重入风险;淘汰。
- main() 全局初始化——覆盖不到 QThreadPool worker(线程由池按需建),
  淘汰;thread_local 恰好「谁用谁初始化」。

### 2.2 流形状:读头即弃,不持句柄跨调用

对齐 QtImageStream 读头化形状(`QtImageSource.cpp:33-62`):

- `open()`:建 decoder(`CreateDecoderFromFilename(GENERIC_READ,
  WICDecodeMetadataCacheOnDemand)`)→ 取帧 0 `GetSize` + `GetFrameCount`
  → **像素上限校验** → 记录 `{path, size, frameCount}` 进流对象 →
  **decoder 随作用域释放**。open 仅读头,不触发像素解码。
- `readFrame(i)` / `readFrameScaled(i, target)`:各自重建 decoder →
  取帧 → 转换/缩放 → `CopyPixels` 进 QImage → 释放。调用间**零句柄驻留**。

**理由**:`CreateDecoderFromFilename` 打开的文件句柄随 decoder 生命周期驻留。
若 decoder 驻留流对象,IImageStream 活着期间文件被锁 → 删除/重命名/覆盖
失败——本项目踩过同型坑(遗留清单片3:缩略图后台读句柄致 QFile::remove
首删失败,300s 看门狗击杀)。QImageReader 语义就是「用时开、用完关」,
WIC 流对齐之。重建 decoder 的读头成本毫秒级,兜底路径可接受。**淘汰**
「decoder 驻留」方案。

**readFrameScaled 契约**(一审中级采纳,对齐 `IImageSource.h:29` 默认实现
语义,三分支写成验收项):
1. `targetSize` 空 → 等价 `readFrame`;
2. target 不小于原图(宽高均 ≥)→ 等价 `readFrame`,**禁止放大**;
3. 缩小 → `bounded = size().scaled(target, Qt::KeepAspectRatio)` 后才喂
   `IWICBitmapScaler`(Fant),输出保比例——**不得把原始 target 直接喂
   Scaler**(WIC Scaler 与 Qt setScaledSize 一样不保比例,记忆
   qt-image-decode-pitfalls 同坑)。
用例:400×200 样张 `readFrameScaled(0, {100,100})` 断言出 100×50;
`{800,800}` 断言出 400×200 原尺寸。

**既有 override 一并对齐**(二审中级采纳):`QtImageSource.cpp:50` 的
override 现直接 `setScaledSize(targetSize)`——不保比例、不禁放大,契约
仅靠「调用方已传保比例 target」的自觉成立(R1 设计门批过的模式,ensure-full
即因此弃调用方自觉)。T6.2 顺手改为同三分支(bounded 后 setScaledSize),
补 400×200→{100,100} 出 100×50、{800,800} 出原图两回归用例。既有调用方
(DocumentSession/ThumbnailLoader)传的已是保比例 target,bounding 幂等
零行为变化;非保比例 target 路径从「变形/放大」变为正确——纯修复。

### 2.3 像素格式映射(缓存真值语义优先)

WIC 帧 native format → QImage 三分支:

| native 格式族 | 转换目标(IWICFormatConverter) | QImage 格式 | 说明 |
|---|---|---|---|
| float 系(GrayFloat/RGBAFloat 等,非 TIFF:BC6H DDS/float JXR) | `GUID_WICPixelFormat128bppRGBAFloat`(实证 float→float 保值不 clamp) | 归一后 `RGB888`/`RGBA8888`(依透明支持) | §2.4;统计仅颜色通道;TIFF float 由 TiffImageSource 承接,到不了 WIC |
| 16bpc 系(48bppRGB/64bppRGBA/16bppGray 等,通道位深 >8) | `GUID_WICPixelFormat64bppRGBA` | 有 alpha→`RGBA64`,无 alpha→`RGBX64` | A1 高位深直通惯例,G 批次同口径 |
| 其余(8bpc 及以下、索引色、CMYK…) | `GUID_WICPixelFormat32bppBGRA` | `ARGB32`(内存布局同 BGRA 小端) | 单次 CopyPixels 直入 `QImage::bits()` |

**备选淘汰**:审核报告原案 `32bppPBGRA→ARGB32_Premultiplied`(显示直通)。
R1 规划非目标节已核实:缓存帧 **straight ARGB32 是编辑/取色的真值格式**,
premul 化改语义(半透明像素取色值失真)。显示端转换成本已由 T1
`fromImageMs` 观测项覆盖(实测未超阈值)。**straight BGRA 定案**。

有无 alpha 判定:`IWICPixelFormatInfo2::SupportsTransparency`(native
format 查询),避免逐格式 GUID 白名单。

### 2.4 float 科研值域承接(G 批次契约不丢;一审高级项重构)

OpenCvImageSource 的 `foldTo8U`(`OpenCvImageSource.cpp:44-91`)是 G 批次
Codex 复核后的定案语义,tOpenCvImageSource 5 用例锁定:

- [0,1] 值域 → 绝对亮度映射(×255);
- 任意值域(科研数据)→ 有限值 min/max 拉伸;
- NaN/±Inf(nodata)→ 掩码排除统计,显式夹到值域端点(NaN/−Inf→min,
  +Inf→max)——不可依赖转换器对非有限值的饱和方向;
- 常数图正值置白、非正置黑;全非有限 → 全黑。

**registry 真实路径事实(一审高级项)**:32F 科研图的主要容器是 TIFF,而
TIFF 在 registry 里永远到不了 WIC——`TiffImageSource`(priority 20)
canHandle 认领全部 tif/tiff+魔数,`open()` 读头(仅维度)即返流,32F 落
`TIFFReadRGBAImageOriented`(libtiff RGBA 接口拒 32-bit 样本)→ readFrame
空图 → kDocumentError,**读头成功解码失败不回退**(T2.2 定案语义)。即使
让 TiffImageSource 读头拒绝 IEEEFP,回退链中 `QtImageSource`(priority 0)
同样拦 TIFF 魔数、qtiff 读头过解码败,WIC 仍摸不到——「专用源读头拒绝→
兜底接管」在 TIFF 上行不通,**淘汰**。OpenCV 时代该契约在 E2E 路径同样
不成立(只在直接实例化测试可达),本设计顺势把它做成 E2E 级:

**归一统计的通道语义**(二审中级采纳,修 G 批次未暴露的缺陷——旧
`foldTo8U` 用 `reshape(1)` 把全部通道 flatten 参与 min/max,alpha 会污染
颜色值域:RGB 1000..2000 + alpha=1 时 min 被拉到 1,RGB=1000 映到 ~127
而非 0;WIC 统一转 RGBAFloat 的 synthetic alpha=1.0 必然触发):

- min/max 与非有限统计**仅扫颜色样本**(gray 1 通道 / RGB 3 通道),
  alpha 不参与;
- alpha 单独映射:float alpha 按 [0,1] clamp × 255(非有限 → 255 不
  透明,保守可见);
- 输出格式:TIFF spp1→`Grayscale8`,spp3→`RGB888`,spp4→`RGBA8888`;
  WIC 侧按 native `SupportsTransparency` 分流——无透明→`RGB888`(丢
  synthetic alpha),有→`RGBA8888`;
- 专项用例:RGB 值域 1000..2000 + alpha 全 1,断言 RGB=1000 映 0
  (而非 ~127)。

**承接一分为二,归一纯函数共享**(`core/src/FloatNormalize.{h,cpp}`,
内部件,移植 foldTo8U 归一语义 + 上述通道语义修正,std::isfinite 掩码 +
min/max 两遍式接口——累计器 `accumulate(样本区,布局)` 供 TIFF strip/tile
逐块累计,`mapRow` 第二遍映射,独立单测):

- **TIFF float → TiffImageSource 直读分支**(新片 T6.4):六维组合旁增
  float 布局匹配(bits==32 && SAMPLEFORMAT_IEEEFP && contig && TopLeft &&
  gray spp1 / RGB spp3/4),strip/tile **两遍读**——第一遍扫 min/max 与
  非有限掩码统计,第二遍映射写入 8bit QImage(中间缓冲仅 strip/tile 大小,
  免 128MP × 16B/px 的全图 float 驻留);不命中仍回退既有 8bit RGBA 路径。
  G 批次 5 用例迁此,E2E 直通(open 成功 → readFrame 出正确归一帧)。
- **非 TIFF float → WicImageStream float 分支**(T6.2):真实场景为
  BC6H(HDR)DDS、float JXR 等 WIC codec 产出的 float native 帧。
  FormatConverter 转 `128bppRGBAFloat`(实证 float→float 保值不 clamp,
  见下)→ CopyPixels 取 float4 → 同一 `normalizeFloatPixels`。统一转换
  目标使归一只处理一种布局,免逐 native 格式写 CopyPixels 分支。

**前置实证(2026-07-10,WPF BitmapDecoder=WIC 包装,tifffile 生成样张)**:
- 32F 灰度 TIFF(任意值域 −50..1200,含 NaN/±Inf 变体)→ native
  `Gray32Float`,解码成功;
- 32F RGB TIFF(SampleFormat=IEEEFP,3 通道)→ native 96bppRGBFloat
  (WPF 无映射报 Default),FormatConverter 转 `Rgba128Float` 成功且值
  正确(px0 与生成器随机序列相符);
- **Gray32Float→Rgba128Float 转换后 −50/1200 原样读回——float→float
  无 clamp**,归一入口统一可行;
- 16U RGB TIFF → native `Rgb48`,16bpc 直通路径成立;
- JXR:WIC WmpBitmapEncoder 生成 → 回读 Bgra32 成功,魔数
  `49 49 BC 01`(canHandle 前缀 `II\xBC` 成立);
- DDS:**未压缩 RGB 掩码 DDS 被 WIC 拒(header corrupted)——WIC DDS
  codec 以 BC 压缩纹理为主**;BC1(DXT1)手拼 160 字节样张解码成功,
  native `Pbgra32`(经 FormatConverter un-premul 转 straight BGRA,语义
  正确)。DDS 支持面 = WIC DDS codec 支持面,记已知限制。

**降级预案**(实现期若遇其他 float 变体解不出/转不出):该样张显式放弃:
删除对应用例、遗留清单记「该 float 变体随 OpenCV 兜底退场,打不开走明确
错误态」,不做静默降级。**备选淘汰**:FormatConverter 直转 8bit(丢科研
值域语义,即 G 批次修复前的病,不允许)。

### 2.5 像素上限护栏(回退不绕护栏)

- `kMaxWicPixels = 128MP`(与 HEIF `kMaxHeifPixels`、TIFF `kMaxDeepPixels`
  同口径);`GetSize` 后 `qint64(w)*h` 校验(乘法用 64 位防溢出),超限
  `open()` 返回 nullptr——**分配前拒绝**,根治 OpenCV 做不到的点。
- **回退链护栏等强度**(记忆 imagesource-registry-fallback-bypasses-guards
  的正向应用):HeifImageSource 128MP 拒绝的图会回退到 WIC(系统装 HEVC
  扩展时 WIC 能解 HEIC)——WIC 同口径上限保证「专用源拒绝的图不被兜底
  无护栏接住」。专项用例锁定。
- 多帧逐帧校验:readFrame(i) 前对该帧 GetSize 再验(GIF/TIFF 帧尺寸可
  逐帧不同)。
- 测试缝:`setMaxPixelsForTest(qint64)`(atomic,沿用 QtImageSource
  `setAllocationLimitMbForTest` 惯例),免造真 128MP 样张。

### 2.6 canHandle / supportedExtensions(认领面收敛)

- `supportedExtensions()`:**只报 WIC 内建且 Qt/专用源没有的**——
  `jxr wdp hdp dds`。不报 png/jpg 等(Qt 主力已报,重复无意义);不报
  avif/heic(假可用问题,见非目标)。
- `canHandle()`:自有扩展名 + 魔数嗅探——常见容器魔数(与
  `QtImageSource.cpp:75-83` kMagics 同集:PNG/JPEG/GIF/BM/RIFF/TIFF,接
  「Qt 读头失败的二次机会」)+ WIC 特有:JXR(`II\xBC`)、DDS(`DDS `)、
  ISO-BMFF `ftyp`(heic/avif 系品牌,偏移 4 处)。
- 认领后解不出(无扩展/损坏)→ open() nullptr → registry 继续回退 →
  最终 kDocumentError + 负缓存(T4.1),行为闭环。

### 2.7 OpenCV 退 core(cmake 解耦 + DLL 拷贝迁移)

- 删 `core/src/OpenCvImageSource.{h,cpp}`、`CoreContext.cpp` 的 T4.2 禁用
  注释段(替换为 WIC 注册)、`core/CMakeLists.txt:55-60`(源列表)与
  `96-104+`(链接+DLL 拷贝);删 `tests/OpenCvImageSourceTest.cpp` 及其
  CMake 段(语义用例移植到 tWicImageSource,§3 测试计划)。
- **DLL 拷贝迁移**(本片最大风险点):core 的 POST_BUILD 是 OpenCV 运行时
  DLL 唯一拷贝点(全仓 grep `JANUS_OPENCV_RUNTIME_DLLS` 仅此一处消费),
  插件 Release 运行时全靠它。方案:`JanusThirdParty.cmake` 尾部新增
  `function(janus_copy_opencv_runtime target)`(拷 `JANUS_OPENCV_RUNTIME_DLLS`
  到 `${JANUS_RUNTIME_OUTPUT_DIR}`,copy_if_different 幂等),**每个链
  `janus::opencv` 的插件与测试目标各自调用**——谁被构建谁保证 DLL 在位,
  部分构建(只建 tests)也自足。
  **备选淘汰**:挂 app(JanusPic)目标——只构建 tests 时 DLL 缺失,
  且「插件的运行时依赖由 app 保证」职责错位。
- **PATH 残留收敛**(一审中级采纳):tests/CMakeLists 有 **15 处**
  `PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin` 测试环境注入
  ——DLL 从 3rdparty 源目录直接兜住,会掩盖「输出目录缺 DLL」,使迁移
  验证不可靠。本片一并删除这些注入(保留 Qt bin 与
  `$<TARGET_FILE_DIR:janus-core>`),**输出目录成为 OpenCV DLL 唯一运行
  来源**,「Release 插件测试仍绿」的事实断言方为有效;插件 CMakeLists 中
  「DLL 由 janus-core 提供」的注释同步改写。
- janus-core 退依赖后按 ABI 纪律全量重建 + 全量 ctest(Debug+Release)。
- 验证:`dumpbin /dependents janus-core.dll` 无 `opencv_*`。

## 3. 关键接口与类边界

全部 **core 内部实现**,零导出头改动、零 ABI 变更(IImageSource 接口原样):

- `core/src/WicRuntime.{h,cpp}`(可测核心):
  - `bool wic::ensureComOnThisThread()`——thread_local RAII;
  - `IWICImagingFactory* wic::factory()`——进程单例,失败返回 nullptr
    (调用方回 open-null 走回退)。
- `core/src/WicImageSource.{h,cpp}`(可测核心,直接实例化测试):
  - `WicImageSource : IImageSource`(priority −10,name "WicImageSource",
    `setMaxPixelsForTest` 静态测试缝);
  - `WicImageStream : IImageStream`(匿名 ns,持 `{path, size, frameCount}`)。
- `core/src/FloatNormalize.{h,cpp}`(可测核心,纯函数件):
  `normalizeFloatPixels(...)` 归一语义 + 两遍式 min/max 扫描接口(供
  TiffImageSource strip/tile 逐块累计),WIC 与 TIFF 两路共享,独立单测。
- `core/src/TiffImageSource.cpp`(T6.4 扩展):float 布局匹配 + 两遍
  strip/tile 直读分支,汇入既有「命中直读/未命中回退降 8」结构。
- 接线胶水(一处):`CoreContext::registerBuiltinImageSources()` 注册
  WicImageSource(无条件,Windows 系统组件不设 `JANUS_HAS_*` 门控宏——
  Win7+ 恒有 WIC,消灭一个配置组合维度)。
- cmake:`target_link_libraries(janus-core PRIVATE windowscodecs)`
  (系统库,零部署增量)。

## 4. 分片计划(5 片,每片独立提交)

| 片 | 内容 | 测试 |
|---|---|---|
| **T6.1** COM 基建 | `WicRuntime`:thread_local RAII 三态处理 + 工厂单例 | 主线程/QThreadPool worker/std::thread 三场景取工厂成功;线程反复建销 ×50 压测无崩;STA 线程(手动 OleInitialize)取工厂仍成功 |
| **T6.2** 解码核心 | `WicImageSource`+`WicImageStream`+`FloatNormalize`:读头/readFrame/readFrameScaled 三分支契约/三分支格式映射/非 TIFF float 归一(统计仅颜色通道)/像素上限;**QtImageSource::readFrameScaled 契约对齐**(二审项) | 直接实例化(绕 registry,tOpenCvImageSource 先例):PNG/BMP/JPG 样张(QImage 运行期落盘)开图像素比对;16bit PNG(Qt 写 RGBA64)直通 RGBA64/RGBX64;BC1 DDS 手拼样张解码;readFrameScaled 保比例/不放大/空 target 三用例(400×200→{100,100} 出 100×50)——WIC 与 Qt 源各一组;`normalizeFloatPixels` 纯函数单测(NaN/Inf/常数图/值域三分支 + **alpha 不污染统计专项**:RGB 1000..2000+alpha1 断言 RGB=1000→0);setMaxPixelsForTest 调低后分配前拒绝;open 后立即 QFile::remove 成功(句柄零驻留回归) |
| **T6.3** 注册接线 | CoreContext 注册 + canHandle/supportedExtensions + E2E | registry 经 DocumentSession 开 .jxr(WIC encoder 运行期生成)与 .dds(BC1 手拼)断言 opened(一审低级采纳:DDS 有 E2E,supportedExtensions 拼错即红);supportedExtensions 含 jxr/dds 不含 avif;HEIF 超限回退不绕护栏专项;错后缀魔数认领;PicTest 格式矩阵人工档(记 docs/perf) |
| **T6.4** TIFF float 直读 | TiffImageSource float 布局匹配 + 两遍 strip/tile 读 + 归一(共享 FloatNormalize;spp4 输出 RGBA8888,alpha 独立映射) | 32F TIFF 预生成样张入库(gray 任意值域/含 NaN·Inf/RGB [0,1]/RGBA 混值域,G 批次 5 用例语义迁移+alpha 通道语义):**经 registry E2E** 开图断言归一像素正确(此前任何时代都做不到的直通);strip 与 tile 双组织;不命中布局(如 planar)回退降 8 不劣化 |
| **T6.5** OpenCV 退 core | 删类删测 + cmake 解耦 + `janus_copy_opencv_runtime` 迁移 + **15 处 opencv/bin PATH 注入删除** | 全量重建(ABI 纪律)+ 全量 ctest 双配置;dumpbin 无 opencv 依赖;Release 下 palette/geometry 等插件测试仍绿——PATH 已收敛,输出目录为 DLL 唯一来源,断言方为有效 |

依赖:T6.1→T6.2→T6.3 串行;T6.4 仅依赖 T6.2(FloatNormalize),可与
T6.3 并行推进;T6.5 收尾(每片绿后提交,后台发实现门审核,不阻塞下一片)。

## 5. 测试计划(离线化)

- **样张策略**:能运行期生成的不入库——PNG/BMP/JPG/16bit PNG 用 QImage
  落盘 QTemporaryDir;JXR 用 WIC 自身 encoder 生成(内建编码器,实证可行;
  「同库自证」仅用于链路验证,格式覆盖真值由 PicTest 人工样张兜底);
  DDS 用 BC1 手拼(实证 160 字节最小样张可解;未压缩掩码 DDS WIC 不认,
  勿用);**32F TIFF 预生成一次提交入库** `tests/fixtures/`(对齐现有 fixture 目录惯例;32×32 float
  TIFF 数 KB,T6.4 用;T6.5 删 OpenCV 后测试不再有 cv::imwrite 可用,
  预生成是唯一零依赖方案。本设计前置实证用 tifffile 生成的样张直接采用,
  生成参数记提交信息)。
- **超限头**:直接实例化 WicImageSource 喂大尺寸 PNG 头(IHDR 手拼或
  setMaxPixelsForTest 调低阈值 + 正常样张,后者优先——免手拼二进制)。
- **无 GUI 依赖**:全部纯 core 测试(QCoreApplication 即可);COM 在
  offscreen/ctest 环境无特殊要求。
- **双配置**:WIC 无配置门控,Debug/Release 用例全跑(对比:旧
  tOpenCvImageSource Debug 全 QSKIP——覆盖净增)。

## 6. 风险与安全

| 风险 | 等级 | 对策 |
|---|---|---|
| 句柄驻留致删除/重命名失败(A5 同型坑) | 高 | 设计层规避(读头即弃,§2.2);open 后 remove 成功回归用例 |
| HEIF 超限图回退 WIC 绕过 128MP 护栏 | 高 | kMaxWicPixels 同口径 + 专项用例(§2.5) |
| TIFF float 直读遇布局变体(planar/异型 strip)读取失败 | 低 | 布局白名单不命中即回退降 8 路径(与 16b 片同结构,不比现状差);WIC 侧非 TIFF float 边缘变体按降级预案显式放弃,不静默 |
| DLL 拷贝迁移遗漏 → Release 插件运行时崩 | 中 | helper 函数逐消费方调用 + 15 处 PATH 注入删除(输出目录为唯一来源);T6.5 用「Release 插件测试仍绿」作事实断言 |
| COM 初始化与 Qt STA 冲突(GUI 线程 OleInitialize) | 中 | RPC_E_CHANGED_MODE 三态处理(§2.1)+ STA 场景用例 |
| WIC 边角格式行为差异(CMYK/渐进 JPEG/损坏档) | 中 | 兜底定位限制暴露面(Qt 主力在前);PicTest 矩阵人工核对记档 |
| CreateDecoderFromFilename 对恶意文件的解析漏洞面 | 低 | 系统组件随 Windows Update 打补丁,比自带第三方库被动更新更及时;上限护栏限制资源放大 |
| 多帧尺寸逐帧异构 | 低 | readFrame 逐帧再验上限(§2.5) |

## 7. 验收标准

1. 全量 `cmake --build`(Debug+Release)+ 全量 `ctest`(Release 为准,
   Debug 抽验)全绿。
2. Release+Debug 双配置:.jxr/.dds 经 registry 可开(E2E);Debug 兜底
   不再缺位(对比 OpenCV 时代 Debug 无兜底)。
3. 构造超限图分配前拒绝;HEIF 超限回退不绕护栏(专项用例)。
4. 32F 科研值域归一**经 registry E2E** 全绿(TiffImageSource 直读,
   G 批次语义;OpenCV 时代只在直接实例化可达,本轮升为端到端);
   readFrameScaled 三分支契约用例全绿。
5. `dumpbin /dependents janus-core.dll` 无 opencv_*;Release 链 OpenCV
   的插件测试全绿(DLL 迁移生效)。
6. 遗留任务清单勾除 T6 相应条目,新遗留(若有)入册。
