# Handoff: JanusPic — 全套界面集(看图态 + 编辑态 + 系统)

> 给使用 Claude Code(或任意开发者)的实现交接包。
> 这份 README 力求**自足**:没参与过设计对话的人,照此 + 附带的 HTML 文件即可还原全部界面。

---

## 1. Overview

**JanusPic** 是一个桌面看图 / 轻修图工具,设计哲学是「一体两面 / Janus」:
- **看图态(Viewer)** — 默认、安静、为「看」优化,主色 **青(cyan)**。
- **编辑态(Editor)** — 能力按需浮现的非破坏式编辑工作台,主色 **品红(magenta)**。

本包含 **22 个高保真界面**,覆盖看图、浏览、对比选片、放映、命令面板、以及 13 个编辑插件(调色 / 滤镜 / 裁剪 / 缩放导出 / 水印 / 马赛克 / 标注 / 边框 / 批处理 / 格式转换·RAW 冲洗 / 打印预览 等),加上设计系统与设置。

---

## 2. About the Design Files(务必先读)

本包里的 `.html / .css / .js` 是**设计参照稿(design references)**,用 HTML 做的高保真原型,用来表达**最终视觉与交互意图**——**不是要直接搬进产品的生产代码**。

你的任务是:**在目标代码库的现有环境里复刻这些设计**,沿用其既有的组件库与工程约定。

> ⚠️ **目标技术栈线索**:`tokens.css` 顶部注释写明「可直接映射到 **Qt QPalette + QSS** 变量」,且 z 层级、字阶都按桌面 HiDPI 设计。**这套界面的预期落地目标是 Qt(C++/PySide/PyQt)桌面应用**。
> - 若你的工程是 Qt:把 §6 的 design tokens 映射成 QSS 变量 / 一份 palette,把 §5 的组件 kit 复刻成可复用 QWidget / QSS class。
> - 若是别的栈(Web/React、Electron、Flutter…):同样先落 tokens,再落组件,最后逐屏拼装。
> - 若尚无工程:Electron + Web 技术栈能最快复刻这套(HTML 稿本就是 Web),但 Qt 更贴合"原生桌面看图器"的性能诉求——按项目定位选。

---

## 3. Fidelity:**高保真(hi-fi)**

所有屏都是 hi-fi:颜色、字阶、间距、圆角、阴影、交互态都已定稿。请**像素级复刻**外观,用代码库现有的控件实现交互。精确数值见 §6,以及——**最权威的是附带的 CSS 文件本身**(`tokens.css` 是单一事实源)。

---

## 4. 架构:三种界面外壳

复刻前先理解这三种"壳",22 屏都是它们的实例:

### A. 看图态外壳(青) — `app.css` / `app.js`
全窗口看图器:顶部菜单栏 + 中央画布舞台(`--stage`,带 checkerboard)+ 底部状态栏 + 可叠加的 HUD / 鸟瞰图 / 取色十字 / 放大镜浮窗(z 层级见 tokens `--z-overlay-*`)。
- 用此壳:`主界面`、`文件浏览`、`对比选片`、`幻灯片放映`。

### B. 编辑态工作台外壳(品红) — `plugins.css` / `plugins.js`(class `.ws`)
全窗口单功能编辑台,CSS Grid 三列:**插件坞(56px)| 画布 | 右侧参数面板(364px)**,加顶栏与底栏。
```
grid-template-areas:
  "dock top    top"
  "dock canvas panel"
  "dock foot   foot";
```
- **关键**:`.ws` 作用域内把 `--accent` 整体重映射为 `--accent-2`(品红),这样同一套青色控件在编辑态自动变品红。
- 用此壳:`调色`、`滤镜库`、`缩放导出`、`水印`、`边框`、`批处理`、`格式转换`、`打印预览`。

### C. 编辑对话框外壳(品红) — `edit.css`(class `.dialog`)
浮在淡化看图器之上的居中模态对话框:`预览区(对比滑块)+ 参数轨 + 操作栏`;以及画布圈选范式 `.cropmode`(裁剪 / 马赛克用)。
- 同样把 `--accent` 重映射为品红。
- 用此壳:`编辑对话框模板`、`裁剪旋转`、`马赛克`、`标注`。

> 看图态(A)与编辑态(B/C)的唯一系统性差异就是**主色青↔品红**。其余控件 kit 完全共享。

---

## 5. 共享组件 Kit(class → 复刻清单)

定义在 `edit.css`(基础)+ `plugins.css`(工作台专业组件)。复刻成你框架里的可复用组件:

