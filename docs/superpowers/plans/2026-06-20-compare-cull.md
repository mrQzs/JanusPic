# 对比选片 v1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 新增看图态「对比选片」窗口：2/4 联并排比对当前文件夹候选图，同步缩放，胶片条载入活动窗格。

**Architecture:** 对标幻灯片：`CompareController`（纯状态 QObject + 纯几何 `computeCompareRects`，单测）+ `CompareWindow`（`Qt::Window`，解码绘制 + 复用 `ThumbnailModel` 胶片条）+ `MainWindow` 惰性成员从 `navigator()->entries()/index()` 启动。

**Tech Stack:** Qt 6.10 Widgets、QtTest、CMake（`build/vs-x64-opencv`）。spec：`docs/superpowers/specs/2026-06-20-compare-cull-design.md`。

---

## Task 1: CompareController + computeCompareRects（纯状态/几何）

**Files:** Create `ui/src/CompareController.{h,cpp}`, `tests/CompareControllerTest.cpp`; Modify `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 写失败测试** `tests/CompareControllerTest.cpp`

```cpp
#include "CompareController.h"
#include <QtTest>

using namespace janus::ui;

class CompareControllerTest : public QObject {
    Q_OBJECT
private slots:
    void start_initsSlots();
    void setMode_expandsAndClampsActive();
    void loadIntoActivePane_setsSlot();
    void cycleActivePane_wraps();
    void setZoom_clamps();
    void rects_twoUp();
    void rects_fourUp();
};

void CompareControllerTest::start_initsSlots() {
    CompareController c;
    c.start({"0","1","2","3","4","5"}, 2);
    QCOMPARE(c.paneCount(), 2);
    QCOMPARE(c.candidateCount(), 6);
    QCOMPARE(c.candidateAt(0), 2);
    QCOMPARE(c.candidateAt(1), 3);
    QCOMPARE(c.activePane(), 0);
    QCOMPARE(c.zoom(), 100);
}

void CompareControllerTest::setMode_expandsAndClampsActive() {
    CompareController c;
    c.start({"0","1","2","3","4","5"}, 2);
    c.setMode(CompareMode::Four);
    QCOMPARE(c.paneCount(), 4);
    QCOMPARE(c.candidateAt(2), 4);
    QCOMPARE(c.candidateAt(3), 5);
    c.setActivePane(3);
    QCOMPARE(c.activePane(), 3);
    c.setMode(CompareMode::Two);          // 收缩 -> 钳 active < 2
    QVERIFY(c.activePane() < 2);
}

void CompareControllerTest::loadIntoActivePane_setsSlot() {
    CompareController c;
    c.start({"a","b","c","d","e","f"}, 0);
    c.setActivePane(1);
    c.loadIntoActivePane(5);
    QCOMPARE(c.candidateAt(1), 5);
    QCOMPARE(c.pathForPane(1), QStringLiteral("f"));
}

void CompareControllerTest::cycleActivePane_wraps() {
    CompareController c;
    c.start({"a","b"}, 0);
    QCOMPARE(c.activePane(), 0);
    c.cycleActivePane(); QCOMPARE(c.activePane(), 1);
    c.cycleActivePane(); QCOMPARE(c.activePane(), 0);
}

void CompareControllerTest::setZoom_clamps() {
    CompareController c;
    c.setZoom(5);    QCOMPARE(c.zoom(), 50);
    c.setZoom(9999); QCOMPARE(c.zoom(), 400);
    c.setZoom(150);  QCOMPARE(c.zoom(), 150);
}

void CompareControllerTest::rects_twoUp() {
    const auto r = computeCompareRects(QSize(800, 600), 2, 8);
    QCOMPARE(r.size(), 2);
    QCOMPARE(r[0].width(), r[1].width());
    QCOMPARE(r[0].height(), 600);
    QCOMPARE(r[1].height(), 600);
    QVERIFY(r[1].left() >= r[0].right());
    QVERIFY(r[0].left() >= 0 && r[1].right() <= 800);
}

void CompareControllerTest::rects_fourUp() {
    const auto r = computeCompareRects(QSize(800, 600), 4, 8);
    QCOMPARE(r.size(), 4);
    QCOMPARE(r[0].size(), r[3].size());          // 对角等尺寸
    QVERIFY(r[1].left() >= r[0].right());          // 右上在右
    QVERIFY(r[2].top() >= r[0].bottom());          // 左下在下
    QVERIFY(r[3].right() <= 800 && r[3].bottom() <= 600);
}

