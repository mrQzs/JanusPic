# JanusPic 幻灯片放映（Slideshow）设计 — v1

> 设计来源：`design_handoff_januspic/JanusPic 幻灯片放映.html` + `slideshow.css` / `slideshow.js`（视觉/交互参考，纯原生 Qt Widgets 实现）。

## 目标

为看图态新增**全屏恒暗幻灯片放映**：对当前文件夹的图像序列定时自动推进，支持播放/暂停、手动翻页、循环、间隔可调，配文件名/计数浮层与自动隐藏控制条。把「定时/翻页/循环/索引」逻辑抽成可测的 `SlideshowController`，全屏呈现与控制条放在 `SlideshowWindow`，`MainWindow` 仅负责启动。纯增量，不改既有看图/浏览状态。

## 范围

### v1 包含
- 视图菜单「幻灯片放映」+ 快捷键 **F5**：以当前 navigator 的图像列表（`entries()`）从当前张（`index()`）开始放映；列表空时不启动。
- 全屏恒暗呈现：当前图缩放居中绘于深色背景。
- 定时自动推进（间隔可调，默认 5s）+ 播放/暂停（Space / 控制条按钮）。
- 手动上/下一张（← / → / 控制条），手动翻页重置当前张计时。
- 循环开关（到尾：循环回首 / 非循环则停在末张并暂停）。
- 顶部浮层：文件名 + 计数（`当前/总数`）。
- 底部控制条：上一张 / 播放暂停 / 下一张 / 间隔 −+ / 循环切换 / 关闭；3 秒空闲自动隐藏（含隐藏光标），鼠标移动复现。
- 退出：Esc / 控制条关闭 / 窗口关闭 → 回到主看图窗。
- 间隔与循环持久化（`ui/slideshow/intervalSec`、`ui/slideshow/loop`）。

### v1 明确 deferred（动画/重特性，后续另起）
- 转场动画（fade / slide / zoom 双层交叉）。
- Ken Burns 平移缩放。
- 随机序（shuffle）。
- EXIF 信息浮层（快门/光圈/ISO/机型）——v1 仅文件名+计数。
- 分段刻度进度条（每张一段）/ 当前张进度填充。
- 设置浮层（弹层）——v1 用控制条内联 −+ 与切换。
- 背景音乐。
- 异步/预读解码——v1 在 `indexChanged` 时**同步**解码（间隔秒级，典型 JPEG/PNG 解码快；RAW 大图偶有短卡顿，可接受，预读列后续）。

## 架构

### `SlideshowController`（`ui/src/SlideshowController.{h,cpp}`，导出无关的内部类；编入测试驱动）

`QObject` 子类，**纯逻辑 + QTimer**，不含任何 UI。可单测。

```cpp
class SlideshowController : public QObject {
    Q_OBJECT
public:
    explicit SlideshowController(QObject* parent = nullptr);

    void start(const QStringList& paths, int startIndex);   // 设序列+起点，按 playing 起停 timer
    void stop();                                            // 停 timer
    void setPlaying(bool on);
    void togglePlay();
    void next();        // 手动：+1（重置计时），发 indexChanged
    void previous();    // 手动：-1（重置计时）
    void setIntervalSec(int sec);   // 钳 [1,60]；运行中即时重设 timer
    void setLoop(bool on);

    bool    playing()  const;
    bool    loop()     const;
    int     intervalSec() const;
    int     index()    const;
    int     count()    const;
    QString currentPath() const;

    // 测试钩子：直接驱动一次推进（绕过真实计时）
    void advanceForTest();

signals:
    void indexChanged(int index, const QString& path);
    void playingChanged(bool on);
    void finished();    // 非循环到末张

private:
    void advance();     // timer 到点：+1；循环回绕 or 停+finished
    void emitCurrent();

    QStringList m_paths;
    int  m_index = 0;
    bool m_playing = true;
    bool m_loop = true;
    int  m_intervalSec = 5;
    QTimer* m_timer;    // setInterval(intervalSec*1000)，singleShot=false
};
```

行为约定：
- `start(paths, i)`：`m_paths=paths`；`m_index=clamp(i,0,count-1)`；`emitCurrent()`；若 `m_playing` 启 timer。空列表 → no-op。
- `advance()`（timer 到点）：`ni=index+1`；`ni>=count` → 若 `loop` 则 `ni=0`，否则 `setPlaying(false)` + `emit finished()` + return（停在末张）；`m_index=ni`；`emitCurrent()`。
- `next()/previous()`：手动翻页，循环回绕（`next` 到末→首，`previous` 到首→末，**不触发 finished**，纯导航）；重置 timer（若 playing），`emitCurrent()`。
- `setPlaying(on)`：启/停 timer；`emit playingChanged(on)`。
- `setIntervalSec`：钳 [1,60]，`m_timer->setInterval(sec*1000)`。
- `emitCurrent()`：`emit indexChanged(m_index, m_paths[m_index])`。

### `SlideshowWindow`（`ui/src/SlideshowWindow.{h,cpp}`，内部非导出类）

`QWidget` 全屏窗口（顶层、`showFullScreen()`），**恒暗**，自带 `SlideshowController`。

