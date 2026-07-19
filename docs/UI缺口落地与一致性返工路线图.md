# JanusPic UI 缺口落地与一致性返工路线图

> 生成日期:2026-07-15 | 依据:`功能UI设计缺口分析.dc.html`(claude.ai/design「JanusPic项目设计集成」)+ 全库代码/设计稿多代理审计
> 方法:两轮多代理工作流——(A)12 项待编码功能逐项「读设计稿 + 审代码复用点 → 分片计划」;(B)19 个已实现界面逐屏「设计稿 vs 现有 Qt UI → 一致性判级 + 返工分片」。每项均实证读码,非臆测。
> 定位:**实现前的分片路线图**,不是代码。逐项开工仍走本仓既定「分片 TDD + Codex 复核 + ctest -C Release 回归」。

---

## 0. 结论速览

`功能UI设计缺口分析.dc.html` 是一份**缺口审计仪表盘**(非单个可实现界面)。它把 36 项功能(F01–F36)对照高保真交付包,识别出:

- **12 项已有设计稿、尚未编码的功能** → 本路线图 **Part A(新功能落地)**。
- **4 项「设计欠债」**(F21 压缩包直读 / F18 动图播放 / F04 画中画放大 / F11 网络URL打开):代码已实现但先于设计落地,UI 不符新稿。
- 进一步地,**所有已实现界面里 UI 未按设计的**,都需返工 → 本路线图 **Part B(一致性返工)**,共审 19 屏。

**两份审计的硬结论:**

| | 项数 | 净工期(人日) | 说明 |
|---|---|---|---|
| **Part A 新功能** | 12 | **约 80–110** | 不含 exiv2 法务、发布签名/安装器打包、i18n 英文翻译校审三项「编码外」成本 |
| **Part B 一致性返工** | 19 屏(15 屏需返工) | **约 60–90**(毛估 77–107,计入共享 UI-Kit 规模效应折减) | **0 屏完全达标**;5 屏 minor、12 屏 major、2 屏 mixed |
| **合计** | | **约 140–200 → 计入两部共享基建重叠后 ~120–170** | UI-Kit / 叠加层范式 / 整屏壳等基建同时服务两部 |

> ⚠️ 两轮审计的「★ 星级」口径不一致(Part A 星≈难度档,Part B 星偏重「差异严重度」),**以人日估计为准**,勿横向比星数。

---

## 1. 统一建议排期(合并 A + B)

核心原则:**共享基建先行 → 设计欠债(高可见度)优先 → F34 领衔新功能 → 首屏印象 → 能力群 → 数据面/收尾**。

### 批 0 · 共享基建(build-once,反哺两部)

先建这批「地基」,后续多项功能与返工屏边际成本骤降(综合可省约 10–15 人日):

| 基建 | 服务对象 | 备注 |
|---|---|---|
| **UI-Kit 下沉**:自绘 `JanusSlider`(药丸滑块)+ 复用既有 `SegmentedControl` + 复用既有 `JanusSwitch` | Part B: S-SLIDE / S-PRINT / S-COMPARE / P-EDITTPL / P-CANVAS / P-DISTINCT(6 屏);Part A: F24/F27/F31/F29 等 | **Part B 头号共性问题**:这三类控件仓内均已存在却未复用,原生 QSlider/QCheckBox/相邻 QPushButton 遍地 |
| **看图态透明叠加层范式**(既有 `AerialOverlay`/`MagnifierPanel`:viewport 子控件、几何随缩放平移重定位、主题重着色、fontMetrics 自适应) | F18 动图HUD / F04 画中画 / F35 手势 / F31 OCR框 / F24 HDR HUD / F32 截图选区 | 已有范式,照搬 |
| **3rdparty 源码静态接入**(`cmake/JanusThirdParty.cmake`,仿 libheif/libjxl/libarchive,零运行时 DLL) | F30 exiv2 / F24 tinyexr / F33 Ed25519(monocypher) | 已有基建 |
| **SQLite 存储范式**(`plugins/favorites` FavoritesStore:连接名唯一/双 key 防失联/失败安全) | F28 标签 / F29 重复清理 | 已有范式 |
| **COM/WinRT 调用级 RAII 公寓守卫**(`core/src/WicRuntime.h` ComCallGuard,已实现) | F27 / F31 / F32 / F34 当前默认探测 | 已实现,直接用 |
| **整屏工具窗壳**(`PrintWindow`/`CompareWindow`:菜单/工具栏/状态栏/scrim 模态)+ **C 编辑对话框外壳** `EditDialogShell` / 工作台外壳 `EditorWorkspace` | F30 ExifEditWindow / F29 DuplicateWindow / F32;P-EDITTPL / P-CANVAS / P-DISTINCT | 后者是 Part B 三大重投入屏的公共前置 |
| **IconRepository 图标复用**(emoji/文字 → SVG 图标) | S-STATES / S-SLIDE / S-BROWSE / S-PLUGINHUB | 图标已备,普遍未用 |

