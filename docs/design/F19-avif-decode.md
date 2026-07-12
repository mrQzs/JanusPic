# F19 · AVIF 解码(规划 P35)

> 2026-07-12 设计稿 v3。双门流程阶段 A;v1 经 Codex 首轮审(2 高 7 中)
> 修订出 v2:① 纳入 nclx 解码契约修正(高,波及既有 HEIC P3 路径);
> ② AV1 能力硬门(高,防「测试全绿但 AVIF 未启用」);③ 认领逻辑纯函数
> 化保证双分支恒有覆盖;④ 片1 产出可验收的二进制审计记录。
> v2 经二轮审(2 高 6 中,集中于 §3.2 分流未闭环)修订出 v3:⑤ passthrough
> 改**白名单法**(只对能精确贴标的 nclx tuple 开启,其余一律 libheif 默认
> sRGB 转换,判据互斥闭环);⑥ options v10 版本闸(旧 heif.dll 防越界写);
> ⑦ 贴标以**解码后 image** profile 为准(覆盖 VUI-only 与 ICC+nclx 共存);
> ⑧ nclx 测试矩阵化、硬门命令改 `cmake -E env`、avis 断言钉死。
> v3 经三轮审(1 高 2 中)修订出 v4:⑨ ICC 判据重构——ICC 存在即开
> passthrough(转换不发生,贴 ICC 恒自洽),不再依赖「无 nclx ⇒ 未转换」
> 的不可靠推断;⑩ 白名单判据明确仅 primaries+transfer 两维(matrix/range
> 任意有效值均命中),矩阵补第二 matrix 正例;⑪ 版本闸抽纯函数三态单测。

## 1. 背景与目标

浏览器右键存图的 AVIF 占比持续上升(痛点表 #9「浏览器存的 AVIF/JXL 打不开」,
⭐⭐)。现状:

- `HeifImageSource`(片H1)已完整落地——RAII 句柄、像素门禁(open+decode
  双门,128MP)、512MB 文件上限、中文路径内存读、ICC/nclx 色彩 profile 提取
  (T7.2)、>8bit 直通 RGBA64(A1 管线)。但本地 libheif 构建
  `WITH_DAV1D=OFF`,**AV1 解不了**;
- 代码已为 AV1 留缝:`primaryDecodable` 把 `av01` 映射到
  `heif_compression_AV1` 再查 `heif_have_decoder_for_format`——编入解码器
  即自动判可解;
- avif 扩展名/brand 当前无人认领(`hasHeifMagic` 白名单不含 avif/avis,
  `supportedExtensions` 不报 avif);WIC 兜底的 `hasIsoBmffImageBrand` 已认
  avif/avis,但系统未装「AV1 Video Extension」时读头失败 → 错误态;
- UI 面早已就位:StateView 空态 chips 展示 AVIF、SettingsDialog 文件关联
  清单含 avif——目前是「宣传先行」,本功能把它变真;
- **首轮审发现的既有缺陷**(高,随本功能一并修):`decodePrimary` 以空
  options 调 `heif_decode_image`,libheif 1.23 语义为「输出转换到 sRGB」
  (`heif_decoding.h` v10 options 注释明文);而 `applyHeifColorProfile`
  读**原始 handle** 的 nclx 给已转 sRGB 的像素贴 Display-P3 标签——
  P3 nclx 的 HEIC/AVIF 像素被二次解释,颜色确定性错误。AVIF 普及会放大
  此暴露面(浏览器导出 P3 AVIF 常见),F19 必须先修此契约。

**目标**:JanusPic 自带 AV1 解码,`.avif` 静态图开箱即看、P3 色彩正确;
全部复用 HeifImageSource 既有护栏;nclx 解码契约修正使 HEIC 同步受益。

**非目标**:

- AVIF **编码**(Batch/Resize 输出走 Qt QImageWriter 插件、缺席禁用卡的
  现状不变,与本次解码通道无关);
- **动画 AVIF(avis)播放**(F18 动图管线扩展另议;libheif 1.23 的
  sequence/track API 属实验面。本次 avis 仅静态语义:有 primary item 则
  显示之,纯 sequence 无 primary → open 返回 null 让位回退,可接受灰区);
