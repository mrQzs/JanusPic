# T11:OpenCV 换实现(−77MB 全退场)

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T10 收官时明示
> 「换实现 −77MB」为非目标、独立立项待质量对齐论证)与
> `docs/design/T10-deploy-trim-lto.md` §2.4(取舍表:delay-load 拿运行时收益,
> 体积留给本项)、`docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`
> (§附体积清单;「下一阶段做(P2)」第 2 条后半)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。
> **修订记录**:v2(2026-07-10)——设计门一审 9 条(2高5中2低)全采纳:
> ①(高)Nearest 口径由 half-pixel round 改对齐 cv `INTER_NEAREST` 的
> floor 映射(原口径非整数比例下必偏一格,parity 逐位断言系统性翻车);
> ②(高)tAlgoParity「Debug 天然不编」表述错误——`JANUS_HAS_OPENCV` 是
> configure 期变量恒 ON,宏才按配置注入,目标 Debug 下仍编译:改沿仓库
> 既有先例(恒编译+源码 `#if` 门控+运行时 QSKIP);③(中)kmeans 对照
> cv 侧固定 `theRNG().state` + 最优匹配容差,消 flaky;④(中)Retinex
> box blur 明确 REFLECT_101 边界,parity 记全图/裁边两项;⑤(中)QSKIP
> 摘除清单实为 5 处(geometry 3 + auto-enhance 2)逐列;⑥(中)增片 0
> 库骨架,kmeans/CLAHE/Retinex 三片显式依赖之;⑦(中)原片 1 XL 拆三
> (机制片/增核片/切换片);⑧(中)Retinex 乘性不变断言改无饱和合成
> 梯度+相关系数,弃逐像素强等价;⑨(低)`std::span` 签名补全;
> ⑩(低)退场验收排除 zlib.dll(多方共用,归属由 TIFF/LibRaw 链判定)。
> v3(2026-07-10)——二审 4 条(3中1低)全采纳,其余修订核验通过:
> ①(中)tAlgoParity 源码骨架明确为「类/main 恒编译 + slot 内 #if/#else
> QSKIP」,禁「整体 #if 包裹」(Debug 零用例空测假绿);②(中)CLAHE/
> Retinex 补 alpha 保留契约断言(半透明逐位 + 全透明隐藏 RGB 不外泄);
> ③(中)Retinex 裁边对照项加 `w>4σ 且 h>4σ` 前置,不满足记 N/A,另备
> ≥512² fixture;④(低)Nearest floor 口径补非整数比例逐点长期契约
> (5→3/3→5 唯一色),防 parity 退场后口径失锁。
> 三审终扫:高/中/低零缺陷,四条 v3 修订全核验成立。**设计门通过。**

---

## 1. 背景与目标

T6.5 已把 OpenCV 退出 core(解码兜底由 WIC 承担),T10.2 已给 4 个消费插件挂
`/DELAYLOAD`(冷启动模块表 opencv/mkl/tbb 零载)。但分发包仍携带全套 DLL:

| 文件 | 体积 | 说明 |
|---|---|---|
| mkl_tbb_thread.2.dll | 29.0MB | OpenCV LAPACK 依赖 |
| opencv_imgproc4120.dll | 28.3MB | 5 个算法点之 4 |
| opencv_core4120.dll | 19.4MB | Mat/kmeans |
| tbb12.dll 等 | ~0.5MB | 线程后端 |
| **合计** | **≈77MB** | 当前分发 ~111MB 的 69% |

OpenCV 在仓内的**全部**存活面(T10.2 已核,三处清单同源):4 个插件引擎的
5 个算法点,全部为插件私有纯函数,**不碰 core ABI**:

