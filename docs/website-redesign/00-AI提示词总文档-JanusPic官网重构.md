# JanusPic.com 官网重塑 · `/teamwork` AI 提示词总文档

> **用途**：统领 **JanusPic｜双映（https://januspic.com/）**「数学对称美学 × 四层三维立体器物感 × 七章文学叙事」全站重构工程的总控说明书与 `/teamwork` 指令发射台。  
> **分批设计文档目录**：`d:\Code\JanusPic\docs\website-redesign\`  
> **目标网站源码目录**：`d:\Code\JanusPic\website\`

---

## 1. 文档体系索引与批次路线图

整套重构工程拆分为 **6 个正交递进的批次**，前 5 批在本地 `d:\Code\JanusPic\website\` 完成从数学地基、三维主舞台、对称双联卷、光学金字塔星图到终章文学统稿的全量铸造与浏览器实测，第 6 批执行极限合成调优、密码学 CSP 封存并原子级部署至线上 `https://januspic.com/`：

| 批次 | 独立设计规范文档 | 核心建设内容 | 主要读写文件 |
|---|---|---|---|
| **批次一 (`WEB-B1`)** | [01-批次一-数学网格与三维材质设计系统.md](./01-%E6%89%B9%E6%AC%A1%E4%B8%80-%E6%95%B0%E5%AD%A6%E7%BD%91%E6%A0%BC%E4%B8%8E%E4%B8%89%E7%BB%B4%E6%9D%90%E8%B4%A8%E8%AE%BE%E8%AE%A1%E7%B3%BB%E7%BB%9F.md) | $\varphi$ 黄金比例与斐波那契令牌、$D_1$ 中轴子午线网格、四层 CSS 3D 凹凸金属原语、SVG 极坐标制图底层、三段对称顶栏与右侧游标卡尺导航器 | `assets/styles.v3.css`<br>`assets/app.v3.js`<br>`index.html`（骨架） |
| **批次二 (`WEB-B2`)** | [02-批次二-中轴圣殿首屏与三维立体主舞台.md](./02-%E6%89%B9%E6%AC%A1%E4%BA%8C-%E4%B8%AD%E8%BD%B4%E5%9C%A3%E6%AE%BF%E9%A6%96%E5%B1%8F%E4%B8%8E%E4%B8%89%E7%BB%B4%E7%AB%8B%E4%BD%93%E4%B8%BB%E8%88%9E%E5%8F%B0.md) | **序章 · 破晓双映**（$1:\varphi:1$ 中轴对称首屏、3D 悬浮金属双瓣徽标与星盘、双语镜像诗碑）+ **第一章 · 空间解构**（「组装态 ⇄ 四层三维爆炸分解态」3D 桌面窗口舞台） | `index.html`（序章+一章）<br>`assets/styles.v3.css`<br>`assets/app.v3.js` |
| **批次三 (`WEB-B3`)** | [03-批次三-镜像对偶架构卷与六境立体画板.md](./03-%E6%89%B9%E6%AC%A1%E4%B8%89-%E9%95%9C%E5%83%8F%E5%AF%B9%E5%81%B6%E6%9E%B6%E6%9E%84%E5%8D%B7%E4%B8%8E%E5%85%AD%E5%A2%83%E7%AB%8B%E4%BD%93%E7%94%BB%E6%9D%BF.md) | **第二章 · 左右对偶**（3D 等轴微内核耦合碑 + 4 对子午线镜像咬合器物铭板）+ **第三章 · 六境流转**（3 观物 × 3 造物环抱选择器 + M1~M6 六套真实 3D 立体场景画板） | `index.html`（二章+三章）<br>`assets/styles.v3.css`<br>`assets/app.v3.js` |
| **批次四 (`WEB-B4`)** | [04-批次四-精密光学金字塔与二十八宿星图.md](./04-%E6%89%B9%E6%AC%A1%E5%9B%9B-%E7%B2%BE%E5%AF%86%E5%85%89%E5%AD%A6%E9%87%91%E5%AD%97%E5%A1%94%E4%B8%8E%E4%BA%8C%E5%8D%81%E5%85%AB%E5%AE%BF%E6%98%9F%E5%9B%BE.md) | **第四章 · 精密光学**（3D 四叉树瓦片金字塔层级交互 + 16-bit RGBA64 单遍 ICC 光路 + 4 枚实测钟表盘）+ **第五章 · 二十八宿**（28 插件对称星图筛选矩阵 + 全格式碑林） | `index.html`（四章+五章）<br>`assets/styles.v3.css`<br>`assets/app.v3.js` |
| **批次五 (`WEB-B5`)** | [05-批次五-归藏交付祭坛与全篇文学辞章精修.md](./05-%E6%89%B9%E6%AC%A1%E4%BA%94-%E5%BD%92%E8%97%8F%E4%BA%A4%E4%BB%98%E7%A5%AD%E5%9D%9B%E4%B8%8E%E5%85%A8%E7%AF%87%E6%96%87%E5%AD%A6%E8%BE%9E%E7%AB%A0%E7%B2%BE%E4%BF%AE.md) | **终章 · 归藏与信约**（三联本地信约碑 + 3D 金属下载祭坛 + SHA-256 印鉴与 CLI 阴刻槽）+ 全站七章双语辞章字长平衡统稿 + 同源对称 `404.html` 与 JSON-LD | `index.html`（终章+统稿）<br>`404.html`<br>`assets/app.v3.js` |
| **批次六 (`WEB-B6`)** | [06-批次六-渲染性能极限收口与线上部署验收.md](./06-%E6%89%B9%E6%AC%A1%E5%85%AD-%E6%B8%B2%E6%9F%93%E6%80%A7%E8%83%BD%E6%9E%81%E9%99%90%E6%94%B6%E5%8F%A3%E4%B8%8E%E7%BA%BF%E4%B8%8A%E9%83%A8%E7%BD%B2%E9%AA%8C%E6%94%B6.md) | GPU 3D 合成层审计、关键 CSS 内联与精确 SHA-256 CSP 封存、`.gz` 预压缩、隔离部署至 `https://januspic.com/`、Lighthouse 双端与 Playwright `1px` 对称度终验 | `index.html`、`404.html`<br>`nginx/januspic.com.conf`<br>远端 `/var/www/januspic.com` |

