# TIFF `IImageSource`（切片 6）Implementation Plan

**Goal:** 给内核 I/O 增加 libtiff-backed `TiffImageSource`，让 TIFF 从“CMake 已接线”进入“可真实打开/可测试”的状态。
**Architecture:** `janus-core` 条件编译并注册 `TiffImageSource`；使用 libtiff 读取单页/多页 TIFF，返回显示级 `QImage`；CMake 复制 libtiff 运行时依赖。设计见 `docs/superpowers/specs/2026-05-27-tiff-image-source-design.md`。
**Tech Stack:** C++20 / Qt 6.10.1 / libtiff 4.x / Qt Test / CMake。

---

## 文件结构总览

**新增**
- `core/src/TiffImageSource.h`
- `core/src/TiffImageSource.cpp`
- `tests/TiffImageSourceTest.cpp`

**修改**
- `cmake/JanusThirdParty.cmake`
- `core/CMakeLists.txt`
- `core/src/CoreContext.cpp`
- `tests/CMakeLists.txt`
- `docs/PRD-产品需求文档.md`
- `docs/技术架构文档.md`

---

## Task 1: CMake 接入运行时

- 将 `TIFF::tiff` 的 Debug/RelWithDebInfo/MinSizeRel 映射到 Release import target。
- 生成 `JANUS_TIFF_RUNTIME_DLLS`，包含 `tiff.dll`、`zlib.dll`、`jpeg62.dll`、`zstd.dll`。
- `janus-core` 在 `JANUS_HAS_TIFF` 时链接 `TIFF::tiff`，定义 `JANUS_HAS_TIFF=1`，post-build 复制运行时 DLL。

## Task 2: 实现 `TiffImageSource`

- `canHandle()` 支持 `.tif/.tiff` 以及 TIFF/BigTIFF magic。
- `open()` 用 `TIFFOpenW`/`TIFFOpen` 打开文件，读取首帧尺寸和目录数量。
- `TiffImageStream::frameCount()` 返回目录数；`readFrame(index)` 通过 `TIFFSetDirectory()` 解码指定页。
- 解码使用 `TIFFReadRGBAImageOriented(..., ORIENTATION_TOPLEFT)`，输出独立内存 `QImage`。
- 加入 1 GiB RGBA 临时缓冲保护，超出当前显示级路径能力时失败返回空图。

## Task 3: 注册与测试

- `CoreContext::registerBuiltinImageSources()` 在 `JANUS_HAS_TIFF` 时注册 `TiffImageSource`。
- 新增 `TiffImageSourceTest`：
  - 验证 source 注册与优先级高于 Qt。
  - 用 libtiff 写单页 RGB TIFF，验证尺寸/颜色。
  - 用 libtiff 写两页 TIFF，验证 `frameCount()` 和 `readFrame()`。

## Task 4: 文档与验证

- 更新 PRD `FR-IO-2` 和当前切片进度。
- 更新技术架构文档的 source 列表、测试数量、依赖状态和演进路线。
- 验证：
  - `cmake --build build/vs-x64 --config Debug`
  - `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`
  - `cmake --build build/vs-x64-opencv --config Debug`
  - `ctest --test-dir build/vs-x64-opencv -C Debug --output-on-failure`

## 验收标准

- 默认配置全量测试通过。
- OpenCV 配置全量测试通过。
- `ImageSourceRegistry::sourceNames()` 包含 `TiffImageSource`。
- 单页和多页 TIFF 均可通过 `IImageSourceRegistry::open()` 打开。
- 文档明确标注瓦片/金字塔/源精度保留仍是后续切片。
