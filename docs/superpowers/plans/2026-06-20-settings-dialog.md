# Settings 偏好对话框实现计划（v1 薄壳）

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把散落的已有配置（主题、内存/缓存、缩略图大小、HUD/缩略图条、安全另存策略、快速另存目录、快捷键入口）收敛进统一的 `SettingsDialog`（左导航 + 分页 + 即时生效），并以单一「设置…」(Ctrl+,) 入口取代现有「设置」菜单散项 + 移除 `MemorySettingsDialog`。

**Architecture:** `SettingsDialog`（内部 ui 类，非导出 `QDialog`）以 `QListWidget` 左导航 + `QStackedWidget` 分页呈现 4 区。即时生效分三类:服务直应用（主题→`IThemeService`、缓存→`document()->setCacheBudget`+config）、看图窗视图态（缩略图大小/HUD/缩略图条由 `setViewerState` 注入初值、变更经信号回 MainWindow 应用）、纯配置（安全另存/快速另存写 config）。

**Tech Stack:** C++20, Qt 6.10 Widgets, CMake, QtTest。复用 `ICoreContext`(config/services/document/commands)、`IThemeService`、`ICommandRegistry::all()/trigger()`。Spec: `docs/superpowers/specs/2026-06-20-settings-design.md`。

**Build/test baseline:** `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tX]`；`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R Rx] --output-on-failure`。良性 `'pwsh.exe' is not recognized` 非致命。

**Test constraints:** `SettingsDialog` 编入测试 exe（同 ThumbnailGridView 范式），链 `janus-core`/`janus-base`/Qt（**不**链 janus-ui，避免与 _sources 中同一 .cpp 重复符号）；offscreen QPA；用公共 API 驱动控件（`QAbstractButton::click()`/`setValue`/`setCurrentIndex`），不合成视口鼠标。测试用 `CoreContext` + 自带 `FakeThemeService`（实现 `IThemeService`）注册到 services。

**已知常量/键（来自现有代码）:** `ui/thumbnailSize`(默认 96，范围 32–256)、`ui/hudEnabled`(默认 false)、`ui/thumbStripVisible`(默认 true)、`memory/preset`∈{low,balanced,performance,custom}、`memory/cacheBudgetMB`、`memory/maxFrameMP`、`ui/safeSaveStrategy`∈{all,keepShooting}、`ui/quickSaveDirMode`∈{same,desktop,custom}、`ui/quickSaveDirPath`、`theme/mode`(经 IThemeService)。内存预设值:low={128,16}、balanced={256,32}、performance={512,64}；budget 范围 64–4096 步进 64；maxMP 4–256。缓存应用公式:`setCacheBudget(qint64(mb)*1048576, qint64(mp)*4000000)`。P08 命令 id:`"com.janus.keybindings.manager"`。

---

## File Structure

**Created:**
- `ui/src/SettingsDialog.h` / `.cpp` — 偏好对话框。
- `tests/SettingsDialogTest.cpp`。

**Modified:**
- `ui/CMakeLists.txt` — `_sources` 加 `SettingsDialog.{cpp,h}`、删 `MemorySettingsDialog.{cpp,h}`。
- `ui/include/janus/ui/MainWindow.h` / `ui/src/MainWindow.cpp` — 设置菜单收敛、`onSettings()`、移除 MemorySettingsDialog 与外观/内存散入口。
- `tests/CMakeLists.txt` — 注册 `tSettingsDialog`；移除 MemorySettings 测试（若有）；调整 `ThemeToggleE2E`。

**Deleted:**
- `ui/src/MemorySettingsDialog.h` / `.cpp`。

---

## Task 1: SettingsDialog 骨架（header + 导航/分页壳 + CMake + 结构测试）

**Files:** Create `ui/src/SettingsDialog.h`、`ui/src/SettingsDialog.cpp`、`tests/SettingsDialogTest.cpp`；Modify `ui/CMakeLists.txt`、`tests/CMakeLists.txt`。

