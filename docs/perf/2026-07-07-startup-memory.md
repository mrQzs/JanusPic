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
DirectWrite 引擎按变量字体的命名权重实例(Noto 约 9 个)多重驻留字体
数据:17MB × ~10 份 ≈ 186MB,与实测吻合。程序自身底座(Qt 核心 +
janus 库 + OpenCV/MKL + 17 插件 + 其余小字体)合计 ~85MB。

## 方案 2(文件注册替代内存注册):实测无效,已回滚

改 `loadBundledFonts` 为「qrc 释出到 CacheLocation/fonts + QSaveFile
原子落盘 + `addApplicationFont(文件)`,失败回退内存注册」,TDD 红绿全过
(释出/尺寸/二次启动零拷贝断言)。**实测 Private 271.3MB,零收益**——
Qt(6.10)DirectWrite 字体库对文件注册的 application font 同样走内存
驻留,不走 DWrite 文件引用映射。按「无效优化不入库」回滚,勿再试同路。

## 方案 1(变量字体换静态权重):唯一有效杠杆

- 实测锚点:摘除 NotoSansSC 后 85.4MB(理论下界,即完全不带 CJK)。
- 预估(未实施,静态字体的 DWrite 驻留倍数未实测):静态 OTF 无命名
  实例,每权重 ~1-2 份驻留。
  - 静态双权重(Regular+Medium,每个 ~8-11MB):85 + 30~40 ≈
    **115~125MB**(较现状省 ~150MB);
  - 子集化(常用字库,每个 ~3-5MB):≈ **95~105MB**(省 ~170MB)。
- 需引入静态字体资产(Google Fonts NotoSansSC 静态版或 pyftsubset
  子集化),属视觉资产决策。

## 其余观察

- `QT_WIDGETS_RHI=0` 无变化(非 Widgets RHI backing store 问题)。
- dxcompiler/dxil 等 D3D 面合计 ~16MB(offscreen 与 freetype 差值),
  正常开销。
- 会话恢复(`ui/general/restoreSession` 默认开)在有 lastDocument 时
  启动即解码上次的图:16-bit 12.6MP 会再叠 ~96MB 帧 + 显示副本——
  与本诊断的裸启动数字无关,但解释「开过图后再启动更大」的感知。
