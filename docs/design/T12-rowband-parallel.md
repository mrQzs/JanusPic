# T12 · resize/rotate 标量核行块并行(R1 遗留优化片)

> 立项来源:T11 OpenCV 换实现 A/B 留档(`docs/perf/2026-07-10-opencv-replacement-ab.md`)
> 记录的两项遗留性能差:resize 11×、任意角旋转 17.7×,「后续行块并行优化片,另行小项立项」。
> 本片即该小项。涉并发,走 2gate 双门。

## 1. 背景与目标

### 1.1 现状(实测,Release / i7 级台机 / 6MP 3000×2000)

| 算法 | imgkernel 标量单线程 | cv(SIMD+并行,已退场) | 相对 | 24MP 外推 |
|---|---|---|---|---|
| resample Lanczos4 →50% | 77 ms | 7 ms | 11.0× | ≈310 ms(预算 ≤2s 内) |
| rotateLanczos 45° expand | 867 ms | 49 ms | 17.7× | ≈3.5 s(**超预算 ≤3s 约 0.5s**) |

两核均为纯标量单线程(`libs/imgkernel/src/Resample.cpp`、`Warp.cpp`),
imgkernel 全库无任何并行代码。调用面(`plugins/resize/ResizeEngine`、
`plugins/geometry/GeometryEngine::rotateArbitrary`、`plugins/batch/BatchEngine`)
均为同步调用,其中裁剪旋转「应用」与批处理直接阻塞等待结果。

### 1.2 目标

1. **旋转 24MP ≤3s 预算兑现**且留余量:8 核机 6MP 45° 由 867ms 降至
   ≤250ms(≥3.5×,预期 ~200ms 级),24MP 外推 ≤1.5s(与 §7 验收同口径)。
2. resize 6MP Lanczos4 由 77ms 降至 ~20ms 级(≥3×,内存带宽制约打折)。
3. **并行结果与串行逐位一致**:数值不变式,T11 全部对照结论(58~125dB、
   90° 逐位、恒等契约)自动继承,不重跑 A/B。
4. 不改 core ABI(imgkernel 为静态库,只被 4 插件与测试私链)。

### 1.3 非目标

- **SIMD 向量化**:收益与工程量另一个量级,不与本片混做;本片只拿
  多核的 ~N 倍并行度。
- CLAHE/Retinex/kmeans 并行:A/B 留档明确「无性能项」(O(n) 单趟毫秒级)。
- 运行时开关(环境变量/设置项):桌面单机软件无现场热调需求,回退即改码
  重发;`workers` 参数已提供代码级控制缝,不再叠加配置面。
- **调用面 workers 贯通**(ResizeEngine/GeometryEngine/IResizeService/
  BatchEngine 均不加参,全走默认 auto):现网调用面全部是前台同步等待
  (对话框「应用」/批处理进度阻塞),无「让路」需求方;贯通到 plugin-sdk
  是接口面扩散,待未来批处理后台化时另行立项(设计门一审中①收敛)。
- 不追平 cv 绝对值:cv 是 SIMD×并行双叠加,标量并行到 7ms 不现实。

## 2. 方案与取舍

### 2.1 并行原语:每次现起 std::thread(推荐)vs 线程池

**方案 A(推荐):imgkernel 内部 `parallelForRows` helper,std::thread 现起。**
`K−1` 个 worker + 调用线程自己执行第 K 份,行域均匀切条带,join 后返回。

- 调用面均为同步阻塞语义(UI「应用」/批处理循环),现起线程与任何
  Qt 线程设施**完全正交**:不与 `capGlobalThreadPool` 收口的全局池
  (BrowseModel 扫描/CompareWindow 哈希共用)抢名额,未来即使从池
  worker 内调用也无嵌套饿死/退化问题。
- 开销量级:Windows 线程创建 ~50µs/个,7 worker ≈0.4ms,对 77~867ms
  的任务 <0.5%;有工作量阈值兜底(§2.4),小图不起线程。
