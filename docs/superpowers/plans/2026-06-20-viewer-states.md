# 看图态 空/加载/错误 状态视图 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为看图态新增 `StateView`（欢迎/加载/错误三态），覆盖画布视口，替换 `#888` 文本占位；由 MainWindow 持有并按文档生命周期驱动，ImageView 零改动。

**Architecture:** `StateView` 是 `QStackedWidget` 承载三页的哑视图，由 MainWindow 挂在 `m_view->viewport()` 上、随视口 resize 同步几何；动作经信号回传 MainWindow 连既有槽。主题经 `IThemeService` 取色 + `changeEvent` 随全局主题刷新。

**Tech Stack:** Qt 6.10 Widgets（MSVC，Windows）；CMake build dir `build/vs-x64-opencv`；Qt Test（offscreen QPA）。

参考规格：`docs/superpowers/specs/2026-06-20-viewer-states-design.md`。设计稿：`design_handoff_januspic/JanusPic 空态与加载态.html` / `states.{css,js}`。

---

## 文件结构

- `ui/src/StateView.h` / `.cpp` — 状态视图（三页 + 自绘 Janus 徽标 + 主题）。`LogoBadge` 在 `.cpp` 内定义、`.h` 前向声明。
- `tests/StateViewTest.cpp` — offscreen，公共 API + `findChild` 驱动。
- 改 `ui/CMakeLists.txt`（`_sources`）、`tests/CMakeLists.txt`（`tStateView`）。
- 改 `ui/include/janus/ui/MainWindow.h` / `ui/src/MainWindow.cpp`（持有/定位/连接/事件改写）。

构建/测试基线：
- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tStateView]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R StateView] --output-on-failure`（良性 `'pwsh.exe' is not recognized` 非致命）。

---

## Task 1: StateView 控件（三页 + 主题 + 状态切换）

**Files:**
- Create: `ui/src/StateView.h`
- Create: `ui/src/StateView.cpp`
- Create: `tests/StateViewTest.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 写头文件**

Create `ui/src/StateView.h`:

```cpp
#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QStackedWidget;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

class LogoBadge;   // 定义在 StateView.cpp（自绘 Janus 双色徽标，无 Q_OBJECT）

// 看图态「无图像」状态视图：欢迎/加载/错误三页。内部非导出类，仅 MainWindow 使用。
class StateView : public QWidget {
    Q_OBJECT
public:
    enum class Kind { None, Welcome, Loading, Error };

    explicit StateView(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);

    void setRecentFiles(const QStringList& paths);   // 仅影响 Welcome chips
    void showWelcome();
    void showLoading(const QString& fileName);
    void showError(const QString& fileName, const QString& message);
    void clear();                                    // Kind::None + hide

    // ---- 测试钩子 ----
    Kind    currentKindForTest() const { return m_kind; }
    QString loadingTextForTest() const;
    QString errorTextForTest() const;
    int     recentChipCountForTest() const;

signals:
    void openRequested();
    void openFolderRequested();
    void retryRequested();
    void recentActivated(const QString& path);

protected:
    void changeEvent(QEvent* e) override;

private:
    QWidget* buildWelcomePage();
    QWidget* buildLoadingPage();
    QWidget* buildErrorPage();
    void     applyTheme();
    void     rebuildRecentChips();

    janus::core::ICoreContext* m_ctx = nullptr;
    Kind            m_kind  = Kind::None;
    QStackedWidget* m_stack = nullptr;
    bool            m_applyingTheme = false;

    LogoBadge*   m_logo      = nullptr;   // welcome
    QWidget*     m_welcome   = nullptr;
    QHBoxLayout* m_recentRow = nullptr;
    QStringList  m_recentPaths;

    QWidget* m_loading  = nullptr;
    QLabel*  m_loadName = nullptr;        // loading 文件名

    QWidget* m_error    = nullptr;
    QLabel*  m_errBox   = nullptr;        // error 信息盒
};

}  // namespace janus::ui
```

- [ ] **Step 2: 写实现**

Create `ui/src/StateView.cpp`:

```cpp
#include "StateView.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace janus::ui {

// 自绘 Janus 双色徽标（左青右品红 + 内圈 surface + 中心双色点）。无 Q_OBJECT → 免 moc。
class LogoBadge : public QWidget {
public:
    explicit LogoBadge(QWidget* p = nullptr) : QWidget(p) { setFixedSize(76, 76); }
    void setColors(const QColor& c, const QColor& m, const QColor& inner) {
        m_c = c; m_m = m; m_in = inner; update();
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
        p.setBrush(m_c); p.drawPie(r, 90 * 16, 180 * 16);
        p.setBrush(m_m); p.drawPie(r, -90 * 16, 180 * 16);
        const qreal pad = r.width() * 0.22;
        p.setBrush(m_in); p.drawEllipse(r.adjusted(pad, pad, -pad, -pad));
        const qreal dpad = r.width() * 0.41;
        const QRectF dot = r.adjusted(dpad, dpad, -dpad, -dpad);
        p.setBrush(m_c); p.drawPie(dot, 90 * 16, 180 * 16);
        p.setBrush(m_m); p.drawPie(dot, -90 * 16, 180 * 16);
    }
private:
    QColor m_c{0x1c, 0xa2, 0xc3}, m_m{0xc0, 0x3a, 0x86}, m_in{Qt::white};
};

StateView::StateView(janus::core::ICoreContext* ctx, QWidget* parent)
    : QWidget(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("stateView"));
    m_stack = new QStackedWidget(this);
    m_welcome = buildWelcomePage();
    m_loading = buildLoadingPage();
    m_error   = buildErrorPage();
    m_stack->addWidget(m_welcome);
    m_stack->addWidget(m_loading);
    m_stack->addWidget(m_error);

    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(m_stack);

    applyTheme();
    hide();
}

QWidget* StateView::buildWelcomePage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(8);

    m_logo = new LogoBadge(page);
    col->addWidget(m_logo, 0, Qt::AlignHCenter);

    auto* title = new QLabel(QStringLiteral("未打开图片"), page);
    title->setObjectName(QStringLiteral("stateTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    auto* sub = new QLabel(QStringLiteral("拖入图片到此处，或选择一张打开"), page);
    sub->setObjectName(QStringLiteral("stateSubtitle"));
    sub->setAlignment(Qt::AlignCenter);
    col->addWidget(sub);

    auto* drop = new QFrame(page);
    drop->setObjectName(QStringLiteral("stateDropzone"));
    auto* drow = new QHBoxLayout(drop);
    drow->setContentsMargins(20, 16, 20, 16);
    drow->setSpacing(10);
    auto* openBtn = new QPushButton(QStringLiteral("打开图片…"), drop);
    openBtn->setObjectName(QStringLiteral("stateOpenBtn"));
    openBtn->setDefault(true);   // 复用全局 QSS 的 :default 主色
    auto* openDirBtn = new QPushButton(QStringLiteral("打开文件夹…"), drop);
    openDirBtn->setObjectName(QStringLiteral("stateOpenFolderBtn"));
    drow->addStretch(1);
    drow->addWidget(openBtn);
    drow->addWidget(openDirBtn);
    drow->addStretch(1);
    col->addSpacing(8);
    col->addWidget(drop);
    connect(openBtn, &QPushButton::clicked, this, &StateView::openRequested);
    connect(openDirBtn, &QPushButton::clicked, this, &StateView::openFolderRequested);

    auto* recentWrap = new QWidget(page);
    auto* rcol = new QVBoxLayout(recentWrap);
    rcol->setContentsMargins(0, 14, 0, 0);
    rcol->setSpacing(8);
    auto* rl = new QLabel(QStringLiteral("最近"), recentWrap);
    rl->setObjectName(QStringLiteral("stateSubtitle"));
    rl->setAlignment(Qt::AlignCenter);
    rcol->addWidget(rl);
    auto* rowHost = new QWidget(recentWrap);
    m_recentRow = new QHBoxLayout(rowHost);
    m_recentRow->setContentsMargins(0, 0, 0, 0);
    m_recentRow->setSpacing(8);
    m_recentRow->setAlignment(Qt::AlignCenter);
    rcol->addWidget(rowHost);
    col->addWidget(recentWrap);
    recentWrap->setVisible(false);   // 无最近时隐藏（rebuildRecentChips 控制）
    recentWrap->setObjectName(QStringLiteral("stateRecentWrap"));
    return page;
}

QWidget* StateView::buildLoadingPage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);

    auto* busy = new QProgressBar(page);
    busy->setObjectName(QStringLiteral("stateBusy"));
    busy->setRange(0, 0);        // 不确定忙碌态（无真实进度，避免伪造百分比）
    busy->setTextVisible(false);
    busy->setFixedWidth(280);
    col->addWidget(busy, 0, Qt::AlignHCenter);

    m_loadName = new QLabel(page);
    m_loadName->setObjectName(QStringLiteral("stateLoadName"));
    m_loadName->setAlignment(Qt::AlignCenter);
    col->addWidget(m_loadName);

    auto* hint = new QLabel(QStringLiteral("解码中…"), page);
    hint->setObjectName(QStringLiteral("stateSubtitle"));
    hint->setAlignment(Qt::AlignCenter);
    col->addWidget(hint);
    return page;
}

QWidget* StateView::buildErrorPage() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    col->setAlignment(Qt::AlignCenter);
    col->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("无法打开此图片"), page);
    title->setObjectName(QStringLiteral("stateErrorTitle"));
    title->setAlignment(Qt::AlignCenter);
    col->addWidget(title);

    m_errBox = new QLabel(page);
    m_errBox->setObjectName(QStringLiteral("stateErrBox"));
    m_errBox->setAlignment(Qt::AlignCenter);
    m_errBox->setWordWrap(true);
    col->addWidget(m_errBox, 0, Qt::AlignHCenter);

    auto* btnRow = new QHBoxLayout;
    btnRow->setSpacing(10);
    auto* retry = new QPushButton(QStringLiteral("重试"), page);
    retry->setObjectName(QStringLiteral("stateRetryBtn"));
    retry->setDefault(true);
    auto* other = new QPushButton(QStringLiteral("打开其他图片…"), page);
    other->setObjectName(QStringLiteral("stateOpenOtherBtn"));
    btnRow->addStretch(1);
    btnRow->addWidget(retry);
    btnRow->addWidget(other);
    btnRow->addStretch(1);
    col->addSpacing(6);
    col->addLayout(btnRow);
    connect(retry, &QPushButton::clicked, this, &StateView::retryRequested);
    connect(other, &QPushButton::clicked, this, &StateView::openRequested);
    return page;
}

void StateView::rebuildRecentChips() {
    if (!m_recentRow) return;
    while (QLayoutItem* it = m_recentRow->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    const int cap = 6;
    int n = 0;
    for (const QString& path : m_recentPaths) {
        if (n >= cap) break;
        auto* chip = new QPushButton(QFileInfo(path).fileName(), m_welcome);
        chip->setObjectName(QStringLiteral("stateRecentChip"));
        chip->setToolTip(path);
        chip->setCursor(Qt::PointingHandCursor);
        connect(chip, &QPushButton::clicked, this, [this, path] { emit recentActivated(path); });
        m_recentRow->addWidget(chip);
        ++n;
    }
    if (QWidget* wrap = m_welcome->findChild<QWidget*>(QStringLiteral("stateRecentWrap")))
        wrap->setVisible(n > 0);
}

void StateView::setRecentFiles(const QStringList& paths) {
    m_recentPaths = paths;
    rebuildRecentChips();
}

void StateView::showWelcome() {
    m_kind = Kind::Welcome;
    m_stack->setCurrentWidget(m_welcome);
    show(); raise();
}
void StateView::showLoading(const QString& fileName) {
    m_kind = Kind::Loading;
    m_loadName->setText(fileName);
    m_stack->setCurrentWidget(m_loading);
    show(); raise();
}
void StateView::showError(const QString& fileName, const QString& message) {
    m_kind = Kind::Error;
    m_errBox->setText(QStringLiteral("%1 — %2").arg(fileName, message));
    m_stack->setCurrentWidget(m_error);
    show(); raise();
}
void StateView::clear() {
    m_kind = Kind::None;
    hide();
}

void StateView::applyTheme() {
    using janus::plugin::IThemeService;
    using janus::plugin::ThemeToken;
    auto* ts = (m_ctx && m_ctx->services())
                   ? m_ctx->services()->get<IThemeService>() : nullptr;
    QColor faint(0x8a, 0x8f, 0x98), hair(0xd8, 0xdb, 0xe0), danger(0xc0, 0x39, 0x2b),
           sunken(0xf1, 0xf2, 0xf4), surface(Qt::white),
           cyan(0x1c, 0xa2, 0xc3), magenta(0xc0, 0x3a, 0x86);
    if (ts) {
        faint   = ts->color(ThemeToken::TextFaint);
        hair    = ts->color(ThemeToken::HairlineStrong);
        danger  = ts->color(ThemeToken::Danger);
        sunken  = ts->color(ThemeToken::SurfaceSunken);
        surface = ts->color(ThemeToken::Surface);
        cyan    = ts->color(ThemeToken::AccentCyan);
        magenta = ts->color(ThemeToken::AccentMagenta);
    }
    if (m_logo) m_logo->setColors(cyan, magenta, surface);
    setStyleSheet(QStringLiteral(
        "#stateTitle{font-size:22px;font-weight:600;}"
        "#stateSubtitle{color:%1;font-size:14px;}"
        "#stateDropzone{border:2px dashed %2;border-radius:14px;}"
        "#stateLoadName{font-weight:500;}"
        "#stateErrorTitle{font-size:20px;font-weight:600;color:%4;}"
        "#stateErrBox{font-family:'JetBrains Mono','Consolas',monospace;color:%1;"
        "background:%3;border:1px solid %2;border-radius:9px;padding:10px 14px;}")
        .arg(faint.name(), hair.name(), sunken.name(), danger.name()));
}

void StateView::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if ((e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange)
        && !m_applyingTheme) {
        m_applyingTheme = true;   // 防 setStyleSheet 再触发 StyleChange 递归
        applyTheme();
        m_applyingTheme = false;
    }
}

QString StateView::loadingTextForTest() const { return m_loadName ? m_loadName->text() : QString(); }
QString StateView::errorTextForTest() const   { return m_errBox ? m_errBox->text() : QString(); }
int     StateView::recentChipCountForTest() const {
    return m_welcome ? m_welcome->findChildren<QPushButton*>(QStringLiteral("stateRecentChip")).size() : 0;
}

}  // namespace janus::ui
```

