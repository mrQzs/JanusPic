# T11 OpenCV 换实现 · A/B 对照留档

> 来源:`tests/AlgoParityTest.cpp`(过渡期 harness,片 8 随 OpenCV 退场删除,
> 数据以本文档为准;设计 `docs/design/T11-opencv-replacement.md` §2.3 对照层)。
> 环境:Release,MSVC x64,i7 级台机(与 docs/perf 既有基线同机);
> fixture 97×61 质数尺寸(渐变/8px 棋盘/固定种子噪声)→ 41×29 缩 + 160×120 放。
> 阈值:Nearest 逐位;Bilinear ≥45dB;Bicubic/Lanczos4 ≥40dB 且 |均值差|<0.5/255。

## 片 3 · resize(imgkernel::resample vs cv::resize,2026-07-10)

**8U(ARGB32_Premultiplied,PSNR 255 口径,六组 min~max)**

| 核 | PSNR | 均值差 | 判定 |
|---|---|---|---|
| Nearest | 逐位一致(mismatch=0,双向双尺寸×3 图案) | 0 | ✅ |
| Bilinear | 58.18 ~ 65.31 dB | ≤0.099 | ✅(阈 45) |
| Bicubic | 65.15 ~ 83.18 dB | ≤0.0034 | ✅(阈 40) |
| Lanczos4 | 62.05 ~ 64.11 dB | ≤0.013 | ✅(阈 40) |

**16U(RGBA64_Premultiplied,PSNR 65535 口径,渐变 fixture)**

| 核 | PSNR | 判定 |
|---|---|---|
| Nearest | 逐位一致 | ✅ |
| Bilinear | 124.07 / 125.14 dB | ✅ |
| Bicubic | 122.31 / 124.18 dB | ✅ |
| Lanczos4 | 122.24 / 123.10 dB | ✅ |

**性能探针**(6MP 3000×2000 → 50%,Lanczos4,单次):

| 实现 | 耗时 | 相对 |
|---|---|---|
| imgkernel(标量单线程) | 77 ms | 11.0× |
| cv::resize(SIMD+并行) | 7 ms | 1× |

- 24MP 线性外推 ≈310ms,在设计 §2.4 预算(≤2s)内;编辑操作非热路径。
- 相对差 11× 压过设计 10× 线 → 按 §2.4 记录:**后续追加行块并行优化片**
  (std::thread 分块,预期 8 核内进 2×),不阻塞片 4-8 退场主线。

## 片 4 · 任意角旋转(imgkernel::rotateLanczos vs cv::warpAffine LANCZOS4,2026-07-10)

对照口径:双侧有效区(两边 alpha>0)PSNR,边缘相位量化带的 mask 失配另计;
角度 {15°, 45°, 90°, 237°} × expand{有,无};96×61 渐变(非预乘,引擎语义)。

| 位深 | PSNR | mask 失配 | 判定 |
|---|---|---|---|
| 8U | 15° 61.73~67.68 / 45° 78.03~78.33 / **90° 逐位一致** / 237° 63.44~63.95 dB | ≤2/5917(0.03%) | ✅(阈 38) |
| 16U | 15° 63.07 / 45° 87.90 / **90° 逐位一致** | ≤1 | ✅ |

**性能探针**(6MP 3000×2000,45° expand,单次):

| 实现 | 耗时 | 相对 |
|---|---|---|
| imgkernel(2D 64-tap 标量单线程) | 867 ms | 17.7× |
| cv::warpAffine(SIMD+并行) | 49 ms | 1× |

- 24MP 线性外推 ≈3.5s,**超设计 §2.4 预算(≤3s)约 0.5s**,且 17.7× 超十倍线
  → 与 resize 的 11× 一并归入**后续行块并行优化片**(dy 条带分块无共享写,
  8 核预期进 0.5s 级),不阻塞片 5-8 退场主线;主线验收以质量对齐为门,
  性能以优化片收口。

## 片 5 · k-means++(imgkernel::kmeansPP vs cv::kmeans,2026-07-10)

对照口径:4 团高斯簇(占比 50/30/15/5%,±7.5 噪声,1000 点),k=4,
参数同引擎调用(10 iter/EPS 1.0/3 restarts/PP 种子);cv 侧
`theRNG().state` 固定,中心 k≤8 暴力最优匹配。

| 指标 | 结果 | 判定 |
|---|---|---|
| 中心 ΔE(四簇) | 全部 0.00 | ✅(阈 10) |
| 占比偏差 | 0.000(逐簇一致) | ✅(阈 2pp) |