| # | 引擎 | cv API | 位深 | 现降级路径(Debug 门控) |
|---|---|---|---|---|
| 1 | resize `resize()` | `cv::resize` ×4 档(NEAREST/LINEAR/CUBIC/LANCZOS4),预乘域 | 8U+16U | Qt `scaled()`(仅 Fast/Smooth 两档,档位名失真) |
| 2 | geometry `rotateArbitrary()` | `getRotationMatrix2D`+`warpAffine`(LANCZOS4,BORDER_CONSTANT 透明) | 8U+16U | **功能禁用** |
| 3 | palette `kmeansExtract()` | `cv::kmeans`(PP_CENTERS,attempts=3,10 iter/EPS 1.0),≤128² 采样点 | 8U | 直方图 4096 桶+重分配 |
| 4 | auto-enhance `clahe()` | `BGR2Lab`+`createCLAHE(2.0, 8×8)` | 8U | **功能禁用** |
| 5 | auto-enhance `retinex()` | `GaussianBlur(σ=maxEdge/8+1)`+log 差+`NORM_MINMAX` | 8U | **功能禁用** |

**目标**:
- G1 五个算法点换自研纯 CPU 实现,质量与 OpenCV 对齐(§2.3 论证机制),
  UI 档位语义(Lanczos/双三次等名称)不失真。
- G2 OpenCV 全退场:CMake 门控/delay-load/DLL 拷贝/3rdparty 树全删,
  分发体积 ~111MB → ~34MB(−77MB),删净重建零残留。
- G3 附带收益:`#if JANUS_HAS_OPENCV` 双分支合一,Debug 配置从「四处降级/禁用」
  变全功能(当前 Debug 与 Release 行为不一致是 3rdparty 仅 Release 库的被迫取舍)。
- G4 A1 16-bit 管线契约不变:16U 域重采样消台阶语义(16i 片)只换执行者不换语义。

**非目标**(防蔓延):
- 不做手写 SIMD(先标量+行块并行,§2.4 预算实测不达标再独立议)。
- 不改 4 引擎公开签名与 plugin-sdk 接口(`IAutoEnhanceService::strategyAvailable`
  保留,恒真;`arbitraryRotationSupported()` 保留恒真——UI 消费点零改动)。
- 不做 GPU/WIC 路线、不引新第三方库(§2.5 备选淘汰)。
- 不动 palette 直方图降级算法之外的取样策略(≤128 边最近邻采样保留)。
- 不做 EXR/HDR 等新格式(OpenCV 解码链 T6.5 已退,与本项无关)。

## 2. 方案与取舍

### 2.1 总体:自研纯 CPU 核,落 `libs/imgkernel` 静态库(推荐)

新建顶层 `libs/imgkernel/`(CMake `janus-imgkernel` STATIC + alias
`janus::imgkernel`,仅依赖 Qt6::Gui):resize 与 geometry 共享同一套
Lanczos4/Cubic 核权重,kmeans/CLAHE/Retinex 各一模块。**静态库不入
janus-core.dll、不新增导出头**——ABI 风险面为零(改动只重编链它的插件与测试,
无 stale-exe 全量重建陷阱);4 插件私链,体积增量 KB 级。

- 备选 a:各插件私有实现——geometry 与 resize 的 Lanczos 核重复两份,淘汰。
- 备选 b:算法进 core 导出——扩 core ABI 面换不来任何复用方,淘汰。

引擎层保持既有职责边界:**引擎管格式策略**(预乘转换、8U/16U 分派、alpha
回贴),**imgkernel 管数值核**(收发裸像素 span/QImage,无状态纯函数)。

### 2.2 五个算法点的替换方案

**① 分离重采样核(resize)**:水平→垂直两趟一维卷积。核函数对齐 OpenCV 语义:
**Nearest 用 cv `INTER_NEAREST` 的 floor 映射 `sx=floor(dx·invScale)`**
(一审高①:cv 最近邻不是 half-pixel round 口径,原设计在非整数比例下
必偏一格);连续核(Bilinear 三角、Bicubic **a=−0.75**——cv 系数非
Catmull-Rom 的 −0.5、Lanczos4 8 tap `sinc(x)·sinc(x/4)`)用采样中心对齐
`(dst+0.5)·scale−0.5`(此为 cv 连续核口径,与最近邻两套并存是 cv 事实
行为)。边界与 cv::resize 同为边缘复制(clamp 索引)。缩小时核支撑
**不**随缩放比放大(cv 非 AREA 模式的既有行为,保持一致避免视觉漂移)。
8U 路径定点(cv 同款 11-bit 系数,int32 累加),16U 路径 float 累加,
末端饱和收口。**垂直趟用滑动行环缓冲(支撑≤8 行),不落全尺寸 float
中间图**(24MP float4 全图中间缓冲是 384MB,禁止)。

