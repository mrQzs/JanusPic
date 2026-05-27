# OpenCV imdecode 兜底（切片 5）Implementation Plan

**Goal:** 在不影响默认构建的前提下，给内核 I/O 增加 OpenCV `imdecode` 兜底源。启用 `JANUS_USE_OPENCV=ON` 时，`CoreContext` 注册 `OpenCvImageSource`，Qt 先读，OpenCV 在 Qt 失败或插件链路需要时作为第二通道。

**Architecture:** `core` 新增私有 `OpenCvImageSource`，实现现有 `IImageSource`；CMake 在 `JANUS_HAS_OPENCV` 时编译并手动导入 OpenCV core/imgcodecs/imgproc；测试新增可条件编译的 `OpenCvImageSourceTest`。规格见 `docs/superpowers/specs/2026-05-27-opencv-imdecode-fallback-design.md`。

**Tech Stack:** C++20 / Qt 6.10.1 / OpenCV 4.12（本地 `3rdparty/opencv`，CUDA 12.8 构建）/ CMake。

---

## 文件结构总览

**新增**
- `core/src/OpenCvImageSource.h`
- `core/src/OpenCvImageSource.cpp`
- `tests/OpenCvImageSourceTest.cpp`

**修改**
- `core/CMakeLists.txt`
- `core/src/CoreContext.cpp`
- `tests/CMakeLists.txt`
- `docs/PRD-产品需求文档.md`
- `docs/技术架构文档.md`

---

## Task 1: 条件编译 OpenCV source

- CMake 在 `JANUS_HAS_OPENCV` 时加入 `OpenCvImageSource.*`。
- `janus-core` 链接 `${JANUS_OPENCV_LIBS}` 并定义 `JANUS_HAS_OPENCV=1`。
- post-build 复制 OpenCV core/imgcodecs/imgproc DLL 到运行目录。
- 如运行时依赖不在 `3rdparty/opencv/bin`，通过 `JANUS_OPENCV_EXTRA_RUNTIME_DIRS` 传入补充目录。
- 默认 `JANUS_USE_OPENCV=OFF` 不编译 OpenCV source。

## Task 2: 实现 `OpenCvImageSource`

- `canHandle()` 使用常规扩展名 + 基础 magic 判断。
- `open()` 用 `QFile` 读取字节后调用 `cv::imdecode(..., IMREAD_UNCHANGED)` 解码，避免 Windows 非 ASCII 路径传给 OpenCV 文件 API。
- 将 `CV_8UC1/3/4` 和 `CV_16UC1` 转为独立内存 `QImage`。
- `priority()` 为 `-10`，保证 Qt source 优先。

## Task 3: 注册与测试

- `CoreContext::registerBuiltinImageSources()` 条件注册 OpenCV source。
- 新增 `OpenCvImageSourceTest`，仅在 `JANUS_HAS_OPENCV` 时构建。
- 测试 source 注册、扩展名、PNG/JPG 解码。

## Task 4: 验证

- 默认构建：
  - `cmake --build build/vs-x64 --config Debug`
  - `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`
- OpenCV 构建：
  - `cmake -S . -B build/vs-x64-opencv -G "Visual Studio 17 2022" -A x64 -DJANUS_QT_ROOT=C:/Qt/6.10.1/msvc2022_64 -DJANUS_3RDPARTY_DIR=D:/Code/JanusPic/3rdparty -DJANUS_USE_OPENCV=ON -DJANUS_OPENCV_EXTRA_RUNTIME_DIRS=D:/Code/SciMed-Image-View/release/win`
  - `cmake --build build/vs-x64-opencv --config Debug`
  - `ctest --test-dir build/vs-x64-opencv -C Debug --output-on-failure`

## 验收标准

- 默认构建和全量测试继续通过。
- OpenCV 启用构建可配置、可编译。
- `OpenCvImageSource` 注册到内置源列表，但优先级低于 `QtImageSource`。
- 新增 OpenCV 单测通过。