QTEST_GUILESS_MAIN(CompareControllerTest)
#include "CompareControllerTest.moc"
```

- [ ] **Step 2: 写 `CompareController.h`**

```cpp
#pragma once

#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace janus::ui {

enum class CompareMode { Two, Four };

// 对比选片状态：候选池 / 窗格槽位 / 活动窗格 / 模式 / 同步缩放。纯逻辑，可单测。
class CompareController : public QObject {
    Q_OBJECT
public:
    explicit CompareController(QObject* parent = nullptr);

    void start(const QStringList& candidates, int startIndex);
    void setMode(CompareMode m);
    void setActivePane(int pane);
    void cycleActivePane();
    void loadIntoActivePane(int candidateIndex);
    void setZoom(int percent);                 // 钳 [50, 400]

    CompareMode mode() const { return m_mode; }
    int     paneCount() const { return m_mode == CompareMode::Four ? 4 : 2; }
    int     candidateCount() const { return int(m_candidates.size()); }
    int     activePane() const { return m_active; }
    int     zoom() const { return m_zoom; }
    int     candidateAt(int pane) const;       // m_slots[pane]，越界 -1
    QString pathForPane(int pane) const;

signals:
    void changed();

private:
    QStringList  m_candidates;
    QVector<int> m_slots;          // 固定 4 槽；仅前 paneCount() 有效
    int          m_active = 0;
    CompareMode  m_mode = CompareMode::Two;
    int          m_zoom = 100;
};

// 纯几何：viewport 等分 paneCount 窗格（2→1×2、4→2×2），gap 间隔，行优先。
QVector<QRect> computeCompareRects(QSize viewport, int paneCount, int gap);

}  // namespace janus::ui
```

- [ ] **Step 3: 写 `CompareController.cpp`**

```cpp
#include "CompareController.h"

#include <algorithm>

namespace janus::ui {

namespace {
constexpr int kMinZoom = 50;
constexpr int kMaxZoom = 400;
}

CompareController::CompareController(QObject* parent) : QObject(parent) {
    m_slots = QVector<int>(4, -1);
}

void CompareController::start(const QStringList& candidates, int startIndex) {
    m_candidates = candidates;
    m_slots.fill(-1);
    const int n = candidateCount();
    if (n > 0) {
        const int s = ((startIndex % n) + n) % n;   // 规范化负/越界
        for (int i = 0; i < 4; ++i)
            m_slots[i] = (s + i) % n;
    }
    m_active = 0;
    emit changed();
}

void CompareController::setMode(CompareMode m) {
    if (m_mode == m) return;
    m_mode = m;
    if (m_active >= paneCount()) m_active = 0;
    emit changed();
}

void CompareController::setActivePane(int pane) {
    if (pane < 0 || pane >= paneCount() || pane == m_active) return;
    m_active = pane;
    emit changed();
}

void CompareController::cycleActivePane() {
    m_active = (m_active + 1) % paneCount();
    emit changed();
}

void CompareController::loadIntoActivePane(int candidateIndex) {
    if (candidateIndex < 0 || candidateIndex >= candidateCount()) return;
    m_slots[m_active] = candidateIndex;
    emit changed();
}

void CompareController::setZoom(int percent) {
    const int z = std::clamp(percent, kMinZoom, kMaxZoom);
    if (z == m_zoom) return;
    m_zoom = z;
    emit changed();
}

int CompareController::candidateAt(int pane) const {
    if (pane < 0 || pane >= m_slots.size()) return -1;
    return m_slots[pane];
}

QString CompareController::pathForPane(int pane) const {
    const int c = candidateAt(pane);
    if (c < 0 || c >= candidateCount()) return {};
    return m_candidates[c];
}

QVector<QRect> computeCompareRects(QSize viewport, int paneCount, int gap) {
    QVector<QRect> rects;
    const int W = viewport.width(), H = viewport.height();
    if (W <= 0 || H <= 0) return rects;
    const int cw = (W - gap) / 2;
    if (paneCount == 4) {
        const int ch = (H - gap) / 2;
        rects << QRect(0, 0, cw, ch)
              << QRect(cw + gap, 0, W - cw - gap, ch)
              << QRect(0, ch + gap, cw, H - ch - gap)
              << QRect(cw + gap, ch + gap, W - cw - gap, H - ch - gap);
    } else {
        rects << QRect(0, 0, cw, H)
              << QRect(cw + gap, 0, W - cw - gap, H);
    }
    return rects;
}

}  // namespace janus::ui
```

- [ ] **Step 4: 入库源 + 注册测试**

`ui/CMakeLists.txt` `_sources` 内（`InfoManagerDialog.h` 之后）加：
```cmake
    src/CompareController.cpp
    src/CompareController.h
