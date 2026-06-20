# 幻灯片放映（Slideshow）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为看图态新增全屏恒暗幻灯片放映（F5）：定时自动推进 + 播放/暂停 + 翻页 + 循环 + 间隔可调 + 文件名/计数浮层 + 自动隐藏控制条。

**Architecture:** `SlideshowController`（QObject + QTimer，纯索引/播放逻辑，可单测）驱动 `SlideshowWindow`（全屏呈现 + 控制条 + 键盘）；`MainWindow` 以 F5/菜单从当前 navigator 启动。图像经 `IImageSourceRegistry::open()->readFrame(0)` 同步解码。恒暗，与 app 主题无关。

**Tech Stack:** Qt 6.10 Widgets（MSVC，Windows）；CMake build dir `build/vs-x64-opencv`；Qt Test（offscreen QPA）。

参考规格：`docs/superpowers/specs/2026-06-20-slideshow-design.md`。设计稿：`design_handoff_januspic/JanusPic 幻灯片放映.html` / `slideshow.{css,js}`。

---

## 文件结构

- `ui/src/SlideshowController.h` / `.cpp` — 定时/索引/播放逻辑（QObject）。
- `ui/src/SlideshowWindow.h` / `.cpp` — 全屏呈现 + 控制条（QWidget）。
- `tests/SlideshowControllerTest.cpp`、`tests/SlideshowWindowTest.cpp`。
- 改 `ui/CMakeLists.txt`、`tests/CMakeLists.txt`、`MainWindow.{h,cpp}`。

构建/测试基线：
- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tSlideshowController]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R Slideshow] --output-on-failure`（良性 `'pwsh.exe'` 非致命）。

---

## Task 1: SlideshowController — 定时/索引/播放逻辑

**Files:**
- Create: `ui/src/SlideshowController.h`
- Create: `ui/src/SlideshowController.cpp`
- Create: `tests/SlideshowControllerTest.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 写头文件**

Create `ui/src/SlideshowController.h`:

```cpp
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QTimer;

namespace janus::ui {

// 幻灯片定时/索引/播放逻辑（纯逻辑 + QTimer，无 UI）。可单测。
class SlideshowController : public QObject {
    Q_OBJECT
public:
    explicit SlideshowController(QObject* parent = nullptr);

    void start(const QStringList& paths, int startIndex);
    void stop();
    void setPlaying(bool on);
    void togglePlay();
    void next();         // 手动 +1（回绕，重置计时，不触发 finished）
    void previous();     // 手动 -1（回绕）
    void setIntervalSec(int sec);   // 钳 [1,60]
    void setLoop(bool on);

    bool    playing() const { return m_playing; }
    bool    loop() const { return m_loop; }
    int     intervalSec() const { return m_intervalSec; }
    int     index() const { return m_index; }
    int     count() const { return int(m_paths.size()); }
    QString currentPath() const;

    void advanceForTest() { advance(); }   // 测试：绕过真实计时驱动一次推进

signals:
    void indexChanged(int index, const QString& path);
    void playingChanged(bool on);
    void finished();     // 非循环到末张

private:
    void advance();      // timer 到点：+1；循环回绕 or 停 + finished
    void emitCurrent();
    void restartTimerIfPlaying();

    QStringList m_paths;
    int  m_index = 0;
    bool m_playing = true;
    bool m_loop = true;
    int  m_intervalSec = 5;
    QTimer* m_timer = nullptr;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 写实现**

Create `ui/src/SlideshowController.cpp`:

```cpp
#include "SlideshowController.h"

#include <QTimer>