> 注：`recentChipCountForTest` 用到 `QPushButton`，`.cpp` 已 `#include <QPushButton>`。

- [ ] **Step 3: 加入 ui 构建**

In `ui/CMakeLists.txt` `_sources`，在 `src/CommandPaletteModel.h` 行后加：

```cmake
    src/StateView.cpp
    src/StateView.h
```

- [ ] **Step 4: 写失败测试 + 注册测试目标**

Create `tests/StateViewTest.cpp`:

```cpp
#include "StateView.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QPushButton>
#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
class FakeTheme : public janus::plugin::IThemeService {
public:
    janus::plugin::ThemeMode   mode()   const override { return janus::plugin::ThemeMode::Light; }
    janus::plugin::ThemeAccent accent() const override { return janus::plugin::ThemeAccent::Viewer; }
    void setMode(janus::plugin::ThemeMode) override {}
    void setAccent(janus::plugin::ThemeAccent) override {}
    QColor color(janus::plugin::ThemeToken) const override { return QColor(0x40, 0x40, 0x40); }
};
}  // namespace

class StateViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    FakeTheme* m_theme = nullptr;
private slots:
    void init() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("StateView"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_theme = new FakeTheme;
        m_ctx->services()->registerService<janus::plugin::IThemeService>(m_theme);
    }
    void cleanup() {
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        delete m_ctx; delete m_cfg; delete m_theme;
        m_ctx = nullptr; m_cfg = nullptr; m_theme = nullptr;
    }

    void switchesKindsAndVisibility() {
        StateView v(m_ctx);
        QCOMPARE(v.currentKindForTest(), StateView::Kind::None);
        v.showWelcome();
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Welcome);
        QVERIFY(v.isVisible());
        v.showLoading(QStringLiteral("huge.tiff"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Loading);
        QVERIFY(v.loadingTextForTest().contains(QStringLiteral("huge.tiff")));
        v.showError(QStringLiteral("bad.psd"), QStringLiteral("解码失败"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Error);
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("bad.psd")));
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("解码失败")));
        v.clear();
        QCOMPARE(v.currentKindForTest(), StateView::Kind::None);
        QVERIFY(!v.isVisible());
    }
};

QTEST_MAIN(StateViewTest)
#include "StateViewTest.moc"
```