- [ ] **Step 1: 写 header** — `ui/src/SettingsDialog.h`:
```cpp
#pragma once

#include <QDialog>
#include <QString>

class QListWidget;
class QStackedWidget;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

// 偏好对话框:左导航 + 分页,即时生效。仅 MainWindow 使用(内部类,非导出)。
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);

    // 看图窗视图态初值由 MainWindow 在 exec() 前注入(对话框不直接持有这些键)。
    void setViewerState(int thumbnailSize, bool hudDefault, bool thumbStripVisible);

    int  pageCountForTest() const;            // 导航/分页项数(测试可见)
    bool hasKeysPageForTest() const;          // 快捷键区是否出现

signals:
    void thumbnailSizeChanged(int px);
    void hudDefaultChanged(bool on);
    void thumbStripVisibleChanged(bool visible);

private:
    void addPage(const QString& title, QWidget* page);  // 注册一页到 nav+stack
    QWidget* buildAppearancePage();
    QWidget* buildPerformancePage();
    QWidget* buildGeneralPage();
    QWidget* buildKeysPage();        // 命令未注册返回 nullptr
    void     restoreDefaults();

    janus::core::ICoreContext* m_ctx = nullptr;
    QListWidget*    m_nav   = nullptr;
    QStackedWidget* m_stack = nullptr;
    bool m_hasKeysPage = false;

    // 控件指针(后续任务填充;此任务先声明为后续 setViewerState/restore 用)
    // —— Task 2/3/4 各自补充自己页面的控件成员。
};

}  // namespace janus::ui
```
> 注:此任务先建壳,`buildAppearancePage/buildPerformancePage/buildGeneralPage` 返回最小空 `QWidget`(后续任务填充内容)。`buildKeysPage` 实现真逻辑(条件出现),因结构测试要验证它。

- [ ] **Step 2: 写 .cpp 壳** — `ui/src/SettingsDialog.cpp`:
```cpp
#include "SettingsDialog.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/CommandRegistry.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace janus::ui {

namespace {
constexpr auto kKeybindingsCommandId = "com.janus.keybindings.manager";
}

SettingsDialog::SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent)
    : QDialog(parent), m_ctx(ctx) {
    setWindowTitle(QStringLiteral("设置"));
    resize(720, 520);

    m_nav   = new QListWidget(this);
    m_nav->setFixedWidth(160);
    m_stack = new QStackedWidget(this);
    connect(m_nav, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);

    addPage(QStringLiteral("外观与主题"), buildAppearancePage());
    addPage(QStringLiteral("性能与缓存"), buildPerformancePage());
    addPage(QStringLiteral("常规"), buildGeneralPage());
    if (QWidget* keys = buildKeysPage()) { m_hasKeysPage = true; addPage(QStringLiteral("快捷键"), keys); }
    if (m_nav->count() > 0) m_nav->setCurrentRow(0);

    auto* body = new QHBoxLayout;
    body->addWidget(m_nav);
    body->addWidget(m_stack, 1);

    auto* restore = new QPushButton(QStringLiteral("恢复默认"), this);
    connect(restore, &QPushButton::clicked, this, &SettingsDialog::restoreDefaults);
    auto* closeBtn = new QPushButton(QStringLiteral("关闭"), this);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    auto* foot = new QHBoxLayout;
    foot->addWidget(restore);
    foot->addStretch(1);
    foot->addWidget(closeBtn);

    auto* root = new QVBoxLayout(this);
    root->addLayout(body, 1);
    root->addLayout(foot);
}

void SettingsDialog::addPage(const QString& title, QWidget* page) {
    m_nav->addItem(title);
    m_stack->addWidget(page);
}

QWidget* SettingsDialog::buildAppearancePage() { return new QWidget(this); }   // Task 3 填充
QWidget* SettingsDialog::buildPerformancePage() { return new QWidget(this); }  // Task 2 填充
QWidget* SettingsDialog::buildGeneralPage() { return new QWidget(this); }      // Task 4 填充

QWidget* SettingsDialog::buildKeysPage() {
    if (!m_ctx || !m_ctx->commands()) return nullptr;
    bool found = false;
    for (const auto& c : m_ctx->commands()->all())
        if (c.id == QLatin1String(kKeybindingsCommandId)) { found = true; break; }
    if (!found) return nullptr;
    auto* page = new QWidget(this);
    auto* lay = new QVBoxLayout(page);
    auto* btn = new QPushButton(QStringLiteral("打开快捷键管理器…"), page);
    connect(btn, &QPushButton::clicked, this, [this] {
        if (m_ctx && m_ctx->commands())
            m_ctx->commands()->trigger(QString::fromLatin1(kKeybindingsCommandId));
    });
    lay->addWidget(btn);
    lay->addStretch(1);
    return page;
}

void SettingsDialog::setViewerState(int, bool, bool) {}   // Task 3 填充
void SettingsDialog::restoreDefaults() {}                 // Task 5 填充

int  SettingsDialog::pageCountForTest() const { return m_stack->count(); }
bool SettingsDialog::hasKeysPageForTest() const { return m_hasKeysPage; }

}  // namespace janus::ui
```