namespace janus::ui {

SlideshowController::SlideshowController(QObject* parent) : QObject(parent) {
    m_timer = new QTimer(this);
    m_timer->setInterval(m_intervalSec * 1000);
    connect(m_timer, &QTimer::timeout, this, &SlideshowController::advance);
}

void SlideshowController::start(const QStringList& paths, int startIndex) {
    m_paths = paths;
    if (m_paths.isEmpty()) { m_timer->stop(); return; }
    m_index = qBound(0, startIndex, count() - 1);
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::stop() { m_timer->stop(); }

void SlideshowController::setPlaying(bool on) {
    m_playing = on;
    if (on) restartTimerIfPlaying(); else m_timer->stop();
    emit playingChanged(on);
}

void SlideshowController::togglePlay() { setPlaying(!m_playing); }

void SlideshowController::next() {
    if (count() == 0) return;
    m_index = (m_index + 1) % count();
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::previous() {
    if (count() == 0) return;
    m_index = (m_index - 1 + count()) % count();
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::setIntervalSec(int sec) {
    m_intervalSec = qBound(1, sec, 60);
    m_timer->setInterval(m_intervalSec * 1000);
}

void SlideshowController::setLoop(bool on) { m_loop = on; }

QString SlideshowController::currentPath() const {
    return (m_index >= 0 && m_index < count()) ? m_paths.at(m_index) : QString();
}

void SlideshowController::advance() {
    if (count() == 0) return;
    int ni = m_index + 1;
    if (ni >= count()) {
        if (m_loop) {
            ni = 0;
        } else {
            setPlaying(false);
            emit finished();
            return;   // 停在末张
        }
    }
    m_index = ni;
    emitCurrent();
    // 计时器为重复型，自动推进无需重启
}

void SlideshowController::emitCurrent() { emit indexChanged(m_index, currentPath()); }

void SlideshowController::restartTimerIfPlaying() {
    if (m_playing && count() > 1) m_timer->start();   // start() 重置间隔
    else m_timer->stop();
}

}  // namespace janus::ui
```

- [ ] **Step 3: 加入 ui 构建 + 注册测试目标**

In `ui/CMakeLists.txt` `_sources`，在 `src/StateView.h` 行后加：

```cmake
    src/SlideshowController.cpp
    src/SlideshowController.h
```

In `tests/CMakeLists.txt`，在 `tStateView` 的 `set_tests_properties(...)` 块之后追加：

```cmake
# 幻灯片控制器（纯逻辑，编入源；offscreen）。
add_executable(tSlideshowController
    SlideshowControllerTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
)
target_include_directories(tSlideshowController PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tSlideshowController PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME SlideshowController COMMAND tSlideshowController)
set_tests_properties(SlideshowController PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 4: 写测试**

Create `tests/SlideshowControllerTest.cpp`:

```cpp
#include "SlideshowController.h"

#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
QStringList abc() { return {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}; }
}

class SlideshowControllerTest : public QObject {
    Q_OBJECT
private slots:
    void startClampsAndEmits() {
        SlideshowController c;
        QSignalSpy spy(&c, &SlideshowController::indexChanged);
        c.start(abc(), 1);
        QCOMPARE(c.index(), 1);
        QCOMPARE(c.currentPath(), QStringLiteral("b"));
        QCOMPARE(spy.count(), 1);
        c.start(abc(), 99);          // 越界钳制
        QCOMPARE(c.index(), 2);
    }
    void advanceLoopsWhenLoop() {
        SlideshowController c;
        c.setLoop(true);
        c.start(abc(), 2);           // 末张
        c.advanceForTest();
        QCOMPARE(c.index(), 0);      // 回绕
    }
    void advanceStopsAndFinishesWhenNoLoop() {
        SlideshowController c;
        c.setLoop(false);
        c.start(abc(), 2);
        QSignalSpy fin(&c, &SlideshowController::finished);
        c.advanceForTest();
        QCOMPARE(c.index(), 2);      // 停末张
        QVERIFY(!c.playing());
        QCOMPARE(fin.count(), 1);
    }
    void nextPrevWrapNoFinish() {
        SlideshowController c;
        QSignalSpy fin(&c, &SlideshowController::finished);
        c.start(abc(), 0);
        c.previous();
        QCOMPARE(c.index(), 2);      // 首→末
        c.next();
        QCOMPARE(c.index(), 0);      // 末→首
        QCOMPARE(fin.count(), 0);    // 手动翻页不触发 finished
    }
    void playPauseAndIntervalClamp() {
        SlideshowController c;
        QSignalSpy ps(&c, &SlideshowController::playingChanged);
        QVERIFY(c.playing());
        c.togglePlay();
        QVERIFY(!c.playing());
        QCOMPARE(ps.count(), 1);
        c.setIntervalSec(99);
        QCOMPARE(c.intervalSec(), 60);
        c.setIntervalSec(0);
        QCOMPARE(c.intervalSec(), 1);
    }
    void timerAutoAdvances() {
        SlideshowController c;
        c.setIntervalSec(1);
        QSignalSpy spy(&c, &SlideshowController::indexChanged);
        c.start(abc(), 0);           // 立即发一次 index 0（spy=1），启 1s 计时
        QCOMPARE(c.index(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 2, 2500);   // 自动推进一次
        QCOMPARE(c.index(), 1);
    }
};

QTEST_MAIN(SlideshowControllerTest)
#include "SlideshowControllerTest.moc"
```

- [ ] **Step 5: 构建 + 跑测试**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tSlideshowController` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R SlideshowController --output-on-failure`
Expected: PASS（6 用例）。

- [ ] **Step 6: Commit**

```bash
git add ui/src/SlideshowController.h ui/src/SlideshowController.cpp ui/CMakeLists.txt tests/SlideshowControllerTest.cpp tests/CMakeLists.txt
git commit -m "feat(slideshow): SlideshowController 定时/索引/播放逻辑（循环/翻页/间隔）+ 单测"
```

---

## Task 2: SlideshowWindow — 全屏呈现 + 控制条

**Files:**
- Create: `ui/src/SlideshowWindow.h`
- Create: `ui/src/SlideshowWindow.cpp`
- Create: `tests/SlideshowWindowTest.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 写头文件**

Create `ui/src/SlideshowWindow.h`:

```cpp
#pragma once

#include <QImage>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class SlideshowController;

// 全屏恒暗幻灯片呈现窗口。内部非导出类，仅 MainWindow 使用。
class SlideshowWindow : public QWidget {
    Q_OBJECT
public:
    SlideshowWindow(janus::core::IImageSourceRegistry* sources,
                    const QStringList& paths, int startIndex,
                    int intervalSec, bool loop, QWidget* parent = nullptr);

    SlideshowController* controllerForTest() const { return m_ctrl; }

signals:
    void closing(int intervalSec, bool loop);   // 关闭时回传供持久化

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    QImage decode(const QString& path) const;
    void onIndexChanged(int index, const QString& path);
    void onPlayingChanged(bool on);
    void showChrome();
    void hideChrome();
    void updateIntervalLabel();

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    SlideshowController* m_ctrl = nullptr;
    QImage   m_current;
    QWidget* m_topBar = nullptr;
    QLabel*  m_nameLabel = nullptr;
    QLabel*  m_counterLabel = nullptr;
    QWidget* m_controls = nullptr;
    QPushButton* m_playBtn = nullptr;
    QLabel*  m_intervalLabel = nullptr;
    QPushButton* m_loopBtn = nullptr;
    QTimer*  m_idleTimer = nullptr;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 写实现**

Create `ui/src/SlideshowWindow.cpp`:

```cpp
#include "SlideshowWindow.h"

#include "SlideshowController.h"
#include "janus/core/IImageSource.h"

#include <QCloseEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
constexpr const char* kDarkBg = "#05070a";
}

SlideshowWindow::SlideshowWindow(janus::core::IImageSourceRegistry* sources,
                                 const QStringList& paths, int startIndex,
                                 int intervalSec, bool loop, QWidget* parent)
    : QWidget(parent, Qt::Window), m_sources(sources) {
    setObjectName(QStringLiteral("slideshowWindow"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet(QStringLiteral(
        "#slideshowWindow{background:%1;}"
        "#ssTopBar,#ssControls{background:rgba(18,20,26,160);border-radius:12px;}"
        "#ssName{color:#f3f5f7;font-size:20px;font-weight:600;}"
        "#ssCounter{color:#dbe0e6;font-family:'JetBrains Mono','Consolas',monospace;font-size:15px;}"
        "#ssInterval{color:#f3f5f7;font-family:'JetBrains Mono','Consolas',monospace;font-size:14px;min-width:54px;}"
        "#ssControls QPushButton{color:#e8eaee;background:transparent;border:0;border-radius:8px;"
        "padding:8px 12px;font-size:16px;}"
        "#ssControls QPushButton:hover{background:rgba(255,255,255,28);}"
        "#ssControls QPushButton:checked{color:#1ca2c3;}")
        .arg(QString::fromUtf8(kDarkBg)));

    m_ctrl = new SlideshowController(this);
    m_ctrl->setIntervalSec(intervalSec);
    m_ctrl->setLoop(loop);

    // 顶部信息浮层
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("ssTopBar"));
    auto* th = new QHBoxLayout(m_topBar);
    th->setContentsMargins(18, 10, 18, 10);
    m_nameLabel = new QLabel(m_topBar);
    m_nameLabel->setObjectName(QStringLiteral("ssName"));
    m_counterLabel = new QLabel(m_topBar);
    m_counterLabel->setObjectName(QStringLiteral("ssCounter"));
    th->addWidget(m_nameLabel);
    th->addStretch(1);
    th->addWidget(m_counterLabel);

    // 底部控制条
    m_controls = new QWidget(this);
    m_controls->setObjectName(QStringLiteral("ssControls"));
    auto* ch = new QHBoxLayout(m_controls);
    ch->setContentsMargins(14, 8, 14, 8);
    ch->setSpacing(6);
    auto* prev = new QPushButton(QStringLiteral("⏮"), m_controls);
    m_playBtn  = new QPushButton(QStringLiteral("⏸"), m_controls);
    auto* next = new QPushButton(QStringLiteral("⏭"), m_controls);
    auto* minus = new QPushButton(QStringLiteral("−"), m_controls);
    m_intervalLabel = new QLabel(m_controls);
    m_intervalLabel->setObjectName(QStringLiteral("ssInterval"));
    m_intervalLabel->setAlignment(Qt::AlignCenter);
    auto* plus = new QPushButton(QStringLiteral("+"), m_controls);
    m_loopBtn = new QPushButton(QStringLiteral("循环"), m_controls);
    m_loopBtn->setCheckable(true);
    m_loopBtn->setChecked(loop);
    auto* closeBtn = new QPushButton(QStringLiteral("✕"), m_controls);
    ch->addWidget(prev);
    ch->addWidget(m_playBtn);
    ch->addWidget(next);
    ch->addSpacing(10);
    ch->addWidget(minus);
    ch->addWidget(m_intervalLabel);
    ch->addWidget(plus);
    ch->addSpacing(10);
    ch->addWidget(m_loopBtn);
    ch->addWidget(closeBtn);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 22, 24, 28);
    root->addWidget(m_topBar);
    root->addStretch(1);
    auto* crow = new QHBoxLayout;
    crow->addStretch(1);
    crow->addWidget(m_controls);
    crow->addStretch(1);
    root->addLayout(crow);

    connect(prev, &QPushButton::clicked, this, [this] { m_ctrl->previous(); showChrome(); });
    connect(m_playBtn, &QPushButton::clicked, this, [this] { m_ctrl->togglePlay(); showChrome(); });
    connect(next, &QPushButton::clicked, this, [this] { m_ctrl->next(); showChrome(); });
    connect(minus, &QPushButton::clicked, this, [this] {
        m_ctrl->setIntervalSec(m_ctrl->intervalSec() - 1); updateIntervalLabel(); showChrome();
    });
    connect(plus, &QPushButton::clicked, this, [this] {
        m_ctrl->setIntervalSec(m_ctrl->intervalSec() + 1); updateIntervalLabel(); showChrome();
    });
    connect(m_loopBtn, &QPushButton::toggled, this, [this](bool on) { m_ctrl->setLoop(on); showChrome(); });
    connect(closeBtn, &QPushButton::clicked, this, [this] { close(); });

    connect(m_ctrl, &SlideshowController::indexChanged, this, &SlideshowWindow::onIndexChanged);
    connect(m_ctrl, &SlideshowController::playingChanged, this, &SlideshowWindow::onPlayingChanged);
    connect(m_ctrl, &SlideshowController::finished, this, [this] {
        showChrome();
        if (m_idleTimer) m_idleTimer->stop();   // 末张：控制条常显
    });

    m_idleTimer = new QTimer(this);
    m_idleTimer->setSingleShot(true);
    m_idleTimer->setInterval(3000);
    connect(m_idleTimer, &QTimer::timeout, this, &SlideshowWindow::hideChrome);

    updateIntervalLabel();
    m_ctrl->start(paths, startIndex);   // 触发首帧 indexChanged
    onPlayingChanged(m_ctrl->playing());
    showChrome();
}

QImage SlideshowWindow::decode(const QString& path) const {
    if (!m_sources) return {};
    auto stream = m_sources->open(path);
    return stream ? stream->readFrame(0) : QImage();
}

void SlideshowWindow::onIndexChanged(int index, const QString& path) {
    m_current = decode(path);
    m_nameLabel->setText(QFileInfo(path).fileName());
    m_counterLabel->setText(QStringLiteral("%1/%2").arg(index + 1).arg(m_ctrl->count()));
    update();
}

void SlideshowWindow::onPlayingChanged(bool on) {
    m_playBtn->setText(on ? QStringLiteral("⏸") : QStringLiteral("▶"));
    if (on && m_idleTimer) m_idleTimer->start();
    else showChrome();   // 暂停：保持可见
}

void SlideshowWindow::updateIntervalLabel() {
    if (m_intervalLabel) m_intervalLabel->setText(QStringLiteral("%1s").arg(m_ctrl->intervalSec()));
}

void SlideshowWindow::showChrome() {
    if (m_topBar) m_topBar->show();
    if (m_controls) m_controls->show();
    unsetCursor();
    if (m_idleTimer && m_ctrl && m_ctrl->playing()) m_idleTimer->start();
}

void SlideshowWindow::hideChrome() {
    if (!m_ctrl || !m_ctrl->playing()) return;   // 仅播放中隐藏
    if (m_topBar) m_topBar->hide();
    if (m_controls) m_controls->hide();
    setCursor(Qt::BlankCursor);
}

void SlideshowWindow::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(QString::fromUtf8(kDarkBg)));
    if (m_current.isNull()) return;
    QSize sz = m_current.size();
    sz.scale(size(), Qt::KeepAspectRatio);
    QRect target(QPoint(0, 0), sz);
    target.moveCenter(rect().center());
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(target, m_current);
}

void SlideshowWindow::keyPressEvent(QKeyEvent* e) {
    switch (e->key()) {
        case Qt::Key_Space:  m_ctrl->togglePlay(); showChrome(); e->accept(); return;
        case Qt::Key_Left:   m_ctrl->previous();   showChrome(); e->accept(); return;
        case Qt::Key_Right:  m_ctrl->next();       showChrome(); e->accept(); return;
        case Qt::Key_Escape: close();              e->accept(); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

void SlideshowWindow::mouseMoveEvent(QMouseEvent* e) {
    showChrome();
    QWidget::mouseMoveEvent(e);
}

void SlideshowWindow::closeEvent(QCloseEvent* e) {
    if (m_ctrl) {
        m_ctrl->stop();
        emit closing(m_ctrl->intervalSec(), m_ctrl->loop());
    }
    QWidget::closeEvent(e);
}

}  // namespace janus::ui
```

- [ ] **Step 3: 加入 ui 构建 + 注册测试目标**

In `ui/CMakeLists.txt` `_sources`，在 `src/SlideshowController.h` 行后加：

```cmake
    src/SlideshowWindow.cpp
    src/SlideshowWindow.h
```

In `tests/CMakeLists.txt`，在 `tSlideshowController` 块之后追加：

```cmake
# 幻灯片窗口（呈现冒烟，编入源 + 控制器 + CoreContext builtin sources；offscreen）。
add_executable(tSlideshowWindow
    SlideshowWindowTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowWindow.h
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SlideshowController.h
)
target_include_directories(tSlideshowWindow PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tSlideshowWindow PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME SlideshowWindow COMMAND tSlideshowWindow)
set_tests_properties(SlideshowWindow PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 4: 写测试**

Create `tests/SlideshowWindowTest.cpp`:

```cpp
#include "SlideshowWindow.h"
#include "SlideshowController.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QApplication>
#include <QDir>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
QString writePng(const QDir& dir, const QString& name) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(Qt::blue);
    const QString p = dir.absoluteFilePath(name);
    img.save(p, "PNG");
    return p;
}
}

class SlideshowWindowTest : public QObject {
    Q_OBJECT
private slots:
    void showsCounterAndNameAndAdvances() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png")),
                          writePng(dir, QStringLiteral("b.png")),
                          writePng(dir, QStringLiteral("c.png"))};

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Slideshow"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowWindow w(ctx.imageSources(), paths, 0, 5, true);
        w.showFullScreen();

        auto* counter = w.findChild<QLabel*>(QStringLiteral("ssCounter"));
        auto* name    = w.findChild<QLabel*>(QStringLiteral("ssName"));
        QVERIFY(counter && name);
        QCOMPARE(counter->text(), QStringLiteral("1/3"));
        QVERIFY(name->text().contains(QStringLiteral("a.png")));

        w.controllerForTest()->next();
        QCOMPARE(counter->text(), QStringLiteral("2/3"));
        QVERIFY(name->text().contains(QStringLiteral("b.png")));
    }

    void escClosesAndEmitsClosing() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QStringList paths{writePng(dir, QStringLiteral("a.png"))};

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Slideshow2"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        SlideshowWindow w(ctx.imageSources(), paths, 0, 7, false);
        w.showFullScreen();
        QSignalSpy closeSpy(&w, &SlideshowWindow::closing);

        QKeyEvent ev(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&w, &ev);

        QVERIFY(!w.isVisible());
        QCOMPARE(closeSpy.count(), 1);
        QCOMPARE(closeSpy.first().at(0).toInt(), 7);      // 间隔回传
        QCOMPARE(closeSpy.first().at(1).toBool(), false); // 循环回传
    }
};

