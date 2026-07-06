# 启动内存诊断:264MB Private 归因与字体方案实验(2026-07-07)

> 起因:用户观察「程序打开就占用 200 多 MB」。本文记录归因实验与两个
> 候选方案的实测结论(其一无效,防将来重试)。
> 环境:Windows 11 / Release / vs-x64-opencv / 无图裸启动(欢迎页,
> 注册表无 session/lastDocument)。测量:Get-Process WorkingSet64 /
> PrivateMemorySize64,启动后 4s 采样。

## 归因分解(对照实验)

| 配置 | Private | 说明 |
|---|---|---|
| 正常启动(qwindows + DirectWrite) | 264~271MB | 基准现象 |
| 摘除全部插件(17 个) | 263.8MB | 插件贡献 ~0.4MB,排除 |
| 窗口 800×600 / 最大化 | 271.1MB(不变) | 非 backing store,排除 |
| qwindows + **FreeType 字体引擎** | **80.6MB** | 差 ~190MB = DWrite 字体栈 |
| offscreen(无窗口栈) | 64.1MB | 窗口/D3D 面 ~16MB |
| **摘除 NotoSansSC 变量字体**(DWrite) | **85.4MB** | **该字体单独 ~186MB** |

**结论**:主因是打包的 16.9MB `NotoSansSC-VariableFont_wght.ttf`(中文
**变量字体**)经 `addApplicationFontFromData`(内存字体)注册后,Windows
DirectWrite 引擎多重驻留字体数据。「17MB × ~10 份」是由实测差额 186MB
反推的**解释模型**(与 Noto 命名权重实例数 ~9 个量级吻合),非直接观测
的驻留实例数(Codex 复核标注)。程序自身底座(Qt 核心 + janus 库 +
OpenCV/MKL + 17 插件 + 其余小字体)合计 ~85MB。

## 方案 2(文件注册替代内存注册):实测无效,已回滚

改 `loadBundledFonts` 为「qrc 释出到 CacheLocation/fonts + QSaveFile
原子落盘 + `addApplicationFont(文件)`,失败回退内存注册」,TDD 红绿全过
(释出/尺寸/二次启动零拷贝断言)。**实测 Private 271.3MB,零收益**——
Qt(6.10)DirectWrite 字体库对文件注册的 application font 同样走内存
驻留,不走 DWrite 文件引用映射。按「无效优化不入库」回滚,勿再试同路。

## 方案 1 终案(片F1,已实施):移除 CJK 打包,中文回退系统雅黑

用户决策「看图器职责还是看图」:不打包任何 CJK 字体。落地(TDD):
- 删 qrc 条目与 17MB 字体文件;loadBundledFonts 移除该行;
- 8 处字体回退链把 "Noto Sans SC" 换/删为显式 "Microsoft YaHei"
  (ThemeStyleSheet 全局 QSS、DualPageWindow ui/mono、JanusStatusBar、
  ThumbSizeSelector、CropRotateDialog、CompareWindow、SlideshowWindow、
  StateView);
- 红:ThemeFontsTest「Noto 资源不得存在」防回潜断言 + SlideshowWindow
  雅黑断言先红;绿:资产移除后全过;StateView/CompareWindow 链本已含
  雅黑(意图保持)。
- **实测:裸启动 Private 81.0MB(原 264~271MB,省 ~190MB / -70%)**;
  带会话恢复图 74.7MB 量级;全量 ctest 125/125 绿;真机截屏验证菜单/
  状态栏/胶片栏中文(含中文文件名)雅黑渲染正常,无豆腐块。
- 附带收益:安装包体积 -16.9MB。
- 若将来品牌字形要求回归,备选是静态双权重(预估 115~125MB)或子集化
  (95~105MB),勿再用变量字体内存注册。

## 其余观察

- `QT_WIDGETS_RHI=0` 无变化(非 Widgets RHI backing store 问题)。
- dxcompiler/dxil 等 D3D 面合计 ~16MB(offscreen 与 freetype 差值),
  正常开销。
- 会话恢复(`ui/general/restoreSession` 默认开)在有 lastDocument 时
  启动即解码上次的图:16-bit 12.6MP 会再叠 ~96MB 帧 + 显示副本——
  与本诊断的裸启动数字无关,但解释「开过图后再启动更大」的感知。
