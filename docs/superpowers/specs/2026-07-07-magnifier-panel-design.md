# 片G1（F04/P22）画中画放大面板 —— 看图态常驻放大

> 差距清单 F04【规划 P22】：常驻小窗放大显示鼠标区域细节（修图审片）。
> 复用件：AerialOverlay（viewport 子控件叠层 + ImageView 定位/喂数据范式）+ 放大镜 P21
> 的「逆向采样」思路（源区 → 面板整幅放大）。

## 决策（已与用户确认）

1. **核心叠层**：新 `MagnifierPanel` 放 ui/src，仿 AerialOverlay 由 ImageView 拥有/驱动。
   ImageView 已有鼠标事件 + 显示帧 + mapToScene 坐标，集成最紧、状态所有权干净（与取色/
   鸟瞰协同）；无 core→plugin 依赖。（P22 规划为插件，但看图态紧耦合更宜核心。）
2. **最小可用（片G1a）**：常驻右上角面板 + 内容随鼠标 + 十字准星 + 默认 3x。
   菜单 + 快捷键（Ctrl+M）开关。**deferred**：倍数可调 / 窗口尺寸可调 / 锁定位置。
   「任意两张图」无关（那是 P25）。

## 架构

### `MagnifierPanel`（ui/src，新）
```cpp
class MagnifierPanel final : public QWidget {
    void setSource(const QImage& shown);       // 显示帧(与 mapToScene 同坐标)
    void setFocusPoint(QPoint centerInImage);  // 面板中心对准此显示像素
    void setZoom(int factor);                  // 钳 [2,16]，默认 3
    bool hasSource() const;
    void paintEvent(...) override;             // 反向采样 + 准星 + 边框
};
```
- viewport 子控件；`WA_TransparentForMouseEvents`（点击穿透，悬停追踪不被面板挡断）+
  `WA_TranslucentBackground`；objectName `magnifierPanel`（宿主按名观察）。
- 方形，边长按字高派生（`max(160, fh*11)`，适配 1080p/4K）。
- **绘制**：`srcRect = 以 m_center 为心、panel/zoom 大小、intersected 图像矩形`；
  `dst` 把 src 按 zoom 放大并偏移使 m_center 落面板中心（near-edge 裁剪仍对准中心）；
  `drawImage(dst, src)` 关 SmoothPixmapTransform（像素级清晰）。准星取品牌青（跨主题恒定），
  中留缺口露出被测像素。深底兜底越界/空图。

### `ImageView`（增量）
```cpp
void setMagnifierEnabled(bool on);
bool magnifierEnabled() const noexcept;
// 私有:positionMagnifier(右上角) / updateMagnifierAt / refreshMagnifierSource / syncMouseTracking
```
- 构造即建 `m_magnifier`（挂 viewport，隐）。
- `setMagnifierEnabled`：刷新源 + 初始聚焦视口中心 + `syncMouseTracking`。
- `syncMouseTracking = 取色 || 放大`（从 setColorPickerMode 重构出，两者共享悬停追踪）。
- `mouseMove`：`m_magnifierEnabled` 时 `updateMagnifierAt(mapToScene→setFocusPoint)`（非互斥,不消费）。
- `setDisplayImage`：换帧/朝向后刷新源（复用局部 `display`，免再转换；动画帧零拷贝共享）。
- `scrollContentsBy`：按末次悬停位刷新聚焦点（平移后光标下像素变了）。
- `clearImage`：隐面板但保持 `m_magnifierEnabled`（常驻，开图即回）；`resizeEvent`：重定位。

### `MainWindow`（增量）
- 视图菜单「画中画放大(&M)」checkable（objectName `actMagnifierPanel`，Ctrl+M）→
  `onMagnifierToggled` → `m_view->setMagnifierEnabled`。

## 测试（离屏合成鼠标不可靠 → 采样靠 grab 像素、集成验状态/显隐）

- **tMagnifierPanel**：默认(zoom 3)；倍数钳位；**聚焦点落面板中心**（红/蓝半图 grab 中心像素）；
  边缘聚焦不崩；空图仅绘准星。
- **tImageViewMagnifier**：默认关；启用→追踪开+面板现身+有源；停用→追踪关+面板隐；
  取色/放大共享追踪；无图启用→隐、开图→现；clearImage 隐但保持启用、再开图自动回。
- **tMagnifierPanelE2E**：真实 MainWindow 视图菜单动作切换 → 面板显隐（objectName 观察）。

## 文件清单

**新增**：`ui/src/MagnifierPanel.{h,cpp}`、`tests/MagnifierPanel{,E2E}Test.cpp`、
`tests/ImageViewMagnifierTest.cpp`、本文档。
**修改**：`ui/src/ImageView.{h,cpp}`、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`、
`ui/CMakeLists.txt`、`tests/CMakeLists.txt`（MagnifierPanel.cpp 编入 8 个 ImageView 测试 target + 3 新 target）。

## 自审（设计作者）

- **占位扫描**：无 TBD；采样/集成/生命周期/测试均具体。
- **一致性**：`setMagnifierEnabled`/`syncMouseTracking`/`refreshMagnifierSource`/objectName
  `magnifierPanel`·`actMagnifierPanel` 贯穿头/实现/测试。
- **歧义**：①聚焦点对准面板中心（near-edge 裁剪不失中心）；②内容随鼠标、面板固定右上角
  （区别 P21 浮窗跟随光标）；③点击穿透保证取色/平移/对比拖拽不被挡。
- **deferred/已知取舍**：缩放（非平移）不触 scrollContentsBy 时聚焦点可能短暂滞留旧像素，
  下次移动即修正；倍数/尺寸/锁位后续片补。