QTEST_MAIN(SlideshowWindowTest)
#include "SlideshowWindowTest.moc"
```

- [ ] **Step 5: 构建 + 跑测试**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tSlideshowWindow` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "Slideshow" --output-on-failure`
Expected: PASS（控制器 6 + 窗口 2）。离屏会有良性字体/raise 警告。

- [ ] **Step 6: Commit**

```bash
git add ui/src/SlideshowWindow.h ui/src/SlideshowWindow.cpp ui/CMakeLists.txt tests/SlideshowWindowTest.cpp tests/CMakeLists.txt
git commit -m "feat(slideshow): SlideshowWindow 全屏呈现 + 控制条 + 键盘 + 自动隐藏 + 解码"
```

---

## Task 3: MainWindow 接线 — F5 启动 + 持久化

**Files:**
- Modify: `ui/include/janus/ui/MainWindow.h`
- Modify: `ui/src/MainWindow.cpp`

- [ ] **Step 1: 头文件加声明**

In `ui/include/janus/ui/MainWindow.h`：

前向声明区（`class StateView;` 旁）加：

```cpp
class SlideshowWindow;
```

`private slots:`（`void onCommandPalette();` 旁）加：

```cpp
    void onSlideshow();   // F5：启动全屏幻灯片放映
```

成员区（`StateView* m_stateView = nullptr;` 旁）加：

```cpp
    SlideshowWindow*                          m_slideshow = nullptr;   // 惰性，WA_DeleteOnClose
