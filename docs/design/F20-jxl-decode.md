# F20 · JPEG XL 解码(规划 P36)

> 2026-07-12 设计稿 v6(定稿)。v5 经 Codex 五轮核验(1 中 3 低)修订:
> ㉓ 灰度三支契约抽**决策纯函数**四格矩阵直测(validIcc /
> encodedSrgbGray / encodedNonSrgb / encodedUnavailable),支2/支3 的
> 失败分流获得 TDD 锁;㉔ 贴标通则前两条限定「彩色路径」,灰度以三支
> 为准;㉕ `GetColorAsEncodedProfile` 显式 TARGET_DATA;㉖ 锚措辞改
> 「色彩语义唯一锚 = TARGET_DATA profile(ICC 优先,encoded 回退
> 判据)」。
> 2026-07-12 设计稿 v5。v4 经 Codex 四轮核验(3 中 3 低)修订:
> ⑱ 灰度 ICC 失败路径唯一契约——灰度(含灰+α)按「ICC 有效→贴/转;
> encoded profile 表明 sRGB-gray 等价→无标签继续;其余→错误态
> (触发面≈0,README 记)」三支闭环,与彩色「失败=无标签灰区」的
> F19 同型口径显式区分,⑬⑭互斥消除;⑲ 预乘灰+α 的 CMS 顺序钉死
> 「去预乘→转换→重预乘」(α=0 → 灰=0),E2E 补预乘变体;⑳ 难产
> fixture(RGB8+A16、预乘 linear-gray+α)改由**自写 JxlEncoder 微型
> 生成器**产出(源码入仓 tests/fixtures/jxl/gen/,显式设
> bits_per_sample=8/alpha_bits=16,cjxl 对 RGBA16 输入只能得
> RGB16+A16);㉑ Create 返回指针检查 null(非 status);㉒ §2.3/§6
> 措辞对齐五库最小闭包与「不接 **libjxl** CMS(灰度例外路径由
> Qt CMS 承担)」。
> 2026-07-12 设计稿 v4。v3 经 Codex 三轮审(4 中 1 低)修订:⑬ 灰+α
> 贴标闭环——Qt 契约 Gray 色彩模型只可贴灰度格式,扩 RGBA 后禁止携带
> Gray 标签:非 sRGB 灰在**灰度域先经 Qt CMS 转 sRGB** 再扩,E2E 补
> linear-gray+alpha 张;⑭ ICC 读取失败契约统一——硬检查范围收窄为
> 解码数据链 API,色彩信息 getter 为非致命面(失败=无标签继续);
> ⑮ 16bit 灰用例改断 Grayscale16,RGBA64 深位断言由 RGB16 彩色张承担;
> ⑯ 补 RGB8+A16 的 E2E 解码断言(RGBA64 + alpha 三点数值);⑰ 片1
> 候选参数清理 v0.12 已移除的 JPEGLI 选项。另:片1 关键可行性已预实测
> 闭合(v0.12.0 完整解码冒烟 SMOKE_OK,详 §2.3/§4)。
> 2026-07-12 设计稿 v3。v2 经 Codex 二轮审(1 高 4 中)修订:
> ⑧ 定版改 **v0.12.0**——上游 README 明文安全公告「强烈建议尽快升
> v0.12(numerous security fixes)」压过新鲜度顾虑(高);⑨ 片1 冒烟
> 升格为**最小完整解码**(ProcessInput→BASIC_INFO→ICC→SetImageOutBuffer
> →FULL_IMAGE,cjxl 自产样张),浅符号冒烟定不出真闭包(中);
> ⑩ `jxlLoopStep` 改显式 `JxlLoopState`(含 outputBufferSet)入参、
> 返回 `{action, nextState}`,生产循环只应用返回转移(中);⑪ 输出计划
> 显式分 DirectQImage / GrayAlphaIntermediate 两路,消解灰+α 与零中转
> 的矛盾(中);⑫ linear-gray 验收改硬门:本地 Qt 6.10(QColorSpace
> 具 Gray 色彩模型)固定可识别 Gray ICC fixture,不留「记灰区」逃生门
> (中)。
> 2026-07-12 设计稿 v2。双门流程阶段 A;v1 经 Codex 首轮审(1 高 6 中)
> 修订:① 版本**最低且固定 v0.11.2**(解码/色彩路径 CVE 修复,不留片1
> 临场判断);② 像素门禁参数域显式 uint32→qint64 并补溢出/INT_MAX 边界
> 用例;③ 灰度**同贴** TARGET_DATA ICC(「永不贴」破坏自洽定理);
> ④ 输出计划纳入 alpha 独立位深/浮点维度;⑤ 事件循环改穷尽状态表 +
> 状态机转移抽纯函数直测;⑥ required 静态库清单由**最小冒烟工程链接
> 闭包**定义(cms/编码侧 optional),CRT 查 .lib 成员 /DIRECTIVES;
> ⑦ 片1 纳入链接冒烟,验收声明与产出物对齐。
> 直接先例:F19 AVIF(`docs/design/F19-avif-decode.md`,四轮审定稿)——
> 本设计凡与 F19 同型的判据(贴标以解码后数据为准、能力硬门、纯函数
> 测试缝、样张真值断言)不再重新论证,直接继承其定稿结论。

## 1. 背景与目标

痛点表 #9「浏览器存的 AVIF/JXL 打不开」(⭐⭐):AVIF 半边已由 F19 落地,
JXL 半边为本功能。现状:

- 代码库零 JXL 痕迹:无源认领 `.jxl` 扩展名;裸码流(FF 0A)与 ISOBMFF
  容器(12 字节签名盒 `00 00 00 0C "JXL " 0D 0A 87 0A`)两种形态的魔数
  均无人嗅探;
- WIC 兜底**不会**抢认:`hasIsoBmffImageBrand` 只认偏移 4 的 `ftyp`
  (JXL 容器首盒是签名盒,`ftyp` 在偏移 12),Windows 也无内建 JXL
  codec——当前 `.jxl` 一律错误态;
- Qt 本地无 jxl imageformat 插件(QtImageSource 兜不住);
- 与 F19 不同,UI 面**未**宣传先行:StateView 空态 chips 与 SettingsDialog
  文件关联清单均无 JXL,本功能需补两处小胶水;
