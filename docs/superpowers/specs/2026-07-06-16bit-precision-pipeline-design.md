# 真 16-bit 精度管线(遗留任务 A1)实现设计

> 状态:Codex 审核已过一轮并修订(3 阻断项全部采纳:D3 换 65536 直索引 LUT、D6 组合清单重列、缓存预算纳入 16d),待用户确认分片后开工,2026-07-06
> 上游:PRD §7.2 切片 18 / 遗留任务清单 §A1(P3 / XL)
> 前序:9 个编辑引擎已 8-bit 实装;convert 已有 `Format_RGBX64` 编码端先例(仅 8 升 16 填充);三路现状调研(编辑链路格式流转 / 引擎像素访问盘点 / 测试基建)已完成
> 范围一句话:让 16-bit 源(TIFF/RAW/PNG16)从解码到导出全程不降 8-bit,深度调整无色带;8-bit 源零改动零开销。

## 1. 目标

- 16-bit 源精度贯通五段链路:**解码 → 会话/显示 → 编辑入口 → 引擎处理 → 导出**。现状五段全部或在源头截断(TiffImageSource 固定 8-bit、LibRaw `output_bps=8`),或在入口截断(全部引擎首行 `convertToFormat(Format_ARGB32)`)。
- 消除深度调整色带:极端曲线、多次叠加在 16-bit 源上输出无量化台阶(PRD 切片 18 验收)。
- 8-bit 源**完全走现有路径**:回归全绿、性能不回退。
- 满足遗留清单设计护栏(2026-07-06):接口不写死 `quint16`,引擎核心「归一化浮点数学在中间、位深适配在两端」,为将来浮点数图(32f TIFF/EXR/HDR)留缝。

## 2. 范围

### In
- 内核精度工具集 `janus::core` `precision.h/cpp`(判定源位深、选工作格式、行级浮点读写适配)。
- TiffImageSource 16-bit 解码路径(常见组合),RawImageSource `output_bps=16`,QtImageSource PNG16 行为固化。
- ImageView 高位深源保持 + 显示前显式降 8;DocumentSession/IImageEditUiService 透传验证(接口零变更)。
- 逐引擎 16-bit 分支:color-adjust、convert(develop + 真 16-bit 编码)、filters(Lut3D)、mosaic;QPainter 系(watermark/frame/annotation)RGBA64 画布验证;geometry/resize 16U 验证。
- QuickSaver/SafeSaver 16-bit 落盘验证(PNG16/TIFF16)。
- 端到端验收用例与直方图量化检测。

### Out
- 浮点数图(32f TIFF/EXR/HDR)支持——护栏已留,独立任务(与 A1 共享本次逐引擎手术成果)。
- GPU/Qt RHI 显示层(A6 决策维持搁置)。
- ICC 色彩管理体系(D12,另期评估)。
- 编辑对话框外壳统一(D1,另期评估;本工程不动对话框形态)。
- Luma 系数统一(color-adjust Rec.601 vs convert 0.2126/0.7152/0.0722):**维持各自现状**,本工程只改精度不改语义。
- auto-enhance 的 OpenCV 策略(Retinex/CLAHE):维持 8-bit 运行(一键近似类功能,先降 8 处理,标注遗留)。
- 辅助显示链路 16-bit 化:主窗口直方图、缩略图(`ThumbnailLoader`)、打印/打印预览(`PrintPreviewDialog` 现转 ARGB32)、比较/双页窗口——统一「辅助 8-bit」(D9),不属于精度链路。
- JPEG/WebP/BMP 目标的 16-bit 保留:格式本身不支持或 Qt handler 必降 8,导出口径仅承诺 PNG/TIFF(D11)。
- i18n、马赛克智能识别等无关项。

