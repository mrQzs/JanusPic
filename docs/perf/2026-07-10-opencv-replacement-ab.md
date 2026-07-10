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

## 待补(后续片实测追加)

- 片 5 kmeans(中心 ΔE 最优匹配 + 占比偏差 <2pp,cv 侧固定 theRNG)
- 片 6 CLAHE(≥30dB + L 直方图相关 ≥0.98)
- 片 7 Retinex(相关 ≥0.98,全图/裁边两项,≥512² fixture)