- 规划原文写「vcpkg」,但仓库真实先例(H1 libheif、F19 dav1d、T11 换
  OpenCV)全部是**源码构建放置 `3rdparty/<lib>/{include,lib,bin}` +
  `JanusThirdParty.cmake` IMPORTED 目标 + 找不到即整体优雅降级**——本
  设计沿用既有模式(取舍见 §2.2)。

**目标**:`.jxl` 静态图(含无损/有损、8/16bit、灰度、带 alpha)开箱即看;
色彩标签与解码后像素自洽(F19 v4 定理);动画 JXL 显示首帧不吃死;全部
护栏(像素门禁/文件上限/回退让位)与 HEIF 源同口径。

**非目标**:

- JXL **编码**(Batch/Resize 的输出格式清单不动;Qt QImageWriter 无 jxl
  后端,缺席禁用卡现状即诚实);
- **动画 JXL 播放**(F18 动图管线扩展另议;本次 `have_animation` 样本仅
  静态语义:解首帧,`frameCount()==1`,与 F19 avis 口径同型);
- HDR **tone-map**(PQ/HLG 或浮点 >1.0 的样本值直取/钳位,「能看」灰区,
  README 声明,与 F19 HDR 口径一致);
- JPEG 比特流重建(jbrd box 的无损回 JPEG 能力,查看器用不上);
- 渐进式/流式解码(整读内存后一次解码,HEIF 同款,文件上限兜量级)。

## 2. 方案与取舍

### 2.1 解码后端:libjxl(推荐)⭑ vs jxl-oxide / Qt 插件(淘汰)

- **libjxl**(参考实现,JPEG XL 委员会官方):BSD-3-Clause;被
  Chrome(实验期)/Safari/Firefox nightly、ImageMagick、darktable 等生产
  采用;OSS-Fuzz 持续覆盖;C API 稳定(`JxlDecoder*`)。版本**固定
  v0.12.0**(2026-07-01;二轮审高级项:上游 README 明文安全公告
  「It is highly recommended to update to v0.12 ASAP due to numerous
  security fixes」——本源处理不可信输入,上游安全建议压过「发布仅
  11 天」的新鲜度顾虑;v1→v2 曾定 0.11.2,其理由〔0.11.1 的
  CVE-2025-12474/CVE-2026-1837 已修〕仍成立但不充分:无法证明 0.11.2
  不受 v0.12 修复项影响,逐项回移审计成本高于直接采用)。版本判断在
  设计期锁死,不留片1 临场裁量;审计文档记录取舍链。
  已实测确认(v0.11.2 与 v0.12.0 双双 checkout 核对):`jxl_dec` 仅
  解码静态目标两版均在(`lib/jxl.cmake` add_library(jxl_dec),不在
  install 集,须构建树手取),v0.11.2 只建解码目标时 brotlienc 根本
  不产出;v0.12.0 相对 0.11 的构建面差异:`JPEGXL_ENABLE_JPEGLI`
  选项移除(jpegli 拆库),tools 的 PNG I/O 由 lodepng 换 libpng+zlib
  子模块(仅影响片1 tools 构建,不进 3rdparty 产物)。片1 冒烟
  **优先 jxl_dec** 链接闭包,成立则不携带编码器体积,不成立退全量
  jxl(§4 片1)。
- jxl-oxide(Rust 实现):引入整条 Rust 工具链与 FFI 层,仓库无先例;
  解码性能弱于 libjxl SIMD。淘汰。
- Qt imageformat 插件(qt-jpegxl / KImageFormats):走 QtImageSource 无
  护栏通道——无分配前 128MP 像素门禁、无 512MB 文件上限、位深/色彩契约
  不可控(常见实现直接压 8bit),正是记忆
  imagesource-registry-fallback-bypasses-guards 的教训面。淘汰。

### 2.2 引入方式:源码构建入 3rdparty(推荐)⭑ vs vcpkg(淘汰)

- **源码构建**:与 H1/F19/T11 完全同型——版本/参数/哈希全录审计文档,
  离线可复现,产物布局 `3rdparty/libjxl/{include,lib}`,
  `JanusThirdParty.cmake` 找不到即 `JANUS_HAS_LIBJXL=OFF` 优雅降级。
- vcpkg:规划原文提法,但仓库从未实际使用;引入第二套依赖管理(manifest
  /triplet/缓存)与既有 3rdparty 模式并存,CRT 口径与审计记录都要另起
  一套约定,收益仅是省一次手工构建。淘汰(规划文案按实态勘误)。

### 2.3 链接方式:静态编入 janus-core.dll(推荐)⭑ vs jxl.dll 家族(退路)

- **静态编入**:libjxl 解码所需最小库集(实测五库:jxl_dec、
  jxl_threads、hwy、brotlicommon、brotlidec)`BUILD_SHARED_LIBS=OFF`
  构建为静态库,PRIVATE 链入 janus-core(本身是 SHARED DLL)。收益:
  - **部署面零增量**(F19「dav1d 静态编入 heif.dll」同精神):无新增
    运行时 DLL,就不存在「缺任一 DLL 即整体禁用」的强制检查机器与
    半配置状态;
  - 许可全宽松:libjxl BSD-3-Clause、highway Apache-2.0、brotli MIT、
    skcms BSD-3——静态链接闭源分发无合规问题(libheif 走动态是因 LGPL,
    此处无该约束);
  - 代价:janus-core.dll 体积 +3~5MB(预估,片1 实测);对照 T11 净省
    77MB,换一整个格式家族可接受。
  - 消费侧须加 `JXL_STATIC_DEFINE`/`JXL_THREADS_STATIC_DEFINE` 编译宏
    (否则头文件按 dllimport 展开,链接必炸——显性错误,好修);
  - **required 库清单 = 最小冒烟工程的真实链接闭包**(首轮审中级项):
    **已预实测闭合**(2026-07-12,v0.12.0,非纸面推演):完整解码冒烟
    (ProcessInput→BASIC_INFO→TARGET_DATA ICC→SetImageOutBuffer→
    FULL_IMAGE 像素真值)以 **jxl_dec + jxl_threads + hwy +
    brotlicommon + brotlidec 五库**链接闭合并跑通(SMOKE_OK);
    `jxl_cms` 与 `brotlienc` 均不在闭包内(且只建解码目标时 brotlienc
    根本不产出)——二者为 **optional**,不得进 §3.6 的启用硬条件,防
    「解码完好却因无用库缺席被静默禁用」;片1 正式落盘时复跑冒烟并录
    审计;
  - 全清单(required+optional 实测结果)与逐库 SHA-256 录审计文档。