- imgkernel 保持仅依赖 Qt6::Gui(std::thread 是标准库),不引入
  Qt6::Concurrent。

**方案 B(淘汰):`QThreadPool::globalInstance()` + QtConcurrent::blockingMap。**
全局池已被 R1/T3.3 收口为 `idealThreadCount−1` 且被目录扫描/相似哈希
共享——前台编辑操作会与后台扫描互挤;从池 worker 内 blocking 调用时
并行度退化为 1(Qt ThreadEngine 借调用线程执行,不死锁但白忙);还给
imgkernel 引入 Concurrent 依赖。三条全是负项。

**方案 C(淘汰):imgkernel 私有常驻 QThreadPool。**
为低频编辑路径养一组常驻线程(含过期回收管理)不值;std::thread 现起
在本耗时量级下与池的差异不可测(<0.5%),机制更少者胜。

### 2.2 rotate 并行(简单件:纯 gather)

`warpRotateT` 输出像素 = 逆映射 + 8×8 tap gather,**行间零依赖**;相位表
`tab` 为函数级 `static const`(C++11 线程安全初始化,进并行区前已建成)。
按输出 dy 条带切分即可,数值路径与串行逐像素同序 → 逐位一致。

### 2.3 resample 并行(环缓冲件:条带私有化)

`resampleSmooth8/16` 的行环缓冲是**逐 dy 滑动窗口的调度结构**,不是数值
依赖:输出像素 (dx,dy) 的值只由 AxisPlan 权重与源行窗口决定,与 ring
槽位/计算线程无关。策略:输出行域切 K 条带,**每条带私有 ring**
(`tapsY × w2 × 4`,Lanczos4 8U 下每条带 ≈ w2×128B,7 条带 6MP 宽 3000
共 ~2.7MB,可接受),条带内 dy 顺序滑动如旧。相邻条带边界的源行水平
重采样最多重复 `tapsY−1` 行(Lanczos4=7 行),相对每条带数百行占比
<3%,换来零共享零同步。**全部条带的 ring/ringRow 在主线程启动 worker
前一次性预分配**(单块 buffer 按条带切或 vector-of-vector),worker 只
持引用——bad_alloc 在主线程按现状语义正常传播,不会落进 noexcept
worker 变成 terminate(设计门一审中④)。`resampleNearestT` 行独立,
共享只读 xmap,同一 helper 顺带并行。AxisPlan 构建(O(dst) 级)保持
串行,占比可忽略。

### 2.4 调度策略(可测的纯函数,hw 注入)

```
chunks = plannedChunks(rows, cols, workers, hw, c)   // hw 由执行层注入,纯函数
                                                     // 可测;c=CostClass(§3)
  rows<1 或 cols<1        → 1
  workers==1 或 workers<0 → 1(显式串行/防御)
  workers>=2(显式)      → min(workers, rows, kMaxExplicitChunks(64))
                            // 测试缝:绕过阈值与条带下限,但保硬资源顶
                            // (二审中①:否则 workers=100000 对高图会开
                            // ~rows 个线程+等量 ring 预分配)
  workers==0(auto):
    hw<=1                 → 1(单核/hw 探测失败保护)
    rows*cols < 阈值      → 1;阈值两档(一审低③):
                            smooth/rotate kMinPixelsSmooth = 1<<18(512²)
                            nearest      kMinPixelsNearest = 1<<21(行拷贝级
                            成本低一个量级,2M 像素以下不值得起线程)
    否则                  → clamp(min(hw, rows / kMinRowsPerChunk(16)), 1, rows)
```
- **显式 workers≥2 绕过工作量阈值与条带下限,但仍受 rows 与
  kMaxExplicitChunks=64 硬顶约束**:这是「我知道我在干什么」语义,
  专供测试用小图逼出多条带(含 rows<workers 每条带 1 行的极端)与
  未来调用方限流;auto 路径才是生产默认,护栏齐全(设计门一审高①:
  否则一致性测试尺寸低于阈值时恒 1 条带,并行路径零覆盖)。