- HDR **tone-map**(PQ/HLG 不做色调映射;HDR 等非白名单 nclx 组合维持
  libheif 默认 sRGB 转换的「代转、能看」现状行为,见 §3.2);
- JPEG XL(F20 另行立项)。

## 2. 方案与取舍

### 2.1 解码后端:dav1d(推荐)⭑ vs aom(淘汰)

- **dav1d**(VideoLAN):解码专用、手写 SIMD、业界最快 AV1 软解;
  BSD-2-Clause;无编码器——与「产品只承诺解码」精确对齐;被
  Firefox/Chrome/VLC 生产采用,fuzz 覆盖充分。定版 **1.5.3**(2026-07 时
  videolan 下载站最新 release)。
- aom(参考实现):解码显著慢、库体积大、自带用不上的编码器。淘汰。

### 2.2 链接方式:dav1d 静态编入 heif.dll(推荐)⭑ vs 独立 dav1d.dll(退路)

- **静态编入**:meson `default_library=static` 构建 dav1d,libheif 重配
  `WITH_DAV1D=ON` 链入。收益:`JanusThirdParty.cmake` 零功能改动,部署面
  不变(仍是 heif.dll/libde265.dll/zlib.dll 三件);BSD-2 静态链接无合规
  问题(LGPL 约束的是 libheif 本身,保持动态链接不变)。
  **可行性已实测闭合**(2026-07-12 本机完成构建,非纸面推演):
  - dav1d 1.5.3 meson 静态构建通过(VsDevCmd 环境;meson `--vsenv` 在
    本机 conda-Python 组合下 LIB 不全,须走 VsDevCmd.bat 全量激活);
  - libheif 的 `FindDAV1D.cmake` 支持直传 `-DDAV1D_INCLUDE_DIR` /
    `-DDAV1D_LIBRARY`(全路径指到 `libdav1d.a`),**完全绕开
    pkg-config/PKG_CONFIG_PATH**,pkgconf 版本坑不再在关键路径上;
  - libde265/zlib 直接复用 `3rdparty/` 现有产物(`-DLIBDE265_*`、
    `-DZLIB_ROOT`),无须重建;
  - 配置摘要出现 `Dav1d AV1 decoder : + built-in`、`AVIF YES(解码)`;
    产物 heif.dll 1.6MB→3.4MB,`dumpbin /dependents` 仍只有
    libde265.dll/zlib.dll+CRT,无新增运行时依赖;
  - CRT 口径:meson release 默认 `/MD`,与工程一致;复现命令显式加
    `-Db_vscrt=md` 固化(防未来 meson 默认变化)。
- 独立 dav1d.dll:需在 CMake 增依赖检查与部署面。仅当静态路损坏时退路。

### 2.3 认领口径:运行时能力查询(推荐)⭑ vs 无条件认领(淘汰)

- **运行时查询**:`heif_have_decoder_for_format(heif_compression_AV1)` 为
  真才认领 avif 扩展名/brand、才在 `supportedExtensions` 上报 avif。收益:
  换机/重建后若 3rdparty 仍是旧 libheif,不产生「对话框可选但打不开」的
  假可用(WicImageSource 注释同款原则,T6 §2.6);旧构建下 avif 直接留给
  WIC 兜底链。
- 无条件认领:旧构建下 supportedExtensions 是静态清单 → 假可用。淘汰。
- **口径边界(首轮审中级项收敛)**:`heif_have_decoder_for_format` 是
  quick check(头文件明言 decoder 未必支持该格式全部变体)——它是
  **认领口径**,不是「所有静态 AVIF 可解」的充分条件。open 后的
  readFrame 失败(罕见变体)兜底为现有错误态,与 HEIC 灰区同款;grid 派生
  项照旧放行(新构建下 av01 tile 随之可解,H1 注释的「AVIF-grid 灰区」
  自然消除)。已知边界记入样张 README。

## 3. 关键接口/类边界

**无新类,无 UI 改动**。全部改动在可测核心(janus-core):

### 3.1 认领逻辑纯函数化(测试缝,首轮审中级项)

能力分支若只依赖真实运行时能力,单个测试二进制只能跑到一个分支。故把
认领逻辑抽成**显式接受能力参数的头内纯函数**(形态先例
`heifWithinPixelLimit`),两分支恒有单元覆盖:

```cpp
// HeifImageSource.h(core 源内头)
bool heifHasAv1Decoder() noexcept;                 // .cpp 内封装能力查询
bool heifAcceptsMagic(const QByteArray& magic, bool hasAv1);   // brand 判定
QStringList heifSupportedExtensions(bool hasAv1);  // heic/heif/hif [+avif]
bool heifAcceptsExtension(const QString& ext, bool hasAv1);
```

生产薄壳:`canHandle`/`supportedExtensions` 传 `heifHasAv1Decoder()` 真值;
brand 规则:HEVC 系与 mif1/msf1 照旧无条件认,`avif`/`avis` 仅 hasAv1 认。

### 3.2 nclx 解码契约修正(高,与 AVIF 同片交付;v3 白名单法闭环)

`decodePrimary` 改为 `heif_decoding_options_alloc()` 取 options 后解码,
规则四条(互斥、有序):

1. **版本闸(二轮审高级项:防旧 DLL 越界写;三轮审中级项:三态可单测)**:
   `output_image_nclx_profile_passthrough` 是 options **v10** 字段
   (libheif ≥1.21 分配);新 EXE 配旧 heif.dll 时 alloc 返回更小结构,
   直接写即堆越界。闸判定抽头内纯函数
   `bool heifOptionsAllowPassthrough(const heif_decoding_options*)`
   (nullptr → false;version < 10 → false;≥ 10 → true),三态直接单测,
   生产调用点传真实 options。闸不过 → 走现状路径(libheif 默认转 sRGB)
   且**跳过 nclx 贴标**(像素已被转 sRGB,贴源标签即首轮审的错配);
   ICC 贴标维持现状(旧 DLL 属罕见回退面,不为其扩大改动,README 记
   已知限制)。旧 DLL 全链 smoke 无法在单二进制内自动化,记人工项。
2. **passthrough 开启条件(v3 白名单法 + v4 ICC 重构)**,闸内满足其一:
   - **ICC 存在**(handle profile type ∈ {prof, rICC};该 getter 在
     ICC+nclx 共存时优先返回 ICC):开 passthrough → nclx 驱动的
     primaries/transfer 转换不发生,像素保持 ICC 所描述的源语义 → 贴
     ICC **恒自洽**(三轮审高级项:此前「handle 无 nclx ⇒ 未转换」在
     ICC+VUI-only 组合下不成立,现判据不再依赖该推断;YCbCr→RGB 矩阵
     仍由容器/码流信令驱动,ICC 语义作用于解码后 RGB,不受影响);
   - **nclx tuple 精确匹配白名单**:初版仅
     `(primaries=P3-D65(12), transfer=sRGB(13))`——**判据仅此两维,
     matrix/range 任意有效值均可命中**(三轮审中级项;matrix/range 是
     YCbCr 解释维度,由 libheif 依信令处理,与 RGB QColorSpace 贴标
     正交)→ 解码输出保持 P3 语义。
   其余一切组合(无 ICC 且 nclx 缺失/unspecified/sRGB/709/PQ/HLG/
   BT.2020/线性/601 系)一律走 libheif 默认「转 sRGB」。**passthrough
   范围 == 可正确贴标范围**,错配在构造上不可能;判据精确匹配,天然
   互斥。白名单未来扩项(如 AdobeRGB)须同步扩贴标映射与用例矩阵。
3. **贴标(v4 与规则 2 一一对应)**:
   - ICC 分支(规则 2 已保证 passthrough):从 handle 读 raw ICC 透传
     `fromIccProfile` 贴标(现状逻辑,长度钳 16MB 不变);
   - nclx 分支:从**解码后 `heif_image`** 读 nclx(handle getter 只返回
     `colr` box,不含码流 VUI;解码后 image 反映 libheif 实际输出语义)
     → 白名单映射 QColorSpace(P3+sRGB → DisplayP3;其余不贴=默认
     sRGB 消费语义)。VUI-only 的 P3(无 colr box):规则 2 不命中 →
     默认转 sRGB → 解码后 image nclx 为 sRGB → 不贴 → 颜色正确、广色域
     保真记灰区(样张难得,README 声明)。
