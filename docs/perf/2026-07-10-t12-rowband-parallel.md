# T12 · resize/rotate 行块并行 · 实测留档

> 设计 `docs/design/T12-rowband-parallel.md`;基线出处
> `docs/perf/2026-07-10-opencv-replacement-ab.md`(T11 A/B,串行标量核)。
> 环境:Release,MSVC x64,20 逻辑核 i7 级台机(与基线同机);
> fixture 12.6MP xorshift 噪声裁 6MP 3000×2000(不可压缩负载);
> 探针 `tPerfBenchmark.exe editKernelScenarios`(3 轮取中位,串行/auto 成对)。

## 实测(6MP,2026-07-10)

| 场景 | 串行 workers=1 | auto workers=0 | 加速 | T11 基线(渐变) |
|---|---|---|---|---|
| resample Lanczos4 →50% | 80.8 ms | **12.1 ms** | **6.7×** | 77 ms |
| resample Nearest →50% | 1.9 ms | 1.8 ms | 1×(阈值下串行) | — |
| rotateLanczos 45° expand | 879.7 ms | **122.9 ms** | **7.2×** | 867 ms |

- 串行列与 T11 基线吻合(80.8/77、879.7/867;渐变→噪声 fixture 的差异
  在轮间波动内),对照口径成立。
- **Nearest auto 走串行是设计行为**:输出 1500×1000=1.5M 像素低于
  nearest 档 2^21 阈值(行拷贝级成本起线程不值,设计 §2.4/一审低③),
  1.9→1.8ms 证明阈值无负优化。
- 加速比 6.7×/7.2× 未随 20 核线性——条带数受 `rows/16` 下限与内存带宽
  制约(resample 输出 1000 行→最多 62 条带但带宽先饱和;rotate 3536 行
  →220 上限,实际 hw=20 封顶),符合标量核并行的预期形态。

## 验收对照(设计 §7,8 核线)

| 验收项 | 线 | 实测 | 判定 |
|---|---|---|---|
| 6MP rotate 45° | ≤250 ms(≥3.5×) | 122.9 ms(7.2×) | ✅ 余量 2× |
| 6MP resize Lanczos4 | ≤25 ms(≥3×) | 12.1 ms(6.7×) | ✅ 余量 2× |
| 24MP rotate 外推 | ≤1.5 s | ≈0.5 s(线性外推) | ✅ T11 预算 ≤3s 兑现且留 5/6 |
| 并行/串行逐位一致 | 测试硬断言 | ImgKernel 34 用例全绿 | ✅ |

T11 遗留性能项(resize 11×/rotate 17.7× 差距的并行部分)就此收口;
与 cv 残余差距为 SIMD 项(resize 12.1 vs 7ms、rotate 122.9 vs 49ms),
属非目标(设计 §1.3),无后续立项计划——绝对值已进交互可感知阈内。