- [ ] **Step 3: CMake** — `ui/CMakeLists.txt` `_sources` 在 `src/MemorySettingsDialog.*` 附近加:
```cmake
    src/SettingsDialog.cpp
    src/SettingsDialog.h
```
`tests/CMakeLists.txt` 末尾加(编入 SettingsDialog.cpp,链 core/base,不链 janus-ui):
```cmake
# 设置对话框（编入源 + CoreContext + FakeThemeService；offscreen）。
add_executable(tSettingsDialog
    SettingsDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/SettingsDialog.h
)
target_include_directories(tSettingsDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tSettingsDialog PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME SettingsDialog COMMAND tSettingsDialog)
set_tests_properties(SettingsDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 4: 写测试(含 FakeThemeService 夹具 + 结构断言)** — `tests/SettingsDialogTest.cpp`:
```cpp
#include "SettingsDialog.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/CommandRegistry.h"

#include <QtTest/QtTest>

using janus::ui::SettingsDialog;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeToken;

// 最小 IThemeService 桩:记录 mode,够 SettingsDialog 用(只调 mode()/setMode())。
class FakeThemeService final : public janus::plugin::IThemeService {
public:
    ThemeMode   mode()   const override { return m_mode; }
    ThemeAccent accent() const override { return ThemeAccent::Viewer; }
    void setMode(ThemeMode m) override { m_mode = m; }
    void setAccent(ThemeAccent) override {}
    QColor color(ThemeToken) const override { return QColor(); }
    ThemeMode m_mode = ThemeMode::Light;
};

class SettingsDialogTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    FakeThemeService* m_theme = nullptr;
private slots:
    void init() {   // 每用例独立 ctx + 干净 config
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Settings"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_theme = new FakeThemeService;
        m_ctx->services()->registerService<janus::plugin::IThemeService>(m_theme);
    }
    void cleanup() {
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        delete m_ctx; delete m_cfg; delete m_theme;
        m_ctx = nullptr; m_cfg = nullptr; m_theme = nullptr;
    }

    void hasThreeBasePagesNoKeysWhenCommandAbsent() {
        SettingsDialog dlg(m_ctx);
        QCOMPARE(dlg.pageCountForTest(), 3);     // 外观/性能/常规
        QVERIFY(!dlg.hasKeysPageForTest());      // 未注册命令 → 无快捷键区
    }
    void keysPageAppearsWhenCommandRegistered() {
        janus::plugin::Command c;
        c.id = QStringLiteral("com.janus.keybindings.manager");
        c.title = QStringLiteral("快捷键管理器");
        c.trigger = [] {};
        m_ctx->commands()->registerCommand(c);
        SettingsDialog dlg(m_ctx);
        QVERIFY(dlg.hasKeysPageForTest());
        QCOMPARE(dlg.pageCountForTest(), 4);
    }
};

QTEST_MAIN(SettingsDialogTest)
#include "SettingsDialogTest.moc"
```
> 实现者:确认 `ConfigStore` 测试构造、`CoreContext` 构造、`registerService/unregisterService` 模板签名与既有测试(如 ThemeToggleE2ETest/ThumbnailGridViewTest)一致;若 `ConfigStore` 测试实例会读到上次残留,用唯一 group 名或在 init 清键。

- [ ] **Step 5: Build + run → FAIL 然后 PASS**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tSettingsDialog
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^SettingsDialog$" --output-on-failure
```
先确认无实现时不编译/失败,补壳后两用例 PASS。