4. **位深**:扩位映射改由**解码后** plane 实际位深
   (`heif_image_get_bits_per_pixel_range`)驱动,替代解码前 handle luma
   bpp(首轮审中级项:两者理论可不一致,解码后口径是真值);请求 chroma
   (RRGGBBAA_LE vs RGBA)仍按 handle bpp 预判,不受影响。

此修正影响既有 HEIC nclx 路径,属 bug 修复(现状:P3 HEIC 像素已被转
sRGB 却贴 P3 标签)。全量回归 + nclx 用例矩阵(§5.3)锁契约。实现时以
`heif_color.h`/`heif_decoding.h` 本地头为准核对各 getter 的 image/handle
级可用性,发现偏差回改设计。

### 3.3 QtImageSource 防御排除

排除清单(现有 svg/svgz 处)追加 `heic/heif/hif/avif`——HeifImageSource
拒收(超限/坏档)后若本地 Qt 将来装了 avif/heic imageformat 插件,registry
会回退到无护栏通道(记忆 imagesource-registry-fallback-bypasses-guards
正是此教训;当前 Qt 无此插件,属零成本防御)。

### 3.4 CMake 与下游

- `cmake/JanusThirdParty.cmake`:仅注释勘误(「AVIF 后端未编入」过时);
- 下游零改动:打开对话框过滤器/目录扫描来自 registry 聚合
  `supportedExtensions`;StateView chips 与 SettingsDialog 关联清单已含
  AVIF;像素门禁/文件上限走 `decodePrimary` 现有路径。

## 4. 分片计划

- **片1 · 3rdparty 基建 + 二进制审计记录**(构建已完成,待入位):
  产出物为**可验收的审计记录**(首轮审中级项:二进制变更须独立可追溯),
  更新 `docs/2026-07-07-libheif-构建说明.md`:
  1. 源码包精确版本 + SHA-256(dav1d-1.5.3.tar.xz / libheif-1.23.1.tar.gz);
  2. 完整可执行命令序列(VsDevCmd 激活、meson 参数含 `-Db_vscrt=md`、
     cmake 直传 `DAV1D_*`/`LIBDE265_*`/`ZLIB_ROOT` 绕 pkg-config);
  3. 配置摘要关键行(`Dav1d AV1 decoder : + built-in`)为**必查项**——
     libheif 的 find_package 非 REQUIRED,找不到 dav1d 会静默降级(首轮审
     高级项),摘要行缺失即构建作废;
  4. 新 heif.dll SHA-256、`dumpbin /dependents` 依赖表、体积对比;
  5. 替换 `3rdparty/libheif/`(dll+lib+include 头同步)。
  提交:`docs:`(审计记录即验收物;能力探针在片2 硬门用例中钉死)。
- **片2 · TDD 全码 + 收尾**:
  先写测试(§5)→ 实现 §3.1–3.3 → 全量 `cmake --build` + 全量
  `ctest -C Release` 绿 + `JANUS_REQUIRE_AV1=1` 硬门核验 → 差距文档标注
  → 经验入记忆。提交:`feat(core,tests): F19片2 …(TDD,Codex 审核中)`,
  Codex 实现审后按需补复核修正提交。

## 5. 测试计划(全离线:本地 fixtures,无网络无对话框)

### 5.1 能力硬门(首轮审高级项:防「全绿但未启用」)

新用例 `av1CapabilityHardGate`:默认 `QSKIP`;环境变量
`JANUS_REQUIRE_AV1=1` 时硬断言 `heifHasAv1Decoder() == true`(环境变量
门控用例先例:设置窗视觉快照)。交付验收与换机重建后的核验命令固定为
`cmake -E env JANUS_REQUIRE_AV1=1 ctest -C Release -R HeifImageSource`
(二轮审中级项:跨 PowerShell/CMD 可执行的写法)——静默降级的构建在此
必红。日常测试套对旧构建仍优雅降级(QSKIP 可见于输出)。

### 5.2 双分支覆盖策略(首轮审中级项)

- **认领口径两分支恒测**:§3.1 纯函数直接以 `hasAv1=true/false` 两参数
  单元覆盖(`heifAcceptsMagic`/`heifAcceptsExtension`/
  `heifSupportedExtensions`),不依赖运行时真实能力;
