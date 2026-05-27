# OpenCV imdecode 兜底（切片 5）实现设计
> 状态：自驱设计（2026-05-27）
> 上游：PRD §4.1 `FR-IO-1` 常规位图 Qt 内置 + OpenCV `imdecode` 双通道兜底
> 前序：切片 1~4 已完成内核浏览闭环、缩略图、异步预读、内存设置、鸟瞰图、目录文件监控
> 范围：内核 I/O 地基，启用 `JANUS_USE_OPENCV=ON` 时注册 OpenCV 解码源

## 1. 背景与目标
当前内核只注册 `QtImageSource`。PRD 已确认 OpenCV 4.12 + CUDA 12.8 作为 Phase A 地基，但 `core` 仍未链接 OpenCV，也没有 `IImageSource` 实现。这个切片补上常规位图的第二解码通道：

- `JANUS_USE_OPENCV=OFF`：默认构建行为不变，不依赖 CUDA/OpenCV。
- `JANUS_USE_OPENCV=ON` 且找到 OpenCV：`core` 手动导入 OpenCV `imgcodecs/imgproc/core` 三个最小运行时，注册 `OpenCvImageSource`。
- `ImageSourceRegistry` 仍按 priority 调度。OpenCV source 只在 Qt source 失败后兜底，避免改变 Qt 的 EXIF auto transform 等现有行为。

## 2. 范围

### In
- 新增 `OpenCvImageSource`：基于 `QFile` + `cv::imdecode` 解码常规位图。
- BGR/BGRA/灰度/16-bit 灰度转换为 `QImage` 可显示格式。
- CMake 条件编译：`JANUS_HAS_OPENCV` 才编译、链接、注册。
- 单测覆盖 source 名称注册和基本 PNG/JPG 解码路径（启用 OpenCV 时运行）。

### Out
- 不做 CUDA `GpuMat` 解码。
- 不做高精度 `PrecisionImageBuffer`，16/32-bit 编辑管线另开切片。
- 不替换 TIFF/RAW 专用源；`TiffSource` / `RawSource` 仍是后续内核 I/O 切片。
- 不改变默认 `JANUS_USE_OPENCV=OFF`，避免没有 CUDA 12.8 的机器配置失败。

## 3. 关键设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 调度优先级 | `OpenCvImageSource::priority() == -10` | Qt 先读，OpenCV 只兜底，保持当前行为稳定 |
| D2 支持扩展名 | `png/jpg/jpeg/bmp/webp/tif/tiff` 等 OpenCV imgcodecs 常规格式 | 先覆盖 PRD FR-IO-1，TIFF 多页/金字塔仍由 TiffSource 负责 |
| D3 QImage 转换 | clone/copy 后返回拥有独立内存的 QImage | 避免 QImage 引用临时 `cv::Mat` 内存 |
| D4 构建开关 | `JANUS_USE_OPENCV=ON` 才启用，且手动 import 最小 DLL；可通过 `JANUS_OPENCV_EXTRA_RUNTIME_DIRS` 补充运行时目录 | 保留默认构建稳定性，避免 OpenCVConfig 强制查找 CUDA package |
| D5 Debug 链接 | 定义 `CV_IGNORE_DEBUG_BUILD_GUARD` | 本地 OpenCV import lib 为 release ABI，Debug 目标必须关闭 OpenCV debug namespace guard |

## 4. 组件与接口

### 4.1 core — `OpenCvImageSource`
新增私有源文件：
- `core/src/OpenCvImageSource.h`
- `core/src/OpenCvImageSource.cpp`

接口仍实现现有 `IImageSource`：
```cpp
class OpenCvImageSource final : public IImageSource {
public:
    bool canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int priority() const override { return -10; }
    QString name() const override { return QStringLiteral("OpenCvImageSource"); }
};
```

### 4.2 core — 注册
`CoreContext::registerBuiltinImageSources()`：
```cpp
register QtImageSource;
#if JANUS_HAS_OPENCV
register OpenCvImageSource;
#endif
```

### 4.3 CMake
- `JanusThirdParty.cmake` 继续由 `JANUS_USE_OPENCV` 控制发现，但不调用 OpenCVConfig；只导入 `opencv_core/imgcodecs/imgproc`。
- `core/CMakeLists.txt` 在 `JANUS_HAS_OPENCV` 时加入源文件、链接 OpenCV libs、定义 `JANUS_HAS_OPENCV=1`。

## 5. 测试
- 默认构建：全部既有 ctest 继续通过，不编译 OpenCV source。
- OpenCV 构建：新增 `OpenCvImageSourceTest`，验证：
  1. `sourceNames()` 包含 `OpenCvImageSource`。
  2. OpenCV source 能打开测试 PNG/JPG。
  3. `supportedExtensions()` 包含常用扩展名。

## 6. 验收标准
1. `cmake --build build/vs-x64 --config Debug` 默认配置通过。
2. 默认配置 `ctest --test-dir build/vs-x64 -C Debug --output-on-failure` 全过。
3. OpenCV 启用配置可成功，不要求 CMake 找到 CUDA package。
4. OpenCV 启用构建后，`ImageSourceRegistry::sourceNames()` 同时包含 `QtImageSource` 和 `OpenCvImageSource`。
5. OpenCV 启用构建后，新增 OpenCV 测试通过。