### 批 1 · 设计欠债 + F34(最高可见度,先立竿见影)

- **F18 动图播放 HUD**(★★★★☆ 7–10d)— 看图核心高频路径,现零控件,整套 HUD/播放条/键位从零。
- **F04 画中画放大面板**(3.5–4.5d)— 现仅裸 loupe,补玻璃外壳/读数/分段;反向采样数学已验证,风险可控。
- **F11 网络 URL 打开对话框**(3.5–4.5d)— 现为 QInputDialog 顶替,换自绘对话框 + 加载/错误分型态。
- **F21 压缩包直读浏览器**(浏览器 UI 片1-3 约 5–6d;密码/全部抽取属后续增强)— 后端已成,补面包屑归档段/归档模式条/网格接入。
- **F34 默认查看器引导 + 文件关联**(★★ 4–6d)— **用户指定新功能起点**;注册写入器与深链已就绪。

### 批 2 · 首屏印象 + 系统集成快赢

- **S-STATES 空态与加载态**(3.5–4.5d)— 首屏必见,性价比最高。
- **S-BROWSE 文件浏览**(6–9d)— 核心入口,大量原生 chrome 未自绘。
- **F14 托盘常驻**(2–3d)+ **F27 视频缩略图**(2–3d)— 系统集成快赢。
- minor 收尾:**S-DUAL**(1.5–2d)/ **S-CMD**(2–3d)/ **S-FLOAT**(1.5–2.5d);**S-MAIN**(2–3d,须先 DesignSync 定菜单栏基准,见附录)。

### 批 3 · 看图态叠加层能力群 + 编辑壳返工

- 新能力:**F35 手势**(2.5–3.5d)/ **F32 截图**(~2wk)/ **F31 OCR**(1.5–2wk)/ **F24 HDR**(1.5–2wk)。
- 编辑壳返工(**复用批 0 UI-Kit,连续做省重复投入**):**P-EDITTPL**(7–9d)→ **P-CANVAS**(7–10d)→ **P-DISTINCT**(14–18d);穿插 **S-COMPARE**(5–7d)/ **S-SLIDE**(2–3d)/ **S-PRINT**(4–5d)。

### 批 4 · 数据面 + 收尾

- **F28 标签/智能文件夹**(~2wk)/ **F29 重复清理**(~2wk)/ **S-PLUGINHUB**(7–9d)/ **S-INFO**(5–7d)。
- 新库/发布/机械:**F30 EXIF**(~2wk)/ **F33 自动更新**(1.5–2wk)/ **F36 i18n**(编码 4–6d + 翻译校审另计)/ **S-SETTINGS** 补缺行(2–3d,须先确认底层功能支持度,勿塞空壳)。

---

## Part A · 12 项新功能落地计划

> 详细数据提取见工作流原始输出;下方为每项的落地摘要。**F34 为用户指定起点,给出完整分片。**

### 综合共享基建与批次(工作流 synth)

- **批1 系统集成补及格线**(F34 领衔):F34 / F14 / F27
- **批2 看图态叠加层能力群**:F35 / F32 / F31 / F24
- **批3 整理工作台数据面**:F28 / F29
- **批4 新库/发布/机械收尾**:F30 / F33 / F36

---

### ★ F34 默认查看器引导 + 文件关联 — ⭐⭐ / 4–6 天(用户指定起点)

**实现状态**:`partial` —— 注册写入器 `registerFileAssociations()`(`ui/src/SettingsDialog.cpp:1305`)与默认应用深链 `defaultAppsUri()`(`:1412`,按 build/UBR 矩阵判 URI)**已就绪**;现有文件关联页 `buildFileAssocPage()`(`:1429`,15 格式磁贴 + 全选/仅常用 + 计数 + 注册按钮 + 警示条)已在。余量集中在引导横幅、当前默认探测、三分组重排、交接对话框。

**外壳/形态**:设置壳内「文件关联」分页 + 顶部引导横幅 + 模态「即将打开系统默认应用」交接对话框(winScrim)+ 状态栏成功 toast。

**设计要点**:①引导横幅(标题 + 动态计数「N 种常用格式仍由系统照片打开」+ 设为默认/稍后/不再提示);②汇总条(环形进度 已关联/总数 + 全选主格式);③三格式分组(常用/现代/RAW,各带 hint 与组计数,磁贴勾选态);④Windows 交接说明块 + 深链链接;⑤成功态弹模态列出将请求关联的格式 → 前往确认深链 + toast。

