# TIFF `IImageSource`（切片 6）实现设计
> 状态：自驱设计，2026-05-27
> 上游：PRD §4.1 `FR-IO-2` 大尺寸 TIFF（多页/瓦片/Strip/金字塔）
> 前序：切片 5 已完成 OpenCV `imdecode` 兜底；libtiff 已在 CMake 中可发现
> 范围：内核 I/O 地基，把 libtiff 从“库接线”推进为真实 `IImageSource`

## 1. 目标

当前内核 I/O 已有 `QtImageSource` 与可选 `OpenCvImageSource`，但 TIFF 仍停留在 CMake 找库阶段。本切片新增 `TiffImageSource`：

- 默认构建中自动启用（只要本地 `3rdparty/libtiff` 可找到）。
- `CoreContext::registerBuiltinImageSources()` 注册 `TiffImageSource`，优先级高于 Qt/OpenCV。
- 支持 `.tif/.tiff` 与 TIFF/BigTIFF magic 识别。
- 支持单页 TIFF 打开，以及多页 TIFF 的 `frameCount()` / `readFrame(index)`。
- 运行时复制 `tiff.dll` 及其压缩依赖，避免“编译过、运行缺 DLL”。

## 2. 范围

### In
- `core/src/TiffImageSource.*`
- CMake 链接 `TIFF::tiff`，复制 `tiff.dll/zlib.dll/jpeg62.dll/zstd.dll`
- 条件测试 `TiffImageSourceTest`
- PRD/架构状态更新

### Out
- 不做瓦片/金字塔按需读取。
- 不做 16/32-bit 源精度保留；当前用 libtiff RGBA raster 路径转为显示用 `QImage`。
- 不扩展 `IDocumentSession` 的当前页/帧导航；多页能力先暴露在 `IImageStream`。
- 不做 OME-TIFF 元数据、BigTIFF 超大图性能路径。

## 3. 设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 解码 API | `TIFFReadRGBAImageOriented(..., ORIENTATION_TOPLEFT)` | 先取得稳定显示级 RGBA 路径，统一方向，覆盖 strip/tile 编码的基础读取 |
| D2 优先级 | `TiffImageSource::priority() == 20` | TIFF 专用源优先于 Qt/OpenCV，避免低能力 fallback 抢先 |
| D3 路径 API | Windows 使用 `TIFFOpenW` | 支持中文/非 ASCII 路径 |
| D4 大图保护 | RGBA 临时缓冲限制 1 GiB | 当前不是瓦片流式切片，必须避免一次性解码超大图导致内存爆炸 |
| D5 Debug 链接 | CMake 将 Debug 映射到 Release import target | 本地 libtiff 只提供 Release 预编译 DLL/import lib |

## 4. 验收标准

1. 默认配置构建通过，`TiffImageSource` 被编译进 `janus-core`。
2. 默认配置 ctest 全量通过，并新增 `TiffImageSourceTest`。
3. OpenCV 配置下 TIFF 和 OpenCV source 共存，ctest 全量通过。
4. 测试覆盖 source 注册、单页 TIFF 解码、多页 TIFF 帧数与 `readFrame(index)`。
5. PRD/架构文档说明当前 TIFF 已支持显示级 source，同时标明瓦片/金字塔/精度保留仍待后续。