- 独立 jxl.dll + jxl_cms.dll + jxl_threads.dll(+brotli×3):镜像 libheif
  段(IMPORTED SHARED + 运行时 DLL 强制检查 + POST_BUILD 拷贝)。部署面
  +4~6 个 DLL。仅当静态路在 MSVC 上有不可逾越的构建障碍时退路。
- CRT 口径(首轮审中级项收紧):**用 `BUILD_SHARED_LIBS=OFF`,不用
  `JPEGXL_STATIC=ON`**——后者在 MSVC 下会主动切 /MT,与工程 /MD 冲突;
  核对手段为 `dumpbin /DIRECTIVES` 查 **.lib 成员**的 `/DEFAULTLIB:MSVCRT`
  指示(静态库不出现在最终 DLL 依赖表,只看 DLL 依赖表验不了静态库的
  CRT),必要时显式 `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`
  固化;不引入 meson(比 F19 的 dav1d 少一个工具链坑)。

### 2.4 认领口径:编译期能力(与 F19 的运行时查询有意不同)

F19 需要运行时查询,是因为 libheif **存在但可能没编 AV1 后端**(能力与
DLL 版本绑定)。JXL 无此分层:libjxl 编入 ⇔ 全部 JXL 可解,能力即
`JANUS_HAS_LIBJXL` 编译门——源未编入则不注册、不认领、不上报,旧
3rdparty(无 libjxl)构建自然优雅降级,无假可用。因此**不需要**
`jxlHasDecoder()` 式运行时探针;「静默禁用」风险改由配置期/测试期双防线
兜(§5.1 硬门 + `--no-tests=error`)。

## 3. 关键接口/类边界

新增 `core/src/JxlImageSource.{h,cpp}`(core 源内私有,不进导出头,
**无 ABI 风险**);注册点 `CoreContext::registerBuiltinImageSources` 加
`#if JANUS_HAS_LIBJXL` 段(先例 HeifImageSource);UI 胶水两处清单各加
一项。其余全部走 registry 聚合,零改动。

### 3.1 认领纯函数(测试缝,F19 §3.1 同型)

```cpp
// JxlImageSource.h(core 源内头)
bool jxlAcceptsMagic(const QByteArray& magic);      // 裸码流 FF 0A / 容器签名盒,两形态
bool jxlAcceptsExtension(const QString& ext);        // jxl
QStringList jxlSupportedExtensions();                // {"jxl"}
inline constexpr qint64 kMaxJxlPixels = 134'217'728; // 128MP,与 HEIF/TIFF 同口径
inline constexpr bool jxlWithinPixelLimit(quint32 w, quint32 h);
```

像素门禁**参数域按来源如实取 `quint32`**(首轮审中级项:JXL 的
xsize/ysize 是 32 位无符号,与 HEIF 的 int 域不同):内部提升 qint64 后
判定,判据顺序与 heifWithinPixelLimit 同构——先每维 `1 ≤ v ≤ 1'000'000`
(该上限同时蕴含「可无损转 Qt int/QSize」,1e6 < INT_MAX;且两维通过后
乘积 ≤1e12 远离 qint64 溢出),再 `w*h ≤ kMaxJxlPixels`。边界用例除
128MP 四角外,补 `UINT32_MAX`、`INT_MAX±1`、单维 1e6±1(锁「溢出/截断
不可达」的构造)。

魔数判据自写纯函数而非 `JxlSignatureCheck`:不依赖链接即可单测,且
canHandle 只有 64 字节头,自写两判据(2 字节裸码流前缀 + 12 字节签名盒
精确匹配)语义完全覆盖。裸码流 `FF 0A` 与 JPEG `FF D8` 无冲突;容器签名
盒全网唯一。`canHandle` 薄壳:扩展名或魔数任一命中即认(HEIF 同款)。

优先级 **20**(与 HEIF/TIFF/SVG 平级;jxl 扩展名/魔数与一切现有源零
交集,平级间 stable_sort 顺序无关紧要),恒高于 QtImageSource(0)/
WIC(−10)。

### 3.2 解码契约(JxlDecoder 事件循环)

`open(filePath)`:

1. QFile 整读内存(中文路径;>512MB 拒收,readAll 之前——HEIF 同口径);
2. `JxlDecoderCreate` + `JxlDecoderSubscribeEvents(BASIC_INFO |
   COLOR_ENCODING | FULL_IMAGE)` + `SetInput`/`CloseInput` 一次性喂入;
   **libjxl API 返回值硬检查,范围两分**(三轮审中级项收口,消除双
   契约):**解码数据链 API**(Subscribe/SetParallelRunner/SetInput/
   ImageOutBufferSize/SetImageOutBuffer/GetBasicInfo)任一非 SUCCESS →
   错误路径,不带病推进(首轮审中级项:未检查的 SetImageOutBuffer
   失败会让下一轮 ProcessInput 反复索要缓冲成忙循环);
   `JxlDecoderCreate`/`JxlThreadParallelRunnerCreate` 返回**指针**,
   检查 null(四轮审低级项);**色彩信息 getter**
   (GetICCProfileSize/GetColorAsICCProfile)为非致命增强面——libjxl
   的返回值不区分「无 profile 可给」与「读取失败」,失败在**彩色路径**
   一律=无标签继续(贴标缺失不构成拒图理由,F19 同型灰区口径);
   **灰度路径(含灰+α)例外**,失败分流见 §3.3 灰度三支契约(四轮审
   中级项:灰度自洽是本设计硬门,无 ICC 则转换无从谈起,不得静默
   降级);