```
`tests/CMakeLists.txt` 末尾加：
```cmake
# 对比选片 · 控制器 + 窗格几何（纯逻辑，GUILESS）。
add_executable(tCompareController
    CompareControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.h
)
target_include_directories(tCompareController PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tCompareController PRIVATE Qt6::Gui Qt6::Test)
add_test(NAME CompareController COMMAND tCompareController)
set_tests_properties(CompareController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 5: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCompareController`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CompareController --output-on-failure`
Expected: 7 用例 PASS。

- [ ] **Step 6: 提交**

```bash
git add ui/src/CompareController.h ui/src/CompareController.cpp tests/CompareControllerTest.cpp ui/CMakeLists.txt tests/CMakeLists.txt
git commit -m "feat(compare): CompareController 纯状态 + computeCompareRects 窗格几何 + tCompareController"
```

---

## Task 2: CompareWindow（窗格绘制 + 胶片条 + 控制）

**Files:** Create `ui/src/CompareWindow.{h,cpp}`, `tests/CompareWindowTest.cpp`; Modify `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 写失败测试** `tests/CompareWindowTest.cpp`

```cpp
#include "CompareWindow.h"
#include "CompareController.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QDir>
#include <QImage>
#include <QListView>
#include <QTemporaryDir>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name, Qt::GlobalColor c) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(c);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}
}

class CompareWindowTest : public QObject {
    Q_OBJECT
private slots:
    void constructsWithDefaults();
    void modeSwitchExpandsPanes();
    void loadIntoActiveChangesPath();
    void decodeReturnsImage();

private:
    QStringList makePaths(QTemporaryDir& tmp) {
        QDir dir(tmp.path());
        return {writePng(dir, "a.png", Qt::red),
                writePng(dir, "b.png", Qt::green),
                writePng(dir, "c.png", Qt::blue)};
    }
};

void CompareWindowTest::constructsWithDefaults() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare1"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    QCOMPARE(w.controllerForTest()->paneCount(), 2);
    QCOMPARE(w.controllerForTest()->candidateCount(), 3);
    auto* strip = w.findChild<QListView*>(QStringLiteral("compareStrip"));
    QVERIFY(strip && strip->model());
    QCOMPARE(strip->model()->rowCount(), 3);
}

void CompareWindowTest::modeSwitchExpandsPanes() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare2"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    w.controllerForTest()->setMode(CompareMode::Four);
    QCOMPARE(w.controllerForTest()->paneCount(), 4);
}

void CompareWindowTest::loadIntoActiveChangesPath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare3"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    auto* c = w.controllerForTest();
    c->setActivePane(1);
    c->loadIntoActivePane(2);
    QVERIFY(c->pathForPane(1).endsWith(QStringLiteral("c.png")));
}

void CompareWindowTest::decodeReturnsImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QStringList paths = makePaths(tmp);
    janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Compare4"));
    janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    CompareWindow w(ctx.imageSources(), paths, 0);
    const QImage img = w.decodeCandidate(0);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(16, 16));
}

QTEST_MAIN(CompareWindowTest)
#include "CompareWindowTest.moc"
```

- [ ] **Step 2: 写 `CompareWindow.h`**

```cpp
#pragma once

#include <QHash>
#include <QImage>
#include <QStringList>
#include <QWidget>

class QLabel;
class QListView;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class CompareController;
class ThumbnailModel;

// 对比选片窗口：2/4 联并排 + 胶片条载图 + 同步缩放。内部非导出类。
class CompareWindow : public QWidget {
    Q_OBJECT
public:
    CompareWindow(janus::core::IImageSourceRegistry* sources,
                  const QStringList& paths, int startIndex, QWidget* parent = nullptr);