### 执行方式说明
- **一键直跑（推荐）**：按批次顺序（批次一 $\to$ 批次六），直接复制下方对应批次的整段 `/teamwork [skip-interview] ...` 指令块发送即可；每段提示词均已内嵌完整上下文（因 `/teamwork` 子团队看不到历史聊天记录），开箱即跑。
- **交互微调模式**：若某批次希望在团队开工前通过问答微调细节，仅需删掉指令首行的 `[skip-interview]`，以 `/teamwork ...` 发送即可。

---

## 2. 跨批次六大全局不可违背公理（Global Axioms）

1. **数学比例公理**：全站间距只取斐波那契序列 `{3, 5, 8, 13, 21, 34, 55, 89, 144}px`，字阶严格遵循 $f_n = \operatorname{round}(16 \cdot \varphi^{n/2})$，核心容器采用 $W = 1296\text{px}$ 双轴对称网格与 $1 : \varphi : 1$ / $1 : \text{spine} : 1$ 比例。
2. **中轴对称公理（$D_1$ Bilateral Symmetry）**：贯穿全站正中设 `1px` 几何子午线；在桌面端 `1440×900` 视口下，每一章节左右对称组件的几何中心或镜像边距相对 `x = 720px` 误差必须 $\le 1\text{px}$。
3. **四层三维器物公理（4-Plane CSS 3D Depth）**：杜绝扁平线框卡片；通过 `perspective: 1600px`、`preserve-3d`、顶缘 `1px` 镜面高光倒角、底缘 `2px` 实体板材底唇、阴刻铣削凹槽（`inset` 内影）与三段衰减投影构建真实立体感；动画仅驱动 `transform` 与 `opacity`。
4. **真品牌与双主题公理**：徽标一律采用仓库真位图（`Logo/Logo.png` 与 `Logo/Logo-flat.png` 派生的 `logo-metal-*.webp/png` 与 `logo-flat-64.webp/png`），**严禁 CSS/SVG 自绘仿制圆环**；完整支持「绿白 · 明镜（金属青 + 暖象牙白）」与「红黑 · 熔炉（金属绯 + 曜石黑）」双主题且满足 WCAG AA 对比度（$\ge 4.5:1$）。
5. **文学雅言与唯一事实公理**：辞章须具「古典器物铭文 × 现代精密光学」之美，禁用浮夸互联网黑话；全部数据严格锚定仓库已验证事实：**28 款内置插件**（编辑 `13` + 本地 AI `4` + 办公工具 `7` + 浏览体验 `4`，其中 `12` 款 `lazy=true`）、`0.025 ms` 帧缓存零拷贝命中、`56.7 ms` GUI 连续翻页首帧上屏（P50）、`4.2 ms` 万图目录滚动步进、`96 MiB` 瓦片金字塔缓存、`85.4 MiB` 常规看图私有内存、`v1.0.0` 便携包 `63.6 MB`（`66,662,819` 字节，SHA-256 `9190737c47b70b4c216161817e995a5bcb207a7e4aa86237d5f17fb7e3df7b88`）。
6. **生产隔离公理**：线上部署（批次六）严禁修改服务器共用 `/etc/nginx/nginx.conf`、`/etc/nginx/conf.d/media4.conf`、`:4443`、`/var/www/wm-speedtest` 及既有 `/var/www/januspic.com/downloads/*` 便携包文件。