In `tests/CMakeLists.txt`，在 `tCommandPalette` 的 `set_tests_properties(... )` 块之后追加：

```cmake
# 状态视图（欢迎/加载/错误，编入源 + CoreContext + FakeThemeService；offscreen）。
add_executable(tStateView
    StateViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/StateView.h
)
target_include_directories(tStateView PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tStateView PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME StateView COMMAND tStateView)
set_tests_properties(StateView PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 5: 跑测试，确认失败→通过**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tStateView`
首次若链接失败说明源未就位；源就位后：
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R StateView --output-on-failure`
Expected: PASS（1 用例 `switchesKindsAndVisibility`）。
（离屏会有良性 `QFontDatabase: Cannot find font directory` / `does not support raise()` 警告，非失败。）

- [ ] **Step 6: Commit**

```bash
git add ui/src/StateView.h ui/src/StateView.cpp ui/CMakeLists.txt tests/StateViewTest.cpp tests/CMakeLists.txt
git commit -m "feat(states): StateView 三态视图（欢迎/加载/错误 + 自绘 Janus 徽标 + 主题取色）+ 单测"
```

---

## Task 2: 锁定 Welcome chips + 信号行为

> 实现已在 Task 1 落地；本任务用测试钉死「最近 chips 截断」与四个信号。若测试暴露缺陷则回 Task 1 修实现。

**Files:**
- Modify: `tests/StateViewTest.cpp`

- [ ] **Step 1: 写测试**

In `tests/StateViewTest.cpp`，类内追加用例：

```cpp
    void recentChipsCapAndText() {
        StateView v(m_ctx);
        QStringList paths;
        for (int i = 0; i < 8; ++i) paths << QStringLiteral("C:/pics/img%1.png").arg(i);
        v.setRecentFiles(paths);
        v.showWelcome();
        QCOMPARE(v.recentChipCountForTest(), 6);   // 截断到 6
        const auto chips = v.findChildren<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(!chips.isEmpty());
        QCOMPARE(chips.first()->text(), QStringLiteral("img0.png"));   // 文本=文件名
    }

    void emitsOpenAndFolderSignals() {
        StateView v(m_ctx);
        v.showWelcome();
        QSignalSpy openSpy(&v, &StateView::openRequested);
        QSignalSpy dirSpy(&v, &StateView::openFolderRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateOpenBtn"))->click();
        v.findChild<QPushButton*>(QStringLiteral("stateOpenFolderBtn"))->click();
        QCOMPARE(openSpy.count(), 1);
        QCOMPARE(dirSpy.count(), 1);
    }

    void emitsRetryAndRecentSignals() {
        StateView v(m_ctx);
        v.setRecentFiles({QStringLiteral("C:/pics/keep.jpg")});
        v.showWelcome();
        QSignalSpy recentSpy(&v, &StateView::recentActivated);
        v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"))->click();
        QCOMPARE(recentSpy.count(), 1);
        QCOMPARE(recentSpy.first().first().toString(), QStringLiteral("C:/pics/keep.jpg"));

        v.showError(QStringLiteral("x.psd"), QStringLiteral("坏了"));
        QSignalSpy retrySpy(&v, &StateView::retryRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateRetryBtn"))->click();
        QCOMPARE(retrySpy.count(), 1);
    }
```

- [ ] **Step 2: 跑测试，确认通过**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tStateView` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R StateView --output-on-failure`
Expected: PASS（4 用例）。

- [ ] **Step 3: Commit**

```bash
git add tests/StateViewTest.cpp
git commit -m "test(states): 锁定 Welcome 最近 chips 截断与 open/folder/retry/recent 信号"
```

---

## Task 3: MainWindow 接线 — 持有/定位/驱动状态

**Files:**
- Modify: `ui/include/janus/ui/MainWindow.h`
- Modify: `ui/src/MainWindow.cpp`

- [ ] **Step 1: 头文件加前向声明 + 成员 + 返回类型**

In `ui/include/janus/ui/MainWindow.h`：

前向声明区（`class CommandPalette;` 旁）加：

```cpp
class StateView;
```

把 `void restoreLastDocument();` 改为：

```cpp
    bool restoreLastDocument();   // 返回是否已发起打开（无文档时显欢迎屏）
```

成员区（`CommandPalette* m_palette = nullptr;` 旁）加：

```cpp
    StateView*      m_stateView = nullptr;   // 看图态 空/加载/错误 覆盖层
    QString         m_lastOpenPath;          // 「重试」复用的最后尝试路径
```

- [ ] **Step 2: 实现 — include + 创建/定位/连接**

In `ui/src/MainWindow.cpp`：

(a) include 区（`#include "CommandPalette.h"` 后）加：

```cpp
#include "StateView.h"
```

(b) 构造里，在 `m_hudLabel ... raise();` 块之后（约第 282 行后）创建并接线 StateView：

```cpp
    // 看图态状态覆盖层（欢迎/加载/错误），覆盖画布视口。
    m_stateView = new StateView(m_ctx, m_view->viewport());
    m_stateView->setGeometry(m_view->viewport()->rect());
    m_stateView->raise();
    m_view->viewport()->installEventFilter(this);   // 视口 resize → 同步几何
    connect(m_stateView, &StateView::openRequested,       this, &MainWindow::onActionOpen);
    connect(m_stateView, &StateView::openFolderRequested, this, &MainWindow::onActionOpenFolder);
    connect(m_stateView, &StateView::recentActivated,     this, [this](const QString& p){ openPath(p); });
    connect(m_stateView, &StateView::retryRequested,      this, [this]() {
        if (!m_lastOpenPath.isEmpty()) openPath(m_lastOpenPath); else onActionOpen();
    });
```

(c) 在创建 `m_recent`（`m_recent = std::make_unique<...>`）之后追加初次喂入最近文件：

```cpp
    if (m_stateView) m_stateView->setRecentFiles(m_recent ? m_recent->items() : QStringList{});
```

- [ ] **Step 3: 实现 — eventFilter 视口 resize 同步几何**

In `ui/src/MainWindow.cpp` `eventFilter`，在 `return QMainWindow::eventFilter(watched, event);` 之前插入：

```cpp
    if (m_stateView && watched == m_view->viewport() && event->type() == QEvent::Resize)
        m_stateView->setGeometry(m_view->viewport()->rect());
```

- [ ] **Step 4: 实现 — onDocumentEvent 四分支改写**

In `ui/src/MainWindow.cpp` `onDocumentEvent`：

`kDocumentOpened` 分支：在设置图像/动画之后（`if (animated) { ... } else if (...) { m_view->setImage(...); }` 块之后）追加：

```cpp
        if (m_stateView) m_stateView->clear();   // 露出画布
```

`kDocumentLoading` 分支：把
```cpp
        m_view->setPlaceholder(QStringLiteral("加载中…"));
```
改为：
```cpp
        if (m_stateView) m_stateView->showLoading(QFileInfo(path).fileName());
```

`kDocumentClosed` 分支：在 `statusBar()->showMessage(QStringLiteral("就绪"));` 之后追加：

```cpp
        if (m_stateView) m_stateView->showWelcome();
```

`kDocumentError` 分支：把
```cpp
        m_view->setPlaceholder(QStringLiteral("无法打开此图片"));   // 别卡在"加载中…"
```
改为：
```cpp
        if (m_stateView)
            m_stateView->showError(QFileInfo(m_lastOpenPath).fileName(), message);
```

- [ ] **Step 5: 实现 — openPath 记录路径 + restoreLastDocument 返回 bool + 启动兜底**

In `ui/src/MainWindow.cpp`：

(a) `openPath` 实现起始处加 `m_lastOpenPath = path;`。找 `void MainWindow::openPath(const QString& path) {`，在函数体第一行插入：

```cpp
    m_lastOpenPath = path;
```

(b) `restoreLastDocument` 改签名与返回：把
```cpp
void MainWindow::restoreLastDocument() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return;

    const QString path = cfg->get(QString::fromLatin1(kLastDocumentKey)).toString();
    if (path.isEmpty()) return;

    if (!QFileInfo(path).isFile()) {
        cfg->remove(QString::fromLatin1(kLastDocumentKey));
        cfg->sync();
        return;
    }
```
改为：
```cpp
bool MainWindow::restoreLastDocument() {
    auto* cfg = (m_ctx ? m_ctx->config() : nullptr);
    if (!cfg) return false;

    const QString path = cfg->get(QString::fromLatin1(kLastDocumentKey)).toString();
    if (path.isEmpty()) return false;

    if (!QFileInfo(path).isFile()) {
        cfg->remove(QString::fromLatin1(kLastDocumentKey));
        cfg->sync();
        return false;
    }
```
并把函数末尾的 `openPath(path);` 改为：
```cpp
    openPath(path);
    return true;
```

(c) 调用处（构造末尾）把
```cpp
    QTimer::singleShot(0, this, &MainWindow::restoreLastDocument);
```
改为：
```cpp
    QTimer::singleShot(0, this, [this]() {
        if (!restoreLastDocument() && m_stateView) m_stateView->showWelcome();
    });
```

- [ ] **Step 6: 构建 + 全量测试，确认无回归**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Expected: 成功（良性 `'pwsh.exe'` 行非致命）。
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（含 `StateView` 与既有 E2E；MainWindow 文档生命周期相关 E2E 不回归）。

- [ ] **Step 7: Commit**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(states): MainWindow 接入 StateView（覆盖视口 + 文档生命周期驱动 + 重试/最近 + 启动欢迎屏）"
```

---

## Self-Review（计划作者）

**Spec coverage：**
- 三态（Welcome/Loading/Error）+ clear → Task 1（StateView 实现）+ Task 1 测试。✅
- Welcome 内容（徽标/拖放/按钮/最近 chips ≤6）→ Task 1（buildWelcomePage/rebuildRecentChips）+ Task 2（chips 截断/文本）。✅
- 信号（open/openFolder/retry/recent）→ Task 1（connect）+ Task 2（信号测试）。✅
- 状态机映射文档事件 → Task 3 Step 4（onDocumentEvent 四分支）。✅
- 覆盖视口 + resize 同步 → Task 3 Step 2/3（创建定位 + eventFilter）。✅
- 主题取色 + changeEvent 刷新 → Task 1（applyTheme/changeEvent）。✅
- 「重试」复用 m_lastOpenPath → Task 3 Step 5a（openPath 写入）+ Step 2（retry 连接）。✅
- 启动无文档显欢迎（restoreLastDocument 返回 bool）→ Task 3 Step 5b/5c。✅
- 最近 chips 喂入（构造 + rebuildRecentMenu）→ Task 3 Step 2c；**补充**：rebuildRecentMenu 末尾同步见下。✅
- ImageView 不改、保留 setPlaceholder → 全程未触 ImageView。✅

**补充任务（spec 要求、上面遗漏的喂入点）：** Task 3 追加一步——

- [ ] **Step 8: rebuildRecentMenu 同步最近 chips**

In `ui/src/MainWindow.cpp` `rebuildRecentMenu()` 末尾（函数最后一行 `}` 前）追加：

```cpp
    if (m_stateView) m_stateView->setRecentFiles(m_recent ? m_recent->items() : QStringList{});
```

并入 Step 7 的提交（或单独 `git commit -m "feat(states): 最近文件变更同步欢迎屏 chips"`）。

**Placeholder scan：** 无 TBD/TODO；每步均含可抄代码与精确命令。

**Type consistency：** `StateView::Kind`、`showWelcome/showLoading/showError/clear`、`setRecentFiles`、四个信号、`...ForTest()` 钩子在头/实现/测试/MainWindow 调用一致；`restoreLastDocument` 返回 `bool` 在声明/定义/调用一致；`m_lastOpenPath`/`m_stateView` 成员一致；`LogoBadge` 前向声明 + .cpp 定义 + `setColors` 一致。

**已知风险/缓解：**
- offscreen 无字体 → 测试只断言文本/可见性/信号/Kind，不断言像素（见 [[janus-ui-test-constraints]]）。
- `changeEvent` 内 `setStyleSheet` 递归 → `m_applyingTheme` 守卫。
- StateView 覆盖视口与 HUD：三态下 HUD 必隐藏（onDocumentEvent 既有逻辑），实践互斥。
- MainWindow 级 E2E 未新增（构造 MainWindow 需全 ctx）；以全量构建 + 全量 ctest 无回归 + codex 审核兜底；StateView 行为已被 tStateView 覆盖。
