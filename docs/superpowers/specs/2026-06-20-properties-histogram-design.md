# JanusPic 图像属性对话框升级 — 信息侧栏 + RGB 直方图（v1）

> 设计来源：`design_handoff_januspic/JanusPic 信息与管理对话框.html` + `info.css` / `info.js`（「属性」屏的左侧信息栏：缩略图 + 文件名 + 尺寸 + 直方图 + 标签）。

## 目标

把当前纯表格的 `ImagePropertiesDialog`（P07，仅 EXIF 分组表）升级为设计稿「属性」屏的 **左信息栏 + 右 EXIF 表** 双栏布局：左侧新增**缩略图 + 文件名 + 尺寸 + RGB 直方图**，右侧沿用现有 EXIF 分组表。直方图计算做成可测纯函数 + 可复用 `HistogramView` 控件。**向后兼容**：QImage 参数带默认值，不传图时即现有纯表格行为，既有测试零改动。

## 范围

### v1 包含
- 新增 `computeRgbHistogram(QImage) -> RgbHistogram`（256 级 R/G/B 计数 + total + peak，纯函数，忽略 alpha）。
- 新增 `HistogramView`（QWidget）：`setImage(QImage)` 重算 + 重绘；R/G/B 三通道加色叠绘、按 peak 归一化高度。
- `ImagePropertiesDialog` 构造新增可选 `const QImage& image = {}`：
  - 传图：左信息栏（缩略图 ≤160px 等比 + 文件名 + `W × H（N.N MP）` + `HistogramView`）+ 右 EXIF 表（`QHBoxLayout`）。
  - 不传图（既有调用/测试）：信息栏隐藏，仅 EXIF 表（现状）。
- `MainWindow::onImageProperties` 传 `doc->currentImage()`。

### v1 明确 deferred
- 文件大小 / 格式 / 色彩空间 / 位深 标签（需 file stat + 格式探测，后续）。
- GPS 小地图、收藏★标签、格式 chips（设计稿装饰，后续）。
- 浏览历史 / 插件管理 / 收藏夹 合并进同一对话框（设计稿其余三屏已各有独立对话框，本轮不合并）。
- 与 color-adjust 插件 `color_adjust::computeHistogram` 的统一：**有意分离**——插件版是编辑态分通道实时预览（含 luma，绑定 color-adjust 实时管线），本内核版是看图态只读 RGB 显示；不触碰插件，统一留后续（避免动工作中的插件引入回归）。

## 架构

### `ui/src/ImageHistogram.{h,cpp}`（内部，编入测试）

```cpp
namespace janus::ui {

struct RgbHistogram {
    std::array<quint32, 256> r{};
    std::array<quint32, 256> g{};
    std::array<quint32, 256> b{};
    quint32 total = 0;            // 计入像素数（= w·h）
    quint32 peak() const noexcept;   // R/G/B 全 bin 最大计数；空图返回 0
};

// 统计 RGB 直方图；空图返回全零。按不透明像素值计（忽略 alpha 通道值）。
RgbHistogram computeRgbHistogram(const QImage& src);

// 只读 RGB 直方图显示控件。setImage 重算并重绘。
class HistogramView : public QWidget {
    Q_OBJECT
public:
    explicit HistogramView(QWidget* parent = nullptr);
    void setImage(const QImage& img);
    const RgbHistogram& histogram() const noexcept { return m_hist; }
    QSize sizeHint() const override { return QSize(220, 96); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    RgbHistogram m_hist;
};

}  // namespace janus::ui
```

- `computeRgbHistogram`：转 `QImage::Format_ARGB32` 后逐像素 `qRed/qGreen/qBlue` 累加对应 bin；`total = w*h`。
- `HistogramView::paintEvent`：深底（沉色），逐 bin 画 R/G/B 三条（加色 `QPainter::CompositionMode_Plus` 或半透明叠加），高度 `count/peak * H`。空图（peak=0）只画底。

### `ImagePropertiesDialog` 扩展

