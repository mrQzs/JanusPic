# RAW `IImageSource`（切片 7）实现设计
> 状态：自驱设计，2026-05-27
> 上游：PRD §4.1 `FR-IO-3` 相机 RAW（10+ 主流）
> 前序：切片 6 已完成 TIFF 显示级解码；LibRaw 已在本地 `3rdparty/libraw` 可发现
> 范围：内核 I/O 地基，把 LibRaw 从“库接线”推进为可注册、可运行时部署的 RAW embedded preview source

## 1. 目标

当前内核 I/O 已有 `QtImageSource`、`TiffImageSource` 与可选 `OpenCvImageSource`，但 RAW 仍停留在 CMake 找库阶段。本切片新增 `RawImageSource`：

- 默认构建中自动启用（只要本地 `3rdparty/libraw` 可找到）。
- `CoreContext::registerBuiltinImageSources()` 注册 `RawImageSource`，优先级高于 Qt/OpenCV，低于 TIFF 专用源。
- 支持主流 RAW 扩展名识别，包括 CR2/CR3/NEF/ARW/DNG/RW2/RAF/ORF 等。
- 使用 LibRaw `unpack_thumb()` + `dcraw_make_mem_thumb()` 读取相机内嵌预览图。
- 支持 JPEG 和 8-bit bitmap thumbnail 输出到显示级 `QImage`。
- 运行时复制 `raw_r.dll` 及其直接依赖，避免“编译过、运行缺 DLL”。

## 2. 范围

### In
- `core/src/RawImageSource.*`
- CMake 将 `janus::libraw` 建模为 shared imported target，并复制 `raw_r.dll/lcms2-2.dll/zlib1.dll`
- 条件测试 `RawImageSourceTest`
- PRD/架构状态更新

### Out
- 不做完整 RAW demosaic。
- 不做相机色彩矩阵、白平衡、曝光、降噪或色彩管理。
- 不做 10/12/14/16-bit 源精度保留；高精度路径后续由 `PrecisionImageBuffer` 承接。
- 不伪造真实 RAW 样本测试；当前仓库没有本地 RAW fixture，真实相机样本验收后续补。

## 3. 设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 解码路径 | LibRaw embedded thumbnail | 与 PRD 的默认 embedded preview 一致，能先建立 RAW 打开闭环，避免在缺少真实样本时过早实现完整 demosaic |
| D2 优先级 | `RawImageSource::priority() == 10` | 高于 Qt/OpenCV fallback，低于 TIFF 专用源，保持格式专用源优先 |
| D3 格式识别 | 扩展名识别 | RAW magic/header 差异大且相机厂商格式多，本切片先用扩展名建立可靠分发 |
| D4 路径 API | Windows 使用 `LibRaw::open_file(wchar_t*)` | 支持中文/非 ASCII 路径 |
| D5 运行时依赖 | 复制 `raw_r.dll/lcms2-2.dll/zlib1.dll` | `dumpbin /dependents raw_r.dll` 确认直接依赖为 lcms2 与 zlib1（系统/VC runtime 除外） |

## 4. 验收标准

1. 默认配置构建通过，`RawImageSource` 被编译进 `janus-core`。
2. 默认配置 ctest 全量通过，并新增 `RawImageSourceTest`。
3. OpenCV 配置下 RAW、TIFF 和 OpenCV source 共存，ctest 全量通过。
4. 测试覆盖 source 注册、常见 RAW 扩展名暴露、损坏 RAW 文件失败且不被 fallback 误打开。
5. PRD/架构文档说明当前 RAW 已支持 LibRaw embedded preview source，同时标明完整 demosaic/色彩/真实样本验收仍待后续。