    CompareController* controllerForTest() const { return m_ctrl; }
    QImage decodeCandidate(int candidateIndex);   // open->readFrame(0)，按 index 缓存（公开供单测）

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;

private:
    QRect canvasRect() const;     // 顶栏与胶片条之间的画布区
    void updateZoomLabel();

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    CompareController* m_ctrl = nullptr;
    ThumbnailModel*    m_stripModel = nullptr;
    QListView*         m_strip = nullptr;
    QWidget*           m_topBar = nullptr;
    QLabel*            m_zoomLabel = nullptr;
    QHash<int, QImage> m_decoded;
};

}  // namespace janus::ui
```

- [ ] **Step 3: 写 `CompareWindow.cpp`**

```cpp
#include "CompareWindow.h"

#include "CompareController.h"
#include "ThumbnailModel.h"
#include "janus/core/IImageSource.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr const char* kBg = "#0b0d12";
constexpr const char* kPaneBg = "#05070a";
constexpr const char* kAccent = "#1ca2c3";
constexpr int kGap = 10;
}

CompareWindow::CompareWindow(janus::core::IImageSourceRegistry* sources,
                             const QStringList& paths, int startIndex, QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources) {
    setObjectName(QStringLiteral("compareWindow"));
    setFocusPolicy(Qt::StrongFocus);
    resize(1100, 720);
    setStyleSheet(QStringLiteral(
        "#compareWindow{background:%1;}"
        "#cmpTop{background:rgba(18,20,26,170);border-radius:10px;}"
        "#cmpTop QPushButton{color:#e8eaee;background:transparent;border:0;border-radius:7px;padding:6px 12px;font-size:14px;}"
        "#cmpTop QPushButton:hover{background:rgba(255,255,255,28);}"
        "#cmpTop QPushButton:checked{color:%2;}"
        "#cmpZoom{color:#f3f5f7;font-family:'JetBrains Mono','Consolas',monospace;font-size:14px;min-width:48px;}"
        "#compareStrip{background:rgba(10,12,16,200);border:0;}")
        .arg(QString::fromUtf8(kBg), QString::fromUtf8(kAccent)));

    m_ctrl = new CompareController(this);

    // 顶栏：2/4 联段选 + 缩放
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("cmpTop"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(14, 8, 14, 8);
    auto* twoBtn  = new QPushButton(QStringLiteral("2 联"), m_topBar);
    auto* fourBtn = new QPushButton(QStringLiteral("4 联"), m_topBar);
    twoBtn->setCheckable(true); fourBtn->setCheckable(true); twoBtn->setChecked(true);
    auto* minus = new QPushButton(QStringLiteral("−"), m_topBar);
    m_zoomLabel = new QLabel(m_topBar);
    m_zoomLabel->setObjectName(QStringLiteral("cmpZoom"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    auto* plus = new QPushButton(QStringLiteral("+"), m_topBar);
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_topBar);
    th->addWidget(twoBtn); th->addWidget(fourBtn);
    th->addStretch(1);
    th->addWidget(minus); th->addWidget(m_zoomLabel); th->addWidget(plus);
    th->addSpacing(10); th->addWidget(closeBtn);

    // 胶片条
    m_stripModel = new ThumbnailModel(m_sources, this);
    m_stripModel->setPaths(paths);
    m_strip = new QListView(this);
    m_strip->setObjectName(QStringLiteral("compareStrip"));
    m_strip->setModel(m_stripModel);
    m_strip->setViewMode(QListView::IconMode);
    m_strip->setFlow(QListView::LeftToRight);
    m_strip->setWrapping(false);
    m_strip->setMovement(QListView::Static);
    m_strip->setFixedHeight(112);
    m_strip->setIconSize(QSize(96, 96));
    m_strip->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(kGap, kGap, kGap, kGap);
    auto* trow = new QHBoxLayout;
    trow->addWidget(m_topBar); trow->addStretch(1);
    root->addLayout(trow);
    root->addStretch(1);          // 画布区（paintEvent 绘制）
    root->addWidget(m_strip);

    connect(twoBtn,  &QPushButton::clicked, this, [this, twoBtn, fourBtn] {
        m_ctrl->setMode(CompareMode::Two);  twoBtn->setChecked(true);  fourBtn->setChecked(false); });
    connect(fourBtn, &QPushButton::clicked, this, [this, twoBtn, fourBtn] {
        m_ctrl->setMode(CompareMode::Four); fourBtn->setChecked(true); twoBtn->setChecked(false); });
    connect(minus, &QPushButton::clicked, this, [this] { m_ctrl->setZoom(m_ctrl->zoom() - 25); });
    connect(plus,  &QPushButton::clicked, this, [this] { m_ctrl->setZoom(m_ctrl->zoom() + 25); });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });
    connect(m_strip, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) m_ctrl->loadIntoActivePane(idx.row());
    });
    connect(m_ctrl, &CompareController::changed, this, [this] { updateZoomLabel(); update(); });

    m_ctrl->start(paths, startIndex);
    updateZoomLabel();
}

