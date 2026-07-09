# F16 高 DPI 专项审查 · 实现设计(规划 P58）

> 类型:检查性工作(审查 + 一处矢量图标锐度加固)。单/双门:HiDPI 语义微妙易错,走双门(本文过审后再实现)。

## 1. 背景与目标

Qt6 在 Windows 上默认启用 per-monitor v2 DPI 感知,`HighDpiScaleFactorRoundingPolicy` 默认 `PassThrough`(分数缩放不取整),`AA_EnableHighDpiScaling`/`AA_UseHighDpiPixmaps` 已是恒真废弃项——因此 `app/src/main.cpp` **不设**任何 HiDPI 属性是正确的,无需补。项目又已有「UI 自适应 1080p/4K、按字体度量/比例布局、不写死 px」的硬要求(见记忆 ui-adaptive-layout)。

F16 把剩余工作圈定为两点:**①图标资源 @2x;②跨屏拖动字体度量审查**。本文先给出全面审查结论,再针对唯一真实缺陷给实现方案。

**目标**
- 对全 HiDPI 面做一次成文审查,判定各处「已覆盖 / 有缺陷」,留档为 F16 交付。
- 修复审查发现的唯一真实缺陷:矢量图标在 **>200% 缩放**屏(4K 笔记本常见 250%/300%)下发虚。
- 保持既有 API/测试语义(逻辑尺寸不变),ABI 变更后全量重建。

**非目标(明确不做)**
- 不引入 `@2x` 光栅图标资源:本项目图标全为运行时矢量渲染(见 §2.3),无 @1x 光栅可配 @2x;唯一光栅 logo 已物理缩放。
- 不采用备选 B「每个控件按各自屏 DPR 精确渲染」(§4,过重);主体用「按在场最高屏 DPR 过量供给」解决锐度+启动时多屏跨屏。片2 仅给**常驻外壳**覆写 `event()` 拦 `DevicePixelRatioChange` 重渲(复用自动最高屏路径,非精确逐屏渲染),闭合运行时 DPI 变更;瞬态视图不逐一挂。
- 不改自绘窗框 `WM_NCHITTEST` 的混合多屏近似(MainWindow.cpp:1436,已注释为「近似」,单屏正确,属已知取舍)。
- 不动字体加载/回退策略(ThemeFontsTest 已钉死)。

## 2. 审查结论(逐面)

### 2.1 应用级 DPI 策略 —— ✅ 已覆盖
`main.cpp` 无显式 HiDPI 设置,依赖 Qt6 默认(per-monitor v2 + PassThrough)。对图像/看图类应用,PassThrough 保留分数缩放、避免「150% 被取整成 200%」的错配,是正确默认。**结论:无需改动。**

### 2.2 品牌 Logo(唯一光栅装饰) —— ✅ 已覆盖
`ui/src/BrandBadge.cpp`:边长由 `fontMetrics().height()` 派生;源图 512px 按 `QSize(s,s)*devicePixelRatioF()` 物理像素缩放 + `setDevicePixelRatio(dpr)` 标记;且已在 `changeEvent` 响应 **`QEvent::DevicePixelRatioChange`** 重渲(BrandBadge.cpp:63-64)——跨屏拖动会自动重算。**结论:HiDPI 正确,且是本仓已有的正确范式。**

### 2.3 工具/菜单图标 —— ⚠️ 唯一真实缺陷
`ui/src/IconRepository.cpp` 把设计稿 82 枚 24×24 描边图标以内嵌 SVG 经 `QSvgRenderer` **运行时矢量渲染**为主题化 `QPixmap`。因此不存在「@1x 光栅需配 @2x」问题——@2x 关注点在矢量方案下自然消解。

**缺陷**:`pixmap()` 内 `const int scale = 2` 固定 2× 超采样 + `setDevicePixelRatio(2)`。设逻辑边长 L、屏 DPR = d:
- d ≤ 2(100%/125%/150%/200%):物理 2L ≥ 需求 dL,Qt 下采样 → **锐利** ✓
- d = 2.5 / 3(250%/300%,4K 笔记本默认):物理只有 2L < 需求 2.5L/3L,合成器**上采样 → 发虚** ✗

即固定 2× 的天花板在 >200% 屏不够。