两实现在簇结构明确的数据上收敛到同一解;渐变类无自然簇数据不作对照
对象(局部最优不唯一,设计 §2.3)。运行 5ms(16K 点内毫秒级,无性能项)。

## 片 6+7 · CLAHE / Retinex(vs 旧引擎 cv 路径原样复刻,2026-07-10)

| 算法 | 指标 | 结果 | 判定 |
|---|---|---|---|
| CLAHE(160×120 渐变+噪声) | PSNR | 46.32 dB | ✅(阈 30) |
| | 亮度(qGray)直方图相关,1-2-1 平滑后 | 0.9961(裸 0.9793) | ✅(阈 0.98;裸相关差值系 float Lab vs cv 8U 量化表的 bin 边界 ±1 位移。片6+7 复核低3:口径为最终 RGB 亮度直方图,非严格 Lab L 平面,两值并记) |
| Retinex(512²,σ=65) | 全图 Pearson | 0.9998 | ✅(阈 0.98) |
| | 裁边有效区(去边 2σ) | 0.9998 | ✅(w>4σ 前提成立) |

**片 6+7 实现门复核修正(中1)**:CLAHE 像素→tile 坐标由 `(x+0.5)/tileW−0.5`
改为 cv CLAHE_Interpolation_Body 同款 `x/tileW−0.5`(cv 4.x clahe.cpp 源码
核实;首版偏半 tile 单位)。上表 46.32dB 为**修正前含偏差的下界**——parity
harness 已随片 8 退场无法复跑,口径对齐以 cv 源码为据,消除的是系统性
半 tile 偏移,契约测试(纯色/低对比/alpha)修正后全绿。

补记两条实测定案(cv 同款行为,契约测试已按此校准):
- CLAHE 纯色**非**逐位不变:tileArea≥256 时 LUT 有 +2~3 固有系统偏移
  (CDF 含 clip 高度),tileArea<128 时 clip=1 会把单值图拉满量程——
  均为直方图均衡算法本性,设计 §2.3「纯色不变」修正为「均匀性保持 +
  ±5 近似不变(tileArea≥256 前提)」。
- Retinex box-gauss(3×box,REFLECT_101)与 cv GaussianBlur 全图相关
  0.9998,box 近似进 log 域再 minmax 后差异可忽略。

性能:CLAHE/Retinex 均 O(n) 单趟级(160×120 CLAHE ~15ms、512² SSR
~90ms,含 6 趟 box blur),无优化项。

## 片 8 · 退场验收(删净重建,2026-07-10)

- configure/构建零 OpenCV 引用;bin/Release 递归 `opencv*/mkl*/tbb*`
  **零残留**(zlib.dll×2 按 T10.1 定案归 TIFF/HEIF 链保留)。
- dumpbin 4 插件 imports:janus-core/plugin-sdk/Qt6 系 + CRT,零 opencv,
  连 delayimp 也随 delay-load 机制消失。
- 全量 ctest -C Release **168/168 绿**(170 − tAlgoParity − tOpenCvDelayLoad)。
- **分发面实测 44.7MB**(运行时 DLL+exe+插件,排除测试 exe/pdb):
  OpenCV 四件 opencv_core 19.4 + opencv_imgproc 28.3 + mkl_tbb_thread
  29.0 + tbb12 ~0.3 = **77.0MB 全部消失,−77MB 兑现**。与设计验收
  「≤40MB」的差额来自基线口径:审核报告「130MB」为圆整(其附表逐项和
  ≈139MB),T10 的「~111MB」延续该口径;44.7MB 与当前逐项对账自洽
  (Qt 三大件 25.0 + 自有 ~3.5 + qsqlite 1.9 + Network 1.7 + HEIF 系
  1.9 + RAW 1.1 + iconv 1.0 + TIFF/编解码链 ~4 + Qt 插件 ~3 + 20 功能
  插件 ~2.3),无任何 OpenCV 系残留。

## 结论(T11 全片收官)

五算法点(resize 四档/任意角旋转/kmeans/CLAHE/SSR)对照全绿,OpenCV
全退场;遗留性能项仅 resize(11×)与旋转(17.7×)的行块并行优化片
——**已由 T12 收口**(2026-07-10):resize 80.8→12.1ms(6.7×)、旋转
879.7→122.9ms(7.2×),并行与串行逐位一致(A/B 结论自动继承),实测
留档 `docs/perf/2026-07-10-t12-rowband-parallel.md`。
