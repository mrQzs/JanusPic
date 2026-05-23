# 鸟瞰图浮层（切片 3c）实现设计

> 状态：设计已在对话中评审通过（2026-05-22）
> 前序：切片3a（异步打开+预读+缓存）、3b（内存设置）
> 范围：在 `ImageView` 视口右下角加一个半透明小窗，提供全局缩略 + 可见视口矩形 + 点击导航

---

## 1. 背景与目标
打开/放大大图后，主视图只能看到一部分，缺乏全局参照。本切片给 `ImageView` 加一个**自动显隐**的鸟瞰浮层：图全可见时隐藏；可见区只覆盖图的一部分时显示，画出全图缩略 + 当前可见矩形；点击/拖动 overlay 即可平移主视图。

## 2. 范围
### In
- `AerialOverlay`（QWidget，半透明右下角浮层）；
- `ImageView` 改造：持有 overlay、根据缩放/平移更新、视口右下角定位、`setOverlayEnabled`；
- View 菜单「鸟瞰图(&O)」(checkable, Ctrl+B) + 持久化 `ui/overlayEnabled`（默认 true）。

### Out（YAGNI）
overlay 拖动位置 / 可调大小、淡出动画、overlay 自身缩放、和缩略图条联动。

## 3. 关键设计决策
- **形态**：浮层而非独立 dock（用户选定）；child of `ImageView::viewport()` → 自动随视口裁剪 + 鼠标事件归 overlay。
- **预览源**：基于 `currentImage()` 一次性缩小到 max 边 180px（KeepAspectRatio），随图切换刷新；缩放/平移只更新视口矩形，不重做预览。
- **自动显隐 + 启用开关**：显示 ⟺ `enabled` && 有图 && 可见 scene 矩形不能覆盖整张图。两者同时具备才显示。
- **mouse → 主视图**：overlay 局部坐标按预览/原图尺寸比换算到 image 坐标 → `ImageView::centerOn(imagePos)`。

## 4. 组件与接口

### 4.1 ui — `AerialOverlay`（`ui/src`，私有）
```cpp
class AerialOverlay : public QWidget {
    Q_OBJECT
public:
    explicit AerialOverlay(QWidget* parent = nullptr);

    void   setImageData(const QImage& preview, QSize imageSize);   // 设缩略 + 全图尺寸；自动 resize widget 到 preview.size()
    void   setVisibleRectInImage(const QRectF& rectInImage);       // 当前可见区（image 坐标），驱动重画
    QPointF overlayToImage(QPoint local) const;                    // 纯几何，可单测

signals:
    void centerRequested(QPointF imagePos);   // 点击/拖动后，主视图应中心化到此 image 点

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    QImage m_preview;          // 缩略副本（KeepAspectRatio, max 边 180）
    QSize  m_imageSize;        // 全图原始尺寸
    QRectF m_visibleInImage;   // 当前可见区（image 坐标）
};
```
- `paintEvent`：半透明深色背景（≈ rgba(0,0,0,140)）→ 画 `m_preview` → 画矩形（accent 色 + 2px 边框）于映射后的位置。
- `mousePress/Move(LeftButton)`：`emit centerRequested(overlayToImage(e->pos()))`。
- 边界：`m_preview` 空或 `m_imageSize` 空 → `overlayToImage` 返回 (0,0)、`paintEvent` 啥也不画。

### 4.2 ui — `ImageView` 改造
- 新成员：`AerialOverlay* m_overlay = nullptr;`、`bool m_overlayEnabled = true;`。
- 新方法：
  - `void setOverlayEnabled(bool on);` / `bool overlayEnabled() const;`
  - `void updateOverlay();`（**私有**helper）
- 构造：`m_overlay = new AerialOverlay(viewport()); m_overlay->hide();`，连 `centerRequested → centerOn`。
- `setImage(const QImage& img)`：在原有逻辑末尾，
   - 若 `!img.isNull()`：`QImage thumb = img.scaled(180, 180, KeepAspectRatio, SmoothTransformation);`
     `m_overlay->setImageData(thumb, img.size());`
   - 否则：`m_overlay->setImageData({}, {});`
   - `updateOverlay();`