- [ ] **Step 6: Commit**
```bash
git add ui/src/SettingsDialog.h ui/src/SettingsDialog.cpp ui/CMakeLists.txt tests/SettingsDialogTest.cpp tests/CMakeLists.txt
git commit -m "feat(settings): SettingsDialog 骨架(左导航+分页+快捷键区条件出现)"
```

---

## Task 2: 性能与缓存 页（内存预设/预算/MP — 即时写 config + setCacheBudget）

**Files:** Modify `ui/src/SettingsDialog.h`、`ui/src/SettingsDialog.cpp`、`tests/SettingsDialogTest.cpp`。

- [ ] **Step 1: 加失败测试**(改预设/自定义即写 `memory/*`):
```cpp
    void performanceWritesMemoryConfig() {
        SettingsDialog dlg(m_ctx);
        auto* perf = dlg.findChild<QWidget*>(QStringLiteral("perfPage"));
        QVERIFY(perf);
        auto* low = perf->findChild<QRadioButton*>(QStringLiteral("memLow"));
        QVERIFY(low);
        low->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(), QStringLiteral("low"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB")).toInt(), 128);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/maxFrameMP")).toInt(), 16);
    }
```
测试文件顶部按需补 `#include <QRadioButton>`。

- [ ] **Step 2: Build + run → FAIL**(perfPage 为空壳,无控件)。

- [ ] **Step 3: 实现 `buildPerformancePage()`** —— 契约(实现者按此写,≤ ~90 行):
  - `objectName("perfPage")`。
  - 4 个 `QRadioButton`:省内存/平衡/流畅/自定义,`objectName` 分别 `memLow`/`memBalanced`/`memPerf`/`memCustom`,同一 `QButtonGroup`。
  - `QSpinBox* budget`(范围 64–4096 步进 64,后缀 " MB",`objectName("memBudget")`)、`QSpinBox* maxmp`(4–256,后缀 " MP",`objectName("memMaxMp")`)。
  - 预设↔值联动(移植 MemorySettingsDialog):非自定义时按 `valuesFor(preset)`(low{128,16}/performance{512,64}/balanced{256,32})填值并禁用两个 spin;自定义时解锁。
  - 初值:从 `m_ctx->config()` 读 `memory/preset`(默认 balanced)、自定义时读 `memory/cacheBudgetMB`/`memory/maxFrameMP`。用 `QSignalBlocker` 包裹初始化设置,避免初始化即触发 apply。
  - **即时生效 apply**(预设变更、或自定义下 spin 变更时):
    ```cpp
    auto applyMemory = [this](const QString& preset, int mb, int mp) {
        auto* cfg = m_ctx ? m_ctx->config() : nullptr;
        if (!cfg) return;
        cfg->set(QStringLiteral("memory/preset"), preset);
        cfg->set(QStringLiteral("memory/cacheBudgetMB"), mb);
        cfg->set(QStringLiteral("memory/maxFrameMP"), mp);
        if (m_ctx->document())
            m_ctx->document()->setCacheBudget(qint64(mb) * 1048576, qint64(mp) * 4000000);
    };
    ```
    其中 `mb/mp` 在非自定义时取 `valuesFor(preset)`,自定义时取两个 spin 当前值。预设 radio `toggled(true)` 与 spin `valueChanged`(仅自定义)均调用 `applyMemory`。
  - 需要 `#include "janus/core/IDocumentSession.h"`、`<QButtonGroup>`/`<QRadioButton>`/`<QSpinBox>`/`<QLabel>`。把 `valuesFor` 放入 .cpp 匿名命名空间。
  - 把会被 `restoreDefaults`/初值用到的控件指针存为成员(`m_memGroup`/`m_memBudget`/`m_memMaxMp` 或在 page 上用 objectName 查找)。

- [ ] **Step 4: Build + run → PASS**(同上命令)。

- [ ] **Step 5: Commit**
```bash
git add ui/src/SettingsDialog.h ui/src/SettingsDialog.cpp tests/SettingsDialogTest.cpp
git commit -m "feat(settings): 性能与缓存页(内存预设/预算/MP 即时写 config + setCacheBudget)"
```

---

## Task 3: 外观与主题 页（主题 + 缩略图大小/HUD/缩略图条）

**Files:** Modify `ui/src/SettingsDialog.h`、`ui/src/SettingsDialog.cpp`、`tests/SettingsDialogTest.cpp`。

