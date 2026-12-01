# H2: ConvertEngine develop 浮点核 float 化与并行优化（2026-12-01）

> 工具：`tPerfBenchmark.exe`（`ci-vs-x64` Release，12.6 MP `4096×3072`，3 样本中位，同机同夹具）
> 对应条目：[遗留任务清单 H2](../遗留任务清单.md) / [07-07 优化评估](2026-07-07-optimization-eval.md)

## 1. 根因分析

1. **7 阶段主循环**：原实现逐像素 `float → double → float` 转换，内层循环存在重复除法（`1 / (1 - dzBlack)`、`smoothstep` 跨度除、`/100.0`）和分支，且单线程执行。
2. **盒式模糊垂直阶段缓存抖动**：`boxBlur` / `boxBlurDeep` 垂直阶段按 `for (x) for (y)` 跨行跳跃访问 48–96 MB 图像（每像素跨步 16–32 KB），在 12.6 MP 下触发数亿次 L1/L2 缓存缺失，实际是 `develop/full-*`（开启 `lumaNR`/`chromaNR`）的另一主要耗时项。

## 2. 优化内容（[ConvertEngine.cpp](../../plugins/convert/src/ConvertEngine.cpp)）

- **保持 D3 唯一浮点核**：8-bit（`ARGB32`）与 16-bit（`RGBA64`）继续共用同一 `float` 7 阶段算子与降噪混合算子，位深适配仅在两端。
- **系数外提与乘数合并**：白平衡增益与曝光乘法合并为单次乘法；去雾除法预计算为倒数；对比度改写为 FMA 形式 `c * contrastF + contrastBias`；`smoothstep` 跨度改预计算倒数。
- **行主序缓存友好盒式模糊**：垂直阶段改为按列条带切分 + 预分配累加行 + 行主序扫描，与原实现**逐位一致**，彻底消除跨行跳跃缓存缺失。
- **行/列条带并行**：沿用 `T12` 范式（`std::thread` + RAII joiner + `janus::base::nestedWorkerLimit()`，阈值 `>= 512²` 像素；主线程预先 `bits()` detach，工作线程零 `QImage` 调用、零堆分配）。

## 3. 优化前后对照（12.6 MP `4096×3072`，中位 ms）

| 场景 | 优化前 | 优化后 | 加速比 / 降幅 |
|---|---:|---:|---:|
| `develop/full-8bit` | 9,525.7 ms | **432.4 ms** | **22.0×（-95.5%）** |
| `develop/full-16bit` | 13,909.7 ms | **460.7 ms** | **30.2×（-96.7%）** |

## 4. 精度与回归验证

- [ConvertEngineTest.cpp](../../tests/ConvertEngineTest.cpp) 全套通过：
  - `mainLoopGoldenAgainstScalarReference`：全 256 灰阶对比独立标量 `double` 参考误差 `<= ±1`；
  - `mainLoopDeepAgreesWithShallowWithinOne`：8/16 位深同图冲洗误差 `<= ±1`；
  - 新增 `parallelFloatKernelAgreesAcrossBandsAndBoundarySizes`：锁定 600×500（越过 512² 并行阈值）跨条带 8/16 一致性、alpha 保真、1×1 / 2×3 / 7×1 极小边界尺寸及 `NaN`/`±Inf` 非有限参数防御。
