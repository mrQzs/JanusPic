# T7:ICC→sRGB 色彩归一入解码 worker

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T7 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(「正确性缺口:
> ICC 色彩管理在查看链路完全缺失(仅导出插件有),广色域屏上 P3/AdobeRGB
> 照片会过饱和」;P2 第 3 条)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。
> **修订记录**:v2(2026-07-10)——设计门一审 5 条(1高2中2低)全采纳:
> ①(高)「查看正确」与「广色域导出保真」是两个承诺——decode 压 sRGB
> 对 sRGB 外色域是**不可逆裁剪**,此后 convert 导 AdobeRGB/ProPhoto 无法
> 恢复源色域 → **产品语义定案:JanusPic 工作真值 = sRGB**(看图器定位,
> 与 IrfanView/XnView 同流派;双真值/源 master 架构是修图软件域,内存与
> 复杂度不值),convert 四空间导出语义即「sRGB 内容的输出标定」(合法
> 超集嵌入,无新增裁剪),§1/§2.3 明示单向性,验收与用户文档措辞对齐
> (「广色域导出不恢复已归一色域」);②(中)灰度 ICC(Grayscale16 deep
> 路径)与 RGB sRGB 目标格式不兼容,convertToColorSpace 可能 no-op 破坏
> 「恒 sRGB」不变量 → 归一函数显式**跳过灰度格式**(记非目标)+转换后
> 断言 colorSpace==SRgb,不成立则日志并保持原帧(禁静默假承诺)(§2.1);
> ③(中)「8 入口全自动 sRGB」表述过满——编辑后真值在 ImageView/undo
> 栈,doc->currentImage() 是未编辑原帧 → 改述「**解码缓存真值**恒 sRGB,
> 编辑链在该基座上派生并继承语义」,测试按各入口真实消费对象取值(§2.3/
> §5);④(低)「Qt save PNG 必嵌 ICC」假设脆 → 主锚改**内存注入 stub**
> (stub 流 readFrame 返回 setColorSpace(AdobeRgb) 帧,零编解码器依赖),
> PNG/TIFF 真文件 E2E 为可用性验证,TIFF ICCPROFILE fixture 为稳定文件锚
> (§5);⑤(低)HDR HEIF(BT.2020/PQ/HLG nclx)非目标明示——tone-map
> 是独立任务,白名单仅 sRGB/P3,未识别不设不转(§1 非目标)。
> **v3(2026-07-10)**——二审 2 条(1中1低,均文档措辞级)采纳:
> ①(中)「colorSpace 恒有效且==sRGB」不变量与例外分叉(无 profile/
> 灰度/32F/未识别帧保留 invalid 元数据)→ 不变量收窄为:「**目标 RGB
> 帧归一后 colorSpace==sRGB;无 profile 帧按 sRGB 语义消费,元数据可为
> 空**(不硬打标,行为最小)」,例外清单=非目标各条;②(低)「保持
> 原帧」与原地 convert 伪码不符 → 伪码补 `original` 快照失败恢复
> (§2.1)。二审确认产品定案自洽、其余 5 条一审修订闭合。**三审过门。**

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
  查看链归一后这些点对已归一帧变为幂等;无 profile 帧仍按 sRGB 语义
  消费(元数据可为空,G1 不变量),行为不变。
- **16-bit 管线(A1,已定型勿动语义)**:工作格式 RGBA64/RGBX64 在两端、
  归一化浮点数学在中间;`QImage::convertedToColorSpace` 对 64-bit 格式
  保位深(Qt 支持),色彩归一不与位深语义冲突。
- 缓存真值(FrameCache)= 解码 worker 产出帧;编辑/导出/打印全部消费
  `currentImage()`。**在 worker 内归一到 sRGB = 全链单一色彩语义**,
  是「缓存真值格式」的自然延伸(straight BGRA 定案同理,T6 §2.3)。

**目标**:

- G1 解码 worker 内色彩归一:**RGB 系**帧带有效非 sRGB `colorSpace()` 时
  转 sRGB。不变量(二审中1收窄):**目标 RGB 帧归一后 colorSpace==sRGB;
  无 profile 帧按 sRGB 语义消费(元数据可为空,不硬打标)**;例外=
  非目标清单(灰度/32F/CMYK-Lab/HDR nclx)。产品语义定案(一审高1):
  JanusPic 工作真值是 sRGB,广色域→sRGB 为单向归一,后续编辑/导出在
  sRGB 基座上派生;convert 四空间导出 = sRGB 内容的输出标定,不承诺
  恢复源色域。广色域照片**显示**正确是本片的正确性目标。