**② 仿射逆映射旋转(geometry)**:目标像素逆映射回源,8×8 Lanczos4 邻域加权
(权重=w(dx)·w(dy) 可分离外积,32 相位 LUT——cv INTER_BITS=5 同粒度);
界外 BORDER_CONSTANT 全透明,与现语义一致。`expandCanvas` 尺寸公式
(epsilon ceil)与 16U convertToFormat 分派留在引擎原地不动。

**③ k-means++(palette)**:kmeans++ 种子 + Lloyd 迭代,参数对齐 cv 调用点
(≤10 iter、中心位移 <1.0 早停、3 restarts 取 SSE 最优)。RNG 用**固定种子**的
xorshift——比 cv 的进程级 theRNG 更强的确定性,测试可复现。数据面 ≤16384×3
float,毫秒级。`#else` 直方图分支随宏消失删除(死代码);`usesKmeans()`/
`openCvBacked()` 两个**无调用方**的死探针一并删除(已 grep 全仓核实仅测试
触达 strategyAvailable/arbitraryRotationSupported 两个保留项)。

**④ CLAHE(auto-enhance)**:sRGB→Lab(D65 float 精确公式,不复刻 cv 8U
量化表)→ L 通道 8×8 tile、256 bin 直方图、clip=max(1, 2.0·tileArea/256)、
裁剪量均匀回填 → tile CDF LUT → 像素双线性混合 4 邻 tile LUT → Lab→sRGB,
a/b 通道原样回写。非整除边缘 tile 按 cv 同思路 REFLECT_101 扩边。

**⑤ Retinex/SSR(auto-enhance)**:大 σ 高斯(σ=maxEdge/8+1,4K 图 σ≈500)
**禁止直接卷积**,用 3 次迭代 box blur 近似(SVG 规范的 boxes-for-gauss 宽度
公式,滑动窗口 O(1)/px,float 3 通道)→ log(I+1)−log(blur+1) → minmax 归一。
**边界语义显式对齐现实现**:cv `GaussianBlur` 默认 `BORDER_REFLECT_101`,
box blur 按同语义反射扩边(一审中④:大 σ 下边缘暗带会被全局 minmax 放大,
不定边界则对照层被边缘系统性拉低)。box 近似与真高斯的差进 log 域再被
minmax 拉伸,视觉稳定性由 §2.3 对照层验证(全图与裁边有效区两项并记)。

### 2.3 质量对齐论证(本项立项门槛,两层机制)

**契约层(留仓,长期回归)**——已核实现有 5 个测试文件(tResizeEngine/
tGeometryEngine/tCropRotateModel/tPaletteEngine/tAutoEnhanceEngine)**全部是
行为契约断言,无一与 OpenCV 输出逐位比对**(尺寸精确/纯色不变/中间色存在/
单调性/16U 域插值证据/alpha 不晕染/扩展画布公式),T10 §2.4 预估的「4 个
golden 面重做」实际不存在——现有断言换实现后原样跑绿,且 **5 处 OpenCV
QSKIP 全部摘除转硬断言**(Debug 全功能;一审中⑤逐清单):
GeometryEngineTest 62/154/176 三处、AutoEnhanceEngineTest 88/98 两处;
ResizeEngineTest 无 QSKIP(降级路径本有实现)勿误记;CropRotateModelTest
无 QSKIP,其 `arbitraryRotationSupported()` 运行时分支恒真后由现有用例
自然覆盖全功能路径。新增自研核性质断言:
- 重采样:DC 增益=1(权重归一,纯色逐位不变)、Lanczos 阶跃振铃存在
  (输出超出输入值域=负瓣证据,区分双线性冒充)、**Nearest floor 映射的
  非整数比例逐点断言**(如 5→3/3→5,每源像素唯一色,按 `floor(dx·invScale)`
  序列逐点比对——二审低4:tAlgoParity 退场后此口径需长期回归锁,现有 2×
  用例覆盖不到)、16U 域插值证据沿用现款。
- 旋转:90° 整数角与 `rotateQuarter` 结果一致(±取整)、透明外区 alpha=0、
  中心像素不动;16U 深度证据沿用。
