# 对比选片 v3（A·B 滑块）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task.

**Goal:** 为对比选片增加 A·B 滑块模式：A 全幅 + B 按竖直 split 裁剪叠看，拖动改 split。

**Architecture:** `CompareController` 加 `CompareMode::Slider` + split 状态 + split 几何纯函数；`CompareWindow` 加 A·B 模式按钮 + `paintSlider` + 拖动。spec：`docs/superpowers/specs/2026-06-21-compare-cull-v3-slider-design.md`。

---

## Task 1: CompareController — Slider 模式 + split + 几何

**Files:** Modify `ui/src/CompareController.{h,cpp}`, `tests/CompareControllerTest.cpp`

- [ ] **Step 1: 追加失败测试**（`CompareControllerTest.cpp`；既有 7 用例不动）

声明加：
```cpp
    void slider_paneCountAndClamp();
    void setSplit_clamps();
    void splitXForCanvas_maps();
    void splitPercentForX_maps();
```
实现加：
```cpp
void CompareControllerTest::slider_paneCountAndClamp() {
    CompareController c;
    c.start({"0", "1", "2", "3", "4", "5"}, 0);
    c.setMode(CompareMode::Four);
    c.setActivePane(3);
    c.setMode(CompareMode::Slider);
    QCOMPARE(c.paneCount(), 2);
    QVERIFY(c.activePane() < 2);
}

void CompareControllerTest::setSplit_clamps() {
    CompareController c;
    QCOMPARE(c.split(), 50);
    c.setSplit(-5);   QCOMPARE(c.split(), 0);
    c.setSplit(150);  QCOMPARE(c.split(), 100);
    c.setSplit(60);   QCOMPARE(c.split(), 60);
}

void CompareControllerTest::splitXForCanvas_maps() {
    const QRect canvas(100, 0, 800, 600);
    QCOMPARE(splitXForCanvas(canvas, 50), 500);
    QCOMPARE(splitXForCanvas(canvas, 0), 100);
    QCOMPARE(splitXForCanvas(canvas, 100), 900);
}

void CompareControllerTest::splitPercentForX_maps() {
    const QRect canvas(100, 0, 800, 600);
    QCOMPARE(splitPercentForX(canvas, 500), 50);
    QCOMPARE(splitPercentForX(canvas, 50), 0);      // 越左 -> 0
    QCOMPARE(splitPercentForX(canvas, 2000), 100);  // 越右 -> 100
    QCOMPARE(splitPercentForX(QRect(0, 0, 0, 10), 5), 0);   // 宽 0 不崩
}
```

- [ ] **Step 2: `CompareController.h`** — 改枚举、加 split、加几何声明

`enum class CompareMode { Two, Four };` 改为：
```cpp
enum class CompareMode { Two, Four, Slider };
```
公有方法区（`setZoom` 后）加：
```cpp
    void setSplit(int percent);                // 钳 [0,100]
    int  split() const { return m_split; }
```
私有成员（`int m_zoom = 100;` 后）加：
```cpp
    int          m_split = 50;
```
末尾几何自由函数（`computeCompareRects` 声明后）加：
```cpp
int splitXForCanvas(const QRect& canvas, int splitPercent);
int splitPercentForX(const QRect& canvas, int x);
```

- [ ] **Step 3: `CompareController.cpp`** — 实现 setSplit + 两几何函数

`setZoom` 实现后加：
```cpp
void CompareController::setSplit(int percent) {
    const int s = std::clamp(percent, 0, 100);
    if (s == m_split) return;
    m_split = s;
    emit changed();
}
```
`computeCompareRects` 实现后加：
```cpp
int splitXForCanvas(const QRect& canvas, int splitPercent) {
    return canvas.left() + canvas.width() * std::clamp(splitPercent, 0, 100) / 100;
}

int splitPercentForX(const QRect& canvas, int x) {
    if (canvas.width() <= 0) return 0;
    return std::clamp(int((x - canvas.left()) * 100 / canvas.width()), 0, 100);
}
```
（`<algorithm>` 已在该文件 include。`paneCount()` 无需改——`Slider` 走既有「非 Four → 2」。）

- [ ] **Step 4: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCompareController`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CompareController --output-on-failure`
Expected: 11 用例 PASS。