**分片**:
- **片1 纯核心**:`DefaultAppProbe`(Win32 COM `QueryCurrentDefault` + HKCU 回退)+ `AssocState` 纯逻辑(算已关联数/分组计数/待接管常用集,可注入 provider 完全可测)+ `unregisterAllAssociations`(与注册对称,注入根可测)。
- **片2 UI**:`buildFileAssocPage` 扁平网格 → 常用/现代/RAW 三个 `SettingsGroup` + `AssocSummaryRing` 汇总环 + 全选主格式;扩展 `refreshAssocCount` 同步环与组计数。
- **片3 UI**:`AssocOnboardingBanner`(计数随 AssocState;设为默认→弹交接对话框;稍后→本会话隐藏;不再提示→写 `ui/assoc/onboardDismissed`)+ `DefaultAppsHandoffDialog`(列格式芯片 + 前往确认走 register+深链)+ 状态栏 toast。
- **片4 接通 + E2E**:设置页「注销所有关联」调 `unregisterAllAssociations`;可选首运行/帮助菜单探测到非默认时引导打开关联页;卸载清理(便携分发以应用内注销为准)。

**关键风险**:①Windows 不能静默改默认(UserChoice 哈希保护),横幅「设为默认」不得伪装成一键接管——现有实现已遵循;②横幅计数须用**有效默认探测态**而非仅保存的勾选态,否则用户已设默认后仍反复提示;③COM 探测不可注入注册表根 → 纯状态模型与 COM 拆开,仅前者严格单测(参照 WIC/COM 调用级 RAII,勿在 DLL TLS 析构 CoUninitialize);④无仓内安装器,卸载清理落为应用内动作。

**新依赖**:Win32 `IApplicationAssociationRegistration`(系统 API,非第三方)。

---

### F30 EXIF 编辑与隐私擦除 — ⭐⭐⭐ / 约 2 周(自参考 ⭐⭐ 上修)

**状态** `partial`(libexif 只读已在)。**上修原因**:需引入 **exiv2** 做跨 EXIF/IPTC/XMP 三命名空间**可写**编辑 + 整屏编辑器,改动面远大于「给只读面板加编辑态」。外壳 C(品红),整屏窗口(参照 PrintWindow/CompareWindow 而非 InfoManager 小对话框)。
**分片**:片0 exiv2 静态接入 + 特性闸 → 片1 `MetadataWriter`(exiv2 元数据-only 就地改写,不重编码像素)→ 片2 可编辑元数据读取扩展(Artist/Copyright/IPTC/XMP + 解码 GPS)→ 片3 `MetadataEditModel` 纯函数(三预设 全清/仅位置/自定义 + 改动摘要)→ 片4 `GpsPreviewCard`(离线示意地图/针,不联网)+ 字段面板 → 片5 `ExifEditWindow` 壳 + 应用确认 + 状态 → 片6 MainWindow 接通(「元数据(&M)」菜单 + InfoManager 属性页「编辑…」入口)+ E2E。
**风险**:exiv2 许可法务另评;元数据-only 写入勿触发像素二次有损;GPS 全移除判定;勿改 ImageMetadata 结构体 sizeof(全量重建 ABI)。**复用**:SafeSaver 原子写盘范式、InfoManagerModel 分组纯函数范式。

### F14 托盘常驻与快速呼出 — ⭐⭐ / 2–3 天(自参考 ⭐ 上修)

**状态** `done` ✅(双门六片落地,见差距清单 F14 条与 `docs/design/F14-tray-resident.md`;实做分片较下述预案多一片:片5 独立出 `TrayLifecycleCoordinator` 驻留决策真值表,设置节为 5 开关)。含 Win32 全局热键 + 注册表开机自启 + 自绘 flyout + close-to-tray 语义改造四块。
**分片**:片1 `AutostartManager`(HKCU Run 键,base)→ 片2 `GlobalHotkeyManager`(RegisterHotKey/WM_HOTKEY,base)→ 片3 `TrayController`+`TrayFlyoutPanel`(ui,不接主窗)→ 片4 设置「托盘与后台」节(4 个 JanusSwitch)→ 片5 main.cpp/MainWindow 接通 + E2E。
**复用**:`SingleInstanceGuard`(base,已实现)、`RecentFiles`(flyout 数据源)。**新依赖**:Win32 user32 RegisterHotKey、HKCU Run 键(均系统 API)。

### F35 鼠标手势 — ⭐⭐ / 2.5–3.5 天