3. 事件循环为**穷尽状态表**(首轮审中级项:「双出口」不足以证无死循环),
   转移判定抽头内纯函数(测试缝,先例 heifOptionsAllowPassthrough):

   ```cpp
   enum class JxlLoopAction { Continue, SetBuffer, Done, Fail };
   struct JxlLoopState {   // 显式状态,生产循环不得自行改写
       bool basicInfoSeen   = false;
       bool outputBufferSet = false;
       bool fullImageSeen   = false;
   };
   struct JxlLoopStep { JxlLoopAction action; JxlLoopState next; };
   JxlLoopStep jxlLoopStep(JxlDecoderStatus ev, bool inputClosed,
                           JxlLoopState s);
   ```

   (二轮审中级项:v2 只回 Action、状态更新留在薄壳,单测锁不住生产
   转移。现在**状态迁移本身是返回值**——薄壳唯一职责是执行 action 的
   副作用〔读 info/设缓冲/取像素〕并把 `next` 原样带入下一轮,漏更新
   在构造上不可能;`outputBufferSet` 入状态后,「FULL_IMAGE before
   buffer」「重复 NEED_IMAGE_OUT_BUFFER」成为可表达、可判 Fail 的
   非法转移。)

   | 事件 | 处理 |
   |---|---|
   | `BASIC_INFO` | 读 JxlBasicInfo → 像素门禁(超 `jxlWithinPixelLimit` → open null 让位回退;WIC 不认 jxl,回退终点错误态,护栏不被绕过);记录 bits/exponent/alpha 三元组/premultiplied/num_color_channels/have_animation |
   | `COLOR_ENCODING` | 取 TARGET_DATA ICC(§3.3);getter 失败:彩色路径=无标签继续(非致命面),灰度路径按 §3.3 三支契约分流(encoded profile sRGB-gray 等价→继续,否则 Fail) |
   | `NEED_IMAGE_OUT_BUFFER` | 未见 BASIC_INFO 或 `outputBufferSet` 已真(重复索要)→ Fail;否则按输出计划(§3.3)分配输出缓冲并 `SetImageOutBuffer`(DirectQImage 路直写 bits(),stride 按 QImage 4 字节扫描线对齐设 `JxlPixelFormat.align`,零中转拷贝);分配失败/尺寸不合/API 非 SUCCESS → Fail |
   | `FULL_IMAGE` | **`outputBufferSet` 为假 → Fail**(无缓冲的「完成」是非法转移);否则首帧完成 → Done(动画样本亦然:`frameCount()==1` 静态语义,非目标边界钉死) |
   | `NEED_MORE_INPUT` | 输入已 CloseInput → 即截断文件,Fail(防误判死循环/假成功) |
   | `SUCCESS` | **未见 FULL_IMAGE 的 SUCCESS = Fail**(防「无帧成功」假绿);此路径理论不可达(FULL_IMAGE 即 Done),纯函数用例仍锁 |
   | `ERROR` / 未知状态 | Fail(未知一律失败,不白名单放行) |

   纯函数全转移矩阵直接单测(含非法序列:SUCCESS-before-FULL_IMAGE、
   CloseInput 后 NEED_MORE_INPUT、FULL_IMAGE-before-buffer、重复
   NEED_IMAGE_OUT_BUFFER、未知枚举值);生产循环是薄壳,只执行 action
   副作用并携带返回的 next 状态;
   - **orientation**:默认 `keep_orientation=false`,libjxl 输出已应用
     EXIF 方向的像素、`xsize/ysize` 为转正后尺寸且 orientation 字段被
     置 IDENTITY(已对照 v0.11.2 本地头 `decode.h`
     JxlDecoderSetKeepOrientation 注释证实,非推测);
4. 并行:`JxlThreadParallelRunner`(jxl_threads 静态库),线程数取
   `QThread::idealThreadCount()` 钳上限(具体值片2 定,先例 T12 行块
   并行的核数口径)。

### 3.3 输出格式与色彩贴标(F19 v4 定理直接继承)

**输出格式选择纯函数**(可单测矩阵;首轮审中级项:alpha 是独立
extra channel,有自己的 `alpha_bits`/`alpha_exponent_bits`,输入维度
必须完整):

```cpp
enum class JxlOutputRoute {
    DirectQImage,          // libjxl 直写 QImage::bits(),零中转
    GrayAlphaIntermediate, // 2 通道中转缓冲,FULL_IMAGE 后扩 RGBA
};
struct JxlOutputPlan {
    JxlOutputRoute route;
    JxlDataType dataType;   // UINT8 / UINT16
    uint32_t    numChannels; // 1/2(灰) 3/4(彩)
    QImage::Format format;   // 最终 QImage 格式(中转路=扩展后格式)
};
// 输入六元组:colorBits, colorExponentBits, numColorChannels,
//             alphaBits, alphaExponentBits, alphaPremultiplied
JxlOutputPlan jxlSelectOutputPlan(...);
```

(二轮审中级项:Qt 无灰+α 格式,「2 通道直写 QImage」不存在合法实现
——v2 隐含矛盾。route 显式二分:仅灰+α 走中转缓冲〔尺寸按
`JxlDecoderImageOutBufferSize` 分配,非手算〕,其余一律直写;§3.2
状态表 NEED_IMAGE_OUT_BUFFER 行的「输出缓冲」按 route 指向 QImage
bits() 或中转缓冲。)

- **深位判据(彩灰通用)**:`deep = colorBits>8 || colorExponentBits>0
  || alphaBits>8 || alphaExponentBits>0`——RGB8+A16、浮点 alpha 等
  组合按最深通道走 UINT16,防 8bit 输出量化深 alpha;
- 彩色非 deep → UINT8×4 → `RGBA8888`(alphaPremultiplied 为真则
  `RGBA8888_Premultiplied`;JXL 元数据显式声明预乘与否,直接映射 Qt
  对应格式,不做像素换算;v0.11.2 另有
  `JxlDecoderSetUnpremultiplyAlpha` 可退预乘,不用——保持数据原语义);
- 彩色 deep → UINT16×4 → `RGBA64(_Premultiplied)`(A1 深位管线;
  UINT16 输出默认全量程重标定——12bit ×65535/4095,已对照 v0.11.2
  `types.h` `JXL_BIT_DEPTH_FROM_PIXEL_FORMAT` 注释证实;浮点转 UINT16
  自然钳位,HDR>1.0 截幅灰区);