---

## 3. 各批次 `/teamwork` 即拷即用提示词全文

---

### 批次一（`WEB-B1`）：数学网格、对称坐标与三维器物材质设计系统

```text
/teamwork [skip-interview] 执行 JanusPic 官网重构【批次一（WEB-B1）：数学网格、对称坐标与三维器物材质设计系统】。

工作目录：`d:\Code\JanusPic\website`
必读设计规范（唯一权威蓝图，必须逐条完整落实）：
- `d:\Code\JanusPic\docs\website-redesign\01-批次一-数学网格与三维材质设计系统.md`
- `d:\Code\JanusPic\docs\website-redesign\00-AI提示词总文档-JanusPic官网重构.md`（§2 六大全局公理）
参考仓库品牌与令牌真值：
- `d:\Code\JanusPic\ui-kit\src\ThemeTokens.cpp`
- `d:\Code\JanusPic\ui\src\AboutDialog.cpp`
- `d:\Code\JanusPic\AGENTS.md` 与 `d:\Code\JanusPic\AGENT_LEARNINGS.md`

### 核心任务要求（Requirements）
1. 在 `d:\Code\JanusPic\website\assets\styles.v3.css` 中建立完整的数学与三维材质令牌系统：
   - 定义 `--phi: 1.618034`、`--sqrt2: 1.414214`、`--janus-tilt: -8.5deg`、斐波那契间距 `--sp-3` ~ `--sp-144`、谐波字阶 `--fs-n2` ~ `--fs-p6` 及 `--canvas-max: 1296px`。
   - 定义四种标准对称构图网格原语：`.grid-triptych-phi`（`1fr 1.618fr 1fr`）、`.grid-diptych-mirror`（`1fr 48px 1fr` 含 `.meridian-spine` 游丝中轴与 45° 鎏金菱形枢轴）、`.grid-hexad-symmetric` 与 `.grid-quadrant-matrix`，以及 `< 960px` 下的中轴对称降维规则。
   - 建立「绿白 · 明镜」（默认浅色）与「红黑 · 熔炉」（`data-theme="dark"`）双主题四层 CSS 3D 物理材质原语：`.stage-perspective`（`perspective: 1600px`）、`.rig-3d`（`preserve-3d`）、`.plate-3d`（阳极氧化凸起金属铭板：顶缘 1px 镜面高光倒角 + 底缘 2px 实体厚度底唇 + 三段接触影/本影/半影）、`.well-3d`（阴刻铣削凹槽内影）、`.btn-anvil-3d`（带 3px 物理立体底座与按压下沉行程的冲压金属主按钮）及 `.metal-bar-3d`。
2. 重构 `d:\Code\JanusPic\website\index.html` 与 `d:\Code\JanusPic\website\assets\app.v3.js` 基础骨架：
   - 保留 `<head>` 无闪烁主题同步脚本、OpenGraph / JSON-LD 元数据与真位图资源引用（严禁自绘假 Logo）。
   - 构建内联零请求 SVG 极坐标制图底层 `.drafting-backdrop`（贯穿中轴子午线 + 章节十字光学准星，克制锋利，无霓虹光污染）。
   - 构建严格三段等宽对称顶栏 `.arch-header`（`grid-template-columns: 1fr auto 1fr`：左翼凹槽圆座真扁平徽标 + `JanusPic ｜ 双映`，正中章节导航锚点与鎏金游标，右翼立体主题拨杆 + `中/EN` 拨钮 + `下载 v1.0.0` 冲压按钮）。
   - 构建右侧垂直毫米刻度「游标卡尺七章定位器」`.vernier-rail`（`IntersectionObserver` 驱动，键盘可达，完整 `aria-label`/`aria-current`）。
   - 建立七章语义分区容器（`#ch-prologue`、`#ch-anatomy`、`#ch-diptych`、`#ch-hexad`、`#ch-optics`、`#ch-constellation`、`#ch-epilogue`）与模块化双语词典框架（切换 `EN` 时自动隐藏 `｜双映` 副字标），并确保 v1.0.0 下载与 SHA-256 入口在过渡期始终完好可用。
   - 本批次仅修改本地 `d:\Code\JanusPic\website\`，暂不部署远端服务器。

### 验收标准（Acceptance Criteria）
- [ ] Playwright 自动化实测 `1440×900` 视口下：顶栏正中导航组中心与 `.meridian-spine` 中轴线严格位于 `x = 720px ± 1px`；`1440×900`、`768×1024`、`390×844`、`320×568` 四档视口横向溢出均为 `0px`。
- [ ] 验证 `.plate-3d`、`.well-3d`、`.btn-anvil-3d` 在绿白与红黑双主题下的立体高光/底唇/内影样式生效，且所有可见文本与背景对比度满足 WCAG AA（≥ 4.5:1）。
- [ ] 双主题切换、中英文切换、游标卡尺章节跳转与键盘焦点漫游全程 `0` 控制台错误。
```