| Class | 组件 | 要点 |
|---|---|---|
| `.slider` (+`.grad`,`data-bip`) | 滑块 | track / fill / knob;`data-bip=1` 为双极(中点 0);`.grad` 为渐变轨(白平衡/HSL)。绘制逻辑见 `plugins.js: paintSlider()` |
| `.selectf` | 下拉触发器 | 点击弹 `.rawmenu` 浮层菜单 |
| `.rseg` | 分段控件(段选) | `button.on` 为选中 |
| `.cmp-seg` | 对比段选 | 原图 / 对比 / 结果 |
| `.switch` (`.on`) | 开关 | 38×22 圆角胶囊 |
| `.chip2` (`.on`) | 预设 chip | 胶囊标签 |
| `.numfield` / `.stepper` | 数字输入 / 步进 | 带单位与 ± 步进 |
| `.posgrid` | 九宫格定位 | 水印位置 |
| `.fmt-card` | 格式卡 | 导出 / 转换格式选择 |
| `.curve-wrap` / `.curve-box` | 色调曲线 | SVG 可拖点,见 `palette.js` |
| `.hsl-dot` | HSL 颜色混合器 | 见 `palette.js` |
| `.crop-overlay` / `.crop-h` | 裁剪手柄 | 见 `crop.js` |
| `.lab-grid` / `.lab-card` | 滤镜大图网格 | 见 `filters.js` |
| `.histo` | 直方图 | 调色用条形;格式转换用 SVG RGB(见 `raw.js`) |
| `.toast` | 吐司提示 | `plugins.js: toast()` |
| `.btn2` `.btn-cancel` `.btn-apply` `.applywrap` | 操作栏按钮 | 主按钮 + 分体下拉 |

### 共享行为(`plugins.js` 暴露的 `window.JP`)
复刻这些通用交互:`wireTheme()` 主题切换、`paintSlider/initSliders/sval` 滑块、`wireCompare()` 原图/对比/分屏拖动、`wireZoom()` 缩放 HUD、`wireCollapse()` 折叠分组、`wireFooter()` 撤销/重做/重置/应用、`resetSection()` 分组重置、`toast()`。

---

## 6. Design Tokens(摘要 — 权威源见 `tokens.css`)

> `tokens.css` 是**单一事实源**。务必让 Claude Code 先消化它,映射成你工程的主题变量(Qt:QSS 变量 / palette;Web:CSS 变量或主题对象),再写任何界面。下面是速览。

**品牌双主色(跨主题恒定)**
- `--janus-cyan: oklch(0.66 0.115 220)` — 看图态锚点
- `--janus-magenta: oklch(0.60 0.180 352)` — 编辑态锚点

**交互主色(浅色主题)**
- 青:`--accent: oklch(0.62 0.115 222)`(hover `0.56` / press `0.50`);soft `oklch(0.93 0.035 220)`;line `oklch(0.78 0.075 220)`
- 品红:`--accent-2: oklch(0.56 0.175 352)`(hover/press 同规律);soft `oklch(0.94 0.045 350)`;line `oklch(0.80 0.090 350)`

**间距(4pt 制)**:0 / 4 / 8 / 12 / 16 / 24 / 32 / 48 / 64 px (`--space-0..8`)

**圆角**:xs 4 · sm 6 · md 9 · lg 14 · xl 20 · pill 999 px

**字体**
- UI:`Space Grotesk` → `Noto Sans SC` → system(中英混排)
- 等宽:`JetBrains Mono`(数值 / EXIF / 尺寸 / 文件名)

**字阶(桌面 HiDPI,基准 13px)**:2xs 10 · xs 11 · sm 12 · base 13 · md 14 · lg 16 · xl 20 · 2xl 26 · 3xl 34 · 4xl 46 px。字重 400/500/600/700。行高 tight 1.2 / normal 1.45。

**描边**:hair 1 · 1.5 · 2 px。文字三级:`--text` 0.28 / `--text-muted` 0.50 / `--text-faint` 0.64(明度,浅色)。

**表面层(浅色)**:stage 0.925 → surface 0.992 → surface-raised 1.0 → sunken 0.965 → hover 0.955 → active 0.93。hairline 0.90 / strong 0.84。

**状态色**:success `oklch(0.60 0.13 155)` · warning `oklch(0.70 0.14 75)` · danger `oklch(0.58 0.18 25)`。

**阴影**:`--shadow-1/2/3/overlay`(见 tokens;Qt 下需自绘或用 QGraphicsDropShadowEffect 近似)。