- 灰度无 alpha → UINT8/UINT16×1 → `Grayscale8/16`(DirectQImage;
  Grayscale8 行宽非 4 倍数时 stride 以 `JxlPixelFormat.align=4` 对齐
  QImage bytesPerLine);
- 灰度带 alpha → **GrayAlphaIntermediate**:×2 通道入中转缓冲,
  FULL_IMAGE 后扩 RGBA(8888/64,deep 判据同上),扩法(G,G,G,A)为
  唯一语义,无取舍。**贴标约束(三轮审中级项)**:Qt 契约 Gray 色彩
  模型只能贴灰度格式,扩成 RGBA 后**禁止携带 Gray ICC**——TARGET_DATA
  为 sRGB-gray 等价 → 直接扩、不贴(=sRGB 消费语义,自洽);非 sRGB
  灰(如 linear-gray+α)→ 在**灰度域先转 sRGB**(灰通道构造
  Grayscale QImage + 贴 Gray ICC → `convertedToColorSpace(sRGB)`,
  Qt 自身 CMS 承担变换)再扩 RGBA 合回 α,交付「转换后像素 + 不贴/
  sRGB 标签」的一致组合;ICC 不可用 → 上条三支契约分流(支2 继续/
  支3 错误态)。**预乘顺序(四轮审中级项)**:alpha_premultiplied 的
  灰+α 走此转换路时,必须「**去预乘 → 灰度域转换 → 重预乘**」
  (α=0 处灰=0,去预乘规约为 0;预乘值直接过非线性变换是确定性
  亮度错误),E2E 含预乘变体(§5.4 生成器产);
- 矩阵用例交叉覆盖至少:RGB8、RGB16、RGB-f16、RGB8+A8、RGB8+**A16**、
  RGB8+**A-f16**、Gray8、Gray16、Gray8+A16、预乘×2 档。

**色彩语义唯一锚 = `JXL_COLOR_PROFILE_TARGET_DATA` 的 profile(ICC
优先,encoded profile 为回退判据;五轮审低级项措辞)**(解码后数据
实际所在色彩空间;libjxl 对 XYB 有损数据无 CMS 时输出到「可表示的目标
空间」并由 TARGET_DATA 如实上报——与 F19 v4「贴标以解码后 image 为准」
同一定理,错配在构造上不可能):

- **彩色路径**(五轮审低级项:通则限定,灰度以下方三支为准):
  `QColorSpace::fromIccProfile(dataIcc)` 有效 → 贴之(含 sRGB:贴上
  等价语义,无分支特判);
- **彩色路径**无效(奇异 profile / PQ 等 Qt 不识)→ 不贴 = 默认 sRGB
  消费语义,颜色「能看」灰区,README 声明(F19 HDR 同款);
- **灰度同贴,失败三支闭环**(首轮审中级项立项;四轮审中级项收口,
  与彩色灰区口径显式区分):非 XYB 的 linear-gray/自定义 gamma/带灰度
  ICC 样本,libjxl 直出原空间数据并由 TARGET_DATA 如实上报——无条件
  剥标即把中灰按 sRGB 传递函数误读。灰度(含灰+α)契约**唯一三支**,
  且决策抽**纯函数**(五轮审中级项:支2/支3 的失败分流须有 TDD 锁,
  真实样张只能命中支1):

  ```cpp
  enum class JxlGrayEncoded { SrgbGray, NonSrgb, Unavailable };
  enum class JxlGrayColorOutcome { UseIcc, ContinueUntagged, Fail };
  JxlGrayColorOutcome jxlGrayColorDecision(bool iccUsable,
                                           JxlGrayEncoded encoded);
  ```

  生产薄壳以真实 getter 结果调用;四格矩阵
  (validIcc / encodedSrgbGray / encodedNonSrgb / encodedUnavailable)
  §5.2 直测。三支语义:
  1. TARGET_DATA ICC 取得且 `fromIccProfile` 有效(→ UseIcc)→ 纯灰
     贴标(Gray 模型贴灰度格式,Qt 契约合法);灰+α 非 sRGB → 灰度域
     转换后扩 RGBA(见下条);
  2. ICC 不可得(getter 失败)或 fromIccProfile 无效 → 查
     `GetColorAsEncodedProfile(JXL_COLOR_PROFILE_TARGET_DATA)`
     (结构化 enum,不依赖 ICC;五轮审低级项:target 显式写死 DATA,
     防误用 ORIGINAL):表明 sRGB-gray 等价(→ ContinueUntagged)→
     无标签继续(=sRGB 消费,自洽);
  3. 其余(非 sRGB 灰且 ICC 不可用,→ Fail)→ **错误态**(转换无从
     谈起,静默降级即误读;实际触发面≈0——libjxl 对 enum 灰空间恒能
     合成 ICC,README 记理论缺口)。
  本地 Qt 6.10 的 QColorSpace 具 Gray 色彩模型,片1 固定产出 Qt 可
  识别的 linear-gray fixture,§5.2 对其硬断言(二轮审中级项,无
  「记灰区」逃生门)。
  注:记忆 srgb-working-truth-color-policy 的「灰度勿用 isGrayscale()」
  约束的是 T7 worker 的归一判定,不禁止源头贴标;片2 须联测「带标
  灰度 QImage 经现有 T7/显示管线不回归」(§5.2-7);
- **不接 CMS**(不调 `JxlDecoderSetCms`/`SetPreferredColorProfile`):
  不引入 jxl_cms 的转换行为面,贴标自洽性不依赖转换正确性;jxl_cms
  是否进链接清单只由闭包实测决定(§2.3),非解码必需。ICC 长度钳
  16MB(HEIF 同口径)。
- TARGET_DATA 语义已对照 v0.11.2 本地头证实(「the color profile of
  the pixel data the decoder outputs」,`decode.h`);
  `GetColorAsICCProfile` 的可用时机为 COLOR_ENCODING 事件后,实现照此。

### 3.4 QtImageSource 防御排除

排除清单(svg/svgz/heic/heif/hif/avif 处)追加 `jxl`——本地 Qt 将来若
装 jxl imageformat 插件,registry 不得回退到无护栏通道(F19 §3.3 同款
零成本防御)。