---

### 批次二（`WEB-B2`）：中轴圣殿首屏与三维爆炸分解主舞台

```text
/teamwork [skip-interview] 执行 JanusPic 官网重构【批次二（WEB-B2）：中轴圣殿首屏与三维爆炸分解主舞台】。

工作目录：`d:\Code\JanusPic\website`
必读设计规范（唯一权威蓝图，必须逐条完整落实）：
- `d:\Code\JanusPic\docs\website-redesign\02-批次二-中轴圣殿首屏与三维立体主舞台.md`
- `d:\Code\JanusPic\docs\website-redesign\01-批次一-数学网格与三维材质设计系统.md`
- `d:\Code\JanusPic\docs\website-redesign\00-AI提示词总文档-JanusPic官网重构.md`
参考仓库母版与设计资产：
- `d:\Code\JanusPic\Logo\展示板.png`、`d:\Code\JanusPic\Logo\Logo.png`
- `d:\Code\JanusPic\docs\Claude-Design-UI设计简报.md`（S2、S3 主窗口外壳与画布浮层规范）
- `d:\Code\JanusPic\design_januspic_integration\app.html`（线性 SVG 图标参考）

### 核心任务要求（Requirements）
1. 在 `#ch-prologue` 实现**序章 · 破晓双映（$1 : \varphi : 1$ 黄金三联中轴圣殿首屏）**：
   - 正中构筑三维悬浮星盘徽标台：底层 `translateZ(-18px)` 为 SVG 黄金分割同心星盘（$R_0 = 210\text{px}$ 15° 刻度虚线环、$R_1 = 130\text{px}$ 鎏金实线环、`-8.5°` 双映分界金丝斜轴及极坐标微铭文），中层 `translateZ(0px)` 为阴刻托盘底座，顶层 `translateZ(+28px)` 悬浮真实 `logo-metal-208.webp` / `logo-metal-392.webp` 金属双瓣徽标位图（严禁自绘假 Logo）。
   - 左右双翼关于中轴严格镜像对称：左翼右对齐排布 `A GLASS FOR EYES THAT LOOK` +「静水澄镜 · 映物无痕」（0.035 ms 帧缓存直达 · 16-bit 真实色深）；右翼左对齐排布 `A FORGE FOR HANDS THAT MAKE` +「炽焰洪炉 · 万象随心」（28 宿插件按需而醒 · 隔离沙箱本地 AI）。
   - 中轴下方依次居中排布：`JanusPic ｜ 双映` 68px 纪念碑主字标、「一眸双映」鎏金横额、以 1px 金竖线对分的英汉双栏四行诗碑（`.poem-diptych`），以及居中对称的立体金属主下载键（`/downloads/JanusPic-1.0.0-portable-x64.zip`）、`SHA256SUMS.txt` 副键与一键复制 `9190737c…e3df7b88` 阴刻铭牌。
2. 在 `#ch-anatomy` 实现**第一章 · 空间解构（支持「组装态 ⇄ 四层三维爆炸分解态」的 3D 桌面主窗口舞台）**：
   - 舞台上方居中安置阴刻凹槽视角拨杆：「组装态 · 正视工作台」⇄「分解态 · 四层三维解构」。
   - 窗口内部必须构建 4 层真实可拆解的 `preserve-3d` 光学图层（拒绝空白渐变占位块！）：
     - Layer 0（爆炸态 `translateZ(-54px)`）：`512×512` 四叉树瓦片金字塔调度网格与活跃视口高亮瓦片；
     - Layer 1（爆炸态 `translateZ(0px)`）：纯中性无彩画布（浅 `#E6E6E6` / 深 `#161616`）与一幅精细多边形/渐变 SVG 绘制的《雪山破晓晨曦》风光建筑光学样张；
     - Layer 2（爆炸态 `translateZ(+46px)`）：品牌色拉丝金属标题栏（圆盘扁平徽标 + 六菜单 + 窗控）、恒定导航与工具栏、底部 5 帧缩略图胶片轨与底部品牌色金属状态栏；
     - Layer 3（爆炸态 `translateZ(+96px)`）：左上 EXIF/缓存遥测 HUD、右上画中画 `8×` 像素晶格放大镜（含真实像素方格与 `RGB16` 取色十字读数）、右下带亮色视口框的鸟瞰导航窗（Aerial Overlay），并在爆炸态浮现微距图层引线标签。
   - 实现 `requestAnimationFrame` 驱动的指针阻尼微倾视差（仅更新 `--tilt-x`/`--tilt-y` 限幅 ±3.5°，移出平滑归零，`prefers-reduced-motion: reduce` 下自动停用动态跟随并保留静态等轴立体切换）。
   - 本批次仅更新本地 `d:\Code\JanusPic\website\`，严格保留批次一建立的网格与其余章节接口。

### 验收标准（Acceptance Criteria）
- [ ] Playwright 自动化测量 `1440×900` 下：首屏中央徽标几何中心、`JanusPic` 主标题块中心、双语诗碑中央金线、第一章视角拨杆与 3D 窗口舞台中心距视口中轴 `720px` 误差全部 `≤ 1px`；首屏左翼铭牌左缘与右翼铭牌右缘距中轴距离差 `≤ 1px`。
- [ ] 点击「分解态 · 四层三维解构」开关后，`aria-pressed="true"`，Layer 0~3 呈现互不相同的非单位 3D `matrix3d` 变换，且在绿白/红黑双主题、中英双语及 `375px` 移动端视口下无遮挡崩溃、无横向溢出、无长任务（`> 50 ms`）。
```

