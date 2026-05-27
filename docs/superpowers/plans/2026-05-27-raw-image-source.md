# RAW `IImageSource`（切片 7）Implementation Plan

**Goal:** 给内核 I/O 增加 LibRaw-backed `RawImageSource`，让 RAW 从“CMake 已接线”进入“可注册、可部署、可打开 embedded preview”的状态。
**Architecture:** `janus-core` 条件编译并注册 `RawImageSource`；使用 LibRaw 读取 embedded thumbnail，返回显示级 `QImage`；CMake 复制 LibRaw 运行时依赖。设计见 `docs/superpowers/specs/2026-05-27-raw-image-source-design.md`。
**Tech Stack:** C++20 / Qt 6.10.1 / LibRaw 0.21.x / Qt Test / CMake。

---

## 文件结构总览

**新增**
- `core/src/RawImageSource.h`
- `core/src/RawImageSource.cpp`
- `tests/RawImageSourceTest.cpp`

**修改**
- `cmake/JanusThirdParty.cmake`
- `core/CMakeLists.txt`
- `core/src/CoreContext.cpp`
- `tests/CMakeLists.txt`
- `docs/PRD-产品需求文档.md`
- `docs/技术架构文档.md`

---

## Task 1: CMake 接入运行时

- 将 `janus::libraw` 从 `UNKNOWN IMPORTED` 调整为 `SHARED IMPORTED`。
- 设置 `IMPORTED_IMPLIB` 指向 `raw_r.lib`，`IMPORTED_LOCATION` 指向 `raw_r.dll`。
- 生成 `JANUS_LIBRAW_RUNTIME_DLLS`，包含 `raw_r.dll`、`lcms2-2.dll`、`zlib1.dll`。
- `janus-core` 在 `JANUS_HAS_LIBRAW` 时链接 `janus::libraw`，定义 `JANUS_HAS_LIBRAW=1`，post-build 复制运行时 DLL。

## Task 2: 实现 `RawImageSource`

- `canHandle()` 支持常见 RAW 扩展名：`cr2/cr3/nef/arw/dng/rw2/raf/orf` 等。
- `open()` 用 LibRaw 打开文件，Windows 走 wide path。
- 使用 `unpack_thumb()` + `dcraw_make_mem_thumb()` 解码 embedded thumbnail。
- JPEG thumbnail 走 `QImage::fromData(..., "JPG")`。
- 8-bit bitmap thumbnail 支持 1/3/4 通道，分别转换为 `Format_Grayscale8`、`Format_RGB888`、`Format_RGBA8888`。
- 不做完整 demosaic，不声明源精度保留。

## Task 3: 注册与测试

- `CoreContext::registerBuiltinImageSources()` 在 `JANUS_HAS_LIBRAW` 时注册 `RawImageSource`。
- 新增 `RawImageSourceTest`：
  - 验证 source 注册，且优先级高于 Qt。
  - 验证常见 RAW 扩展名出现在 registry。
  - 写入损坏 `.cr2` 文件，验证 registry 打开失败，避免 fallback 误报成功。

## Task 4: 文档与验证

- 更新 PRD `FR-IO-3` 和当前切片进度。
- 更新技术架构文档的 source 列表、测试数量、依赖状态和演进路线。
- 验证：
  - `cmake --build build/vs-x64 --config Debug`
  - `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`
  - `cmake --build build/vs-x64-opencv --config Debug`
  - `ctest --test-dir build/vs-x64-opencv -C Debug --output-on-failure`

## 验收标准

- 默认配置全量测试通过。
- OpenCV 配置全量测试通过。
- `ImageSourceRegistry::sourceNames()` 包含 `RawImageSource`。
- RAW 常见扩展名通过 `IImageSourceRegistry::supportedExtensions()` 暴露。
- 文档明确标注完整 demosaic/色彩管理/真实相机样本验收仍是后续切片。