**状态** `done` ✅(双门五片落地,见差距清单 F35 条与 `docs/design/F35-mouse-gestures.md`;实做动作域为内置目录而非 CommandRegistry〔内建动作无稳定 id〕,GestureStore 实名 GestureMap,录制对话框并入片4)。**分片**:片1 `GestureRecognizer` 纯核心(方向序列识别)→ 片2 `GestureStore`(IConfigStore 持久)→ 片3 `GestureOverlay`(透明自绘轨迹 HUD)→ 片4 设置「手势」页 + 录制对话框 → 片5 MainWindow/ImageView 接通(右/中键拖拽,阈值内静态右键仍走原上下文菜单)+ E2E。
**复用**:CommandRegistry(动作派发)、叠加层范式。**无新依赖**。

### F27 视频首帧缩略图 — ⭐⭐ / 2–3 天

**状态** `done` ✅(双门六片落地,见差距清单 F27 条与 `docs/design/F27-video-thumbnails.md`;实做核心类名 `VideoThumbnailer`〔core〕+ 进程级 `VideoThumbQueue`〔ui,单例挂 qApp〕,与原分片设想的差异:提取器并入片1 不单设 Provider 类、片0 增 MF SinkWriter 夹具自举)。**分片实做**:片0 夹具(tiny.mp4 自举+gate.jpg 环境门)→ 片1 `VideoThumbnailer`(THUMBNAILONLY+MTA/STA 分量合并+IPropertyStore+失败分类)→ 片2 BrowseModel(Kind::Video+元数据旁表+KindFilter 双态)→ 片3 `VideoThumbQueue`+网格呈现 → 片4 详情列+信息面板 → 片5 窗口接通(过滤段/外呼播放器信号/焦点兜底/状态栏)+ E2E。
**复用**:ThumbnailGridView/BrowseDetailsView 管线、ComCallGuard。**新依赖**:Windows Shell `IShellItemImageFactory` + `IPropertyStore`(系统,链 shell32/gdi32/propsys)。

### F24 EXR / HDR 色调映射 — ⭐⭐ / 1.5–2 周

**状态** `none`(16-bit 管线 A1 已在,缺显示端控件)。**分片**:片0 tinyexr/.hdr 构建接入 → 片1 `ExrImageSource` 解码 → 片2 `HdrToneMapper` 算子引擎(Reinhard/ACES/Hable/Linear + 曝光/gamma/白点,行级并行)→ 片3 `HdrToneMapPanel` 控制条(算子 2×2 网格 + 三滑块 + 直方图,**用批 0 JanusSlider**)→ 片4 MainWindow 接通 + E2E。**新依赖**:tinyexr(单头 MIT,复用已有 libzlib)+ Radiance RGBE(.hdr)自研小解码器。

### F33 自动更新 — ⭐⭐⭐ / 1.5–2 周(若差分/静默自装延后则 ⭐⭐ / 1 周)

**状态** `partial`(`UpdateChecker` A4 已在)。**分片**:片0 Ed25519 静态接入(monocypher)→ 片1 清单模型 + 验签核心 → 片2 `UpdateDownloader`(进度/续传)→ 片3 `UpdateDialog` 六态模态 → 片4 关于与更新设置页 → 片5 `UpdateInstaller` 重启替换器(仅验签通过)→ 片6 接通 + E2E。
**风险**:**发布侧签名 + 安装器打包流水线是仓外前置**(现无 .iss/.nsi/.wxs);首版建议先做完整包下载 + 验签 + 手动重启,delta/静默后置。**新依赖**:monocypher(SHA-256 用 Qt 内置)。

### F32 屏幕截图 — ⭐⭐⭐ / 约 2 周