- kmeans:双簇可分点集精确恢复两中心;SSE 不高于同数据直方图法;固定种子
  结果逐次一致。
- CLAHE:纯色不变;局部对比增益 ≤ clip 理论界;输出 L 直方图熵 ≥ 输入
  (均衡方向性);**alpha 保留断言**(半透明像素 alpha 逐位不变 + 全透明
  像素隐藏 RGB 不外泄——二审中2:现测试仅 GrayWorld 有 alpha 用例,
  CLAHE/Retinex 的回贴契约裸奔,自研替换时最易破)。
- Retinex:乘性光照近似不变性,用**无饱和合成梯度**验证(值域 ≤255/k,
  k∈{1.5, 2},断言 ×k 前后输出相关系数 ≥0.99,**不做逐像素强等价**——
  一审中⑧:log(I+1) 的 +1 偏置破坏严格尺度不变,8U 饱和会误杀正确实现);
  纯色输入不产生 NaN/全黑;alpha 保留断言同 CLAHE(共用 fixture)。

**对照层(一次性,数据留档)**——过渡期 OpenCV 仍在构建内,新增对照
harness `tAlgoParity`,构建面**沿仓库既有先例**(tGeometryEngine 等 6 个
目标同款):CMake 层 `if(JANUS_HAS_OPENCV)` 恒 ON 时目标在所有配置都
编译,链 `janus::opencv` 门控库;**源码骨架:QTest 类与 main 恒编译,
每个 slot 内 `#if JANUS_HAS_OPENCV` 执行 parity、`#else QSKIP("Debug
无 OpenCV")`**(二审中1:禁止「整体 #if 包裹」写法——那会在 Debug 编出
零用例空测假绿;先例见 OpenCvDelayLoadTest.cpp:91 的 slot 内跳过)。
一审高②背景:`JANUS_HAS_OPENCV` 是 configure 期变量,宏与链接才是按
配置的 generator expression,目标 Debug 下必被编译;不新增专用开关。**kmeans 对照的 RNG 闭环**(一审中③):harness 调 `cv::kmeans`
前固定 `cv::theRNG().state`,中心比对用最优匹配(k≤8 暴力配对)+ ΔE
容差,不要求簇序一致。对合成图案(渐变/棋盘/噪声)+ tests 现有 fixture
样张,输出自研 vs cv 的 PSNR/均值差:

| 算法 | 初始阈值(实测定案,过实现门时修订) |
|---|---|
| Nearest | 逐位一致 |
| Bilinear | PSNR ≥ 45dB |
| Bicubic/Lanczos4(缩放) | PSNR ≥ 40dB,均值差 <0.5/255 |
| 旋转(双侧有效区) | PSNR ≥ 38dB(相位 LUT 量化差) |
| CLAHE | PSNR ≥ 30dB + L 直方图相关系数 ≥0.98 |
| Retinex | 相关系数 ≥ 0.98,全图与裁边有效区两项并记;裁边项仅当 `w>4σ 且 h>4σ` 才计,否则记 N/A(二审中3:σ=maxEdge/8 下小/细长图 2σ 裁空,64×16 fixture 即空集),parity 另备 ≥512² 专用 fixture |
| kmeans | cv 侧固定 theRNG().state;中心最优匹配 ΔE 容差,占比偏差 <2pp |

对照结果记 `docs/perf/2026-07-XX-opencv-replacement-ab.md`;收尾片随 OpenCV
退场删除 harness(数据留 docs,代码留 git 历史)。**阈值不达标 = 该片不过门**,
回炉核实现(此即 T10 遗留的「质量对齐论证」的可执行化)。

### 2.4 性能预算(编辑操作,非热路径;超 10× 才追加优化片)

24MP(6000×4000)Release 标量+行块并行(`std::thread` 分块,不引 QtConcurrent
新依赖)预算:resize Lanczos4 ≤2s、旋转 Lanczos4 ≤3s、Retinex(3×box)≤1.5s、
CLAHE ≤0.5s、kmeans(16K 点)≤50ms。片内用 QElapsedTimer 实测记入 AB 留档
文档与 cv 并列;**不入测试硬断言**(机器差异 flaky)。与 cv 差距 >10× 的算法
点追加定点/并行优化片,不阻塞退场主线。