### 3.5 UI 胶水(两处静态清单,共 3 行级改动)

- `ui/src/StateView.cpp` 空态 chips:`AVIF` 后加 `JXL`;
- `ui/src/SettingsDialog.cpp` 文件关联 `kFormats`:`avif` 后加 `jxl`
  (注释「14 格式磁贴」同步改 15;`kCommon` 不动,jxl 非常用默认不勾)。
- 打开对话框过滤器/目录扫描收录:registry 聚合自动生效,零改动。

### 3.6 CMake

- `cmake/JanusThirdParty.cmake` 新增 libjxl 段:`find_path`(jxl/decode.h)
  + 逐静态库 `find_library`,**required 集(片1 冒烟闭包所定)全部命中**
  才 `JANUS_HAS_LIBJXL=ON` 并创建 IMPORTED STATIC 目标组(聚合
  INTERFACE 目标 `janus::libjxl`,INTERFACE_COMPILE_DEFINITIONS 带
  `JXL_STATIC_DEFINE`/`JXL_THREADS_STATIC_DEFINE`);required 缺任一即
  整体禁用 + STATUS 说明(libheif 段先例);optional 库(cms/编码侧,
  若闭包实测证明不需要)不进判据,防无谓配置期禁用(首轮审中级项);
- `core/CMakeLists.txt`:`JANUS_HAS_LIBJXL` 门控源文件与
  `target_link_libraries(janus-core PRIVATE janus::libjxl)`;无 DLL 拷贝
  段(静态无运行时产物);
- `tests/CMakeLists.txt`:`tJxlImageSource` 段镜像 tHeifImageSource
  (私有源直接实例化 + fixtures 绝对路径注入;PATH 注入不需要 libjxl bin
  ——静态无 DLL,只留 Qt/janus-core 两段)。

## 4. 分片计划

- **片1 · 3rdparty 基建 + 审计记录 + 样张制备**:
  1. `git clone --recursive`(release tag;release 源码包不含 vendored
     deps,以带子模块 clone 为准)libjxl,锁 tag + 各子模块 commit 入
     审计;
  2. 静态构建(参数已在 v0.12.0 实测通过,三轮审低级项:清理已移除的
     JPEGLI 选项:`BUILD_SHARED_LIBS=OFF BUILD_TESTING=OFF
     JPEGXL_ENABLE_FUZZERS=OFF JPEGXL_ENABLE_DEVTOOLS=OFF
     JPEGXL_ENABLE_TOOLS=OFF JPEGXL_ENABLE_DOXYGEN=OFF
     JPEGXL_ENABLE_MANPAGES=OFF JPEGXL_ENABLE_BENCHMARK=OFF
     JPEGXL_ENABLE_EXAMPLES=OFF JPEGXL_ENABLE_JNI=OFF
     JPEGXL_ENABLE_SJPEG=OFF JPEGXL_ENABLE_OPENEXR=OFF
     JPEGXL_ENABLE_TRANSCODE_JPEG=OFF JPEGXL_ENABLE_PLUGINS=OFF`;
     目标 `jxl_dec jxl_threads`;子模块仅需
     highway/brotli/skcms〔skcms 为配置期强制,产物不进闭包〕),
     产物入 `3rdparty/libjxl/{include,lib}`(include 取构建树
     `lib/include` 全量——公开头+生成的 export/version 头同源);
  3. **另开构建目录带 `JPEGXL_ENABLE_TOOLS=ON`** 单独出 cjxl/djxl(仅供
     样张制备与真值交叉验证,不入 3rdparty、不入部署面;先于冒烟——
     冒烟要吃它产的样张);
  4. **最小完整解码冒烟工程**(首轮审中级项立项;二轮审中级项升格:
     浅符号冒烟因静态库按 COMDAT 惰性抽取,定不出真实闭包):独立小
     工程(源码全文与命令录审计文档,产物不入仓),消费宏
     `JXL_STATIC_DEFINE`/`JXL_THREADS_STATIC_DEFINE`、/MD 编译,对
     cjxl 自产微型样张走**完整解码路径**——SetParallelRunner +
     SetInput/CloseInput + ProcessInput 事件循环 + BASIC_INFO 读取 +
     TARGET_DATA `GetColorAsICCProfile` + `ImageOutBufferSize/
     SetImageOutBuffer` + FULL_IMAGE 像素校验;**优先 jxl_dec**
     (§2.1),链接直至闭合,由此确定 required/optional 库清单
     (§2.3/§3.6 的判据来源;**已预实测 SMOKE_OK**,五库闭包见 §2.3,
     片1 对 3rdparty 落盘产物复跑并录审计);顺带
     `dumpbin /DIRECTIVES` 核 .lib 成员 CRT 指示;
  5. 新文档 `docs/2026-07-12-libjxl-构建说明.md`(镜像 libheif 构建说明
     格式):版本/tag/子模块 commit + 源码 SHA-256、完整命令序列、
     required/optional 静态库清单 + 逐库 SHA-256、冒烟工程源码与链接
     命令、CRT 核对记录(/DIRECTIVES 输出摘录)、许可清单(BSD-3/
     Apache-2.0/MIT/BSD-3)、样张生成命令;
  6. 样张生成(§5.4)入 `tests/fixtures/jxl/` + README(来源/许可/命令)。
  提交:`docs:`(审计记录+冒烟闭包即验收物;能力探针由片2 硬门用例
  钉死)。
- **片2 · TDD 全码 + 收尾**:
  先写测试(§5)→ 实现 §3.1–3.6 → 全量 `cmake --build` + 全量
  `ctest -C Release` 绿 + `JANUS_REQUIRE_JXL=1` 硬门核验 → 差距文档
  F20 标注 → 经验入记忆。提交:`feat(core,ui,tests): F20片2 …(TDD,
  Codex 审核中)`,Codex 实现审后按需补复核修正提交。

## 5. 测试计划(全离线:本地 fixtures,无网络无对话框)

### 5.1 能力硬门(F19 §5.1 同型,针对**配置期**静默禁用改良)

