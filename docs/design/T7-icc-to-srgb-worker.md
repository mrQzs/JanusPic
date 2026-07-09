# T7:ICC→sRGB 色彩归一入解码 worker

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T7 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(「正确性缺口:
> ICC 色彩管理在查看链路完全缺失(仅导出插件有),广色域屏上 P3/AdobeRGB
> 照片会过饱和」;P2 第 3 条)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。

## 1. 背景与目标

**现状(2026-07-10,代码实测)**:

- **查看链零色彩管理**:`core/src` 全目录无任何 colorSpace/ICC 处理。
  Qt 源(qjpeg/qpng)解出的 QImage 自带 `colorSpace()` 元数据(Qt 6
  QImageReader 自动读 ICC chunk),但**无人消费**——AdobeRGB/P3 照片的
  像素按 sRGB 直显,饱和度失真;TIFF/WIC/HEIF 直读源连元数据都不提取
  (libtiff `TIFFTAG_ICCPROFILE` 34675、WIC ColorContexts、libheif
  profile 均弃读);RAW 源 LibRaw 输出默认已是 sRGB(output_color=1,
  无缺口)。
- **导出侧已各自为政**:convert(四空间选择,`ConvertEngine.cpp:196`)、
  batch(`BatchEngine.cpp:259`)、resize(`ResizeDialog.cpp:405`)在编码
  前 `convertedToColorSpace(SRgb)`——源帧 colorSpace 无效时假定 sRGB。
  查看链归一后这些点变为幂等(colorSpace 恒有效且==sRGB),行为不变。
- **16-bit 管线(A1,已定型勿动语义)**:工作格式 RGBA64/RGBX64 在两端、
  归一化浮点数学在中间;`QImage::convertedToColorSpace` 对 64-bit 格式
  保位深(Qt 支持),色彩归一不与位深语义冲突。
- 缓存真值(FrameCache)= 解码 worker 产出帧;编辑/导出/打印全部消费
  `currentImage()`。**在 worker 内归一到 sRGB = 全链单一色彩语义**,
  是「缓存真值格式」的自然延伸(straight BGRA 定案同理,T6 §2.3)。

**目标**:

- G1 解码 worker 内色彩归一:帧带有效非 sRGB `colorSpace()` 时
  `convertedToColorSpace(QColorSpace::SRgb)`,缓存真值恒 sRGB 语义——
  广色域照片显示/编辑/导出全链正确。
- G2 专用源补 ICC 元数据提取:TIFF(`TIFFTAG_ICCPROFILE`)、WIC
  (ColorContexts)、HEIF(nclx/ICC profile),使 G1 的归一对其生效。
- G3 8/16-bit 双位深保真:RGBA64 系帧转换保位深(A1 语义不动);
  32F 科研 TIFF 豁免(FloatNormalize 值域拉伸无色彩管理语义,注释锁定)。

**非目标**(防蔓延):

- 不做显示器 ICC 校正(完整 CMS:显示 profile/渲染意图/软打样是另一个
  量级,QPrinter 无通道的先例 D12 同理)——本片把「内容→sRGB」做对,
  显示端维持 Qt raster 的 sRGB 假定。
- 不做 Exif ColorSpace 标记推断(无 ICC chunk 仅 Exif 标 AdobeRGB 的
  JPEG:Qt 不识别,主流相机此类文件通常同时嵌 ICC;误判风险>收益,
  记已知限制)。
- 不做 RAW 源改造(LibRaw output_color 已 sRGB)。
- 不做 CMYK/Lab 特种空间(QColorSpace 不支持的 profile:`isValid()`
  为假,自然跳过归一,行为与现状一致——按嵌入 profile 无效处理)。
- 不动降采样/ensure-full/多页(T8)语义:归一是 decode() 内帧后处理,
  对上层管线透明。

## 2. 方案与取舍

### 2.1 转换点:decode() worker 帧后处理(推荐)

`DocumentSession::decode()` 在 readFrame/readFrameScaled 返回后:

```cpp
// T7:色彩归一——非 sRGB 的有效 profile 统一转 sRGB(缓存真值语义)。
// 32F 科研值域帧不会带 colorSpace(FloatNormalize 无色彩管理语义)。
const QColorSpace cs = img.colorSpace();
if (cs.isValid() && cs != QColorSpace(QColorSpace::SRgb))
    img.convertToColorSpace(QColorSpace::SRgb);
```

- worker 线程安全:QColorSpace 值类型,QImage detach 后转换,无共享态。
- 性能:仅非 sRGB 源触发;Qt 内部逐像素三次样条/矩阵变换,24MP 8-bit
  实测 ~几十 ms 量级(worker 内,不卡 UI;与解码本身同数量级下限)。
- 保位深:RGBA64 输入 → RGBA64 输出(Qt convertToColorSpace 保格式),
  A1 管线语义零触碰。
- `decodeCurrentFullSync`(GUI 线程同步全解)走同一 decode() ——自动
  获得归一,全尺寸帧与降采样帧色彩一致(8 入口契约不破)。
- 备选 A:显示端(ImageView)转换——编辑/导出仍拿原始色域帧,导出侧
  三处 setColorSpace(SRgb) 的「无效即假定 sRGB」写死会把 AdobeRGB 值
  当 sRGB 编码,缺口仍在;且每次重绘转换浪费。淘汰。
- 备选 B:各源内转换——N 处实现 N 处测试面,且 Qt 源(最大流量)在
  QImageReader 后本就带元数据,worker 单点消费天然收口。淘汰(源只
  负责「如实提取元数据」,转换单点在 worker)。