### 2.5 备选方案与淘汰理由

- **A:WIC IWICBitmapScaler 承接 resize**——插值枚举(Fant/Cubic)与对用户
  承诺的 4 档名不对齐;64bpp RGBA scaler 行为版本差异;COM 纪律面扩进插件
  worker(T6 三坑记忆)。淘汰。
- **B:stb_image_resize2 等单头库**——无 Lanczos 档;引第三方供应链/许可
  审视面。淘汰;仅当自研核对照层连续不达标时作为降级预案重议。
- **C:维持 delay-load 现状**——零风险但 −77MB 不落地,与立项目标冲突,
  仅作基线。淘汰。
- **D:重构建 OpenCV 精简(去 MKL/静态裁剪)**——T10 §1 已论证:3rdparty
  预构建树仓外再出包不可控,换实现路线下中间态投资无谓。沿用淘汰。

## 3. 关键接口与类边界(全部可测核心,无 UI 胶水)

```
libs/imgkernel/include/janus/imgkernel/
  Resample.h   enum class Kernel { Nearest, Bilinear, Bicubic, Lanczos4 };
               QImage resample(const QImage& premultiplied, QSize target, Kernel);
               // 入参已预乘(ARGB32_Premultiplied 或 RGBA64_Premultiplied),
               // 位深按 format 内部分派;出参同入参格式。
  Warp.h       QImage rotateLanczos(const QImage& straight, double degrees,
                                    QSize dsize, QPointF center, QPointF shift);
               // 非预乘直插值(与现 warpAffine 语义一致:透明边缘晕染取舍不变);
               // dsize/平移由引擎算好传入,核只做逆映射采样。
  Kmeans.h     // 自含 <span> 与 <QVector3D>(C++20,一审低⑨)
               struct KmeansResult { QVector<QVector3D> centers; QVector<int> counts; };
               KmeansResult kmeansPP(std::span<const QVector3D> pts, int k,
                                     int iters, double eps, int restarts, quint32 seed);
  Clahe.h      QImage claheLab(const QImage& argb32, double clipLimit, QSize tiles);
  Retinex.h    QImage ssr(const QImage& argb32, double sigma);
```

引擎侧(签名全部不动):ResizeEngine 保留预乘/16U 分派与出口格式还原;
GeometryEngine 保留 expandCanvas 公式与 16U convertToFormat;PaletteEngine
保留 ≤128 采样与 finalize 排序;AutoEnhanceEngine 保留 alpha 留存回贴。
`#if JANUS_HAS_OPENCV` 五处双分支全部合一为单实现。

## 4. 分片计划(每片独立提交;一审中⑥⑦:增片 0 骨架、原重采样片 XL 三拆)

| 片 | 内容 | 依赖 |
|---|---|---|
| 0 | imgkernel 库骨架:目录/CMake target(STATIC+alias)/空模块头/tImgKernel 测试壳注册 | — |
| 1 | 重采样机制片:Nearest(floor 口径)+Bilinear,8U 定点/16U float,行环缓冲,坐标与边界断言 | 片0 |
| 2 | 增核片:Bicubic(a=−0.75)+Lanczos4(振铃/DC 归一断言),复用片 1 机制 | 片1 |
| 3 | ResizeEngine 切换 + 删死探针 openCvBacked + tAlgoParity(resize 部分)AB 留档 | 片2 |
| 4 | Warp 旋转核(32 相位 LUT)+ GeometryEngine 切换 + 摘 geometry 3 处 QSKIP + AB(旋转) | 片2 |
| 5 | kmeansPP + PaletteEngine 切换(删直方图分支与 usesKmeans)+ AB(kmeans,RNG 闭环) | 片0 |
| 6 | claheLab + AutoEnhance 切换 + 摘 AutoEnhanceEngineTest:88 QSKIP + alpha 保留契约用例 + AB(CLAHE) | 片0 |
| 7 | ssr(box-gauss,REFLECT_101)+ 切换 + 摘 :98 QSKIP + alpha 用例 + AB(Retinex,≥512² fixture)+ AB 留档文档收口 | 片0 |
| 8 | **退场收尾**:删 CMake 门控全家(JANUS_USE_OPENCV/janus::opencv/copy_runtime/delayload helper)、删 tOpenCvDelayLoad 与 tAlgoParity、4 插件+6 测试摘链接、`#if JANUS_HAS_OPENCV` grep 清零、3rdparty/opencv 树处置(git 管辖则删提交)、bin 删净重建断言 opencv*/mkl*/tbb* 零残留(**zlib.dll 除外**——TIFF/LibRaw 链共用,归属单独判定,不入 OpenCV 残留失败项;一审低⑩)+ dumpbin 4 插件 imports 无 opencv、体积核对(−77MB)记录、全量 ctest -C Release、路线图/差距文档标注 | 片3-7 全绿 |