QImage CompareWindow::decodeCandidate(int candidateIndex) {
    auto it = m_decoded.find(candidateIndex);
    if (it != m_decoded.end()) return it.value();
    QImage img;
    if (m_sources && candidateIndex >= 0) {
        const QString path = m_stripModel->pathAt(candidateIndex);
        if (!path.isEmpty()) {
            auto stream = m_sources->open(path);
            if (stream) img = stream->readFrame(0);
        }
    }
    m_decoded.insert(candidateIndex, img);
    return img;
}

QRect CompareWindow::canvasRect() const {
    const int top = m_topBar ? m_topBar->geometry().bottom() + kGap : kGap;
    const int bottom = m_strip ? m_strip->geometry().top() - kGap : height() - kGap;
    return QRect(kGap, top, width() - 2 * kGap, bottom - top);
}

void CompareWindow::updateZoomLabel() {
    if (m_zoomLabel) m_zoomLabel->setText(QStringLiteral("%1%").arg(m_ctrl->zoom()));
}

void CompareWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kBg)));
    const QRect canvas = canvasRect();
    if (canvas.width() <= 0 || canvas.height() <= 0) return;
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const double f = m_ctrl->zoom() / 100.0;
    for (int i = 0; i < rects.size(); ++i) {
        const QRect pane = rects[i].translated(canvas.topLeft());
        p.fillRect(pane, QColor(QString::fromUtf8(kPaneBg)));
        const int cand = m_ctrl->candidateAt(i);
        const QImage img = (cand >= 0) ? decodeCandidate(cand) : QImage();
        if (!img.isNull()) {
            QSize fit = img.size();
            fit.scale(pane.size(), Qt::KeepAspectRatio);
            const QSize scaled(int(fit.width() * f), int(fit.height() * f));
            QRect target(QPoint(0, 0), scaled);
            target.moveCenter(pane.center());
            p.drawImage(target, img);
        }
        const QString name = QFileInfo(m_ctrl->pathForPane(i)).fileName();
        if (!name.isEmpty()) {
            p.setPen(QColor("#e8eaee"));
            p.drawText(pane.adjusted(10, 8, -10, -10), Qt::AlignTop | Qt::AlignLeft, name);
        }
        if (i == m_ctrl->activePane()) {
            p.setPen(QPen(QColor(QString::fromUtf8(kAccent)), 2));
            p.setBrush(Qt::NoBrush);
            p.drawRect(pane.adjusted(1, 1, -1, -1));
        }
    }
}

void CompareWindow::mousePressEvent(QMouseEvent* e) {
    const QRect canvas = canvasRect();
    const auto rects = computeCompareRects(canvas.size(), m_ctrl->paneCount(), kGap);
    for (int i = 0; i < rects.size(); ++i) {
        if (rects[i].translated(canvas.topLeft()).contains(e->pos())) {
            m_ctrl->setActivePane(i);
            break;
        }
    }
    QWidget::mousePressEvent(e);
}

void CompareWindow::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_1: m_ctrl->setMode(CompareMode::Two);  e->accept(); return;
        case Qt::Key_2: m_ctrl->setMode(CompareMode::Four); e->accept(); return;
        case Qt::Key_Left:
        case Qt::Key_Right: m_ctrl->cycleActivePane();      e->accept(); return;
        case Qt::Key_Escape: close();                       e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

}  // namespace janus::ui
```

- [ ] **Step 4: 入库源 + 注册测试**

`ui/CMakeLists.txt` `_sources` 内（`CompareController.h` 之后）加：
```cmake
    src/CompareWindow.cpp
    src/CompareWindow.h