- **真实解码用例**按实际能力门控:有 AV1 跑断言,无 AV1 `QSKIP`;
- 现有 `rejectsAvifPrimaryWithoutAv1Decoder` 反转为
  `avifPrimaryFollowsDecoderCapability`:有 AV1 → `open` 成功 +
  `readFrame(0)` 非空;无 → 维持拒收断言(锁「回退让位」不回归)。

### 5.3 用例清单(tests/HeifImageSourceTest.cpp 内扩展)

1. `av1CapabilityHardGate`(§5.1);
2. 纯函数认领两分支(§5.2,覆盖 avif/avis brand、avif 扩展名、
   supportedExtensions 上报口径、HEVC 系不受 hasAv1 影响);
3. `avifPrimaryFollowsDecoderCapability`(§5.2);
4. `decodesAvifRgb`:8bit AVIF 尺寸 + **像素数值断言**(样张已知真值或
   梯度/端点粗校),格式 ARGB32/RGB32;
5. `decodesAvifAlpha`:**透明/半透明/不透明三点数值断言**(首轮审中级项:
   仅 `hasAlphaChannel()` 会让全不透明的坏解码假绿);
6. `avifDeepBitDepthToRgba64`:10/12bit 样张 → RGBA64/RGBX64 + 数值断言
   (端点/梯度,抓重复扩位与未扩位);
7. **nclx 契约矩阵**(首轮审高级项的自动化锁;二/三轮审中级项:矩阵须
   覆盖分流真实边界与 matrix 维度):

   | 样张(来源见 §5.5) | profile 形态 | 期望分流 | 断言 |
   |---|---|---|---|
   | sdr_p3_lossless.avif(自造,`--cicp 12/13/0` 无损 identity matrix) | nclx P3+sRGB | passthrough | `colorSpace()==DisplayP3` 且四色块像素**精确**等于源值(无损锁真值) |
   | 自造 sdr_p3_m6(`--cicp 12/13/6` 有损 BT.601 matrix) | nclx P3+sRGB,**不同 matrix** | passthrough | 同样命中白名单(锁「判据仅 primaries+transfer 两维」,三轮审中级项);`colorSpace()==DisplayP3`,色块像素容差断言 |
   | colors_sdr_srgb.avif | nclx sRGB | 默认(等价) | 无标签;多色采样非常数 |
   | cosmos1650_yuv444_10bpc_p3pq.avif | nclx P3+**PQ**(HDR)10bit | 默认转 sRGB | 无标签;RGBA64 系;非常数+范围断言(兼顾第 6 条位深维度) |
   | paris_icc_exif_xmp.avif | **ICC**(prof 型) | **passthrough(v4 规则 2)** | `colorSpace()` 有效(fromIccProfile 成功)且非 DisplayP3 误标 |
   | rainbow-451x461.heic | 既有 HEIC | 按其实际形态 | 锁修正后行为不回归(HEIC 路径同步受益) |

   版本闸三态由 `heifOptionsAllowPassthrough` 纯函数用例直测(nullptr /
   version=9 / version=10,三轮审中级项);ICC+HDR-nclx 共存与 VUI-only
   样张难以获得 → README 记缺口(v4 规则 2 下 ICC 共存已由构造保证自洽,
   VUI-only 走默认路径颜色正确);range(limited/full)维度由无损真值
   断言间接锁定(range 错读必偏离精确值);
8. `avisAnimated`(二轮审中级项:两态皆过锁不住契约,断言钉死):
   colors-animated-8bpc.avif 按片2 实测结构固定**唯一**期望——有 primary
   item 则断言 open 成功且 readFrame(0) 非空;确属纯 sequence 则断言 open
   null(让位回退)。另一形态的样张若可从 §5.5 来源获得则两态各锁一张,
   否则记 README 缺口;
9. QtImageSource `excludesGuardedFormats`:supportedExtensions 不含
   svg/heic/heif/hif/avif(固化 §3.3)。

### 5.4 registry E2E(首轮审中级项修订:行为断言,不做来源断言)