片 5/6/7 与片 1-4 无文件冲突(imgkernel 内不同模块 + 不同插件),可在前片
Codex 审核期间并行动工(codex-review-pipeline 既有节奏);片 0 是所有片的
物理前置,先行独立过门。

## 5. 测试计划

- 全部纯函数 QTest,离线零环境依赖(无对话框/网络/系统调用,不需测试缝)。
- 现有 5 个引擎测试文件原样跑绿是每片的底线;新增断言见 §2.3 契约层。
- tAlgoParity 构建面沿既有先例(§2.3):目标恒编译、源码 `#if` 门控、
  Debug 运行时 QSKIP——不新增 CMake 开关,不破任何配置构建;ctest 可
  -R 单跑;过渡期专用,片 8 随 OpenCV 退场删除。
- 5 处 QSKIP(§2.3 逐清单)摘除后,tGeometry deep 与 CLAHE/Retinex 用例
  在 Debug 也强制执行,即 G3 的回归化;tResize deep 本无 QSKIP 不在列。
- 收尾片验收含**删净重建**(build 目录清空重配)防陈旧 DLL/PATH 兜底假绿
  (T6.5/T10 既有手法);全量回归以 Release 为准(build-test-release-config)。

## 6. 风险与安全

- **数值域**:预乘域 Lanczos 负瓣 → 中间 int32/float、末端逐通道饱和(与 cv
  饱和语义一致);16U 峰值 65535 口径的 PSNR 换算别错位。
- **内存**:重采样垂直趟行环缓冲 O(W×8×ch);Retinex float3 全图 ≈288MB@24MP
  ——与现 cv 实现同量级(cv 也 CV_32F 全图),不新增风险,但 box blur 就地
  两缓冲实现,不叠加第三份。
- **坐标约定**:cv 的 `(dst+0.5)*scale−0.5` 与 32 相位 LUT 粒度不对齐会系统性
  半像素漂移——AB 层的均值差断言即为此设。
- **并发**:核函数无状态、无全局;行块并行只写各自行区间,无共享写。
  kmeans 固定种子消除跨进程不确定性。
- **生命周期**:imgkernel 收 const QImage& 返回新 QImage,无 view 逃逸
  (cv::Mat view 时代的 clone 纪律自然消失)。
- **供应链/许可**:零新第三方,纯自研公域算法。
- **行为漂移面**:Debug 从禁用变可用是**新增能力**不是回归;唯一用户可感知
  变化是编辑结果与旧版逐位不同(插值实现差异,AB 层保证感知等价)——
  发布说明记一句即可,无持久化数据兼容问题(输出是一次性图像)。

## 7. 验收标准

1. 五算法点全部自研实现,`#if JANUS_HAS_OPENCV`/`cv::` 全仓 grep 零命中。
2. tAlgoParity 各项阈值达标(或经实现门修订后达标),数据留档 docs/perf。
3. 全量 ctest -C Release 绿(含摘 QSKIP 后的 Debug 门控用例);删净重建后
   bin/Release 无 opencv*/mkl*/tbb* 任何 DLL(zlib.dll 归属由 TIFF/LibRaw
   依赖链单独判定,不入本项失败项),dumpbin 4 插件 imports 零 opencv。
4. 分发体积实测 ≤40MB(基线 ~111MB,−77MB 兑现)并记录。
5. R1 路线图 §9 与差距文档标注完成;delay-load 机制(T10.2)随退场删除的
   回归说明入提交。