- [ ] **Step 1: 加失败测试**(主题即时经服务生效;视图态控件发信号):
```cpp
    void themeTogglesViaService() {
        SettingsDialog dlg(m_ctx);
        auto* ap = dlg.findChild<QWidget*>(QStringLiteral("appearancePage"));
        QVERIFY(ap);
        auto* dark = ap->findChild<QRadioButton*>(QStringLiteral("themeDark"));
        QVERIFY(dark);
        dark->click();
        QCOMPARE(m_theme->mode(), ThemeMode::Dark);
    }
    void viewerControlsEmitSignals() {
        SettingsDialog dlg(m_ctx);
        dlg.setViewerState(96, false, true);
        auto* ap = dlg.findChild<QWidget*>(QStringLiteral("appearancePage"));
        auto* size = ap->findChild<QSlider*>(QStringLiteral("thumbSize"));
        auto* hud  = ap->findChild<QCheckBox*>(QStringLiteral("hudDefault"));
        QVERIFY(size && hud);
        QSignalSpy sizeSpy(&dlg, &SettingsDialog::thumbnailSizeChanged);
        QSignalSpy hudSpy(&dlg, &SettingsDialog::hudDefaultChanged);
        size->setValue(160);
        hud->setChecked(true);
        QCOMPARE(sizeSpy.count(), 1);
        QCOMPARE(sizeSpy.at(0).at(0).toInt(), 160);
        QCOMPARE(hudSpy.count(), 1);
        QCOMPARE(hudSpy.at(0).at(0).toBool(), true);
    }
```
顶部补 `#include <QSlider>`、`#include <QCheckBox>`、`#include <QSignalSpy>`(QtTest 已含 spy)。

- [ ] **Step 2: Build + run → FAIL**(appearancePage 空壳)。

- [ ] **Step 3: 实现 `buildAppearancePage()` + `setViewerState()`** —— 契约(≤ ~90 行):
  - `objectName("appearancePage")`。
  - **主题**:浅色/深色 `QRadioButton`(`objectName` `themeLight`/`themeDark`,同 `QButtonGroup`)。初值从 `IThemeService::mode()` 读(`m_ctx->services()->get<IThemeService>()`,null 守卫,默认 Light);用 `QSignalBlocker` 设初值。`toggled(true)` → `ts->setMode(Light/Dark)`(null 守卫)。
  - **缩略图大小**:`QSlider`(Horizontal,范围 32–256 步进 16,`objectName("thumbSize")`)+ 数值标签。`valueChanged(int v)` → `emit thumbnailSizeChanged(v)`。
  - **HUD 默认显示**:`QCheckBox`(`objectName("hudDefault")`)。`toggled(bool)` → `emit hudDefaultChanged(on)`。
  - **缩略图条默认可见**:`QCheckBox`(`objectName("thumbStripVisible")`)。`toggled(bool)` → `emit thumbStripVisibleChanged(on)`。
  - 把这三个控件指针存为成员(`m_thumbSize`/`m_hudDefault`/`m_thumbStrip`)供 `setViewerState`/`restoreDefaults` 用。
  - `setViewerState(int size, bool hud, bool strip)`:用 `QSignalBlocker` 分别 block 三控件后 `setValue/setChecked`(避免注入初值时误发信号),再同步数值标签。**主题不在此注入**(构造时已从服务读)。
  - 需要 `<QSlider>`/`<QCheckBox>`/`<QRadioButton>`/`<QButtonGroup>`/`<QLabel>`、`janus/plugin/IThemeService.h`、`janus/plugin/ServiceLocator.h`。

- [ ] **Step 4: Build + run → PASS**。

- [ ] **Step 5: Commit**
```bash
git add ui/src/SettingsDialog.h ui/src/SettingsDialog.cpp tests/SettingsDialogTest.cpp
git commit -m "feat(settings): 外观与主题页(主题经服务即时切;缩略图大小/HUD/缩略图条发信号)"
```

---

## Task 4: 常规 / 文件操作 页（安全另存策略 + 快速另存目录）

**Files:** Modify `ui/src/SettingsDialog.cpp`(+ header 控件成员如需)、`tests/SettingsDialogTest.cpp`。

