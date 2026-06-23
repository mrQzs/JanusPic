# 双页模式（漫画/绘本阅读器）v1 — 设计 spec

## 视觉权威源

Claude Design 稿（已与用户确认）：
`https://claude.ai/design/p/3a5f593d-335e-433a-ad4c-fd02ad88a781?file=dualpage.dc.html`
本地同步副本：`design_handoff_januspic/JanusPic 双页模式.html`

## 背景与目标

JanusPic 现有看图态（单图 ImageView）、对比选片（任意图裁决并排）、幻灯片（全屏轮播）。
缺一个**连续翻阅相邻两页**的阅读形态——漫画 / 绘本 / 扫描书。本切片新增**双页模式**：
独立全屏阅读窗，左右两页并排、翻页 ±2、封面单独成页、支持从右往左（日漫 RTL）。

这是全新功能（无原设计稿），经 brainstorming 对齐 + Claude Design 出 hi-fi 稿确认。

## 范围（v1）

独立 `DualPageWindow`（`Qt::Window`，恒暗沉浸），漫画/绘本阅读器：

1. **双页并排**：中央左右两页等高并排，书脊缝 + 内缘阴影；每页适应高度完整可见。
2. **配对**：封面单独成页 → 其后 1-2、3-4… 两两成对；**可切奇偶偏移**（修正扫描错位）。
   末尾奇数页单页显示。
3. **翻页**：±2 跨页步进（`空格`/`PageDn`/方向键），`Home`/`End` 跳首末；点页面左右热区翻页。
   **方向感知**：RTL 时方向键与翻页视觉整体镜像。
4. **方向**：LTR（默认，左起）/ RTL（右起，日漫）一键切换（`D` 键 / 演示按钮）；可持久化。
5. **Chrome（极简）**：顶栏书名 + 页码 `12–13 / 120`；底部细进度条（方向感知）；
   鼠标静止 2 秒自动隐藏全部 chrome（仿 Slideshow idle-hide）；`Esc` 退出。

### 非目标（v1 不做，YAGNI）

- 单页局部放大 / 缩放（阅读器固定适应高度）。
- 跨页大图（双页跨幅）自动识别。
- 书签、阅读进度跨会话记忆、目录跳转。
- 翻页动画特效（v1 用轻量缩放过渡即可）。

## 架构（纯逻辑 Controller + 薄自绘 Window）

镜像 `CompareController`+`CompareWindow`、`SlideshowController`+`SlideshowWindow` 既有分层。

### 新文件 `ui/src/DualPageController.h/.cpp`（namespace `janus::ui`，GUILESS 可测）

**纯逻辑：配对 / 翻页 / 方向 / 进度，无 I/O、无 widget。**

```cpp
enum class ReadDir { LTR, RTL };
struct Spread { int left = -1; int right = -1; };   // right==-1 表示单页（仅 left）

class DualPageController : public QObject {
    Q_OBJECT
public:
    void start(int pageCount, int startPage);     // 构建 spreads，定位到含 startPage 的跨页
    void setCoverAlone(bool alone);               // 封面偏移；保持当前页归属
    void setDirection(ReadDir dir);
    void nextSpread();  void prevSpread();         // 逻辑顺序 ±1，clamp
    void goToPage(int page);                       // 跳到含该页的跨页
    void goHome();  void goEnd();

    int      pageCount() const;
    int      spreadCount() const;
    int      spreadIndex() const;                  // 当前跨页序号
    Spread   currentSpread() const;
    Spread   spreadAt(int index) const;
    bool     coverAlone() const;
    ReadDir  direction() const;
    double   progress() const;                     // 当前跨页末页 / (pageCount-1)，[0,1]
signals:
    void changed();
private:
    void rebuild();                                // 由 pageCount + coverAlone 生成 m_spreads
    QVector<Spread> m_spreads;
    int m_pageCount = 0; int m_index = 0;
    bool m_coverAlone = true; ReadDir m_dir = ReadDir::LTR;
};

// 纯函数（直接可测，无状态）：
QVector<Spread> buildSpreads(int pageCount, bool coverAlone);
int spreadIndexOfPage(const QVector<Spread>& spreads, int page);
```