- `hw` 为参数而非内部读取(一审中②):`hardware_concurrency()` 由执行层
  `parallelForRows` 读取后传入,`hw==0/1`、任意核数的决策全部可离线单测,
  不随 CI 机器漂移。
- 阈值依据:512² Lanczos4 全程 ~3ms,起线程收益已薄;缩略图/小图零负担。
- 决策函数纯、无副作用,单测直接断言;执行层只测数值一致(见 §5)。
- **前台占满取舍**:编辑操作是用户同步等待,worker 数取全部核
  (调用线程算一份),不做「UI 留核」——UI 线程本就阻塞在调用里,
  消息泵已停,留核无受益者。

### 2.5 QImage 跨线程纪律

- worker 内**零 QImage 成员调用**:主线程先取 `out.bits()`(刚构造
  ref==1,不复制)与 `src.constBits()` + 各自 `bytesPerLine()`,worker
  只做 `base + y*bpl` 指针算术。规避对 QImage COW/detach 的一切跨线程
  假设(constScanLine 理论只读安全,统一指针算术更强)。
- 条带互斥覆盖全行域,无重叠写;False sharing 仅条带边界一处 cache
  line,可忽略。
- worker lambda 约定 noexcept(纯算术;违约 std::terminate 即崩即见),
  helper 用 RAII joiner 防 join 泄漏。**一切可失败操作(ring 预分配、
  QImage 构造、AxisPlan/相位表构建)都在主线程并行区之前完成**,worker
  内只剩指针算术与累加,noexcept 约定由结构保证而非自觉(一审中④)。

## 3. 关键接口与边界

公共 API 加尾参(imgkernel 静态库仓内私链,全量重建,无 ABI 面;调用方
源级零改动):

```cpp
// Resample.h — workers: 0=auto(硬件并发) 1=串行 n=显式(测试/调用方限流)
QImage resample(const QImage& premultiplied, const QSize& target, Kernel k,
                int workers = 0);
// Warp.h — 同语义
QImage rotateLanczos(const QImage& straight, double degrees,
                     const QSize& dsize, const QPointF& center,
                     const QPointF& shift, int workers = 0);
// src/ParallelFor.h(内部头,不进 include/ 公共面)
namespace internal {
enum class CostClass { Nearest, Smooth };                // 阈值两档(§2.4)
int plannedChunks(int rows, qint64 cols, int workers,
                  unsigned hw, CostClass c);             // 纯决策,hw 注入可测
void parallelForRows(int rows, int chunks, Fn&& fn);     // fn(y0,y1) noexcept;
}                                                        // hw 读取在此层
```

`plannedChunks` 经公共头 `namespace internal` 再导出声明(或测试目标
加 `src/` include 路径,与现网 KernelMath 处理一致,片 1 定案)。
负值 workers 按 1(串行)防御。

## 4. 分片计划(每片独立提交,TDD)

- **片 1:ParallelFor helper + rotate 并行。**
  `src/ParallelFor.h`(plannedChunks + parallelForRows + RAII joiner)、
  `Warp.cpp` 接入(基址预取 + 条带 lambda)、`rotateLanczos` 加 workers
  参。测试:决策函数全分支;多档 workers 逐位一致;边界(h=1、
  h<workers、1×1);既有 90° 逐位/NaN 防御回归。
- **片 2:resample 三核并行 + 探针留档。**
  `Resample.cpp` smooth8/16 私有 ring 化 + nearest 接入 + workers 参贯通。
  测试:4 kernel × 双位深 × 缩/放 × workers{1,2,3,8} 逐位一致;恒等/
  纯色契约回归;质数尺寸不整除条带。`PerfBenchmarkTest` 加
  `edit/resample-6mp-lanczos4`、`edit/rotate-6mp-45` 信息行(无硬断言,
  CI 抖动);Release 实测补记 `docs/perf`(对照 77/867ms 基线)+
  路线图/A/B 文档遗留项标记完成。