- [ ] **Step 1: 加失败测试**:
```cpp
    void safeSaveStrategyWritesConfig() {
        SettingsDialog dlg(m_ctx);
        auto* gp = dlg.findChild<QWidget*>(QStringLiteral("generalPage"));
        QVERIFY(gp);
        auto* keep = gp->findChild<QRadioButton*>(QStringLiteral("safeKeep"));
        QVERIFY(keep);
        if (keep->isEnabled()) {   // 无 libexif 构建会禁用,跳过
            keep->click();
            QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(),
                     QStringLiteral("keepShooting"));
        }
        auto* all = gp->findChild<QRadioButton*>(QStringLiteral("safeAll"));
        QVERIFY(all);
        all->click();
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(),
                 QStringLiteral("all"));
    }
```

- [ ] **Step 2: Build + run → FAIL**(generalPage 空壳)。

- [ ] **Step 3: 实现 `buildGeneralPage()`** —— 契约(≤ ~90 行):
  - `objectName("generalPage")`。
  - **安全另存策略**:`QRadioButton` 擦除全部/保留拍摄参数(`objectName` `safeAll`/`safeKeep`,同 `QButtonGroup`)。初值读 `ui/safeSaveStrategy`(默认 all),`QSignalBlocker` 设初值。`toggled(true)` → `cfg->set("ui/safeSaveStrategy", "all"|"keepShooting")`。**门禁**:`if (!core::SafeSaver::keepShootingSupported()) { safeKeep->setEnabled(false); safeKeep->setChecked(false); safeAll->setChecked(true); }`(`#include "janus/core/SafeSaver.h"`——确认头路径;参考 MainWindow.cpp 用法)。
  - **快速另存目录**:`QRadioButton` 原目录/桌面/自定义(`objectName` `qsSame`/`qsDesktop`/`qsCustom`,同 `QButtonGroup`)+ 自定义时显示路径 `QLineEdit`(readonly,`objectName("qsPath")`)+「浏览…」按钮。初值读 `ui/quickSaveDirMode`(默认 same)/`ui/quickSaveDirPath`。`toggled(true)` → `cfg->set("ui/quickSaveDirMode", ...)`;浏览 → `QFileDialog::getExistingDirectory` → 写 `ui/quickSaveDirPath` + 设 mode=custom。
  - 控件成员供 restore 用。需要 `<QRadioButton>`/`<QButtonGroup>`/`<QLineEdit>`/`<QPushButton>`/`<QFileDialog>`。

- [ ] **Step 4: Build + run → PASS**。

- [ ] **Step 5: Commit**
```bash
git add ui/src/SettingsDialog.h ui/src/SettingsDialog.cpp tests/SettingsDialogTest.cpp
git commit -m "feat(settings): 常规/文件操作页(安全另存策略含 libexif 门禁 + 快速另存目录)"
```

---

## Task 5: 恢复默认（复位所有 v1 设置）

**Files:** Modify `ui/src/SettingsDialog.cpp`、`tests/SettingsDialogTest.cpp`。

- [ ] **Step 1: 加失败测试**:
```cpp
    void restoreDefaultsResetsAll() {
        // 先改成非默认
        m_ctx->config()->set(QStringLiteral("memory/preset"), QStringLiteral("performance"));
        m_theme->setMode(ThemeMode::Dark);
        SettingsDialog dlg(m_ctx);
        dlg.setViewerState(200, true, false);
        QSignalSpy sizeSpy(&dlg, &SettingsDialog::thumbnailSizeChanged);
        auto* restore = dlg.findChild<QPushButton*>();   // 「恢复默认」是首个 QPushButton
        // 更稳妥:给恢复按钮 objectName("btnRestoreDefaults") 并据此查找
        auto* btn = dlg.findChild<QPushButton*>(QStringLiteral("btnRestoreDefaults"));
        QVERIFY(btn);
        btn->click();
        QCOMPARE(m_theme->mode(), ThemeMode::Light);
        QCOMPARE(m_ctx->config()->get(QStringLiteral("memory/preset")).toString(), QStringLiteral("balanced"));
        QCOMPARE(m_ctx->config()->get(QStringLiteral("ui/safeSaveStrategy")).toString(), QStringLiteral("all"));
        // 视图态默认经信号回传:缩略图 96、HUD off、缩略图条 visible
        QVERIFY(sizeSpy.count() >= 1);
        QCOMPARE(sizeSpy.last().at(0).toInt(), 96);
    }
```