---

### 批次三（`WEB-B3`）：镜像对偶架构卷与六境流转立体画板

```text
/teamwork [skip-interview] 执行 JanusPic 官网重构【批次三（WEB-B3）：镜像对偶架构卷与六境流转立体画板】。

工作目录：`d:\Code\JanusPic\website`
必读设计规范（唯一权威蓝图，必须逐条完整落实）：
- `d:\Code\JanusPic\docs\website-redesign\03-批次三-镜像对偶架构卷与六境立体画板.md`
- `d:\Code\JanusPic\docs\website-redesign\00-AI提示词总文档-JanusPic官网重构.md`
参考仓库架构与模式真值：
- `d:\Code\JanusPic\README.md`（微内核七项能力、ABI 双重门禁、Windows Job 进程隔离）
- `d:\Code\JanusPic\docs\Claude-Design-UI设计简报.md`（§2.4 与 S4 六模式工具栏预设表、S5~S9 各模式真实工作台细节）

### 核心任务要求（Requirements）
1. 在 `#ch-diptych` 实现**第二章 · 左右对偶（澄镜微内核 ‖ 中轴圭表 ‖ 洪炉插件体系双联卷）**：
   - 章首居中跨坐中轴构筑一座纯 CSS/SVG **三维等轴微内核—插件耦合碑**（展示 Core 微内核七柱 ↔ `janus-plugin-2.3` ABI 双重门禁 ↔ Windows Job 物理隔离的 `JanusAiWorker.exe` 子进程内存围栏）。
   - 下方采用 `.grid-diptych-mirror` 沿中央 `48px` 鎏金游标中轴脊排布 **4 对严格等高、镜像咬合的 `.plate-3d` 立体器物铭板**（每对由中央 45° 金色菱形枢轴 `◇ 01` ~ `◇ 04` 连接）：
     1. 代际异步与邻帧预读 ‖ 静态占位与十二宿懒加载；
     2. 九十六兆瓦片金字塔 ‖ 版本化会话与全局撤销栈（`EditorSession`）；
     3. 十六位深与单遍色彩归真 ‖ 零 OpenCV 自研轻量算子库（`imgkernel` + `lensfun`）；
     4. 压缩书册直读与万图巡航（`4.2 ms` 滚动） ‖ Job 内核沙箱与纯本地 AI（寸图不离本机）。
2. 在 `#ch-hexad` 实现**第三章 · 六境流转（3 观物 × 3 造物环抱对称选择器与 6 套真实 3D 立体画板）**：
   - 桌面端采用严格左右环抱对称布局：左翼列「观物三境」（`M1 日常看图` · `M3 整理与选片` · `M5 漫画与长图`），右翼列「造物三境」（`M2 截图与办公` · `M4 修图与创作` · `M6 批量处理与输出`），遵循设计简报规则只用专属线性 SVG 图标与名称区分，不用杂色区分；支持完整 WAI-ARIA `tablist`/`tab` 鼠标与方向键漫游。
   - 中央 `.hexad-stage-3d` 顶部固定导航梁（上一张/下一张/100%/适应/全屏）恒定不动，右侧动态刷新当前模式最多 6 项前置工具芯片（严格对齐简报 S4 表）；舞台内部必须为 M1~M6 各自绘制**专属多层 3D 矢量微观现场**（M1 风光画幅+胶片轨+鸟瞰、M2 悬浮气泡箭头标注+马赛克晶格+离线 OCR 结果卡、M3 2×2 四联同步对比选片灯箱含星级/采用/淘汰角标、M4 A|B 垂直分屏前后对比+悬浮 RGB 色调曲线面板、M5 16° 立体折页双页漫画对开书册含中央书脊阴影与 CBZ 页码胶囊、M6 三阶批量流水线反应槽）。
   - 完整录入规范文档 §4 定稿级双语文案，确保中英文状态下左右对称列均无高度坍塌或文字溢出。