- [ ] **Step 5: 提交**

```bash
git add ui/src/CompareController.h ui/src/CompareController.cpp tests/CompareControllerTest.cpp
git commit -m "feat(compare): CompareController 增 Slider 模式 + split 状态 + split 几何纯函数"
```

---

## Task 2: CompareWindow — A·B 按钮 + 叠看绘制 + 拖动

**Files:** Modify `ui/src/CompareWindow.{h,cpp}`, `tests/CompareWindowTest.cpp`

- [ ] **Step 1: 追加失败测试**（`CompareWindowTest.cpp`；既有 11 用例不动）

声明加：
```cpp
    void sliderButtonSwitchesMode();
    void sliderPaintSmoke();
```
实现加：
```cpp
void CompareWindowTest::sliderButtonSwitchesMode() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpSlider1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    auto* sliderBtn = w.findChild<QPushButton*>(QStringLiteral("cmpSliderBtn"));
    QVERIFY(sliderBtn);
    sliderBtn->click();
    QVERIFY(w.controllerForTest()->mode() == CompareMode::Slider);
    QCOMPARE(w.controllerForTest()->paneCount(), 2);
}

void CompareWindowTest::sliderPaintSmoke() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("CmpSlider2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    CompareWindow w(ctx.imageSources(), paths, 0, &cfg);
    w.controllerForTest()->setMode(CompareMode::Slider);
    w.controllerForTest()->setSplit(70);
    w.resize(900, 600);
    QImage shot(w.size(), QImage::Format_ARGB32);
    w.render(&shot);                    // paintSlider 不崩
    QVERIFY(!shot.isNull());
}
```

- [ ] **Step 2: `CompareWindow.h`** — 加 override + paintSlider + 标志

`protected:` 区（`mousePressEvent` 后）加：
```cpp
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
```
`private:` helper 区（`applyBest` 后）加：
```cpp
    void paintSlider(QPainter& p, const QRect& canvas);
```
成员区加：
```cpp
    bool m_draggingSplit = false;
```
（cpp 已 include `<QPainter>`/`<QMouseEvent>`；头里 `QPainter` 仅用于成员函数声明的引用参数，需前置 `class QPainter;`。）

- [ ] **Step 3: `CompareWindow.cpp`** — A·B 按钮 + 三按钮同步 + 绘制分支 + 拖动 + 3 键

(a) 模式按钮区，`modeGroup->addButton(fourBtn);` 后加：
```cpp
    auto* sliderBtn = new QPushButton(QStringLiteral("A·B"), m_topBar);
    sliderBtn->setObjectName(QStringLiteral("cmpSliderBtn"));
    sliderBtn->setCheckable(true);
    modeGroup->addButton(sliderBtn);
```
`th->addWidget(twoBtn); th->addWidget(fourBtn);` 改为：
```cpp
    th->addWidget(twoBtn); th->addWidget(fourBtn); th->addWidget(sliderBtn);
```

(b) `connect(fourBtn, ... setMode(Four) ...)` 后加：
```cpp
    connect(sliderBtn, &QPushButton::clicked, this, [this] { m_ctrl->setMode(CompareMode::Slider); });
```

(c) `changed` 连接改为同步三按钮：
```cpp
    connect(m_ctrl, &CompareController::changed, this, [this, twoBtn, fourBtn, sliderBtn] {
        twoBtn->setChecked(m_ctrl->mode() == CompareMode::Two);
        fourBtn->setChecked(m_ctrl->mode() == CompareMode::Four);
        sliderBtn->setChecked(m_ctrl->mode() == CompareMode::Slider);
        updateZoomLabel();
        refreshCull();
        update();
    });
```

(d) `paintEvent` 开头（`const QRect canvas = canvasRect();` + 空判后）加分支：
```cpp
    if (m_ctrl->mode() == CompareMode::Slider) { paintSlider(p, canvas); return; }
```

(e) `mousePressEvent` 开头加 Slider 分支：
```cpp
void CompareWindow::mousePressEvent(QMouseEvent* e) {
    if (m_ctrl->mode() == CompareMode::Slider) {
        m_draggingSplit = true;
        m_ctrl->setSplit(splitPercentForX(canvasRect(), e->pos().x()));
        QWidget::mousePressEvent(e);
        return;
    }
    const QRect canvas = canvasRect();
    // ……既有网格 setActivePane 逻辑不变……
```

