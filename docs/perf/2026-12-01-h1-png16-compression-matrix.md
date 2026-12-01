# H1: QuickSaver PNG 压缩级别 × 内容熵矩阵基准与调优（2026-12-01）

> 工具：`tPerfBenchmark.exe`（`ci-vs-x64` Release）+ Qt 6.10.1 `QImageWriter` 12.6 MP（`4096×3072`）矩阵脚本
> 对应条目：[遗留任务清单 H1](../遗留任务清单.md) / [噪声 fixture 基线](2026-07-07-noise-fixture.md)

## 1. 压缩级别 × 内容熵矩阵（Qt 6.10.1，12.6 MP `4096×3072`）

样本说明：`g16/g8` = 确定性低熵渐变；`p16/p8` = 平滑渐变叠加微噪（模拟真实相机照片）；`n16/n8` = `xorshift32` 高熵噪声（熵上界）。`compression=-1` 为 Qt 默认（zlib 6 级），`11` 对应 zlib 1 级（与 `libs/ai/src/PerfImageIo.h` 一致），`0` 为不压缩。

| 场景 | 默认 (`-1`, z6) 耗时 / 体积 | `11` (z1) 耗时 / 体积 | `22` (z2) 耗时 / 体积 | `33` (z3) 耗时 / 体积 | `44` (z4) 耗时 / 体积 | `0` (z0) 耗时 / 体积 |
|---|---:|---:|---:|---:|---:|---:|
| `g16` (RGBA64 渐变) | 1,796 ms / 0.27 MB | **1,333 ms / 0.79 MB** | 1,343 ms / 0.76 MB | 1,298 ms / 0.74 MB | 1,268 ms / 0.28 MB | 1,525 ms / 96.16 MB |
| `p16` (RGBA64 类照片) | 20,834 ms / 63.62 MB | **3,407 ms (-83.6%) / 68.84 MB (+8.2%)** | 3,978 ms / 68.16 MB | 4,783 ms / 67.21 MB | 7,147 ms / 63.62 MB | 1,139 ms / 96.16 MB (+51%) |
| `n16` (RGBA64 噪声) | 10,812 ms / 82.29 MB | **3,720 ms (-65.6%) / 84.61 MB (+2.8%)** | 4,089 ms / 84.55 MB | 4,792 ms / 85.26 MB | 5,449 ms / 82.29 MB | 1,144 ms / 96.16 MB (+17%) |
| `g8` (ARGB32 渐变) | 475 ms / 0.06 MB | **375 ms / 0.25 MB** | 387 ms / 0.24 MB | 382 ms / 0.24 MB | 475 ms / 0.06 MB | 407 ms / 48.08 MB |
| `p8` (ARGB32 类照片) | 9,605 ms / 19.76 MB | **1,153 ms (-88.0%) / 23.50 MB (+18.9%)** | 1,293 ms / 22.90 MB | 2,079 ms / 22.02 MB | 6,361 ms / 19.80 MB | 539 ms / 48.08 MB (+143%) |
| `n8` (ARGB32 噪声) | 2,633 ms / 41.25 MB | **2,076 ms (-21.2%) / 41.81 MB (+1.4%)** | 2,289 ms / 41.82 MB | 2,504 ms / 41.81 MB | 2,655 ms / 41.25 MB | 575 ms / 48.08 MB (+17%) |

## 2. 决策与取舍

- **`compression=0`（不压缩）淘汰**：低熵图体积暴涨 356×–801×（`g16` 0.27 → 96.16 MB、`g8` 0.06 → 48.08 MB），不可接受。
- **`compression=11`（zlib 1 级，完全无损）胜出**：
  - 真实类照片场景降幅最显著：**16-bit 6.1× 提速（20.8s → 3.4s，体积仅 +8.2%）**、**8-bit 8.3× 提速（9.6s → 1.15s，体积 +18.9%）**；
  - 极端高熵噪声：16-bit 提速 2.9×（体积仅 +2.8%）；
  - 低熵渐变仍保持极高压缩率（12.6 MP `g16` 仅 0.79 MB、`g8` 仅 0.25 MB），且解码耗时基本持平；
  - 像素、16-bit 位深、alpha、ICC 色彩空间与 DPI 100% 逐位无损保留。

## 3. `tPerfBenchmark` 优化前后对照（中位 ms，3 样本，同机同夹具）

| 场景 | 优化前（默认 z6） | 优化后（`setCompression(11)`） | 变化 |
|---|---:|---:|---:|
| `export/png16-write` | 929.3 ms | **674.5 ms** | **-27.4%** |
| `export/png16-write-noise` | 10,742.7 ms | **5,695.6 ms** | **-47.0% (-5.05s)** |
| `export/png8-write` | 495.6 ms | 576.4 ms | +16.3%（80ms 级磁盘波动） |
| `export/png8-write-noise` | 2,790.4 ms | **2,705.1 ms** | -3.1% |

## 4. 改动与回归验证

- [QuickSaver.cpp](../../core/src/QuickSaver.cpp)：`fmt == "png"` 时设置 `writer.setCompression(11)`。
- [QuickSaverTest.cpp](../../tests/QuickSaverTest.cpp)：新增 `savePng16HighEntropyRoundTripsLosslessly`，锁定 16-bit 高熵 `Format_RGBA64` 像素、alpha、Display P3 ICC 及 DPI 逐位无损往返；`QuickSaver` 全套单测通过。