### 验收标准（Acceptance Criteria）
- [ ] Playwright 自动化测量 `1440×900` 下：第二章 4 枚菱形枢轴中心均位于 `x = 720px ± 1px`，4 对左右铭板在中文与英文模式下同行高度差均为 `0px`；第三章左翼三境列与右翼三境列关于中央 3D 舞台严格左右镜像（边距误差 `≤ 1px`）。
- [ ] 逐一触发 M1~M6 六个模式（点击与键盘方向键），验证 6 套不同的 SVG/3D 场景图层、前置工具芯片与底部金属状态栏读数全部准确切换，`0` 控制台错误、`0px` 横向溢出。
```

---

### 批次四（`WEB-B4`）：精密光学金字塔与二十八宿插件星图

```text
/teamwork [skip-interview] 执行 JanusPic 官网重构【批次四（WEB-B4）：精密光学金字塔与二十八宿插件星图】。

工作目录：`d:\Code\JanusPic\website`
必读设计规范（唯一权威蓝图，必须逐条完整落实）：
- `d:\Code\JanusPic\docs\website-redesign\04-批次四-精密光学金字塔与二十八宿星图.md`
- `d:\Code\JanusPic\docs\website-redesign\00-AI提示词总文档-JanusPic官网重构.md`
参考仓库代码与实测真值：
- `d:\Code\JanusPic\plugins\*\plugin.json`（28 款插件 ID、分类与 `lazy` 标志真值）
- `d:\Code\JanusPic\README.md`（全格式解码表与 16-bit/金字塔说明）
- `C:\Users\MrQzs\.gemini\antigravity\brain\d1bd8c51-dc0c-4784-b631-a7a78dffac84\daily_viewing_performance_report.md`

### 核心任务要求（Requirements）
1. 在 `#ch-optics` 实现**第四章 · 精密光学（天圆地方几何对偶与四大实测钟表仪表）**：
   - 上部采用 `.grid-diptych-mirror` 构建「左方 ‖ 右圆」对称双翼：
     - 左翼：**三维等轴四叉树瓦片金字塔交互模型**（`L2 Overview 1×1`、`L1 Mid-Mip 2×2`、`L0 Exact 4×4 512²` 三层 `preserve-3d` 悬浮晶格 + 视口投射锥高亮 + `Fit (L2)` / `50% (L1)` / `200% (L0 Tiles)` 三档交互切换按钮，直观展示 `96 MiB` 按需瓦片调度）。
     - 右翼：**十六位色深与单遍色彩归真光路仪**（SVG 双轨对比 8-bit 256 级阶梯断层 vs `RGBA64` 65,536 级连续光谱 + `m_source` 纯净源像素分流至显示端单遍 HDR/ICC 校色与无污染保存端的光路几何图）。
   - 下部横跨 4 个等宽对称象限构建 **4 枚半圆游丝刻度盘式实测性能仪表**：`0.025 ms` 帧缓存零拷贝命中、`56.7 ms` 连续翻页首帧上屏（GUI P50）、`4.2 ms` 万图目录丝滑巡航（峰值 `220.2 MiB`）、`85.4 MiB` 常规看图私有内存（12 插件懒加载 + `/DELAYLOAD`）。
2. 在 `#ch-constellation` 实现**第五章 · 二十八宿（28 款插件对称星图矩阵与四大谱系格式碑林）**：
   - 顶部居中安置阴刻三段透镜筛选器：「二十八宿全览 (28)」·「常驻协同宿 (16)」·「按需唤醒宿 · 零启动驻留 (12)」，切换时非命中插件以 `opacity` + `translateZ(-10px)` 退居景深后层，命中插件立体浮起高亮。
   - 按 `04` 设计文档 §3.2 的左右等高镜像星宫结构，一字不差地完整排布仓库全部 **28 款内置插件**（图像编辑 `13` 宿 · 本地 AI `4` 宿 · 办公与批量工具 `7` 宿 · 浏览与交互体验 `4` 宿，其中 `mosaic`、`annotation`、`palette`、`convert`、`ai-upscale`、`ai-inpaint`、`collage`、`long-image-split`、`image-to-pdf`、`qrcode`、`ocr`、`magnifier` 共 **12 款**精确标注 `data-lazy="true"` 与 `[Lazy]` 潜星印记）。
   - 下方构建中轴对称的 **4 行阴刻凹槽全谱系格式碑林**（日常与动图 · 次世代高压缩 · 专业摄影与印前 · 免解压书册与媒资）。