```
`tests/CMakeLists.txt`（`tCompareController` 块之后）加：
```cmake
# 对比选片 · 窗口冒烟（编入源 + 控制器 + ThumbnailModel/Loader + CoreContext builtin sources；offscreen）。
add_executable(tCompareWindow
    CompareWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CompareController.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.h
)
target_include_directories(tCompareWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tCompareWindow PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME CompareWindow COMMAND tCompareWindow)
set_tests_properties(CompareWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
```

- [ ] **Step 5: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCompareWindow`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CompareWindow --output-on-failure`
Expected: 4 用例 PASS。

- [ ] **Step 6: 提交**

```bash
git add ui/src/CompareWindow.h ui/src/CompareWindow.cpp tests/CompareWindowTest.cpp ui/CMakeLists.txt tests/CMakeLists.txt
git commit -m "feat(compare): CompareWindow 多窗格绘制 + 胶片条载图 + 同步缩放 + tCompareWindow"
```

---

## Task 3: MainWindow 启动「对比选片」

**Files:** Modify `ui/include/janus/ui/MainWindow.h`, `ui/src/MainWindow.cpp`

- [ ] **Step 1: `MainWindow.h` 加前置/槽/成员**

`namespace janus::ui` 前置区（`class SlideshowWindow;` 旁）加：
```cpp
class CompareWindow;
```
私有槽区（`void onSlideshow();` 旁）加：
```cpp
    void onCompare();           // 对比选片窗口
```
成员区（`SlideshowWindow* m_slideshow` 旁）加：
```cpp
    CompareWindow* m_compare = nullptr;   // 对比选片（惰性，WA_DeleteOnClose）
```

- [ ] **Step 2: `MainWindow.cpp` include + 菜单 + 实现**

include（`#include "SlideshowWindow.h"` 旁）加：
```cpp
#include "CompareWindow.h"
```
`buildMenus()` 内幻灯片项之后（`addAction(slideshowAct);` 后）加：
```cpp
    auto* compareAct = m_viewMenu->addAction(QStringLiteral("对比选片"));
    connect(compareAct, &QAction::triggered, this, &MainWindow::onCompare);
```
在 `onSlideshow()` 之后加实现：
```cpp
void MainWindow::onCompare() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.size() < 2) {
        statusBar()->showMessage(QStringLiteral("需要至少两张图片才能对比"), 3000);
        return;
    }
    if (m_compare) { m_compare->raise(); m_compare->activateWindow(); return; }

    m_compare = new CompareWindow(m_ctx->imageSources(), paths, nav ? nav->index() : 0, this);
    m_compare->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_compare, &QObject::destroyed, this, [this] { m_compare = nullptr; });
    m_compare->show();
}
```

- [ ] **Step 3: 全量构建 + 全量回归**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（含新 `CompareController`/`CompareWindow`）。

- [ ] **Step 4: 提交**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(compare): MainWindow View 菜单接入对比选片窗口（nav 候选 + 惰性成员）"
```

---

## Self-Review

**1. Spec coverage:** CompareController 状态/几何 → Task 1；CompareWindow 绘制/胶片条/缩放/活动窗格 → Task 2；MainWindow 启动 + `≥2` 守卫 → Task 3。v1 deferred（评级/落库、A·B 滑块、独立缩放、槽位徽标）均未实现 ✓。

**2. Placeholder 扫描:** 无 TBD；每个 code step 完整代码；CMake 片段可直接粘贴。

**3. 类型一致性:** `CompareController`/`CompareMode{Two,Four}`/`computeCompareRects`/`CompareWindow`/`controllerForTest`/`decodeCandidate`/objectName(`compareStrip`/`compareWindow`/`cmpTop`/`cmpZoom`) 贯穿头/实现/测试/接线；`decodeCandidate` 公开以供 `tCompareWindow` 断言；胶片条经 `ThumbnailModel::setPaths/pathAt` 与候选索引同序。

**4. 构建顺序:** 控制器（Task 1）先于窗口（Task 2，编入控制器源）；窗口入 `_sources`（Task 2）后才被 MainWindow 引用（Task 3）。测试解码用 `CoreContext::registerBuiltinImageSources`（同 `tSlideshowWindow`），故 opencv bin 入 PATH。