```cpp
ImagePropertiesDialog(const QString& fileName,
                      const janus::core::ImageMetadata& meta,
                      const QImage& image = {},
                      QWidget* parent = nullptr);
```

- 布局：根 `QVBoxLayout` → `QHBoxLayout body`（`m_aside`(QWidget) + `m_table`）→ 底部 Close 按钮。
- `m_aside`（objectName `propAside`）：垂直栈——`QLabel m_thumb`（缩略图，`image.scaled(160,160, KeepAspectRatio, SmoothTransformation)`）、`QLabel`(文件名)、`QLabel m_dims`（`%1 × %2（%3 MP）`，MP=`w*h/1e6` 一位小数）、`HistogramView m_histo`（`setImage(image)`）。
- `image.isNull()` → `m_aside->setVisible(false)`（既有不传图路径 = 现状仅表格）。
- EXIF 表 `m_table` 构建/填充逻辑**完全不变**（既有 `populate` 原样）。

## 数据流

- `MainWindow::onImageProperties`：`ImagePropertiesDialog dlg(fileName, m_currentMeta, doc->currentImage(), this); dlg.exec();`。`doc->currentImage()` 在文档打开后可用；动图/解码失败时为 null → 信息栏自动隐藏，退化为纯表格。

## 测试（离屏 QPA）

### `tImageHistogram`（纯计算 + 控件，编入 `ImageHistogram.cpp`）
1. **纯红 4×4**：`computeRgbHistogram` → `r[255]==16`、`g[0]==16`、`b[0]==16`、`total==16`、`peak()==16`。
2. **空图**：`total==0`、`peak()==0`，各 bin 全 0。
3. **双色**（8 像素红 + 8 像素蓝）：`r[255]==8`、`b[255]==8`、`g[0]==16`、`total==16`。
4. **HistogramView::setImage** → `histogram().total` 等于像素数（控件层冒烟，不断像素）。

### `tImagePropertiesDialog`（扩展，既有 5 用例不动）
5. **传图显示信息栏**：构造带 16×16 纯红 QImage → `findChild<HistogramView*>()` 非空且 `histogram().total==256`；尺寸标签 `propDims` 文本含 `16 × 16`；信息栏 `propAside` 可见；EXIF 表仍在（既有断言不受影响）。
6. **不传图隐藏信息栏**：用既有 2 参构造 → `findChild<HistogramView*>()`==nullptr 或 `propAside` 不可见；`findChild<QTableWidget*>()` 仍在（既有 5 用例已覆盖表格）。

> 既有 5 用例用 2 参构造（默认 QImage 为空）→ 编译与行为不变，全部继续通过。

## 文件清单

**新增**
- `ui/src/ImageHistogram.h` / `.cpp`。
- `tests/ImageHistogramTest.cpp`。

**修改**
- `ui/CMakeLists.txt` — `_sources` 加 `ImageHistogram.{cpp,h}`。
- `ui/src/ImagePropertiesDialog.h` / `.cpp` — 构造加可选 QImage；双栏布局 + 信息栏。
- `ui/src/MainWindow.cpp` — `onImageProperties` 传当前图。
- `tests/ImagePropertiesDialogTest.cpp` — 加 2 个用例（传图/不传图）。
- `tests/CMakeLists.txt` — 注册 `tImageHistogram`；`tImagePropertiesDialog` 加编 `ImageHistogram.cpp`（属性对话框现引用 HistogramView）。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tImageHistogram]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R "Histogram|ImageProperties"] --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；计算/控件/对话框扩展/数据流/测试均具体到方法/objectName。
- **一致性**：`RgbHistogram`/`computeRgbHistogram`/`HistogramView`/`setImage`/`histogram()` 贯穿头/实现/对话框/测试；可选 QImage 默认值保证既有 5 用例零改动；objectName（`propAside`/`propDims`）测试可见。
- **范围**：聚焦信息栏 + 直方图；文件大小/格式标签/地图/三屏合并明确 deferred；适合单个实现计划。
- **歧义**：与插件直方图「有意分离、不触碰插件」已写明；不传图退化为纯表格已定义；尺寸 MP 计算公式给定。