### 验收标准（Acceptance Criteria）
- [ ] Playwright DOM 真值审计：全页 `.plugin-star-item` 总数严格等于 `28`，`[data-lazy="true"]` 数量严格等于 `12`，四宫计数严格为 `13 / 4 / 7 / 4`，与 `d:\Code\JanusPic\plugins\*\plugin.json` 逐一比对 100% 一致。
- [ ] `1440×900` 下第四章方圆双翼、4 枚性能钟表盘、第五章筛选器、左右星宫外框及 4 行格式碑林关于视口中轴 `720px` 对称误差均 `≤ 1px`；金字塔层级切换与星图三态筛选交互流畅、双语完整、键盘无障碍满分。
```

---

### 批次五（`WEB-B5`）：归藏交付祭坛、全篇文学辞章统稿与对称 404 圣殿

```text
/teamwork [skip-interview] 执行 JanusPic 官网重构【批次五（WEB-B5）：归藏交付祭坛、全篇文学辞章统稿与对称 404 圣殿】。

工作目录：`d:\Code\JanusPic\website`
必读设计规范（唯一权威蓝图，必须逐条完整落实）：
- `d:\Code\JanusPic\docs\website-redesign\05-批次五-归藏交付祭坛与全篇文学辞章精修.md`
- `d:\Code\JanusPic\docs\website-redesign\00-AI提示词总文档-JanusPic官网重构.md`
参考仓库合规与发版资料：
- `d:\Code\JanusPic\LICENSING.md`
- `d:\Code\JanusPic\docs\发布流程.md`

### 核心任务要求（Requirements）
1. 在 `#ch-epilogue` 实现**终章 · 归藏与信约（三联本地信约碑 + 三维金属浮雕下载祭坛 + 对称跋文页脚）**：
   - 上部以 `1 : 1 : 1` 等宽对称三联 `.plate-3d` 立起三大本地隐私信约碑：「绝不静默联网」·「绝不整盘扫库」（精准居中骑跨子午线）·「绝不越界驻留」。
   - 中部打造同轴双层 **3D 金属浮雕下载祭坛**（最大宽 `960px`，四角镶嵌鎏金星盘准星）：
     - 上层居中悬浮 `56×56px` 真位图金属双瓣徽标、「执此双映 · 静观万象」主标、系统与体积规格带（`Windows 10 / 11 x64 · 63.6 MB ZIP / 114.2 MB 解压 · 28 宿全内置`），以及左右对称的冲压金属主下载键（`/downloads/JanusPic-1.0.0-portable-x64.zip`）与 `SHA256SUMS.txt` 副键；
     - 下层以 `.grid-diptych-mirror` 对称排布两座等高 `.well-3d` 阴刻槽：左槽为 **密码学完整 SHA-256 印鉴槽**（`9190737c47b70b4c216161817e995a5bcb207a7e4aa86237d5f17fb7e3df7b88` 双行等宽排版 + 一键复制 + `Get-FileHash` 命令），右槽为 **CLI 命令行启动碑刻槽**（`JanusPic.exe [--tray-start] [-f|--fullscreen] [-s|--slideshow] [path...]`）。
   - 底部构筑三行居中礼制跋文页脚（`.site-footer`），准确声明 `GPL-3.0-or-later` 组合版本与原内核/插件 `Apache-2.0` 许可关系（对齐 `LICENSING.md`）。
2. 执行**全站七章中英双语文学辞章统稿与视觉重心校准**：
   - 严格按 `05` 文档 §3「四不四要」准则审校序章至终章每一处标题、对仗导语、卡片正文、按钮文案与 ARIA 标签；消灭一切残留口水话或未译节点，确保中英文两套语言下所有左右对称卡片的行数与高度严格平衡。
3. 重塑同源中轴对称美学的 `d:\Code\JanusPic\website\404.html`，并核验 `index.html` 的 OpenGraph / Twitter / `SoftwareApplication` JSON-LD / `sitemap.xml` / `robots.txt` 完整有效。

### 验收标准（Acceptance Criteria）
- [ ] Playwright 双语全树遍历审计：`zh-CN` 与 `en` 两种语言切换 100% 幂等，`en` 模式下除品牌双语诗碑外无任何未翻译中文遗漏；全站所有左右镜像卡片对在双语下同行高度差均为 `0px`，中轴偏差 `≤ 1px`。
- [ ] `404.html` 具备相同的黄金比例星盘、3D 金属铭牌与无闪烁双主题记忆；下载直链、SHA-256 一键复制与 JSON-LD 结构化数据全部校验通过。
```

---

### 批次六（`WEB-B6`）：渲染性能极限收口、哈希级 CSP 封存与线上隔离部署验收

```text
/teamwork [skip-interview] 执行 JanusPic 官网重构【批次六（WEB-B6）：渲染性能极限收口、哈希级 CSP 封存与线上隔离部署验收】。