```

- [ ] **Step 2: 实现 — include + 菜单项 + 槽**

In `ui/src/MainWindow.cpp`：

(a) include 区（`#include "StateView.h"` 后）加：

```cpp
#include "SlideshowWindow.h"
```

并确保有 `#include "janus/core/IDirectoryNavigator.h"`（文件首部已有该 include；若无则补）。

(b) `buildMenus()` 视图菜单，在命令面板入口（`m_paletteAct` 那段）之前插入幻灯片入口：

```cpp
    auto* slideshowAct = m_viewMenu->addAction(QStringLiteral("幻灯片放映"));
    slideshowAct->setShortcut(QKeySequence(Qt::Key_F5));
    connect(slideshowAct, &QAction::triggered, this, &MainWindow::onSlideshow);
    addAction(slideshowAct);
```

(c) 在 `onCommandPalette()` 实现之后追加：

```cpp
void MainWindow::onSlideshow() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    const QStringList paths = nav ? nav->entries() : QStringList{};
    if (paths.isEmpty()) {
        statusBar()->showMessage(QStringLiteral("没有可放映的图片"), 3000);
        return;
    }
    if (m_slideshow) { m_slideshow->raise(); m_slideshow->activateWindow(); return; }

    auto* cfg = m_ctx ? m_ctx->config() : nullptr;
    const int  interval = cfg ? cfg->get(QStringLiteral("ui/slideshow/intervalSec"), 5).toInt() : 5;
    const bool loop     = cfg ? cfg->get(QStringLiteral("ui/slideshow/loop"), true).toBool() : true;

    m_slideshow = new SlideshowWindow(m_ctx->imageSources(), paths, nav->index(),
                                      interval, loop, this);
    m_slideshow->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_slideshow, &SlideshowWindow::closing, this, [this](int sec, bool lp) {
        if (auto* c = m_ctx ? m_ctx->config() : nullptr) {
            c->set(QStringLiteral("ui/slideshow/intervalSec"), sec);
            c->set(QStringLiteral("ui/slideshow/loop"), lp);
        }
    });
    connect(m_slideshow, &QObject::destroyed, this, [this] { m_slideshow = nullptr; });
    m_slideshow->showFullScreen();
}
```