## 3. 设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 高位深载体 | **不新建 `PrecisionImageBuffer` 类**;直接用 `QImage(Format_RGBA64)` 作编辑链高位深工作格式,配 `janus::core` 精度工具函数集。**红线:16-bit 路径全面禁用 `QRgb`/`qRed`/`scanLine<QRgb>` 像素访问**,工具函数(命名格式无关:`readNormalizedRow`/`writeNormalizedRow`,不叫 `rgba64RowToFloat`)是唯一像素读写通道(Codex 审核高风险 1:仓库现存大量 QRgb 前提代码,混用会把 RGBA64 隐式降 8 或错误解释) | QImage 格式自描述、Qt 原生支持(Qt raster engine 有完整 64-bit fetch/store 路径)、convert 已有先例;新缓冲类是清单在未调研时的设想,实际是重复造轮。护栏落地:工具函数签名只收发 `QImage`/`float` span,不出现 `quint16`;将来浮点图 = `Format_RGBA32FPx4` 进同一枚举,不返工 |
| D2 高位深触发 | **源位深自动**:仅当源解码出 >8bpc(`isDeepColor()`)才走 RGBA64 链;另设逃生舱配置 `edit/precisionPipeline`(默认开,关=全链降 8) | 8-bit 源(绝大多数 JPG/PNG)零开销零风险;逃生舱应对低内存机器与线上问题(RGBA64 内存 2 倍:4K 帧 66MB) |
| D3 引擎数学模式 | **单一浮点核 + 两端采样器**:引擎内 0..1 归一化浮点函数只有一份;8-bit 端沿用现有 256 级 LUT 烘焙(代码不动),16-bit 端新增 **65536 级直索引 LUT(`quint16`,无插值)**(color-adjust,曲线 PCHIP 采样同步升 65536 级)或**逐像素浮点直算**(convert develop 本就是逐像素浮点,仅换出入口) | 数学一份杜绝双路径语义漂移;直索引无插值误差,量化台阶=16-bit LSB 即无色带;**8-bit 源升 16 后(v×257)查 65536 表的求值点 x=v/255 与 256 表完全重合**,两路径仅输出舍入差 ≤±1,验收 4 才现实可达(Codex 审核阻断项 1:原 4096 级+线性插值方案在极端曲线下插值误差与 256 表舍入差均可能超 ±1,已废弃);128KB×3 通道、65536 次求值仅在「应用」时构建一次,预览不受影响 |
| D4 预览策略 | 编辑对话框 200ms 防抖**缩略预览维持 8-bit 不动**;仅「应用/确定」跑高位深全尺寸 | 预览性能零回退;缩略图上色带本不可见;业界通行(darktable 同型) |
| D5 显示降 8 | `ImageView::m_source` 保留高位深;`setDisplayImage` 前显式 `convertToFormat(ARGB32)` 生成显示帧(鸟瞰缩略同源自显示帧)。落点:`ui/src/ImageView.cpp` `setImage()`(93-103)与 `setDisplayImage()`(78-87)。**同片修缓存预算模型**:`ui/src/MainWindow.cpp:1688` 按 4B/px 估算 max frame MP,RGBA64 实为 8B/px——32MP 深色帧约 256MB 将超 `FrameCache` 默认 `maxEntryBytes=128MB` 导致深色图不缓存(Codex 审核阻断项 3);预算按帧真实 `sizeInBytes()` 或位深感知系数估算 | QPixmap::fromImage 对 RGBA64 每次隐式转换开销大且不可控;显式降 8 一次,后续缩放/漫游全在 8-bit 上,交互性能与现状一致;缓存预算不修则 16-bit 源预读/切图行为劣化,性能验收不成立 |
| D6 TIFF 16-bit 解码 | libTIFF 低级 API 支持组合按**六个维度**判定:Photometric(RGB/MinIsBlack)× BitsPerSample=16 × SampleFormat(UINT/缺省)× SamplesPerPixel(1/3/4,含 ExtraSamples alpha)× PlanarConfig=contig × 存储(**strip 与 tile 两分支都做**,`TIFFReadEncodedStrip/Tile`);命中出 `Format_RGBA64`/`Grayscale16`,其余(planar-separate/palette/YCbCr/浮点)回退现有 8-bit RGBA 接口。**Predictor/压缩/大小端不进判定清单——由 libTIFF 解码层天然抽象**(Codex 审核阻断项 2:RGBA16 与 tiled 是常见形态,漏掉会让核心场景静默回退 8-bit;自研清单混入 libTIFF 已抽象的维度则扩大实现面) | 覆盖真实世界 16-bit TIFF 主流形态;回退保证不比现状差;浮点 TIFF 明确排除(Out) |
| D7 RAW 16-bit | fullDecode 分支 `output_bps=16`(LibRaw 原生支持)→ RGBA64;嵌入预览分支维持 8-bit | 16-bit 正是 RAW 冲洗价值所在;预览分支本就是速度优先 |
| D8 QPainter 系引擎 | watermark/frame/annotation 直接在 RGBA64 画布上 QPainter 绘制(Qt raster engine 原生支持 64-bit 目标);合成用 `Format_RGBA64_Premultiplied` 中转避免慢路径 | 零自定义像素代码的引擎不重写;专设验证片兜底,若发现 Qt 缺口再局部处理 |
| D9 直方图与辅助显示 | **直方图(主窗口 `ImageHistogram` 与 color-adjust 面板)、缩略图、打印/打印预览、比较/双页窗口统一归类「辅助 8-bit」**:维持现状 ARGB32 采样,不入精度链路(高位深帧降 8 后喂给它们,bin=value>>8 或走现有转换) | 这些是视觉参考/输出旁路,16-bit 无感知收益;显式写明边界,避免用户把打印/缩略的 8-bit 行为当 bug(Codex 建议改进 2) |
| D10 ABI | `IImageEditUiService`/`IDocumentSession` **接口零变更**(QImage 格式自描述,currentImage/applyImage 原样传高位深帧);若后续需新钩子,按「尾部追加」规约 | 调研确认:接口传 QImage,不关心格式;插件 DLL 二进制兼容无风险 |
| D11 导出 | QuickSaver/SafeSaver 已透传格式(接什么写什么),补 16-bit 用例验证;convert `prepareForEncode` 在高位深输入时**跳过降 8 中转**(现 `convertToFormat(RGB32)` 会先杀 16-bit 再升回,是假 16-bit 根源)。**16-bit 保留仅承诺 PNG/TIFF**(Qt handler 对 RGBA64 分别写 bpc=16 / BITSPERSAMPLE=16);JPEG/WebP/BMP 目标必然降 8,UI 与文档按目标格式声明口径(Codex 高风险 4) | 真 16-bit 落盘 = 修 prepareForEncode 一处 + 验证两个 Saver;格式口径写清避免「另存 JPG 丢精度」被当 bug |