registry `open()` 只返回 `IImageStream`(无来源名接口),改为行为口径:
有 AV1 时 avif 文件经 CoreContext registry 端到端 open 成功且
readFrame 尺寸正确(整链可用即目标);无 AV1 时 `QSKIP`(「不吃死」已由
§5.2 单元用例锁定,不在 E2E 重复)。

### 5.5 样张策略

- 首选 libheif 1.23.1 源码包 `tests/data/`(片1 构建时顺手拷,已得
  8bit meta 与 alpha 样张——**实测两张均为 mif3 低开销 `mini` box 格式**,
  作结构多样性保留);**10bit/HDR/ICC/avis 用第二来源**(首轮审后放宽:
  nclx 自动化锁是高优先,不因来源洁癖降级为人工目检)——libavif 官方
  测试集(已预检:自产样张随 libavif 许可,cosmos1650 为 CC-BY 3.0),
  README 逐张声明来源与许可;
- **自造样张**(官方 avifenc,README 记录生成命令,无第三方授权负担):
  SDR-P3-nclx 两张(§5.3-7:无损 identity-matrix 真值张 + 有损 BT.601
  matrix 张);**alpha 三档张**(四块 alpha=0/128/255/255 的 RGBA 无损,
  §5.3-5 的透明/半透明/不透明数值断言用可控真值,mif3 alpha 张内容不可
  预知不作主断言);
- 实在无从获得的组合(如 12bit HDR AVIF)记 README「已知缺口」,留人工
  (先例 RAW A6);
- `initTestCase` 只对**无条件样张**加存在性断言(样张存在与解码能力无关)。

### 5.6 手动核验(非自动化门)

真机开 3–5 张浏览器另存的 AVIF(含 P3),目检色彩与缩放;记录于片2
提交说明。

## 6. 风险与安全

- **构建静默降级**(高,已闭环):libheif `find_package(DAV1D)` 非
  REQUIRED——防线三层:构建文档必查配置摘要行(§4 片1)、审计记录哈希
  对账、`JANUS_REQUIRE_AV1=1` 硬门用例(§5.1)。
- **构建工具链**(已实测闭合,见 §2.2):meson/ninja pip 安装;pkgconf
  不在关键路径(cmake 直传变量);nasm 本机已有,换机按构建文档补装;
  meson `--vsenv` 不可靠,固定走 VsDevCmd.bat。
- **不可信输入面**:AV1 码流交 dav1d(生产级 fuzz 历史);容器结构仍由
  libheif 解析;像素门禁在 `heif_decode_image` 之前按容器声明尺寸拦截,
  512MB 文件上限在 readAll 之前——新格式不新增护栏缺口。
- **nclx 契约修正的回归面**:passthrough 仅在「ICC 存在或白名单 tuple
  命中」时生效(v4 规则 2);无 profile/非白名单 nclx 与现状同路径;
  ICC 路径从「默认转换+贴标」变为「passthrough+贴标」,是消除二次解释
  的行为修正(修 bug 方向),由 §5.3-7 矩阵 + 全量回归锁;旧 heif.dll
  由 options 版本闸兜底(§3.2 规则 1),不越界、不错贴。
- **半配置状态**:静态编入使能力与 heif.dll 同生死,无新增运行时 DLL;
  运行时能力查询(§2.3)兜住「换机旧 3rdparty」降级路径。
- **ABI/重建**:改 `HeifImageSource.h`(core 源内头)加自由函数,不改类
  布局;heif.dll 为第三方运行时,导出面同版本。照记忆
  stale-exe-abi-after-header-change 质量门:提交前全量构建 + 全量
  `ctest -C Release`,不做单目标增量。
- **灰区声明**:纯 sequence 的 avis 无 primary item → open null → WIC
  (装系统扩展)或错误态;`heif_have_decoder_for_format` 口径边界见 §2.3。

## 7. 验收口径

1. 全量构建 + 全量 ctest(Release)绿,含新增用例;
2. `cmake -E env JANUS_REQUIRE_AV1=1 ctest -C Release -R HeifImageSource`
   绿(硬门);
3. 真机 `.avif` 双击/拖入即显,P3 样张色彩正确(nclx 用例 + 目检双口径);
4. 构建说明文档含完整审计记录(哈希/命令/摘要行/依赖表),与 3rdparty
   实态一致;
5. 差距文档 F19 标注 ✅。