JXL 的静默失效面在配置期(3rdparty 缺失/找错路径 → 源不编入 → 测试
target 不存在 → `ctest -R JxlImageSource` **零匹配也返回 0**)。双防线:

1. 硬门用例挂**无条件构建**的 `tWicRegistryE2E`(已实例化 CoreContext
   registry):`jxlCapabilityHardGate` 默认 QSKIP;`JANUS_REQUIRE_JXL=1`
   时硬断言 `registry->supportedExtensions().contains("jxl")`——配置期
   被静默禁用的构建在此必红(测试 target 恒存在,不受 JANUS_HAS_LIBJXL
   影响);
2. 验收命令追加 `--no-tests=error`:
   `cmake -E env JANUS_REQUIRE_JXL=1 ctest -C Release -R "WicRegistryE2E|JxlImageSource" --no-tests=error`。

### 5.2 用例清单(新建 tests/JxlImageSourceTest.cpp)

1. 纯函数认领:魔数双形态正例(裸码流头/容器签名盒)+ 负例(JPEG FF D8、
   PNG、HEIF ftyp、截断 11 字节容器头);扩展名 jxl 认/无关拒;
   supportedExtensions 上报;
2. 像素门禁边界:`jxlWithinPixelLimit` 128MP 四角 + `UINT32_MAX`/
   `INT_MAX±1`/单维 1e6±1(§3.1,溢出与 int 截断不可达);
3. 输出格式选择矩阵:`jxlSelectOutputPlan` 六元组交叉(§3.3 清单:
   RGB8/RGB16/RGB-f16/RGB8+A8/RGB8+A16/RGB8+A-f16/Gray8/Gray16/
   Gray8+A16/预乘两档)纯函数直测;
3a. 事件循环状态机:`jxlLoopStep` 全转移矩阵(§3.2 表全行 + 非法序列:
   SUCCESS-before-FULL_IMAGE、CloseInput 后 NEED_MORE_INPUT、未知枚举)
   纯函数直测;
3b. 灰度色彩决策:`jxlGrayColorDecision` 四格矩阵(五轮审中级项——
   validIcc→UseIcc / encodedSrgbGray→ContinueUntagged /
   encodedNonSrgb→Fail / encodedUnavailable→Fail)纯函数直测,支2/
   支3 的失败分流由此获得 TDD 锁(真实样张只能命中支1);
4. `decodesJxlRgbLossless`:无损色块样张,尺寸 + **像素精确断言**
   (cjxl -d 0 真值,F19 无损锁真值先例);
5. `decodesJxlAlpha`:alpha 三档(0/128/255)数值断言(防「仅
   hasAlphaChannel 假绿」,F19 §5.3-5 同款);预乘样张若 cjxl 可产则加
   格式断言(`RGBA8888_Premultiplied`)+ 数值,不可产则纯函数矩阵已锁
   映射、README 记 E2E 缺口;
6. 深位两条(三轮审中级项:16bit 灰按 §3.3 出 Grayscale16,RGBA64
   断言由彩色张承担,v3 曾自相矛盾):
   - `deepRgb16ToRgba64`:16bit 无损**彩色**梯度 → RGBA64 端点/中点
     数值断言(抓重复扩位/未扩位);
   - `deep16GrayToGrayscale16`:16bit 无损灰阶梯度 → **Grayscale16**
     端点/中点数值断言;
6a. `decodesDeepAlpha`(三轮审中级项:混合位深路径须 E2E 锁定,纯函数
   矩阵不够):RGB8+**A16** 样张 → 格式 RGBA64 + alpha 三点
   (0/32768/65535)数值断言(抓 A16 被截 8bit);
7. 灰度:8bit 灰 → Grayscale8 数值;16bit 灰 → Grayscale16;灰+α →
   RGBA 扩展数值;贴标按 §3.3 统一规则断言(sRGB 灰 → 标签 sRGB 等价
   或按 fromIccProfile 实况;**linear-gray 样张 → 标签非 sRGB 误读**,
   首轮审中级项);另联测带标灰度 QImage 经现有 T7 worker/显示管线
   不崩不回归(§3.3 注);
8. 色彩契约矩阵(TARGET_DATA 锚):

   | 样张(§5.4) | profile 形态 | 期望 |
   |---|---|---|
   | 色块无损 sRGB | enum sRGB | 标签为 sRGB 等价语义(或按实现口径断言非 P3 误标);像素精确 |
   | P3-ICC 无损(PNG+DisplayP3 ICC → cjxl -d 0) | ICC 透传 | `colorSpace().isValid()` 且非 sRGB;像素精确(无损数据不转换) |
   | P3 有损(XYB) | enum P3 | TARGET_DATA 合成 ICC 有效;像素容差断言 |
   | linear-gray 无损 | enum 线性灰 | **硬断言**(Qt 6.10 Gray 模型):标签有效、色彩模型 Gray/等价、传递函数 Linear;无「记灰区」降级路(§3.3) |
   | sRGB 灰度 | enum 灰 | 按 §3.3 统一规则(有效即贴) |
   | linear-gray+α 无损 | enum 线性灰+alpha | **扩 RGBA 路硬断言**(三轮审中级项):格式 RGBA 系、无 Gray 标签、像素等于灰度域转 sRGB 后真值(容差),alpha 保持 |
   | linear-gray+α **预乘**(生成器产) | 同上+premul | 「去预乘→转换→重预乘」顺序真值(四轮审中级项:半透明处直转预乘值是确定性亮度错),α=0 像素为 0,格式 _Premultiplied |

   PQ/HLG-HDR 与浮点 >1.0 样张:能取得则断言「不误标 + 解码非空 +
   RGBA64 系」,取不得记 README 缺口(F19 同款处置);
9. `animatedJxlFirstFrame`:动画样张(cjxl 从 APNG/GIF 转)open 成功、
   `readFrame(0)` 非空且首帧像素正确、`frameCount()==1`(静态语义钉死);
10. 截断文件:完整样张截断至 60% 字节 → open null 或 readFrame 空
    (锁 §3.2 的 NEED_MORE_INPUT=错误 契约,不吃死不死循环);
11. QtImageSource `excludesGuardedFormats`:断言追加 jxl(固化 §3.4)。

### 5.3 registry E2E(F19 §5.4 同型,行为断言)