- G2 专用源补 ICC 元数据提取:TIFF(`TIFFTAG_ICCPROFILE`)、WIC
  (ColorContexts)、HEIF(ICC/nclx 白名单),使 G1 的归一对其生效。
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
- **不做灰度 ICC 归一**(一审中2):Grayscale8/16 帧与 RGB sRGB 目标
  格式不兼容(convertToColorSpace 可 no-op),归一函数显式跳过灰度
  格式——灰度 profile 主要是 gamma 差异,显示失真远小于广色域彩色,
  保持现状;若将来需要,升格 RGBA64 再转是通路(独立评估)。
- **不做 HDR HEIF(BT.2020/PQ/HLG nclx)**(一审低2):无 tone-map
  的强转会错得更离谱;nclx 白名单仅 sRGB/Display-P3,未识别不设不转
  (维持现状显示),HDR tone-map 是独立任务。
- **不承诺广色域导出保真**(一审高1定案):sRGB 归一单向,convert 导
  AdobeRGB/ProPhoto 是输出标定而非色域恢复;需要广色域工作流的用户
  属专业修图域(产品定位外)。
- 不动降采样/ensure-full/多页(T8)语义:归一是 decode() 内帧后处理,
  对上层管线透明。

## 2. 方案与取舍

### 2.1 转换点:decode() worker 帧后处理(推荐)

`DocumentSession::decode()` 在 readFrame/readFrameScaled 返回后:

```cpp
// T7:色彩归一——RGB 系帧的有效非 sRGB profile 统一转 sRGB。不变量
// (二审中1收窄):目标 RGB 帧归一后 colorSpace==sRGB;无 profile 帧按
// sRGB 语义消费(元数据可为空,不硬打标)。灰度跳过(非目标);32F
// 不带 colorSpace。转换未达成(Qt 对该组合 no-op/部分变更)则恢复原帧
// 并日志——禁止「标记 sRGB 像素半变换」的假承诺(一审中2/二审低1)。
const QColorSpace cs = img.colorSpace();
if (cs.isValid() && cs != QColorSpace(QColorSpace::SRgb) &&
    !img.isGrayscale() /* 按格式白名单实作 */) {
    const QImage original = img;
    img.convertToColorSpace(QColorSpace::SRgb);
    if (img.colorSpace() != QColorSpace(QColorSpace::SRgb)) {
        img = original;   // 隐式共享,快照零拷贝
        if (m_logger)
            m_logger->warn(kLogCat, QStringLiteral("ICC normalize no-op: %1").arg(path));
    }
}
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

### 2.3 「解码缓存真值 = sRGB」的语义定案

- **准确表述**(设计门中2:编辑后真值在 ImageView 画布/undo 栈,
  `doc->currentImage()` 是未编辑原帧):FrameCache 条目与
  `currentImage()`(解码基座)恒 sRGB;编辑链(applyImage→画布→undo)
  在该基座上派生,像素运算不改色彩空间语义 → 各消费入口
  (ensureFullCurrentImage/currentSourceImage/orientedImage)**继承**
  sRGB 语义,零改动;测试按各入口真实消费对象取值(§5)。
- 导出插件三处既有 `convertedToColorSpace/setColorSpace(SRgb)` 变为
  幂等安全网,保留不动(防绕过会话的直读路径)。
- convert 的四空间导出:源恒 sRGB → 目标空间**输出标定**(sRGB 内容
  嵌入更大色域容器,合法无损;不恢复归一时已裁剪的源色域——单向性
  见 §1 非目标)。此前对无效 colorSpace 源盲设 sRGB 在广色域源上是错
  的,归一后反而更准。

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

- **T7.1(tDocumentSession 扩展)**:**主锚 = 内存注入 stub**(设计门
  低1:零编解码器依赖)——stub 流 readFrame 返回
  `setColorSpace(AdobeRgb)` 的已知色帧:①open → currentImage
  `colorSpace()==SRgb` 且锚点像素 == `convertedToColorSpace` 独立参照
  (锁「转换发生且正确」);②sRGB/无 profile stub:像素逐位不变;
  ③RGBA64 AdobeRGB stub:转换后仍 RGBA64 且 sRGB(位深保真);
  ④Grayscale16 带 profile stub:跳过归一、像素不变(非目标锁定);
  ⑤decodeCurrentFullSync 与异步路径同真值(按 `currentImage()` 断言
  ——本片消费对象即解码基座,编辑派生链非本片改动面)。
  E2E 可用性:AdobeRGB PNG(setColorSpace+save,若 Qt 不嵌 ICC 则该
  用例改用 T7.2 的 TIFF fixture 并记录)。
- **T7.2**:TIFF:libtiff 直写带 `TIFFTAG_ICCPROFILE`(AdobeRGB profile
  字节自 `QColorSpace(AdobeRgb).iccProfile()` 生成)样张 → 直开 stream
  → readFrame colorSpace 有效——**稳定文件锚**;32F 分支不带 colorSpace
  (豁免锁定);WIC/HEIF:样张可得则测,不可得(带 ICC 的 JXR/DDS
  构造成本高)则以「提取代码 + 空 ColorContexts 不崩单测」为准并记录。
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