**状态** `none`。**分片**:片0 构建接入(Win32 gdi32/user32/dwmapi)→ 片1 `ScreenCapture`+`WindowEnumerator`(GDI 抓虚拟桌面/矩形/HWND + 每屏 DPR 映射)→ 片2 `ScreenshotOverlay` 选区叠加(冻结帧 + 8 柄 resize)→ 片3 放大镜取色 + 窗口高亮 → 片4 确认动作(复制/保存/打开/**交接已实现标注屏**)→ 片5 `PinnedShotWindow` 钉图(可选)→ 片6 接通 + Ctrl+Shift+A + E2E。**复用**:plugins/annotation(注释交接)、剪贴板通道、SafeSaver。**新依赖**:Win32 GDI/DWM(系统)。

### F31 OCR 文字提取 — ⭐⭐ / 1.5–2 周

**状态** `none`。**分片**:片0 core 启用 C++/WinRT → 片1 `OcrEngine` 纯核心(QImage→SoftwareBitmap→`Windows.Media.Ocr`)→ 片2 `OcrController` 异步 + 世代闸 → 片3 `OcrPanel` 侧栏(SegmentedControl 语言 + 可选中结果)→ 片4 `OcrBoxOverlay` 画布叠加 → 片5 接通 + Ctrl+Shift+O + E2E。**复用**:SegmentedControl、AerialOverlay 叠加范式、WicRuntime 公寓 RAII。**新依赖**:`Windows.Media.Ocr`(WinRT,零模型分发,windowsapp.lib)。

### F28 标签 / 关键词 + 智能文件夹 — ⭐⭐ / 约 2 周(8 片)

**状态** `none`。**分片**:片1 `TagStore`(SQLite 建表)→ 片2 智能文件夹规则模型 + 求值(纯)→ 片3 服务接口 + TagsPlugin 注册 → 片4 标签胶囊入网格 + 右栏编辑面板 → 片5 左栏标签筛选 + 智能文件夹面板 → 片6 新建智能文件夹对话框 → 片7 批量赋值对话框 + 选择条 → 片8 FileBrowserWindow 接通(「整理」菜单 + 按标签/关键词过滤)+ E2E。**复用**:FavoritesStore 范式(智能文件夹「收藏」规则读之)、CullStore(「评分」规则)、BrowseModel 过滤、ThumbnailGridView 角标。

### F29 重复 / 相似图片清理 — ⭐⭐ / 约 2 周

**状态** `none`(dHash 已在对比选片)。**分片**:片1 感知哈希上提 core + 分组引擎 → 片2 保留策略 + 删除计划 + 回收执行器(每组≥1 keeper 不变式)→ 片3 扫描协调器 + 后台线程 → 片4 结果网格(DuplicateWindow 壳 + 分组卡/图块)→ 片5 左栏 + 操作条 + 三态 + 相似度阈值滑杆 → 片6 删除确认对话框 + 回收站批删 → 片7 接通 +「整理」菜单 + E2E。**复用**:`SimilaritySort` dHash、回收站删除管线。

### F36 国际化 i18n(中/英)— ⭐⭐⭐ / 编码 4–6 天(+ 英文翻译校审另计)

**状态** `none`(全仓 tr() 仅 `FileBrowserWindow.cpp` 52 处,无 .ts)。**分片**:片0 LinguistTools + qt_add_translations → 片1 `LanguageController`(键→QLocale/.qm)→ 片2 ui/src tr 化机械 pass(56 文件)→ 片3 plugins tr 化(63 文件)+ 插件重译 → 片4 SettingsDialog 语言与区域页 → 片5 MainWindow 接通 + 运行时全局重译(postEvent LanguageChange)+ E2E。**风险**:119 文件逐一补 `retranslateUi`,极易漏;~4400 处英文译文与校审是编码外成本。

---

## Part B · UI 一致性返工(已实现界面 vs 设计稿)

> 审 19 屏,**0 屏完全达标**。判级:**minor 5 · major 12 · mixed 2**。4 项设计欠债(F21/F18/F04/F11)是用户点名重点。

### 判级分桶

| 判级 | 屏 |
|---|---|
| **aligned(达标)** | (无) |
| **minor(小改)** | S-MAIN 主界面 · S-DUAL 双页 · S-CMD 命令面板 · S-FLOAT 悬浮工具栏 · S-SETTINGS 设置 |
| **major(较大返工)** | F21 压缩包 · F18 动图HUD · F04 画中画 · F11 网络URL · S-BROWSE 文件浏览 · S-INFO 信息对话框 · S-COMPARE 对比选片 · S-SLIDE 幻灯片 · S-PLUGINHUB 插件中心 · S-STATES 空态加载 · P-EDITTPL 编辑模板+调色+边框 · P-CANVAS 马赛克+裁剪+缩放 |
| **mixed(部分)** | S-PRINT 打印预览 · P-DISTINCT 水印+滤镜+转换+批处理+标注 |

> 记忆记载「设置/打印已对齐」得到印证:S-SETTINGS 仅 minor、S-PRINT 为 mixed(工作台外壳部分未接令牌),非大缺口。

### 头号共性问题(批量修一次收多屏)

| 共性问题 | 影响屏 | 批修 |
|---|---|---|
| 原生 `QSlider` 未自绘成设计药丸滑块(track/fill/knob+tick+读数),全仓 QSS 无 QSlider 规则 | S-SLIDE / S-PRINT / S-COMPARE / P-EDITTPL / P-CANVAS / P-DISTINCT | **下沉 `JanusSlider`** 一次替换六屏 |
| 分段用相邻 checkable QPushButton 未设 `janusSegment`(:checked 强调不生效),**仓内 `SegmentedControl` 已存在却未复用** | 同上 6 屏 | 统一改用 `SegmentedControl` |
| 开关用原生方形 QCheckBox 而非 40×23 胶囊,**`JanusSwitch` 已存在未用** | S-SLIDE / S-PRINT / S-PLUGINHUB / P-EDITTPL / P-CANVAS / P-DISTINCT | 统一换 `JanusSwitch` |
| 令牌色用错/硬编码(硬编码青黄替 accent-2 品红、内联写死深色、菜单栏白字钉死) | S-MAIN / S-COMPARE / S-PRINT / P-CANVAS / P-EDITTPL / P-DISTINCT | 接主题服务 + tokens 强调族 |
| 编辑/工作台类屏缺 `ws` 全窗外壳(左插件坞/顶栏身份区/前后对比裂像/底栏) | S-PRINT / P-CANVAS / P-DISTINCT / P-EDITTPL | 抽 `EditorWorkspace`/`EditDialogShell` 外壳 |
| 状态图标/徽标缺失或用 emoji/📁,**IconRepository 已备图标未用** | S-STATES / S-SLIDE / S-BROWSE / S-PLUGINHUB | 统一走 IconRepository |

**→ 结论**:批 0 的「UI-Kit 下沉」(JanusSlider + 复用 SegmentedControl + 复用 JanusSwitch)+ 编辑工作台外壳,是 Part B 最高杠杆的一步——先建则 P-EDITTPL/P-CANVAS/P-DISTINCT/S-SLIDE/S-PRINT/S-COMPARE 六屏返工规模效应最大。

### 返工优先级(工作流 synth,含 F21/S-INFO 修复)

1. **F18 动图HUD** — 设计欠债 + 看图核心高频,整套 HUD 几乎从零,可见度最高。
2. **F04 画中画** — 设计欠债,现仅裸 loupe,补外壳/读数/分段收益直观。
3. **F11 网络URL** — 设计欠债,现 QInputDialog 顶替。
4. **S-STATES 空态/加载** — 首屏必见,性价比高。
5. **S-BROWSE 文件浏览** — 核心入口,大量原生 chrome;`role=` 属性未命中 QSS 硬伤明确。
6–8. **P-DISTINCT → P-CANVAS → P-EDITTPL** — 连续做复用下沉 UI-Kit,规模效应最大(引擎/model/撤销栈不动)。
9. **S-COMPARE** — 内联写死深色不接令牌、无主题。
10. **S-PLUGINHUB** — 纯原生,市场后端属功能范围可拆。
11–15. **S-SLIDE / S-CMD / S-SETTINGS / S-FLOAT / S-DUAL** — minor 快速收口。
16. **S-MAIN** — 置末:须先 DesignSync 定菜单栏基准(渐变 vs 扁平),贸然返工反致偏离(见附录)。
（并入设计欠债:**F21 压缩包浏览器** 建议随 S-BROWSE 一并做,同属文件浏览工作台。）

### 逐屏返工摘要

#### 设计欠债 4 项(用户点名重点)

- **F21 压缩包直读浏览器** · major · ★★★★ 9–12d(浏览器 UI 片1-3 仅 5–6d)
  现状:后端(DirectoryNavigator/ArchiveExtractor 扁平抽取 + viewer 环绕翻页)已成,但**设计所绘三栏虚拟目录浏览器 UI 几乎全缺**——归档在网格根本不显示(`BrowseModel.cpp:92` 跳过非图片),面包屑不进 .zip 层级,无归档模式条,加密直接报错。
  分片:片1 BreadcrumbBar 归档感知自绘 → 片2 ArchiveModeBar + 读取索引条 → 片3 归档接入文件浏览器网格(重建虚拟子目录树)→ 片4 密码对话框(**设计 §1.3 列为 v1 非目标,属后续增强**)→ 片5 抽取进度对话框 + 全部抽取。
  风险:片4/5 非纯 UI(回接 core passphrase/进度事件,触已验证抽取状态机);两条并存归档入口(viewer 扁平流 vs 工作台三栏)须归口,勿破坏 viewer 临时目录 lease/护栏。

- **F18 动图播放 HUD** · major · ★★★★☆ 7–10d
  现状:纯自动播放零控件;`FrameSequencePlayer` 仅 start/stop,无帧号/seek/step/pause/speed。
  分片:片1 播放控制抽象层(统一 QMovie 与 APNG,**严禁回归 kMinFrameDelayMs 钳制/单发单帧/loopCount=0/播满停末帧 时间契约与 APNG 组帧安全**)→ 片2 左上信息 HUD 卡 → 片3 底部 playbar(scrub/transport/速度段/循环/导出帧)→ 片4 键位 + 状态栏帧读数 + 导出 toast → 片5 令牌/QSS + 真机抓图视觉回归。

- **F04 画中画放大面板** · major · ★★★★ 3.5–4.5d
  现状:裸方形 loupe(反向采样已对,`WA_TransparentForMouseEvents` 整幅穿透),无头部/读数/倍率分段/pin/dock/close/像素网格。
  分片:片1 玻璃外壳 + 头部栏(撤销整幅穿透,header 可点、loupe 区不拦鼠标)→ 片2 读数行(色板/XY/HEX,复用 P21 取色口径)+ 像素网格 + 状态栏镜像 → 片3 倍率分段 2/4/8×(默认改 4×,复用 SegmentedControl)+ 滚轮/P/G/dock 交互 + 提示条。

- **F11 网络 URL 打开对话框** · major · ★★★★ 3.5–4.5d
  现状:`onOpenFromUrl()` 用 QInputDialog 顶替。
  分片:片1 自绘 `UrlOpenDialog` + 输入态 → 片2 UrlImageFetcher 追加 `progress` 信号(**additive,不动 SSRF/超时/magic-bytes 护栏**)+ 加载态 → 片3 成功卡 + 三错误分型(network/not-image/unsupported)→ 片4 最近网址持久化 + 保留副本 + 状态栏联动。

#### 核心屏

- **S-BROWSE 文件浏览** · major · ★★★★ 6–9d — 路径栏重构为设计 browsebar / 面包屑药丸 / **修 `role=` 属性令 QSS 命中** / 网格单元(folder 图标 + 计数药丸替 emoji + hover)/ 详情视图扁平行 + 缩略图 / 文件夹树节点徽标 + 驱动器用量条。6 片。
- **S-INFO 信息与管理对话框** · major · ★★★★ 5–7d — 补 id-head/tools/foot 外壳 + `.lbtn` 族;属性页自绘(aside sunken/star/mono 路径/ptag 芯片/GPS 图);插件页(plug-row + **自绘 switch** + 搜索/分段);历史页(缩略图行)。4 片。**产品取舍**:合并单对话框+左轨 vs 设计分离对话框,须先拍板。
- **S-COMPARE 对比选片** · major · ★★★★ 5–7d — 移除内联深色 QSS 接主题 + 状态栏 / 工具栏自绘(mode-seg)/ 窗格内 HUD(pane-tag/评级)/ A·B 滑块 + 胶片条 dock 头。4 片。风险:相似排序重排清 m_decoded 为既有高危。
- **S-STATES 空态与加载态** · major · ★★★ 3.5–4.5d — 加载卡(预览+conic spinner+统计+进度)/ 圆形 state-ic 徽标 / recent chip 药丸+缩略色块 / 按钮三态图标 + dropzone / 空文件夹文案。5 片。
- **S-PLUGINHUB 插件中心** · major · ★★★★☆ 7–9d — 窗壳令牌化 + 头/底栏 / 左导航(分组+图标+可更新徽标)/ 已装列表行自绘 / 详情抽屉富化 / 市场外壳(市场后端属功能可拆)。5 片。
- **S-SLIDE 幻灯片放映** · major · ★★ 2–3d — 控制条文字/emoji 键改 SVG 图标 + 实心白播放键 / 设置浮层换 JanusSwitch+SegmentedControl。2 片(**批 0 UI-Kit 直接收益**)。

#### 编辑类插件(共享外壳 + UI-Kit)

- **P-EDITTPL 编辑对话框模板 + 调色 + 边框** · major · ★★★★ 7–9d — 片1 建 `EditDialogShell` C 外壳基类 → 片2 rail 控件件套(SliderRow/段选/开关/色板九宫)→ 片3 ColorAdjustDialog 迁移(不动引擎)→ 片4 FrameDialog 迁移。
- **P-CANVAS 马赛克 + 裁剪旋转 + 缩放导出** · major · ★★★ 7–10d — 片1 编辑控件下沉为 UI-Kit → 片2/3/4 三屏重皮(引擎/model/撤销栈不动)。
- **P-DISTINCT 水印 + 滤镜库 + 格式转换 + 批处理 + 标注** · mixed · ★★★★ 14–18d — 片1 抽 `EditorWorkspace`(ws-dock/ws-top/ws-foot)→ 片2 JanusSlider → 片3 分段/开关/下拉统一 → 片4 水印九宫锚点 → 片5 滤镜瓷砖网格 → 片6 转换白平衡吸管 + 渐变轨(仅补引擎已支持项;**镜头校正节因引擎欠账按附录 B#5 另立项、不塞空壳**)→ 片7 批处理可拖拽操作卡 → 片8 标注壳内收口。

#### minor 收尾屏

- **S-CMD 命令面板** · minor · ★★ 2–3d — 搜索行(图标+命令pill+Esc)/ 页脚 hint chip + 计数 / 分组头图标 + 空态 / 快捷键 per-key chip + 行高 fontMetrics 化。4 片。
- **S-SETTINGS 设置对话框** · minor · ★★ 2–3d — 文件关联磁贴富卡化(与 **F34 合并做**)/ 补设计缺行 + 启动三选下拉(**仅对底层功能已具备者补,勿塞空壳**)。2 片。
- **S-FLOAT 窗口悬浮工具栏** · minor · ★★ 1.5–2.5d — active/hover 强调族补齐 / HUD 气泡快捷键提示。2 片。
- **S-DUAL 双页模式** · minor · ★ 1.5–2d — 双页页框 0.69 比例居中 + 顶栏/卷号强调 / 封面占位版式。2 片。像素级自绘已还原,仅几何微调。
- **S-MAIN 主界面 + 窗口外壳** · minor · ★★ 2–3d — 顶栏配色对齐令牌(QMenuBar 金属渐变→flat)/ 状态栏底色 / 坞控制条形态。**先决**:代码注释引用的 105°渐变/#2a2c31 在本地 app.css 不存在,可能是新设计——**须先 DesignSync 拉主界面新稿定基准**,否则贸然返工反致偏离。

---

## 2. 跨部风险与护栏(逐项开工通用清单)

- **UI 返工不得回归已验证功能逻辑**:Part B 全部聚焦视图层;引擎/model/撤销栈/时间契约/安全护栏一律不动(F18 时间契约、F11 SSRF、F21 抽取状态机、各插件引擎)。
- **自绘控件通用清单**(每个新自绘件对照自查):`hitButton` 全件命中(QCheckBox 子类默认命中区仅原生指示器)· `FontChange` 重算几何 · 焦点环画界内或退出 Tab 链 · 无障碍名落持焦子件 + buddy + 合理 Tab 序。
- **QSS 特异度坑**:`QWidget{font-size}` 会钉死 chrome 几何(字号缩放走 QSS 非 setFont);`QFrame[attr] QLabel`(0,1,2)压过 `QLabel[attr]`(0,1,1);`role=` 等自定义属性须确保被 QSS 命中。
- **自适应**:HUD/面板/卡片按 fontMetrics/比例布局适配 1080p/4K,不写死 px(DPR 会缩放的写死 px → 矮窗裁切)。
- **ABI**:内部非导出类增成员安全;导出函数改签名须**加重载**而非改默认参(dumpbin 验双符号);插件 ABI 尾插虚函数按「新插件 on 旧宿主」方向全量升版门挡。
- **COM/WinRT**:调用级 RAII 公寓守卫,勿在 DLL TLS 析构 CoUninitialize。
- **构建/测试纪律**:GUI QTest 需 `QT_PLUGIN_PATH`;`ctest -C Release` 全量回归;**同一构建树严禁双份 ctest 并发**(GUI 撞车崩 0xc0000409 伪装回归);加导出头改 sizeof 须全量重建防陈旧 exe。
- **视觉核验**:真 exe 挂全局 QSS + 环境变量门控 offscreen PNG 快照 / PrintWindow 抓图像素取样,勿目测判色(前台自动化本环境不可行)。

---

## 附录 A · 方法与数据来源

- 依据设计源:claude.ai/design 项目「JanusPic项目设计集成」(projectId `3a5f593d-335e-433a-ad4c-fd02ad88a781`),含 16 份新 `.dc.html` 功能设计稿 + 仓内 `design_handoff_januspic/` 25 屏交付包。
- Part A 工作流:12 审计代理 + 1 综合,1.19M tokens,0 错。
- Part B 工作流:19 审计代理 + 1 综合;**F21 因输出超 StructuredOutput 上限失败、S-INFO 返回占位串**,两者已用独立代理补审并并入(本文数据为修复后)。

## 附录 B · 已知需先拍板 / 澄清项

1. **S-MAIN 菜单栏基准**:代码注释的渐变配色本地 app.css 不存在,需先 DesignSync 拉主界面最新稿确认是「扁平」还是「新渐变」,再定返工方向。
2. **F21 密码 UI**:设计 doc §1.3 将加密包密码框列为 **v1 非目标**;是否本轮做,需产品确认(本文按后续增强排片4/5)。
3. **S-INFO 对话框形态**:设计倾向「分离对话框 + 头部图标」,现实现为「合并单对话框 + 左轨」,是产品取舍,动壳前须拍板。
4. **编码外成本**:F30 exiv2 许可法务、F33 发布签名 + 安装器打包流水线(仓内现无 .iss/.nsi/.wxs)、F36 ~4400 处英文翻译校审——均在人日估计之外,需单独立项。
5. **S-SETTINGS / P-DISTINCT 的「功能欠账」**:部分设计控件背后功能未实现(如启动三选、镜头校正引擎),返工时**只补底层已支持项**,功能欠账另立项,勿塞空壳。
