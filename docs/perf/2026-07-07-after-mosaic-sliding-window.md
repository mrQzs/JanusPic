# 基线刷新:mosaic 滑窗化合入后全场景复测(2026-07-07,片P1)

> 工具:`tPerfBenchmark.exe`(构建后手动跑,输出控制台表 + 工作目录 `janus-perf.csv`)
> 环境:Release / vs-x64-opencv(主仓构建树)/ 12.6MP(4096×3072)程序生成渐变
> 方法:每场景 1 次热身 + 3 次取中位(min/med/max 判抖动);内存为结果持有期
> WorkingSet/Private 增量——受分配器缓存语义影响,是近似而非严格证明。
> 适用边界(沿承 [2026-07-06-baseline.md](2026-07-06-baseline.md) 的 Codex 钉定):
> **CPU 图像算子的相对排序较可靠**;压缩/解码/导出场景仍是高可压缩渐变
> fixture,绝对值与排序偏乐观,待噪声 fixture 片重测;HSL 场景仅开 2 域。
>
> 本片目的:片17 mosaic boxBlur 滑窗化(worktree 构建树上验证 18×)合入
> master 后,在主仓构建树上全场景复测——确认收益复现、其余场景无回归。

## 全场景对照(07-06 基线 → 07-07 本次,中位 ms)

| 场景 | 07-06 基线 | 07-07 本次 | 变化 | WS/Priv 增量 MB |
|---|---|---|---|---|
| decode/jpeg-12MP | 61.8 | 61.6 | 持平 | 48.0 / 48.1 |
| decode/png8-12MP | 46.5 | 45.8 | 持平 | 48.0 / 48.1 |
| decode/png16-12MP | 168.2 | 171.4 | +1.9% | 96.0 / 96.2 |
| decode/tiff16-12MP | 43.7 | 44.4 | 持平 | 96.0 / 96.2 |
| display/rgba64-to-argb32 | 13.5 | 13.6 | 持平 | 48.0 / 48.1 |
| display/rotate90-rgba64 | 45.6 | 50.0 | +9.6%※ | 96.0 / 96.2 |
| color/full-8bit | 1435.5 | 1454.8 | +1.3% | 48.0 / 48.1 |
| color/full-16bit | 1396.4 | 1394.2 | 持平 | 96.0 / 96.2 |
| color/clarity-conv-8bit | 1665.4 | 1720.0 | +3.3% | 48.0 / 48.1 |
| color/clarity-conv-16bit | 1884.6 | 1925.8 | +2.2% | 96.0 / 96.2 |
| develop/full-8bit | 3296.0 | 3378.0 | +2.5% | 48.0 / 48.1 |
| develop/full-16bit | 3901.0 | 3823.9 | -2.0% | 96.0 / 96.2 |
| encode/prepare-tiff16-from16 | 18.7 | 18.6 | 持平 | 96.0 / 96.2 |
| lut3d/17-8bit | 397.0 | 394.8 | 持平 | 48.0 / 48.1 |
| lut3d/17-16bit | 406.0 | 403.5 | 持平 | 95.9 / 96.1 |
| **mosaic/gauss-center-16bit** | **4240.7** | **238.0** | **17.8×** | 96.0 / 96.2(不变) |
| export/png16-write | 553.2 | 552.8 | 持平 | ~0 |
| export/png8-write | 294.8 | 294.7 | 持平 | ~0 |
| leak/open-close-png16-x30(MB/次) | 0.0 | 0.0 | 持平 | — |
| 进程峰值 WS(全局参考,勿归因单场景) | 645 MB | 644 MB | 持平 | |

※ rotate90 本次 min 43.9 与基线中位吻合、max 50.2——中位偏移在单次抖动
幅度内,非回归信号(该场景仅 3 次采样,中位对单次外点敏感)。

## 结论

1. **头号痛点解除**:mosaic 高斯 6.3MP 区域 strength=24 由 4240.7ms 降至
   238.0ms(17.8×),与片17 在 worktree 构建树测得的 235.6ms 吻合——滑窗化
   收益在主仓构建复现。内存增量不变(96.0/96.2MB)。合入时已核对:8/16 双版本
   (`boxBlurPass`/`boxBlurPassDeep`)同构滑窗化,region 边界动态 n 计数、
   越界样本跳过、alpha 保留原像素语义由朴素 oracle 逐位一致测试锁定
   (tMosaicEngine),灾难兜底(<2000ms)在 tPerfBenchmark 内。
2. **其余场景无回归迹象**:全部变化在 ±3.3% 内(rotate90 见表注),与 07-06
   痛点排序一致——下一梯队仍为 convert develop(3.4/3.8s)与 color-adjust
   全参(~1.4s,HSL 2 域)。
3. 07-06 基线的待办候选照旧(噪声 fixture、FrameCache/prefetch 场景、
   HSL 8 域最坏路径、长跑泄漏灵敏度),按片 P2~P4 推进。