(f) `keyPressEvent` 加 `3` 键（`Key_2` case 后）：
```cpp
        case Qt::Key_3: m_ctrl->setMode(CompareMode::Slider); e->accept(); return;
```

(g) 新方法（放 `paintEvent` 之后或文件末尾命名空间内）：
```cpp
void CompareWindow::paintSlider(QPainter& p, const QRect& canvas) {
    p.fillRect(canvas, QColor(QString::fromUtf8(kPaneBg)));
    const double f = m_ctrl->zoom() / 100.0;
    auto drawImg = [&](int candIdx, const QRect& clip) {
        const QImage img = (candIdx >= 0) ? decodeCandidate(candIdx) : QImage();
        if (img.isNull()) return;
        QSize fit = img.size();
        fit.scale(canvas.size(), Qt::KeepAspectRatio);
        const QSize scaled(int(fit.width() * f), int(fit.height() * f));
        QRect target(QPoint(0, 0), scaled);
        target.moveCenter(canvas.center());
        p.save();
        p.setClipRect(clip);
        p.drawImage(target, img);
        p.restore();
    };
    const int splitX = splitXForCanvas(canvas, m_ctrl->split());
    drawImg(m_ctrl->candidateAt(0), canvas);                                                  // A 全幅
    drawImg(m_ctrl->candidateAt(1), QRect(splitX, canvas.top(), canvas.right() - splitX + 1, canvas.height()));  // B 右半
    p.setPen(QPen(QColor(QString::fromUtf8(kAccent)), 2));
    p.drawLine(splitX, canvas.top(), splitX, canvas.bottom());
    p.setPen(QColor("#e8eaee"));
    p.drawText(canvas.adjusted(10, 8, -10, -10), Qt::AlignTop | Qt::AlignLeft,
               QStringLiteral("A · %1").arg(QFileInfo(m_ctrl->pathForPane(0)).fileName()));
    p.drawText(canvas.adjusted(10, 8, -10, -10), Qt::AlignTop | Qt::AlignRight,
               QStringLiteral("B · %1").arg(QFileInfo(m_ctrl->pathForPane(1)).fileName()));
}

void CompareWindow::mouseMoveEvent(QMouseEvent* e) {
    if (m_draggingSplit && m_ctrl->mode() == CompareMode::Slider)
        m_ctrl->setSplit(splitPercentForX(canvasRect(), e->pos().x()));
    QWidget::mouseMoveEvent(e);
}

void CompareWindow::mouseReleaseEvent(QMouseEvent* e) {
    m_draggingSplit = false;
    QWidget::mouseReleaseEvent(e);
}
```

- [ ] **Step 4: 全量构建 + 全量回归**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（`CompareController` 11 + `CompareWindow` 13）。

- [ ] **Step 5: 提交**

```bash
git add ui/src/CompareWindow.h ui/src/CompareWindow.cpp tests/CompareWindowTest.cpp
git commit -m "feat(compare): A·B 滑块模式（叠看 + 竖直 split 拖动 + 三模式段选/3 键）"
```

---

## Self-Review

**1. Spec coverage:** Slider 模式 + split + 几何 → Task 1；A·B 按钮 + 叠看绘制 + 拖动 + 键 → Task 2。deferred（独立缩放、抓手美化、胶片条徽标）未实现 ✓。

**2. Placeholder 扫描:** 无 TBD；控制器/几何/绘制/拖动全量代码。

**3. 类型一致性:** `CompareMode::Slider`/`setSplit`/`split`/`splitXForCanvas`/`splitPercentForX`/`paintSlider`/objectName `cmpSliderBtn` 贯穿头/实现/测试；`paneCount` 不改（Slider 走非 Four 分支），既有 2/4 与 v2 裁决用例不受影响；三按钮经既有互斥 `QButtonGroup` + `changed` 同步。

**4. 风险:** 离屏不模拟鼠标拖拽——split 数学由 `splitPercentForX` 纯函数测，window 层测按钮/模式 + `render()` 不崩；`paintSlider` 用 `setClipRect`（v1 已证可避免溢出）。