- [ ] **Step 2:** 给「恢复默认」按钮设 `objectName("btnRestoreDefaults")`(Task 1 的 .cpp 里补上)。Build + run → FAIL(restoreDefaults 为空)。

- [ ] **Step 3: 实现 `restoreDefaults()`**:
  - 主题 → `ts->setMode(ThemeMode::Light)` 并把 `themeLight` radio 设选中(QSignalBlocker)。
  - 内存 → 选中 `memBalanced`(其 toggled 会触发 applyMemory 写 balanced 256/32),或直接调用 applyMemory("balanced",256,32) + 同步 radio(QSignalBlocker)。
  - 安全另存 → 选中 `safeAll`(写 all)。快速另存 → 选中 `qsSame`(写 same)。
  - 视图态 → `m_thumbSize->setValue(96)`、`m_hudDefault->setChecked(false)`、`m_thumbStrip->setChecked(true)`(**不** block,让其 valueChanged/toggled 发信号回 MainWindow 应用);若担心重复,显式 `emit thumbnailSizeChanged(96); emit hudDefaultChanged(false); emit thumbStripVisibleChanged(true);` 并对控件值用 QSignalBlocker 设置后手动 emit 一次。任选其一,确保信号各发一次。
  - 默认常量(dialog 本地):缩略图 96、HUD false、缩略图条 true、内存 balanced(256/32)、安全另存 all、快速另存 same、主题 Light。

- [ ] **Step 4: Build + run → PASS**。

- [ ] **Step 5: Commit**
```bash
git add ui/src/SettingsDialog.h ui/src/SettingsDialog.cpp tests/SettingsDialogTest.cpp
git commit -m "feat(settings): 恢复默认复位全部 v1 设置(主题/内存/安全另存/快速另存/视图态)"
```

---

## Task 6: MainWindow 整合 + 移除 MemorySettingsDialog

**Files:** Modify `ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`、`ui/CMakeLists.txt`、`tests/CMakeLists.txt`；Delete `ui/src/MemorySettingsDialog.{h,cpp}`。

- [ ] **Step 1: MainWindow.h** — 移除 `onMemorySettings` 槽声明;新增 `void onSettings();` 私有槽。
- [ ] **Step 2: MainWindow.cpp**:
  - 顶部:`#include "MemorySettingsDialog.h"` → 换为 `#include "SettingsDialog.h"`。
  - `buildMenus()`:删除「内存优化设置...」action、「安全另存策略」子菜单整段、「外观」子菜单整段(theme light/dark);替换为单一:
    ```cpp
    auto* settingsAct = m_settingsMenu->addAction(QStringLiteral("设置..."));
    settingsAct->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
    connect(settingsAct, &QAction::triggered, this, &MainWindow::onSettings);
    ```
  - 删除 `onMemorySettings()` 整个函数定义。
  - 新增:
    ```cpp
    void MainWindow::onSettings() {
        if (!m_ctx) return;
        SettingsDialog dlg(m_ctx, this);
        // 注入看图窗视图态初值
        const int size = thumbnailSize();
        const bool hud = m_hudAct ? m_hudAct->isChecked() : false;
        const bool strip = m_thumbDock ? m_thumbDock->isVisible() : true;
        dlg.setViewerState(size, hud, strip);
        // 视图态变更即时应用(各自既有路径已负责持久化)
        connect(&dlg, &SettingsDialog::thumbnailSizeChanged, this, [this](int px){ setThumbnailSize(px); });
        connect(&dlg, &SettingsDialog::hudDefaultChanged, this, [this](bool on){
            if (m_hudAct) m_hudAct->setChecked(on);   // 触发 onHudToggled → 应用 + 写 kHudEnabledKey
        });
        connect(&dlg, &SettingsDialog::thumbStripVisibleChanged, this, [this](bool v){
            if (m_thumbDock) m_thumbDock->setVisible(v);   // visibilityChanged → 写 ui/thumbStripVisible
        });
        dlg.exec();
    }
    ```
    > 实现者:确认 `setThumbnailSize`/`thumbnailSize`/`m_hudAct`/`m_thumbDock` 在此可见(均为 MainWindow 私有成员/方法,onSettings 是成员可访问)。`#include <QKeySequence>` 如需。