`tWicRegistryE2E` 或 tJxlImageSource 内经 CoreContext registry 端到端:
`.jxl` open 成功 + readFrame 尺寸正确(整链可用);无 JXL 构建下该用例
随 target 不存在自然缺席,「不吃死」由硬门 + WIC 不认 jxl 的现状锁定
(WIC 用例已有 jxl 不认领的负向断言则复用,没有则在 registry E2E 补
「无 JXL 构建下 open null」推理记录,不强造双分支)。

### 5.4 样张策略(自造为主,全部许可干净)

- **自造两通道(README 录全部命令,无第三方授权负担)**:
  - **cjxl 通道**(常规张):四色块无损真值张(含 sRGB enum);alpha
    三档张(0/128/255 无损);**16bit 彩色梯度张**(§5.2-6 RGBA64
    断言面);16bit 灰阶梯度张;8bit 灰度张;灰+α 张;
  - **自写 JxlEncoder 微型生成器**(四轮审中级项:cjxl 对 RGBA16
    输入只能得 RGB16+A16,混合位深与预乘无法命令行表达;生成器源码
    入仓 `tests/fixtures/jxl/gen/`,对 b12-tools 构建树一次性编译
    运行,产物 .jxl 入仓):**RGB8+A16 深 alpha 张**(§5.2-6a,显式
    `bits_per_sample=8`+`alpha_bits=16`,alpha 端点/中点可控);
    **linear-gray+α 张**(⑬ 扩 RGBA 贴标契约的 E2E 面)及其
    **预乘变体**(⑲ 去预乘→转换→重预乘顺序的 E2E 面,含 α=0 像素);
  - **linear-gray 张**(cjxl 色彩描述参数 `-x color_space=…`
  或带灰度 ICC 的 PNG 输入;片1 **必产**且验收其 TARGET_DATA ICC 被
  Qt 6.10 识别为 Gray/Linear——二轮审中级项,该张是灰度契约的硬门
  fixture,不允许缺席降级);P3-ICC 无损张(ImageMagick/Python 造 P3 ICC
  PNG → cjxl -d 0);P3 有损 XYB 张;动画张(**生成器产**两帧微型
  动画——已实测本 tools 构建的 cjxl 不带 GIF 输入解码器,「现有 GIF →
  cjxl」路不通);截断张(dd 截字节,测试内截亦可);
- **补充来源**:libjxl 仓库 testdata / jxl-conformance 样张仅在自造覆盖
  不到的结构(如 f16 HDR)时引入,逐张核许可入 README;
- 真值交叉验证:djxl 解回 PNG 与测试断言值对账(片1 顺手,README 记);
- `initTestCase` 对全部样张加存在性断言(样张存在与解码能力无关,
  F19 无条件样张先例)。

### 5.5 手动核验(非自动化门)

真机开 3–5 张浏览器/相机导出的真实 JXL(含 P3、16bit),目检色彩与
缩放;记录于片2 提交说明。

## 6. 风险与安全

- **配置期静默禁用**(高,F19 同型风险的 JXL 变体):三层防——审计文档
  哈希对账、硬门用例挂无条件 target(§5.1)、验收命令 `--no-tests=error`。
- **不可信输入面**:码流交 libjxl(OSS-Fuzz 生产级历史;v0.11.2 含
  解码/色彩路径 CVE 修复,§2.1);像素门禁在 BASIC_INFO 后、输出缓冲
  分配前,参数域 uint32 显式(§3.1);512MB 上限在 readAll 前;
  截断/损坏 → 错误态用例锁死(§5.2-10);事件循环穷尽状态表 + 全 API
  返回值硬检查 + 未知状态一律失败(§3.2),忙循环路径在状态机纯函数
  矩阵上不可达。
- **静态链接闭合风险**(中):MSVC 下 libjxl 静态库清单/宏
  (`JXL_STATIC_DEFINE`)配齐才可链——全部显性链接错误,且片1 最小
  冒烟工程(§4 片1-3)以真实链接闭包提前引爆,不留到片2 的
  janus-core 接线才暴露;若遇不可逾越障碍走 §2.3 退路(shared 家族 +
  强制检查),回改设计。
- **色彩契约**:不接 **libjxl** CMS ⇒ libjxl 侧无转换行为面(四轮审
  低级项:灰度例外路径的转换由 **Qt CMS** 承担,§3.3,输入输出均在
  Qt 类型域,行为面由 §5.2 灰度矩阵锁);贴标唯一锚 TARGET_DATA(自洽
  由构造保证);彩色路径 Qt 不识的 profile 不贴 = 灰区(F19 同型),
  灰度路径按三支契约无静默降级。浮点/HDR 钳位灰区 README 声明。
- **ABI/重建**:全部新增物(私有源/新测试),CoreContext 只改 .cpp 注册
  段,不碰导出头与类布局;照质量门全量构建 + 全量 `ctest -C Release`
  (记忆 stale-exe-abi-after-header-change / build-test-release-config),
  同构建树不并发双 ctest。
- **体积**:core.dll +3~5MB(片1 实测入审计);部署 zip 增量同幅,对照
  T10/T11 口径可接受,超预期(>8MB)则复查裁剪选项(如去 brotlienc、
  检查 hwy 目标集)。
- **半配置状态**:静态编入使能力与 janus-core.dll 同生死——不存在
  「core 在而 jxl DLL 缺」的中间态,这是 §2.3 推荐静态路的核心安全收益。

## 7. 验收口径

1. 全量构建 + 全量 ctest(Release)绿,含新增用例;
2. `cmake -E env JANUS_REQUIRE_JXL=1 ctest -C Release -R
   "WicRegistryE2E|JxlImageSource" --no-tests=error` 绿(硬门);
3. 真机 `.jxl` 双击/拖入即显(含 16bit 与 P3 样张色彩正确:用例 + 目检
   双口径);动画 JXL 显示首帧不吃死;
4. `docs/2026-07-12-libjxl-构建说明.md` 审计记录(tag/哈希/命令/库清单/
   许可)与 3rdparty 实态一致;
5. StateView chips 与 SettingsDialog 关联清单含 JXL;
6. 差距文档 F20 标注 ✅。