### 2.2 专用源元数据提取(G2)

- **TiffImageSource**:`TIFFGetField(tiff, TIFFTAG_ICCPROFILE, &len, &data)`
  → `QColorSpace::fromIccProfile(QByteArray)` → `img.setColorSpace(...)`。
  提取点在整数路径(8/16-bit)帧构造后;**32F 直读分支不设**(豁免,
  注释锁定)。无 ICC tag/解析失败 → 不设(维持现状语义)。
- **WicImageSource**:`IWICBitmapFrameDecode::GetColorContexts` 取首个
  `WICColorContextProfile` 的字节流 → 同 fromIccProfile。WIC 兜底流量
  低(JXR/DDS/损坏档),尽力提取,失败静默。
- **HeifImageSource**:`heif_image_handle_get_raw_color_profile`(ICC 型)
  → 同上;nclx 型 profile 映射常见枚举(BT.709→sRGB 不转,Display-P3
  →QColorSpace(DisplayP3)),未识别不设。
- Qt 源:零改动(QImageReader 已自动)。

### 2.3 「缓存真值 = sRGB」的语义定案

- FrameCache 条目、currentImage()、undo 基态、编辑链输入、导出/打印/
  壁纸/复制 8 入口:全部自动获得 sRGB 语义,**无一处需要改动**。
- 导出插件三处既有 `convertedToColorSpace/setColorSpace(SRgb)` 变为
  幂等安全网,保留不动(防绕过会话的直读路径)。
- convert 的四空间导出:源恒 sRGB → 目标空间转换语义更准(此前对
  无效 colorSpace 源盲设 sRGB,广色域源会错;归一后真值正确)。

## 3. 关键接口/类边界

- `core/src/DocumentSession.cpp`:decode() 帧后处理 4 行(唯一转换点)。
- `core/src/TiffImageSource.cpp`:整数路径 ICC tag 提取(~15 行)。
- `core/src/WicImageSource.cpp`:GetColorContexts 提取(~25 行,COM)。
- `core/src/HeifImageSource.cpp`:profile 提取(~20 行)。
- **零 ABI/接口变更**(QImage 元数据通道,IImageStream 签名不动)。

## 4. 分片计划

| 片 | 内容 | 独立验证 |
|---|---|---|
| T7.1 worker 归一点 + Qt 源通道 | §2.1 转换点;AdobeRGB PNG(Qt 生成即嵌 ICC)E2E | tDocumentSession 新用例(见 §5);全量构建+ctest |
| T7.2 专用源提取 | §2.2 三源 | 各源单测(手拼带 ICC 样张)+ E2E;全量构建+ctest |

## 5. 测试计划

- **T7.1(tDocumentSession 扩展)**:
  ①AdobeRGB 样张构造:`QImage(Format_RGB32)` 填充已知色 →
  `setColorSpace(QColorSpace::AdobeRgb)` → save PNG(Qt 自动嵌 ICC)→
  open → currentImage `colorSpace()==SRgb` 且锚点像素值 == 参照转换值
  (`convertedToColorSpace` 独立算参照,断言逐位一致——锁「转换发生且
  正确」而非只锁「标记变了」);②sRGB/无 profile 源:像素逐位不变
  (零成本路径);③RGBA64 AdobeRGB PNG16:转换后仍 RGBA64(位深保真)
  且 colorSpace==SRgb;④decodeCurrentFullSync 与异步路径同真值。
- **T7.2**:TIFF:libtiff 直写带 ICC tag 样张(fixture 先例扩展)→
  TiffImageSource 直开 stream → readFrame colorSpace 有效;32F 分支
  不带 colorSpace(豁免锁定);WIC/HEIF:各自样张可得则测,不可得
  (WIC 需带 ICC 的 JXR/DDS 样张,构造成本高)则以「提取代码 + 失败
  静默路径单测(空 ColorContexts 不崩)」为准并记录。
- 全量门:每片 `cmake --build`(Release)+ `ctest -C Release`,Debug 抽验。
- 人工档(不占片):广色域样张目测比对(审核报告验收项),记 docs/perf。

## 6. 风险与安全

| 风险 | 级 | 缓解 |
|---|---|---|
| 转换改变既有测试的像素断言(golden 面) | 中 | 既有测试样张均无 ICC(Qt 生成 PNG 默认不嵌)→零影响;新断言只对显式嵌 ICC 样张 |
| QColorSpace 对畸形 ICC 崩溃/误转 | 低 | fromIccProfile 失败→invalid→跳过归一(现状行为);模糊 ICC 输入属 Qt 解析面(上游),样张单测锁死不崩 |
| 16-bit 转换精度损失 | 低 | Qt 64-bit 通道转换;A1 验收(极端曲线无色带)已有回归基座 |
| WIC GetColorContexts COM 生命周期 | 低 | ComPtr RAII 先例(T6 ComCallGuard 域内);失败静默 |
| 大图转换耗时叠加解码 | 低 | 仅非 sRGB 源;worker 内异步;24MP 实测量级记录进实施终态 |
| HEIF nclx 未识别枚举误映射 | 低 | 白名单映射(sRGB/P3),未识别不设(保守) |

安全面:ICC 字节流仅经 QColorSpace::fromIccProfile 解析(Qt 内建,
无自研解析器);长度上限由 tag/context 读取 API 自然钳制,无放大面。