- [ ] **Step 3: 删除 MemorySettingsDialog** — 删 `ui/src/MemorySettingsDialog.h`/`.cpp`;`ui/CMakeLists.txt` `_sources` 移除这两行 + 加 `SettingsDialog.{cpp,h}`(若 Task 1 已加则只删 Memory)。
- [ ] **Step 4: 调整 ThemeToggleE2E** — `tests/ThemeToggleE2ETest.cpp` 原先 `findActionByText("深色")` 触发主题;外观子菜单已移除。改为直接经服务驱动验证主题基建仍工作:
  ```cpp
  // 主题入口已迁入 SettingsDialog;此处直接验证 IThemeService→app 样式表基建。
  theme.setMode(ThemeMode::Dark);
  QVERIFY(qApp->styleSheet().contains(
      janus::core::tokenColor(ThemeToken::Surface, ThemeMode::Dark).name()));
  QCOMPARE(cfg.get("theme/mode", 0).toInt(), 1);
  ```
  (删除 `findActionByText`/`dark->trigger()` 相关行;保留 ctx/theme/MainWindow 构造与 show。)若移除后 `findActionByText` 变未使用,一并删去以免告警。
- [ ] **Step 5: 移除 MemorySettings 测试(若有)** — 检查 `tests/CMakeLists.txt` 是否有 `tMemorySettingsDialog`/相关 `add_test`;有则删除其 `add_executable`/`add_test`/`set_tests_properties` 及测试源引用。(若不存在则跳过。)
- [ ] **Step 6: 构建门禁**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target janus-ui
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target JanusPic
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^(SettingsDialog|ThemeToggleE2E)$" --output-on-failure
```
janus-ui + app 干净链接;两测试 PASS。
- [ ] **Step 7: Commit**
```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp ui/CMakeLists.txt tests/CMakeLists.txt tests/ThemeToggleE2ETest.cpp
git rm ui/src/MemorySettingsDialog.h ui/src/MemorySettingsDialog.cpp
git commit -m "feat(settings): 设置菜单收敛为「设置…」(Ctrl+,);移除 MemorySettingsDialog;主题入口迁入"
```

---

## Task 7: 全量回归

- [ ] **Step 1: 全量构建 + ctest**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure
```
预期 100% 通过(原套件 - MemorySettings 测试如有 + 新增 SettingsDialog)。
- [ ] **Step 2: 确认干净树** `git status`(仅会话前已存在的无关未跟踪项)。

---

## Self-Review（计划作者）

**1. Spec 覆盖:** 4 区(外观与主题/性能与缓存/常规/快捷键)→ Task 3/2/4/1 ✓;即时生效三类(服务直应用=主题Task3+缓存Task2、视图态信号=Task3+Task6、纯配置=Task4)✓;全面整合 + Ctrl+, + 移除 MemorySettingsDialog → Task 6 ✓;恢复默认 → Task 5 ✓;测试(离屏+公共 API 驱动+FakeThemeService)贯穿;ThemeToggleE2E 主题入口迁移 → Task 6 Step 4 ✓;deferred 项未进任何 task(正确)。

**2. 占位扫描:** Task 1/6 给全代码;Task 2/3/4 给完整测试 + 精确控件契约(objectName/键/范围/默认/apply 公式),实现者按契约写页面体(每页 ≤ ~90 行,纯机械 Qt 布局);无 TBD。

**3. 类型一致:** 信号 `thumbnailSizeChanged(int)/hudDefaultChanged(bool)/thumbStripVisibleChanged(bool)` 在 header(Task1)、apply(Task3)、MainWindow 连接(Task6)、测试(Task3/5)一致;config 键全程用既有字面量;`setViewerState(int,bool,bool)` 签名一致;内存预设值/范围与 MemorySettingsDialog 一致;`setCacheBudget` 公式与 MainWindow 一致。

**执行注记:** Task 6 集成较重,分派标准/强模型;主题入口迁移务必同步改 ThemeToggleE2E,否则 `findActionByText("深色")` 失败。Task 1 已把 SettingsDialog.{cpp,h} 加入 _sources,Task 6 只需删 Memory 两行——避免重复添加。