## 5. 测试计划(全部离线纯函数,无 UI/IO 缝)

1. **逐位一致性(核心不变式)**:固定种子噪声+渐变 fixture,
   `QCOMPARE(out(workers=N), out(workers=1))` 全字节。两个档位
   (一审高①:显式 workers 绕过阈值,小图才真跑多条带):
   - **小图显式档**(并行执行正确性的**确定性**覆盖):质数尺寸
     257×131 级 × workers{2,3,8} ——条带不整除、rows<workers(如
     h=3 × workers=8)、条带边界 ring 重复行全部逼出,与真实机器核数
     无关,ctest 常跑快速覆盖;
   - **大图 auto 档**(默认路径烟雾):769×401(308K 像素 > smooth
     阈值 1<<18,质数)× workers=0 与串行逐位对比。**不断言执行层
     chunks>1**(真实 hw 不可控,单核机上 auto 本就该串行,断言会假红
     ——二审低②);多核机上它是真并行对照,单核机上退化为串行自比,
     两者都是有效的行为断言。「该尺寸在 hw≥2 时决策必 >1」由第 2 点
     决策单测(注入 hw)独立锁定。
   rotate 角度集 {15,45,90,237}×expand×双位深,同两档结构。
2. **调度决策**:plannedChunks 全分支断言——阈值下/上(两档 CostClass
   各测)、rows 不足、workers 显式(≥2 绕护栏)/0/1/负、hw∈{0,1,4,64}
   注入(一审中②:hw 为参数,不依赖 CI 机器核数)。
3. **既有回归网定位**(一审中⑤修正):既有 ImgKernelTest fixture 全部
   低于阈值,默认参数下仍走串行——它们守的是「默认参数下小图行为逐位
   不变」;并行正确性由本节 1/2 的新增测试专门覆盖,不依赖既有用例。
4. **性能**:不进 ctest 断言;PerfBenchmarkTest 信息行(nearest 与
   Lanczos4 分开报数,一审低③)+ docs/perf 留档人工对照(既有 A/B 模式)。

## 6. 风险与安全

| 风险 | 缓解 |
|---|---|
| QImage COW 跨线程 detach | worker 零成员调用,主线程预取基址(§2.5) |
| 条带划分错行(漏行/重叠写) | 均匀切分 base+rem 单实现;质数尺寸测试盯防;逐位一致测试兜底 |
| worker 内 bad_alloc → terminate | ring/一切可失败操作主线程预分配(§2.3/§2.5),worker 只剩算术 |
| worker 异常逃逸 terminate | lambda noexcept 由结构保证+RAII joiner 保 join |
| 小图负优化 | auto 路径两档像素阈值,决策函数单测锁死 |
| 一致性测试静默测串行 | 显式 workers 绕护栏确定性逼出多条带;auto 档决策由注入 hw 单测锁定(§5.1/5.2) |
| 显式 workers 资源爆炸 | kMaxExplicitChunks=64 硬顶(二审中①) |
| 与全局池互挤/嵌套 | std::thread 正交,不触任何 Qt 池(§2.1) |
| 数值漂移毁 T11 对照结论 | 逐像素计算序不变→逐位一致,测试硬断言;A/B 表自动继承 |
| 过订阅(未来嵌套并行调用方) | workers 参数留缝;现网调用面均单任务同步,不成立 |

## 7. 验收标准

- 全量 `cmake --build` + 全量 `ctest -C Release` 绿(168 + 新增)。
- 8 核机 Release:6MP rotate 45° ≤250ms(≥3.5×),6MP resize Lanczos4
  ≤25ms(≥3×);24MP rotate 外推 ≤1.5s(预算 3s 兑现且留半)。
- 并行/串行逐位一致测试全绿;既有 168 项无一转红。
- docs/perf 留档 + R1 路线图遗留项闭环标记。