- `clearImage()`：清 overlay 数据 + 调 `updateOverlay()`（→ 自动隐）。
- `resizeEvent`：base 调用 + 把 `m_overlay` 放到 viewport 右下角（margin 12，`raise()`）。
- 覆写 `scrollContentsBy(int dx, int dy) override`：base 调用 + `updateOverlay()`（捕拖拽平移）。
- 缩放/适应等已有路径调用 `updateOverlay()`（在 `setAbsoluteScale` / `refit` / wheel scale 末尾各加一句）。
- `updateOverlay()`：
   - 若 `!m_overlayEnabled` 或 `m_item->pixmap().isNull()` → `m_overlay->hide()`，返回。
   - `QRectF imageRect(QPoint(0,0), m_item->pixmap().size());`
   - `QRectF vis = mapToScene(viewport()->rect()).boundingRect();`
   - 若 `vis.contains(imageRect)` → 全图可见 → `hide()`，返回。
   - 否则 `setVisibleRectInImage(vis.intersected(imageRect))` + `show()` + `raise()`。

### 4.3 ui — `MainWindow`
- View 菜单加 checkable 动作「鸟瞰图(&O)」（Ctrl+B）；`addAction(...)` 到窗口（全屏快捷键也生效）。
- 触发槽：`m_view->setOverlayEnabled(checked); ctx->config()->set("ui/overlayEnabled", checked); ctx->config()->sync();`
- 构造末尾（与现有 `applyMemoryBudgetFromConfig` 同一处）读 `ui/overlayEnabled`（默认 true）→ 设动作 checked + `m_view->setOverlayEnabled(...)`。

## 5. 数据流
- 打开新图 → `setImage(img)` → 生成缩略 → overlay 数据更新 → `updateOverlay()` 决定显隐。
- 缩放（按键/滚轮/适应）→ `updateOverlay()`。
- 拖拽平移 → `scrollContentsBy` → `updateOverlay()`。
- overlay 点击/拖 → `centerRequested(imagePos)` → `ImageView::centerOn(imagePos)` → 主视图滚动 → `scrollContentsBy` → `updateOverlay()` 重画矩形。

## 6. 边界
- 加载占位中（无 pixmap）→ 隐藏。
- 视口 ≥ 图（fitToWindow 或图小于视口）→ 隐藏。
- 视图未被显示（如启动时还没 show）→ overlay 跟着隐藏；`setOverlayEnabled` 仅记录意愿，下次 `updateOverlay` 才生效。
- `setOverlayEnabled(false)` 时 overlay 不显示，**也不再生成缩略**？仍生成（一次性，便宜），简化逻辑。

## 7. 测试
- **Qt Test** `AerialOverlay::overlayToImage`：固定 preview(180×120) + imageSize(1800×1200) → (0,0)→(0,0)、(180,120)→(1800,1200)、(90,60)→(900,600)。
- 端到端（缩放显隐、点击导航、Ctrl+B 切换持久化）= 手动验收。

## 8. 受影响文件
**新增**：`ui/src/AerialOverlay.{h,cpp}`、`tests/AerialOverlayTest.cpp`
**修改**：`ui/src/ImageView.{h,cpp}`、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`、`ui/CMakeLists.txt`、`tests/CMakeLists.txt`

## 9. 验收标准
1. 打开一张大图（4-huge.png）→ 适应窗口（默认） → overlay 隐藏。
2. 放大或缩到「实际大小」使图溢出视口 → overlay 自动出现在右下角，矩形指出当前可见区。
3. 拖动主图 / 滚轮缩放 → overlay 矩形随之移动 / 大小变化。
4. 点击或拖动 overlay → 主视图中心跳到对应位置。
5. Ctrl+B（或视图菜单）切换启用；关闭后即使溢出也不显示。重启保留上次启用状态。
6. 切到小图或适应窗口 → overlay 自动隐藏。
7. `AerialOverlay::overlayToImage` 单测通过；既有 5 个测试不回归；构建绿。