**z 层级(画布叠加层避让)**:stage 0 · 鸟瞰 20 · HUD 30 · 取色 40 · 圈选 50 · 放大镜 60 · chrome 100 · 悬浮工具条 120 · dialog 200。

**主题机制**:`<html data-theme="light|dark">`,深色为护眼沉浸态。所有色用 `oklch()` 表达;切换持久化在 `localStorage['janus-theme']`。

---

## 7. Screens / Views(逐屏)

> 每屏的**精确布局/尺寸/数值**以对应 HTML+CSS 文件为准(已附在本包)。下表给用途、外壳与关键文件,便于定位。

### 看图态 Viewer(主色青)
| 屏 | 文件 | 用途 | 外壳 / 专属文件 |
|---|---|---|---|
| 主看图界面 | `JanusPic 主界面.html` | 单图沉浸看图;HUD / 鸟瞰 / 取色 / 放大镜叠加层 | A · `app.css` `app.js` |
| 文件浏览 | `JanusPic 文件浏览.html` | 文件夹 + 缩略图;网格/详情 + 信息面板 | `browse.css` `browse.js` |
| 对比选片 | `JanusPic 对比选片.html` | 多图并排比对;评级、标记、筛选 | `compare.css` `compare.js` |
| 幻灯片放映 | `JanusPic 幻灯片放映.html` | 全屏放映;过场与节奏 | `slideshow.css` `slideshow.js` |
| 插件命令面板 | `JanusPic 命令面板.html` | 全局命令检索 (Ctrl+K) | `plugins.css` `plugins.js` |
| 信息与管理 | `JanusPic 信息与管理对话框.html` | 属性 / 直方图 / EXIF / 历史 对话框 | `info.css` `info.js` |
| 空 / 错 / 载态 | `JanusPic 空态与加载态.html` | 空、错误、加载占位规范 | `states.css` `states.js` |

### 编辑态 Editor(主色品红)
| 屏 | 文件 | 徽标 | 外壳 / 专属文件 |
|---|---|---|---|
| 调色 | `JanusPic 调色.html` | P13 | B(`.ws`)· `palette.css` `palette.js`(曲线/HSL/直方图) |
| 滤镜库 | `JanusPic 滤镜库.html` | P19 | B · `filters.js`(大图网格) |
| 裁剪 / 旋转 | `JanusPic 裁剪旋转.html` | P11 | C(`.cropmode`)· `crop.js` |
| 缩放 / 导出 | `JanusPic 缩放导出.html` | P12 | B · `resize.js` |
| 水印 | `JanusPic 水印.html` | P16 | B · `watermark.js`(九宫格定位) |
| 马赛克 | `JanusPic 马赛克.html` | P17 | C · `mosaic.js` |
| 标注 / 圈注 | `JanusPic 标注.html` | P21 | C · `annotate.css` `annotate.js`(图层) |
| 边框 / EXIF | `JanusPic 边框.html` | P18 | B · `border.js` |
| 批量处理 | `JanusPic 批处理.html` | P20 | B · `batch.css` `batch.js`(队列 + 流水线) |
| 格式转换 / RAW 冲洗 | `JanusPic 格式转换.html` | P22 | B · `raw.css` `raw.js`(RGB 直方图 / 白平衡 / 影调 / 镜头校正 / 输出格式) |
| 打印预览 | `JanusPic 打印预览.html` | P23 | B · `print.css` `print.js`(纸张/版式/边距/份数/色彩管理 + 实时纸张台面) |
| 编辑对话框模板 | `JanusPic 编辑对话框模板.html` | — | C · `edit.css`(对话框骨架规范) |
| 插件中心 | `JanusPic 插件中心.html` | — | `pluginhub.css` `pluginhub.js`(浏览/安装/启停) |

### 系统 System
| 屏 | 文件 | 用途 |
|---|---|---|
| 设计系统与 Tokens | `JanusPic 设计系统.html` | 活的样式指南:色彩 / 字体 / 图标 / 组件 |
| 设置 / 偏好 | `JanusPic 设置.html` | 主题 / 关联 / 缓存 / 快捷键(`settings.css` `settings.js`) |
| 界面总览(索引) | `JanusPic 总览.html` | 全部 22 屏的实时缩略图导航,**建议从这里开始浏览** |

---

## 8. Interactions & Behavior(跨屏通用)