### 2.4 跨屏拖动的字体度量 —— ✅ 本就正确(附一处锐度依赖)
Qt6 高 DPI 下,`fontMetrics().height()/horizontalAdvance()` 返回**逻辑(设备无关)像素**,跨 DPR 恒定(缩放经 DPR 体现在绘制,不体现在逻辑度量)。故所有「由字高派生的尺寸/间距」(FloatToolbar/FullScreenBar/WindowControls/JanusStatusBar 的 `relayoutMetrics`)在跨屏时**布局天然稳定**,无需在 DPR 变化时重排;这些控件在 `FontChange` 重算已足够。
- 唯一跨屏会变的是**图标位图锐度**,即 §2.3。修好 §2.3(按最高屏 DPR 过量供给)后,拖到高 DPR 屏仍锐利,无需给每控件补 `DevicePixelRatioChange`。
- 未发现任何缓存物理像素/构造期锁定 DPR 的地方;`WM_NCHITTEST` 每事件实时取 `devicePixelRatioF()`(MainWindow.cpp:1436),跨屏实时正确(混合多屏为已知近似)。

**结论:字体度量跨屏正确,无需改。**

### 2.5 任务栏/Alt-Tab 图标 —— ✅ 已覆盖
`app.setWindowIcon(:/app/JanusPic.ico)`,多尺寸 ICO,系统自选合适分辨率。**无需改。**

## 3. 关键接口/类边界

改动集中于**可测纯函数** `IconRepository::pixmap`(核心),不碰任何 UI 胶水。**保留原 3 参导出符号不变(ABI 兼容),新增 4 参重载**(无默认值——避免默认参数只解决源码兼容却仍改导出符号的误区,亦作测试缝):

```cpp
// 保留(旧 mangled 符号不变,旧插件继续可链):
JANUS_UI_API QPixmap pixmap(const QString& id, const QColor& color, int logicalPx);
JANUS_UI_API QIcon   icon  (const QString& id, const QColor& color, int logicalPx);
// 新增(无默认;3 参版内部以 targetDpr=0 转调):
JANUS_UI_API QPixmap pixmap(const QString& id, const QColor& color, int logicalPx, qreal targetDpr);
JANUS_UI_API QIcon   icon  (const QString& id, const QColor& color, int logicalPx, qreal targetDpr);
```

- `targetDpr > 0`:显式目标 DPR(**测试缝**——离线传 1.0/2.0/2.5/3.0 直接断言物理尺寸与 DPR,不依赖真实屏)。
- `targetDpr <= 0`(3 参版走此路):自动,取 `QGuiApplication::screens()` 中最大 `devicePixelRatio()`(无 qApp/无屏时退化为 1)。
- 超采样与烙入 DPR 同值:`ss = clamp(ceil(effectiveDpr), 2, 4)`。
  - 下限 2:保留低 DPI 下的平滑下采样(= 现行为,现有测试不破)。
  - 上限 4:约束内存(400%+ 极罕见);18px 图标 @4× = 72×72×4B ≈ 20KB,可忽略。
- 物理尺寸 `logicalPx*ss`,`setDevicePixelRatio(ss)`,逻辑尺寸恒为 `logicalPx`(现有 `deviceIndependentSize()==18` 断言不破)。

**为何自动取「最高屏 DPR」而非「各控件当前屏 DPR」**:同一 `QIcon` 可能被搬到任意屏显示;按在场最高 DPR 过量供给,则移到任何 ≤ 该值的屏都靠下采样保持锐利,**一处核心改动即同时解决锐度与跨屏**,无需改任何调用点、无需给控件补事件处理。代价仅是低 DPI 屏上多占几 KB,可忽略。

## 4. 方案与取舍

| 方案 | 做法 | 取舍 |
|---|---|---|
| **A(推荐)** 显式 `targetDpr` 参数 + 缺省自动取最高屏 DPR | 核心单函数改造;所有现调用点零改动即受益;测试走显式 DPR 缝 | ABI 变更(需全量重建);低 DPI 屏轻微过量供给(可忽略) |
| B 各控件按自身屏 DPR 精确渲染 + 逐一挂 `DevicePixelRatioChange` | 内存最省、语义最精确 | 触及全部调用点 + ~6 控件加事件;面广、风险高、测试负担大;收益(省几 KB)不成比例 → **淘汰** |
| C 仅把固定 2 抬到固定 3 | 一行改 | 非原理性:400% 仍虚,100% 白占内存;治标 → **淘汰** |

采用 A。B 的「精确」在图标可跨屏搬动的前提下并无实际锐度优势(A 已锐利),只换来大面积改动。

## 5. 分片计划