## 4. 分片计划(每片 TDD:先失败测试后实现,Codex 交叉审核后提交,逐片人工验收)

| 片 | 内容 | 涉及 | 估级 |
|---|---|---|---|
| **16a** | 内核精度工具:`isDeepColor()`/`workingFormatFor()`/行级 float span 读写适配器(RGBA64↔float、ARGB32↔float);纯函数 TDD | core | M |
| **16b** | TiffImageSource 16-bit 解码(D6 六维组合:含 RGBA16/ExtraSamples 与 **strip+tile 双分支** + 回退);程序生成 16-bit TIFF fixture(QImageWriter 写 RGBX64 TIFF 再读回) | core | M-L |
| **16c** | RawImageSource `output_bps=16`(D7)+ QtImageSource PNG16 行为固化测试 + **源优先级断言**(16-bit TIFF/PNG 不落到 OpenCV 兜底被静默降 8,Codex 高风险 5);RAW 无样张部分留人工验收 | core | S-M |
| **16d** | 显示/会话贯通:ImageView 高位深保持 + 显式降 8 显示(D5,落点 `setImage`/`setDisplayImage`);**缓存预算模型位深感知**(`MainWindow.cpp:1688` 4B/px 估算修正,阻断项 3);DocumentSession/编辑服务透传用例;逃生舱配置键(D2) | ui/core | M |
| **16e** | color-adjust 16-bit:65536 级直索引 LUT(D3),HSL 八域/饱和逐像素浮点 16 分支,曲线 PCHIP 采样升 65536,面板直方图从工作帧降 8 采样(D9)——最硬骨头 | color-adjust | L |
| **16f** | convert:develop 出入口 16-bit(数学核不动)+ prepareForEncode 真 16-bit(D11)+ RAW16 接入 | convert | M-L |
| **16g** | filters Lut3D 三线性插值 16-bit 出入口 + mosaic 扩位(块均值/模糊/毛玻璃/mask) | filters/mosaic | M |
| **16h** | QPainter 系验证与适配:watermark/frame/annotation 在 RGBA64(_Premultiplied)画布**精度测试 + 性能基准**(文字抗锯齿/路径/缩放 stamp——Qt 对 RGBA64 仅「次级优化」,精度成立但速度需实测,Codex 高风险 2) | 3 插件 | M |
| **16i** | geometry/resize 16U 验证 + QuickSaver/SafeSaver 16-bit 落盘(PNG16/TIFF16)+ **端到端验收**:16-bit TIFF→S 型曲线→16-bit PNG,直方图梳齿检测断言 | 收尾 | M |