- [ ] **Step 3: 构建 + 全量测试**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Expected: 成功（良性 `'pwsh.exe'` 非致命）。
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（含 SlideshowController/SlideshowWindow + 既有 E2E 无回归）。

- [ ] **Step 4: Commit**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(slideshow): MainWindow 接入幻灯片放映（F5 + 视图菜单 + 当前文件夹启动 + 间隔/循环持久化）"
```

---

## Self-Review（计划作者）

**Spec coverage：**
- 控制器 start/stop/play/pause/next/prev/interval/loop/advance/finished → Task 1（实现 + 6 用例）。✅
- 全屏呈现 + 缩放居中 → Task 2（paintEvent）。✅
- 顶部文件名/计数浮层 → Task 2（onIndexChanged + ssName/ssCounter）。✅
- 底部控制条（⏮⏯⏭ + 间隔−+ + 循环 + 关闭）→ Task 2（构造 + 连接）。✅
- 自动隐藏（3s 空闲 + 光标）→ Task 2（m_idleTimer/showChrome/hideChrome）。✅
- 键盘 Space/←/→/Esc → Task 2（keyPressEvent）+ 测试 escCloses。✅
- 解码 `open()->readFrame(0)` → Task 2（decode）。✅
- F5/菜单启动 + 空列表不启动 + 持久化 → Task 3（onSlideshow）。✅
- 间隔/循环 config 键 `ui/slideshow/*` → Task 3 读 + closing 写。✅

**Placeholder scan：** 无 TBD/TODO；每步均含可抄代码与精确命令。

**Type consistency：** `SlideshowController` 方法/信号（indexChanged/playingChanged/finished、next/previous/advanceForTest）在头/实现/窗口订阅/测试一致；`SlideshowWindow` 构造签名、`closing(int,bool)` 信号、`controllerForTest()`、objectName（ssName/ssCounter/ssInterval/ssTopBar/ssControls）一致；config 键 `ui/slideshow/intervalSec`、`ui/slideshow/loop` 在 Task 3 读写一致。

**已知风险/缓解：**
- 同步解码大图/RAW 偶有短卡顿 → v1 接受（间隔秒级），预读列 deferred。
- offscreen 无字体 → 测试只断言标签文本/可见性/信号，不断像素（见 [[janus-ui-test-constraints]]）。
- 自动隐藏依赖 idle timer + 播放态；暂停/末张常显，已在 showChrome/hideChrome/finished 处理。
- `WA_DeleteOnClose` 仅 MainWindow 设（测试直接构造不设）→ 测试 Esc 后窗口仍存活、`isVisible()` 可断言。
- MainWindow 级未新增 E2E（构造需全 ctx）；以全量构建 + ctest 无回归 + codex 兜底；放映逻辑已由 tSlideshowController/tSlideshowWindow 覆盖。
