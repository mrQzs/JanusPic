# 字体库内存:Qt DirectWrite 字体库复制全部已装字体索引(2026-10-29)

> 起因:用户打开一张 165×165 的二维码图,任务管理器显示约 106 MB。
> 环境:Windows 11 / Release / build/vs-x64 / Qt 6.10.1 / 4K 屏 200% 缩放 / 窗口最大化。
> 本机字体:C:\Windows\Fonts 747 个文件 + 用户字体 55 个文件(共 833 MB,含大量中日韩字体族)。
> 测量:对进程逐段 VirtualQueryEx + QueryWorkingSetEx,按分配块归类(只读,不注入)。

## 归因(同一张图,刚启动)

| 项 | 私有提交 | 说明 |
|---|---|---|
| DirectWrite 字体集 | 46.8 MB | 12 块约 4 MB 的分配,内容是全部已装字体的名称 / 度量 / 许可证文本(Noto Sans JP/KR/SC 各字重、Sitka、Segoe UI Variable、STKaiti…) |
| 窗口后台缓冲 | 30.4 MB | 最大化 3864×2088 物理像素 × 4 字节(光栅后台缓冲),随窗口大小变 |
| NT 堆 | 22.8 MB | Qt 控件、样式表、图标、26 个插件、翻译 |
| 其它 | 5.3 MB | |
| 图片本身 | ≈0.1 MB | 165×165 |
| **合计** | **105.3 MB** | 闲置后字体集页面被系统换出,任务管理器会降到 ~77 MB |

## 对照实验

同一构建、`--new-instance`、最小化启动,4 秒后采样:

| QT_QPA_PLATFORM | 私有提交 | 字体集 |
|---|---|---|
| (默认,DirectWrite 字体库) | 105.3 MB | 46.8 MB |
| `windows:fontengine=gdi` | 64.5 MB | 0 |
| `windows:fontengine=freetype` | 59.5 MB | 0 |

最小 Qt 程序(只建 QGuiApplication、注册打包字体、画几行字)排除了本程序自身的影响:

| 配置 | 私有提交 |
|---|---|
| DirectWrite 字体库 + 打包字体 | 62.4 MB(字体集 47.2) |
| DirectWrite 字体库,不注册打包字体 | 59.4 MB(字体集 47.3) |
| GDI 字体枚举 + 打包字体 | 13.6 MB |

结论:字体集由 Qt 6.8 起默认的 `QWindowsDirectWriteFontDatabase` 产生,与是否注册内存字体无关,
大小随本机已装字体数量增长(字体少的机器会小得多)。2026-07-07 的 NotoSansSC 问题
(docs/perf/2026-07-07-startup-memory.md)是另一回事:那是打包的变量字体本身被多重驻留。

## 方案(已实施)

1. `app/src/main.cpp`:没人指定平台时,构造 QApplication 前设
   `QT_QPA_PLATFORM=windows:fontengine=gdi`,构造完撤掉(不传给子进程)。GDI 枚举字体;
   绘制:缩放不为 100% 时仍是 DirectWrite 引擎,100% 时是 GDI 引擎——与 Qt 6.7 以前的默认
   相同,外观与 DirectWrite 的 GDI_CLASSIC 渲染模式(DirectWrite 字体库在 100% 下的默认)一致。
2. GDI 只认可变字体的默认实例,Space Grotesk 可变字体的默认实例是 Light(300),正文会整体变细;
   改为打包五个静态字重(scripts/make-static-fonts.py 从同一可变字体切出,
   Light / Regular / Medium / SemiBold / Bold)。顺带修正:原先 DirectWrite 字体库下 600 字重
   的拉丁文字实际显示为常规体(可变字体没有 SemiBold 命名实例),现在是真正的半粗。
3. 渲染对比(最小程序,200%):300 / 400 / 500 / 700 与原先一致,600 变为半粗;中文(雅黑)与
   JetBrains Mono 不变。

## 没动的

- 窗口后台缓冲 30 MB:改用 GPU 后台缓冲只是把内存挪到显存并加载显卡驱动,不划算。
- NT 堆 23 MB:界面与插件的正常开销,本次未细分。