依赖(Codex 建议改进 1:引擎片不得在真实 16-bit 输入与显示路径就绪前收验):**16a → 16b(真实 fixture)→ 16d → 引擎片(16e/16f/16g/16h,相互独立)→ 16i 收尾**;16c 可与 16b 并行。16e 的纯引擎单测可提前铺,但片级验收须在 16d 之后(避免只有合成单测、错过 session/view/cache 级问题)。

## 5. 验收标准

1. 16-bit TIFF 开图 → 调色曲线极端 S 型 → 导出 16-bit PNG:输出直方图无梳齿(自动化断言:相邻非零 bin 间隔 ≤ 阈值),肉眼渐变无色带(人工验收)。
2. RAW 全尺寸解码 → 冲洗 → TIFF 16-bit 导出:落盘像素为真 16-bit(存在非 257 倍数的通道值,证明非 8 升 16 填充)。
3. 8-bit 源(JPG/PNG8)全链路走原路径:既有测试全绿;编辑引擎既有用例不改一行仍过。
4. 同参数下 8-bit 路径与 16-bit 路径(结果降 8 后)**语义等价**:滑杆类参数(无曲线)逐像素 ±1(D3 求值点重合性质);**代表性/中等曲线(含较陡的常用 S 型)±2 且均值无偏**(16e 实测修正:8-bit 曲线为「表组合」——输入先量化到 256 级,16-bit 为函数组合,中间量化差 0.5/255×曲线斜率;16-bit 更准,该差异恰为本工程消除的量化误差。**不为强一致人为给 16-bit 加中间量化——违背 D3 精度目标,Codex 16e 审核确认此取向**);任意陡/极端曲线不做逐像素一致断言,只验 16-bit 输出无色带与无偏趋势。**空间域滑杆(clarity/texture/sharpen/降噪)同样不入 ±1 承诺**——盒式模糊在各自位深域截断,blur 中间值可有 1 LSB 分歧且经混合放大无数学上界(16f Codex 高风险项);其一致性由方向性断言与人工验收保障。
5. 16-bit 源打开/缩放/漫游交互流畅度与 8-bit 无明显差异(D5 显示降 8 保障;人工验收)。
6. 逃生舱 `edit/precisionPipeline=false` 时全链行为与现状一致。