- **片1(core+tests)**:`IconRepository` 新增 4 参 `pixmap/icon` 重载,`ss=clamp(ceil(effectiveDpr),2,4)`;3 参版转调(targetDpr=0=自动取最高屏 DPR)。`IconRepositoryTest` 补:显式 dpr=1.0/2.0/2.5/3.0 → 物理尺寸=`L*clamp(ceil(d),2,4)` 且 `devicePixelRatio()` 一致、逻辑尺寸恒 L;越界 dpr(如 8.0)被上限钳到 4;自动路径(3 参版)只断言逻辑尺寸恒定+非空(不硬断物理值,见 §6);既有「18 逻辑尺寸」回归。**调用点不改**(3 参版享自动路径),覆盖启动时在场多屏的跨屏拖动。
- **片2(常驻外壳 DPR 重渲)**:给 `FloatToolbar`/`FullScreenBar`/`WindowControls`/`MainWindow`(顶栏快捷条 `retintQuickBar`)重写 **`event()`**(非 `changeEvent`),拦截 `QEvent::DevicePixelRatioChange` 复用各自渲染路径(`retint`/`relayoutMetrics`/`renderIcons`/`retintQuickBar`)重渲图标,闭合运行时**热插拔更高 DPI 屏 / 系统缩放调高**(见 §7 风险3)。MainWindow 直属的 qbar `QToolButton` 无自渲逻辑,须由 MainWindow 处理(Codex 实现审 [中] 采纳)。
  - **实现期关键发现(经 Qt 6.10.1 源码 `qwidget.cpp:9415` 核实 + 测试实证)**:`QEvent::DevicePixelRatioChange` **不经 `changeEvent()` 派发**——`QWidget::event()` 对该类型内部更新字体/DPI 缓存后直接 `break`,不转发 `changeEvent`。故正确钩子是 `event()` 覆写(先调基类再重渲)。**连带修正**:`BrandBadge` 原把 DPR 处理挂在 `changeEvent`(BrandBadge.cpp:63-64)是**死代码**(从不触发),本片一并迁到 `event()`——正是高 DPI 专项审查该揪出的隐患。
  - 代表用例(可离线实证):`WindowControls`/`BrandBadge` 清空图标 → `sendEvent(DevicePixelRatioChange)` → 断言图标被重渲回填(旧 `changeEvent` 写法此用例必失败)。瞬态视图(缩略图角标/信息面板星标/幻灯收藏)在下次重建时自然重渲,列为可接受残留。
- 全量构建 + 全量 ctest 绿 → 标注差距文档 F16 已完成。

## 6. 测试计划(离线化)

- 纯函数无对话框/无网络,`QGuiApplication`(offscreen)下即可跑。
- **测试缝**:`targetDpr` 显式参数绕开「真实屏 DPR」不可控问题。**不硬断自动路径的物理值**——offscreen 的实际 DPR 可受 `QT_SCALE_FACTOR`/环境缩放影响,不能假设恒为 1;故新用例只钉**显式路径**的物理尺寸/DPR/逻辑尺寸三元关系,自动路径仅断言逻辑尺寸恒定+非空。既有 `deviceIndependentSize()==18` 断言与 DPR 无关,任何供给因子下都不破。
- 覆盖(显式路径):锐度供给(2.5/3.0 → ss=3)、下限(1.0 → ss=2)、上限钳制(8.0 → ss=4)、逻辑尺寸恒定;3 参版(自动)非空 + 逻辑尺寸恒定。

## 7. 风险与安全

- **ABI**:采用「保留 3 参符号 + 新增 4 参重载」后,旧 mangled 符号原样保留,旧插件链接**不断**;新符号为增量。仍须**全量重编**依赖 janus-ui 的 exe/测试(新增导出、头变更),否则陈旧产物加载/解析新旧符号错配(**符号解析失败**,非栈错位——修正原文档措辞;`stale-exe-abi-after-header-change` 记忆讲的是 sizeof/成员变更那类,本片不含结构体布局变更)。质量门本就要求全量 build+ctest。
- **内存**:上限钳 4 + 图标皆小尺寸,过量供给内存可忽略(18px@4× = 72×72×4B ≈ 20KB/枚)。
- **风险3 · 运行时 DPI 变更**:「按在场最高屏供给」只覆盖**启动时已在场**的屏;运行中热插拔更高 DPI 屏 / 系统缩放调高,既有 `QIcon` 不会自动重建。片2 给常驻外壳补 `DevicePixelRatioChange` 重渲闭合之;瞬态视图列为可接受残留(下次重建自愈)。
- **无并发/无 IO/无路径/无网络**:纯计算,无 SSRF/穿越/原子写盘面。
- **生命周期**:`QGuiApplication::screens()` 在有 qApp 时安全;无 qApp 早期调用(`qobject_cast<QGuiApplication*>` 得空)退化 DPR=1(下限 2 兜底),不崩。