- **主题切换**:任意 `[data-theme-toggle]` 元素 → 翻转 `<html data-theme>`,写 `localStorage['janus-theme']`,图标 moon↔sun。
- **对比预览**:`.cmp-seg` 三态(原图 / 对比 / 结果);"对比"态显示可拖动分屏竖线(`.cv-split`,clip-path inset),拖动改 `--split`。
- **缩放 HUD**:fit / − / 百分比 / +,步进档位数组。
- **下拉菜单**:点 `.selectf` → body 上挂 `.rawmenu` 浮层,按触发器位置定位,选中回填文本并 apply;点击空白/resize 关闭。
- **折叠分组**:`.sec-head.click` 切 `.collapsed`,chevron 旋转。
- **撤销 / 重做 / 重置 / 应用 / 取消**:底栏统一,`wireFooter()`。
- **吐司**:右下/居中胶囊,1.6s 自动消失。
- **图标**:`icons.js` 注入一个隐藏 SVG sprite;用法 `<svg class="i"><use href="#i-xxx"></use></svg>`(stroke 用 currentColor)。Qt 下改用 QIcon / SVG 资源,id 命名沿用。

各屏专属交互(曲线拖点、裁剪手柄、批处理队列、RAW 实时滤镜、打印纸张几何计算等)见对应 `*.js`,逻辑均有中文注释。

---

## 9. State Management(复刻时需要的状态)

设计稿是纯前端模拟,但已隐含每屏的状态形状。落地时:
- **全局**:当前主题、当前图 / 选区、缩放比例、视图模式(网格/详情)。
- **编辑插件**:各参数值(滑块/开关/段选)、对比模式、撤销栈、预设选择;非破坏式——参数存为「配方」叠加在原图上(见 `raw.js` / `palette.js` 注释)。
- **打印预览**(`print.js` 的 `S` 对象是现成范本):纸张/方向/无边距、版式(single/nup/contact)+ 每页张数/列数、缩放模式、四向边距+联动锁、份数、色彩管理、页面标记、当前页;`render()` 据此重算纸张几何 + 分页 + 摘要。
- **批处理**:任务队列(每项:源、操作流水线、状态、进度)。

---

## 10. Assets

- **图标**:全部内联在 `icons.js`(一套描边风 SVG sprite,id 形如 `#i-zoom-in` `#i-print` …)。无外部图标依赖。
- **占位图**:界面里的"照片"都是 CSS 合成的港口日出场景(`.scene`,见 `plugins.css`)——这是**占位**,产品里替换为真实图像渲染管线 / 缩略图。
- **字体**:Google Fonts 的 `Space Grotesk` + `Noto Sans SC` + `JetBrains Mono`。Qt 下需随包内嵌这三种字体文件。
- 无位图资源、无品牌 logo 图片(logo 是纯 CSS 的青/品红双色圆,见各页 `.dock-logo` / `.logo`)。

---

## 11. Files(本包清单)

所有文件**平铺**在本文件夹内,HTML 对 `tokens.css` / `icons.js` 等的相对引用可直接解析——**双击任意 `JanusPic *.html` 即可在浏览器查看原型**。建议入口:`JanusPic 总览.html`。

- 入口/索引:`JanusPic 总览.html`、`JanusPic 设计系统.html`
- 22 个界面 HTML:见 §7 各 `JanusPic *.html`
- 基础:`tokens.css`(令牌)、`icons.js`(图标 sprite)
- 外壳:`app.css`/`app.js`、`plugins.css`/`plugins.js`、`edit.css`
- 各屏专属 css/js:见 §7 表格"专属文件"列

---

## 12. 建议的实施顺序(给 Claude Code)

1. **先落地基**:把 `tokens.css` 映射成工程主题(Qt:QSS 变量/palette;含浅深两主题与青/品红双主色)。提交 review。
2. **再落组件 kit**(§5):slider / select / segmented / switch / chip / numfield / toast / footer 按钮 …,做成可复用控件。提交 review。
3. **搭三种外壳**(§4):看图态、工作台 `.ws`、对话框 `.dialog`/`.cropmode`。
4. **逐屏拼装**,不要一次做完 22 屏。建议次序:`主界面` → `文件浏览` → `调色`(验证工作台+曲线/HSL)→ `裁剪旋转`(验证圈选范式)→ 其余编辑插件 → 系统屏。每屏 review 后再下一屏。
5. 每屏实现前,先让 AI **读对应 HTML+CSS+JS** 并复述布局与交互,再动手。

> 黄金法则:**tokens 与组件 kit 先行且全局复用**,这是 22 屏视觉一致的根本。直接逐屏抄会失控。
