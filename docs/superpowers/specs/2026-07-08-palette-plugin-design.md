# 片G2（F05/P29）调色板/色卡提取插件 `com.janus.palette`

> 差距清单 F05【规划 P29】：从图片提取主色调,生成色卡(设计师刚需,在线工具收费点)。
> 复用：OpenCV(依赖已在)K-Means + 现成插件脚手架(auto-enhance 的 OpenCV 引擎门控 +
> color-adjust 的命令→对话框→adopt 范式)。

## 决策（已与用户确认）

1. **插件**(合规划 `com.janus.palette`):PaletteEngine(cv::kmeans 纯逻辑)+ PaletteDialog +
   PalettePlugin;仿 auto-enhance/color-adjust。无 core→plugin 逆依赖,OpenCV 门控自然。
2. **最小可用(片G2a)**:kmeans 提主色(k=5/8/12 可选,含占比)+ 对话框色块/HEX/占比 +
   点击复制单个/全部 HEX + 导出色卡 PNG(含 HEX 标签)。**deferred**:ASE / Procreate `.swatches`。

## 架构

### `PaletteEngine`（纯逻辑,OpenCV 门控 + 降级）
```cpp
namespace palette {
struct Swatch { QColor color; double proportion; };   // 占比 [0,1]
QVector<Swatch> extract(const QImage& src, int k);     // 主色(占比降序,空簇过滤,≤k)
QImage renderCard(const QVector<Swatch>&, int width);  // 每主色一横带 + 对比色 HEX/占比
bool usesKmeans() noexcept;                            // 本构建走 kmeans?
}
```
- `extract`:转 ARGB32 → 降采样 ≤128 边(主色统计对分辨率不敏感)→ 跳全透明像素 →
  **OpenCV 路**:`cv::kmeans`(KMEANS_PP_CENTERS,3 attempts),按簇计数,空簇过滤,占比降序;
  **无 OpenCV 路**(Debug 门控):每通道量化 16 级直方图,取频次前 k 桶。功能不缺席,质量降。
- `renderCard`:横带布局,文字对比色(按亮度取黑/白),右对齐占比%。

### `PaletteDialog`
- QComboBox k(5/8/12,默认 8);色块 = 可点 QPushButton(底色主色/对比文字/点击复制 HEX);
  「复制全部 HEX」「导出色卡…」「关闭」。k 变更 → `rebuild()` 重提取重铺(**同步 delete 旧色块**,
  deleteLater 会与新色块并存致切 k 瞬时重复)。objectName:`paletteDialog`/`palK`/`palSwatch`/
  `palSwatches`/`palCopyAll`/`palExport`。
- 导出:`QFileDialog::getSaveFileName` → `renderCard(swatches, 800)` → `save(png)`。

### `PalettePlugin`
- 命令 `com.janus.palette.extract`(标题「调色板提取…」,Ctrl+Alt+P,anchor main_menu/plugins)→
  `onExtract`:取 `currentImage`(空则静默返回)→ 建 `PaletteDialog`(WA_DeleteOnClose)→
  `adoptEditorDialog`(编辑态主题)→ show。已关闭尸体 deleteLater 重建。
- `shutdown`:**同步 delete** 对话框(延迟删除晚于 DLL 卸载会崩,对齐 color-adjust)。

## 测试

- **tPaletteEngine**(方法无关,kmeans 与直方图两路都成立):纯色头色近独占;双色两色都在、各半;
  双色占比和≈1;k 上界;空/非法返回空;renderCard 带色匹配/空图返回空。
- **tPalettePluginUi**(装真实 DLL):触发命令 → `paletteDialog` 现身 → 色块就位、k 切换改主色数、
  点击色块/复制全部入剪贴板(#RRGGBB)、导出弹文件框。

## 文件清单

**新增**:`plugins/palette/{plugin.json,CMakeLists.txt}`、`plugins/palette/src/Palette{Engine,Dialog,Plugin}.*`、
`tests/Palette{Engine,PluginUi}Test.cpp`、本文档。
**修改**:`plugins/CMakeLists.txt`(装配)、`tests/CMakeLists.txt`(引擎 target OpenCV 门控 + UI 入 offscreen 批量)。

## 自审（设计作者）

- **占位扫描**:无 TBD;提取/降级/渲染/对话框/测试均具体。
- **一致性**:`extract`/`renderCard`/`usesKmeans`/objectName 贯穿引擎/对话框/测试;插件仿 color-adjust。
- **范围**:kmeans + 色卡 PNG;ASE/.swatches deferred;单片可完成。
- **已知取舍**:①降采样降低精度换速度;②直方图降级路占比和可能<1(仅 Debug,Release 走 kmeans=100%);
  ③kmeans 有随机性,主色近似(测试用容差)。
