# JanusPic 打印（Print）设计 — v1

> 设计来源：`design_handoff_januspic/JanusPic 打印预览.html` + `print.css` / `print.js`（视觉/交互参考）。v1 借 Qt 原生 `QPrintPreviewDialog`，设计稿的自绘打印台面留后续。

## 目标

为看图态新增**打印当前图**能力（File ▸ 打印…）：用 `QPrintPreviewDialog` 提供纸张/方向/边距/份数/缩放，预览与打印时把当前图按比例适配可打印区并居中。把「图像适配页面」的几何计算抽成纯函数 `computePrintTarget`，可单测。纯增量，不改既有看图状态。

## 范围

### v1 包含
- File 菜单「打印…」`QAction`，有图时启用（随文档打开/关闭/加载/失败启停，与「属性/安全另存」同步）。
- `onPrint()`：构造 `QPrinter` + `QPrintPreviewDialog`，`paintRequested(QPrinter*)` 回调把当前图按 `computePrintTarget` 适配可打印区居中绘制。
- 纸张大小、方向、边距、份数、缩放比例：由 `QPrintPreviewDialog` 原生工具栏提供。
- `computePrintTarget(QSizeF imageSize, QRectF pageRect) -> QRectF`：KeepAspectRatio 缩放 + 居中；空输入返回空矩形。

### v1 明确 deferred
- 设计稿自绘打印预览台面（实时纸张几何 + 拖拽边距）。
- N-up / 联系印相表（contact sheet）/ 多版式。
- 边距四向联动锁、份数分页排版、色彩管理（ICC）、页面标记（裁切线/信息条）。
- 批量打印多图（v1 仅当前图）。

## 架构

### `ui/src/PrintLayout.{h,cpp}`（纯几何，仅 Qt Core/Gui，无 PrintSupport）

```cpp
namespace janus::ui {
// 把 imageSize 按比例缩放塞入 pageRect 并在其中居中。空输入返回 QRectF()。
QRectF computePrintTarget(QSizeF imageSize, QRectF pageRect);
}
```

实现：`if (imageSize.isEmpty() || pageRect.isEmpty()) return {};`；`QSizeF s = imageSize.scaled(pageRect.size(), Qt::KeepAspectRatio);`；`QRectF t({0,0}, s); t.moveCenter(pageRect.center()); return t;`。

> 单独成文，使纯逻辑测试 `tPrintLayout` 只需链 Qt6::Gui，不拉入 PrintSupport。

### `MainWindow` 接线（打印调用，链 Qt6::PrintSupport）

- File 菜单（「快速另存为」子菜单之后、退出分隔符之前）新增 `m_printAct = m_fileMenu->addAction("打印...")`；`setEnabled(false)` 初始；`Ctrl+P` 已被颜色拾取占用，故不设快捷键（仅菜单）。`connect → onPrint`。
- `onPrint()`（`ui/src/MainWindow.cpp`，include `<QPrinter>` `<QPrintPreviewDialog>` `"PrintLayout.h"`）：
  ```
  doc 有图守卫；QImage img = doc->currentImage(); 若 img.isNull() 返回。
  QPrinter printer(QPrinter::HighResolution);
  printer.setDocName(QFileInfo(path).fileName());
  QPrintPreviewDialog preview(&printer, this);
  connect(&preview, &QPrintPreviewDialog::paintRequested, this, [img](QPrinter* p){
      QPainter painter(p);
      const QRectF page = p->pageRect(QPrinter::DevicePixel);
      const QRectF target = computePrintTarget(QSizeF(img.size()), page);
      painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
      painter.drawImage(target, img);
  });
  preview.exec();
  ```
- 启停同步：`onDocumentEvent` 的 `kDocumentOpened` 启用 `m_printAct`；`kDocumentLoading`/`kDocumentClosed`/`kDocumentError` 禁用（与既有 `m_propertiesAct`/`m_safeSaveAct`/`m_quickSaveMenu` 同处加一行）。

### CMake

- 顶层 `find_package(Qt6 ... COMPONENTS ... PrintSupport)`（在现有 `Core Gui Widgets Sql Test Concurrent` 后加 `PrintSupport`）。
- `ui/CMakeLists.txt`：`PUBLIC_LINKS` 加 `Qt6::PrintSupport`；`_sources` 加 `PrintLayout.{cpp,h}`。

## 测试（离屏 QPA）

### `tPrintLayout`（纯几何，编入 `PrintLayout.cpp`，链 janus-core/Qt6::Gui/Test）
1. **横图**：image 4000×2000 → page (0,0,800,1000) → 宽受限 → target ≈ (0,300,800,400)（居中 y）。
2. **竖图**：image 2000×4000 → page (0,0,800,1000) → 高受限 → target ≈ (150,0,500,1000)（居中 x）。
3. **正方**：image 1000×1000 → page (0,0,800,1000) → (0,100,800,800)。
4. **带偏移页**：page (40,40,720,920)（含边距）→ 目标完全落在该矩形内且居中（断言 `pageRect.contains(target)` 且中心一致）。
5. **空输入**：空 image 或空 page → 返回空 `QRectF()`。

> 断言用 `qFuzzyCompare` 或对宽高取整比较，容许 1px 误差。`QPrintPreviewDialog` 为原生模态，不在测试内驱动（无打印机环境）；其绘制路径由 `computePrintTarget` 覆盖 + 构建 + codex 兜底。

## 文件清单

**新增**
- `ui/src/PrintLayout.h` / `.cpp`。
- `tests/PrintLayoutTest.cpp`。

**修改**
- `CMakeLists.txt`（顶层）— `find_package` 加 `PrintSupport`。
- `ui/CMakeLists.txt` — `_sources` 加 `PrintLayout.{cpp,h}`；`PUBLIC_LINKS` 加 `Qt6::PrintSupport`。
- `ui/include/janus/ui/MainWindow.h` — `onPrint()` 槽；成员 `QAction* m_printAct`。
- `ui/src/MainWindow.cpp` — include；File 菜单「打印...」；`onPrint()`；`onDocumentEvent` 四分支启停。
- `tests/CMakeLists.txt` — 注册 `tPrintLayout`（offscreen）。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tPrintLayout]`（首次需重配置以拉 PrintSupport）。
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R PrintLayout] --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；几何函数、打印调用、菜单/启停、CMake、测试均具体。
- **一致性**：`computePrintTarget` 签名/语义在头/实现/MainWindow/测试一致；`m_printAct` 启停点与既有 `m_propertiesAct` 同步；PrintSupport 在 find_package + ui 链接 + MainWindow 使用一致；纯逻辑独立成文以隔离 PrintSupport 依赖。
- **范围**：聚焦「打印当前图 + 原生预览」；自绘台面/Nup/联系表/色彩管理/批量明确 deferred，适合单个实现计划。
- **歧义**：v1 用 Qt 原生 `QPrintPreviewDialog`（非自绘设计稿）已写明；`Ctrl+P` 冲突（颜色拾取）→ 打印不设快捷键已定；page 用 `DevicePixel` 可打印区已指定。