工作目录：`d:\Code\JanusPic\website`
必读设计规范（唯一权威蓝图，必须逐条完整落实）：
- `d:\Code\JanusPic\docs\website-redesign\06-批次六-渲染性能极限收口与线上部署验收.md`
- `d:\Code\JanusPic\docs\website-redesign\00-AI提示词总文档-JanusPic官网重构.md`
线上部署上下文与隔离红线：
- SSH 访问：`ssh -i ~/.ssh/keyde -p 22222 root@januspic.com`
- 线上 Web 根目录：`/var/www/januspic.com`；线上独立虚拟主机：`/etc/nginx/conf.d/januspic.com.conf`（对应本地 `d:\Code\JanusPic\website\nginx\januspic.com.conf`）
- **绝对隔离红线**：严禁修改服务器 `/etc/nginx/nginx.conf`、`/etc/nginx/conf.d/media4.conf`、`:4443` 服务、`/var/www/wm-speedtest`，以及严禁损坏或覆盖 `/var/www/januspic.com/downloads/JanusPic-1.0.0-portable-x64.zip`（`66,662,819` 字节，SHA-256 `9190737c47b70b4c216161817e995a5bcb207a7e4aa86237d5f17fb7e3df7b88`）和 `/var/www/januspic.com/downloads/SHA256SUMS.txt`。

### 核心任务要求（Requirements）
1. **前端 3D 合成层与关键渲染路径极限收口**：
   - 审计全站 3D 变换与动画，确保仅驱动 `transform` 与 `opacity` GPU 合成属性，按需动态管理 `will-change`，杜绝显存图层爆炸与布局抖动（`CLS = 0`）。
   - 为首屏下方离屏章节校准 `content-visibility: auto; contain: layout style; contain-intrinsic-size`，确保首屏主线程计算开销最小且锚点跳转零偏移。
   - 将确定性压缩后的 `styles.v3.css` 内联至 `index.html` 与 `404.html` 的 `<head>`（消除外部 CSS 渲染阻塞请求），保留 LCP 徽标 WebP `preload`（`fetchpriority="high"`），清理本地 `website/` 下已被 `.v3.` 取代的旧版 `.v2.` 冗余文件。
2. **密码学哈希级严格 CSP 与 Nginx 传输调优**：
   - 精确计算 `index.html` 与 `404.html` 内联 `<script>` 和 `<style>` 的 UTF-8 `SHA-256` Base64 哈希，写入 `d:\Code\JanusPic\website\nginx\januspic.com.conf` 的 `Content-Security-Policy`（严禁出现 `'unsafe-inline'`），并确保 `/`、`/index.html`、`/404.html` 及自定义 `404` 响应均携带完整安全头（`HSTS`、`COOP: same-origin`、`X-Frame-Options: DENY`、`nosniff`、`Referrer-Policy`、`Permissions-Policy`、`CSP`）。
3. **预压缩与线上 `https://januspic.com/` 原子级隔离部署**：
   - 在临时目录生成 `index.html.gz`、`404.html.gz`、`sitemap.xml.gz`、`assets/styles.v3.css.gz`、`assets/app.v3.js.gz`（`gzip -9`，`mtime=0`；本地 `d:\Code\JanusPic\website\` 不保留 `.gz` 临时文件）。
   - 部署更新至远端 `/var/www/januspic.com/` 与 `/etc/nginx/conf.d/januspic.com.conf`，清理远端过时 `.v2.` 静态文件，设置 `root:root` 与 `0755`/`0644` 权限，通过 `nginx -t` 校验后平滑 `systemctl reload nginx`。

### 验收标准（Acceptance Criteria）
- [ ] **线上公网 Playwright 几何对称度与立体交互全量断言（针对 `https://januspic.com/`）**：在 `1440×900` 下实测全站七章所有中轴组件与镜像双翼距视口中轴 `720px` 误差全部 `≤ 1px`；在 `1440×900`、`768×1024`、`390×844`、`320×568` 下执行「组装态 ⇄ 三维爆炸分解态」、双主题、中英文、`M1–M6` 六境、四叉树金字塔、28 宿星图筛选与全页滚动，全程 `0` 长任务（`> 50 ms`）、`0` 控制台/CSP 报错、`0px` 横向溢出。
- [ ] **线上公网 Lighthouse 13.x 双端实测**：Desktop Performance `≥ 99`（力争 `100`）、Accessibility `100`、Best Practices `100`、SEO `100`；Mobile Performance `≥ 98`（力争 `100`）、Accessibility `100`、Best Practices `100`、SEO `100`，双端 `CLS = 0`。
- [ ] **服务器隔离与便携包完整性复核**：远端 `sha256sum -c /var/www/januspic.com/downloads/SHA256SUMS.txt` 为 `OK`，公网 `HEAD` / `Range` 请求 `https://januspic.com/downloads/JanusPic-1.0.0-portable-x64.zip` 返回 `200`/`206`（`66,662,819` 字节），且 `/etc/nginx/nginx.conf`、`media4.conf` 与 `/var/www/wm-speedtest` 的校验和及修改时间零变动。
```