- 构造：`SlideshowWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths, int startIndex, int intervalSec, bool loop, QWidget* parent=nullptr)`。
- 呈现：`paintEvent` 把 `m_current`（QImage）按比例缩放居中绘于深色底（`#05070a`）。无图时仅深底。
- 顶部浮层（子 QLabel）：文件名（大）+ 右上计数 `i/N`。
- 底部控制条（子 QWidget，半透明深色）：⏮ / ⏯ / ⏭ + 「间隔 Ns」−+ + 循环切换 + ✕ 关闭。
- 自动隐藏：`m_idleTimer`（3s）到点隐藏控制条+顶栏+光标（`setCursor(Qt::BlankCursor)`）；`mouseMoveEvent`/任意控件交互复现（`Qt::ArrowCursor`）。播放暂停时不隐藏。
- 键盘（`keyPressEvent`）：Space→`togglePlay`；←→→`previous/next`；Esc→`close()`。
- 解码：连 `controller.indexChanged` → `m_current = decode(path)`（`sources->open(path)->readFrame(0)`，null 守卫）→ `update()` + 刷新顶栏文件名/计数。
- `controller.playingChanged` → 切 ⏯ 图标/文案；`controller.finished` → 末张停（控制条常显，不再自动隐藏）。
- 关闭：`closeEvent` → `controller.stop()`；发 `intervalSec()/loop()` 供 MainWindow 持久化（或 MainWindow 关后读 controller——见下）。

### `MainWindow` 接线

- 视图菜单「幻灯片放映」`QAction` + `F5`；`addAction` 保证全屏隐藏菜单也生效。
- `onSlideshow()`：取 `nav=ctx->navigator()`；`paths=nav->entries()`；空 → 状态栏提示「无可放映的图片」并返回；否则读 config `ui/slideshow/intervalSec`(默认5)/`ui/slideshow/loop`(默认true)，`new SlideshowWindow(ctx->imageSources(), paths, nav->index(), interval, loop, this)`，`showFullScreen()`。`m_slideshow` 持有，惰性。
- 关闭回调：连 `SlideshowWindow::closing(int intervalSec, bool loop)` → 写回 config（持久化用户在放映中改的间隔/循环）。

## 测试（离屏 QPA）

### `tSlideshowController`（纯逻辑，编入 `SlideshowController.cpp`）
1. **start + 起点钳制**：`start({a,b,c}, 1)` → `index()==1`、`currentPath()=="b"`、`indexChanged` 发过一次（QSignalSpy）。越界起点钳到 [0,count)。
2. **advance 循环**：`loop=true`，从末张 `advanceForTest()` → `index()==0`。
3. **advance 非循环 finished**：`loop=false`，末张 `advanceForTest()` → `index()` 不变（停末张）、`playing()==false`、`finished()` 发一次。
4. **next/previous 回绕**：首张 `previous()` → 末张；末张 `next()` → 首张；均不发 `finished`。
5. **play/pause**：`togglePlay()` 翻 `playing()` + `playingChanged` 发；`setIntervalSec(99)` 钳到 60。
6. **timer 实发**：`setIntervalSec(1)`（其实测可设很小？固定钳 ≥1s）→ 用 `QSignalSpy(indexChanged)` + `QTRY_COMPARE_WITH_TIMEOUT` 等一次自动推进（≤1.5s）。

> 说明：间隔下限 1s。timer 实发用例用 `QTRY_*` 等 ~1.2s，单测可接受。

### `tSlideshowWindow`（呈现冒烟，编入 `SlideshowWindow.cpp` + `SlideshowController.cpp` + CoreContext builtin sources）
7. 写 2–3 张临时 PNG；构造窗口（`ctx.imageSources()`，起点 0）；`showFullScreen()`；断言顶栏计数标签文本含 `1/3` 与首张文件名；调用 `controllerForTest()->next()` → 计数变 `2/3`、文件名更新。
8. Esc 关窗：`QTest::keyClick(window.windowHandle(), Qt::Key_Escape)` → 窗口 `isVisible()==false`（QTRY）。

> `SlideshowWindow` 暴露 `SlideshowController* controllerForTest()` 与计数/文件名标签 objectName（`#ssCounter`/`#ssName`）供测试 findChild。

## 文件清单

**新增**
- `ui/src/SlideshowController.h` / `.cpp`。
- `ui/src/SlideshowWindow.h` / `.cpp`。
- `tests/SlideshowControllerTest.cpp`、`tests/SlideshowWindowTest.cpp`。

**修改**
- `ui/CMakeLists.txt` — `_sources` 加两对。
- `ui/include/janus/ui/MainWindow.h` / `ui/src/MainWindow.cpp` — `onSlideshow()`、F5 菜单项、成员 `m_slideshow`、config 读写。
- `tests/CMakeLists.txt` — 注册 `tSlideshowController`、`tSlideshowWindow`（offscreen）。

## 构建/测试基线

- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tSlideshowController]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R Slideshow] --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

## 自审（设计作者）

- **占位扫描**：无 TBD；控制器行为、窗口呈现、接线、测试均具体到方法/信号/键名。
- **一致性**：控制器信号（indexChanged/playingChanged/finished）贯穿窗口订阅与测试；`next/previous` 回绕 vs `advance` finished 的语义已区分；间隔/循环持久化键一致。
- **范围**：聚焦核心放映；转场/KenBurns/shuffle/EXIF/scrub/设置浮层/音乐/异步预读明确 deferred，适合单个实现计划。
- **歧义**：恒暗（不随 app 主题）已明确；解码用 `imageSources()->open()->readFrame(0)` 同步路径已指定；空列表不启动、非循环停末张已定义。