- `buildSpreads`：`coverAlone` → `[0]`、`[1,2]`、`[3,4]`…；`!coverAlone` → `[0,1]`、`[2,3]`…；
  尾部不足成对则单页。`pageCount<=0` → 空。
- **方向不改配对**——只影响 Window 的左右摆放与键位映射，故 Controller 的 spreads 与 dir 解耦。

### 薄 widget `ui/src/DualPageWindow.h/.cpp`（`Qt::Window`，自绘）

- ctor `(IImageSourceRegistry* sources, QStringList paths, int startIndex, IConfigStore* config=nullptr, parent=nullptr)`。
- 持 `DualPageController` + `QCache<int,QImage> m_decoded`（有界 LRU，复用 CompareWindow 模式）。
- `paintEvent`：按 `direction()` 摆放当前跨页左右页（RTL 镜像），书脊缝、内缘阴影，适应高度；
  绘顶栏（书名 + 页码）、底部进度条（方向感知）。
- 键盘：`空格`/`PageDown`→next、`PageUp`→prev、`方向键`（方向感知 next/prev）、
  `Home`/`End`、`C`（切 coverAlone）、`D`（切 direction）、`Esc`（close）。
- 鼠标：点画布左/右半翻页（方向感知）；进度条点击跳页。
- idle-hide：`QTimer` 2.2s 无鼠标移动 → 隐藏 chrome（`m_idle` 标志，paint 据此略过 chrome）。
- 持久化（可选 config）：`direction` / `coverAlone` 关闭时回写。
- 可测种子：`controllerForTest()`、`decodePage(int)`（公开供单测）。

### `MainWindow` 入口

- 看图器「视图(&V)」或「插件(&P)」菜单加「双页阅读…」→ 懒建 `DualPageWindow`（`WA_DeleteOnClose`
  + destroyed 置空 m_dualPage），传当前 `nav->entries()`/`nav->index()` + `m_ctx->config()`。
  沿用 `onCompare` 既有懒建范式。

## 配对 / 方向 / 翻页判定（可测核心）

| 规则 | 定义 |
|---|---|
| 配对(coverAlone) | `[0]`,`[1,2]`,`[3,4]`…；尾奇数页单页 |
| 配对(!coverAlone) | `[0,1]`,`[2,3]`…；尾奇数页单页 |
| 切 coverAlone | 重建 spreads，定位回当前页所在新跨页 |
| 翻页 | spreadIndex ±1，clamp `[0, spreadCount-1]` |
| 方向键(LTR) | `→`=next, `←`=prev |
| 方向键(RTL) | `←`=next, `→`=prev |
| 进度 | 当前跨页末页 / (pageCount-1) |
| 摆放(LTR) | left 在左、right 在右 |
| 摆放(RTL) | left 在右、right 在左（视觉镜像） |

## 解码

复用 `m_sources->open(path)->readFrame(0)` → QImage，按 page index 有界缓存（同 CompareWindow）。
"页"= 候选路径序列的第 N 张（漫画一页一图）。

## 测试策略（TDD）

- **新 `tDualPageController`（GUILESS）**：buildSpreads（封面单独 / 从头成对 / 尾奇数单页 /
  空 / 单页输入）、spreadIndexOfPage、start 定位、next/prev clamp、goToPage、切 coverAlone 保持页归属、
  setDirection 不改配对、progress 边界。
- **新 `tDualPageWindow`（offscreen）**：构造默认、翻页改 spreadIndex、方向切换、coverAlone 切换、
  decodePage 接通真实图、paintEvent 冒烟（含 RTL）、idle 标志切换。ConfigStore 用例双跑校验。

## 影响面

- 新增：`ui/src/DualPageController.{h,cpp}`、`ui/src/DualPageWindow.{h,cpp}`、
  `tests/DualPageControllerTest.cpp`、`tests/DualPageWindowTest.cpp`、
  `design_handoff_januspic/JanusPic 双页模式.html`。
- 改动：`ui/CMakeLists.txt`、`tests/CMakeLists.txt`、`MainWindow.{h,cpp}`（入口 + 懒建窗口）。
- 不动 PRD §7.2（UI 功能区，非插件能力行）。
