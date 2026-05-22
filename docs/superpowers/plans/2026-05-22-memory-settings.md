# 内存优化设置对话框（切片 3b）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 加「设置 → 内存优化设置…」对话框，让预读缓存预算（省内存/平衡/流畅/自定义）可视化配置、立即生效并持久化。

**Architecture:** `FrameCache` 加运行时 `setBudget`；`IDocumentSession::setCacheBudget` 委托之；`MemorySettingsDialog`（QDialog 预设+自定义）；`MainWindow` 加设置菜单，启动读 config 应用、对话框确定后写 config 并即时应用。

**Tech Stack:** C++20 / Qt 6.10.1（Widgets/Core/Gui/Test）/ CMake。规格：`docs/superpowers/specs/2026-05-22-memory-settings-design.md`。

> 提交以 `Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>` 结尾。

---

## 文件结构总览
**新增**：`ui/src/MemorySettingsDialog.{h,cpp}`
**修改**：`core/include/janus/core/FrameCache.h`（+setBudget）、`core/include/janus/core/IDocumentSession.h`（+setCacheBudget）、`core/src/DocumentSession.{h,cpp}`（+委托）、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`（设置菜单+应用+对话框）、`ui/CMakeLists.txt`、`tests/FrameCacheTest.cpp`

**命令**：配置 `cmake --preset vs-x64`；构建 `cmake --build build/vs-x64 --config Debug`；测试 `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`。

---

## Task 0: 分支与规格入库
- [ ] **Step 1: 建分支**
```bash
cd D:/Code/JanusPic
git checkout master
git checkout -b feat/memory-settings
```
- [ ] **Step 2: 提交 spec + plan**
```bash
git add docs/superpowers/specs/2026-05-22-memory-settings-design.md docs/superpowers/plans/2026-05-22-memory-settings.md
git commit -m "docs: memory settings dialog slice spec + plan

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 1: FrameCache.setBudget + IDocumentSession.setCacheBudget

**Files:** Modify `tests/FrameCacheTest.cpp`, `core/include/janus/core/FrameCache.h`, `core/include/janus/core/IDocumentSession.h`, `core/src/DocumentSession.h`, `core/src/DocumentSession.cpp`

- [ ] **Step 1: 加失败测试用例**

在 `tests/FrameCacheTest.cpp` 的 `private slots:` 末尾（`skipsOversizedFrame();` 之后）加：
```cpp
    void setBudgetAdjustsLive();
```
在 `skipsOversizedFrame()` 实现之后、`int main(` 之前加实现：
```cpp
void FrameCacheTest::setBudgetAdjustsLive() {
    FrameCache c(256LL * 1024 * 1024, 128LL * 1024 * 1024);
    QImage im(320, 320, QImage::Format_ARGB32);   // ~0.4MB
    im.fill(Qt::blue);
    for (int i = 0; i < 5; ++i) c.put(QString::number(i), im);

    int present = 0;
    for (int i = 0; i < 5; ++i) if (c.contains(QString::number(i))) ++present;
    QCOMPARE(present, 5);                       // 256MB 容得下 5 张

    c.setBudget(1024 * 1024, 128LL * 1024 * 1024);   // 总预算降到 1MB -> 触发淘汰
    present = 0;
    for (int i = 0; i < 5; ++i) if (c.contains(QString::number(i))) ++present;
    QVERIFY(present < 5);

    c.setBudget(256LL * 1024 * 1024, 256 * 1024);     // 单图上限 256KB
    c.put(QStringLiteral("big"), im);                 // ~0.4MB > 256KB -> 不缓存
    QVERIFY(!c.contains(QStringLiteral("big")));
}
```

- [ ] **Step 2: 构建测试，确认失败（红）**

Run:
```
cmake --build build/vs-x64 --config Debug --target tFrameCache
```
Expected: 编译失败——`FrameCache` 无 `setBudget`。

- [ ] **Step 3: FrameCache 加 setBudget**

`core/include/janus/core/FrameCache.h`：在 `clear()` 方法之后加：
```cpp
    void setBudget(qint64 maxBytes, qint64 maxEntryBytes) {
        QMutexLocker lock(&m_mutex);
        m_cache.setMaxCost(int(std::max<qint64>(1, maxBytes / 1024)));   // 调整即触发必要淘汰
        m_maxEntryKb = int(std::max<qint64>(1, maxEntryBytes / 1024));
    }
```

- [ ] **Step 4: 构建并测试（绿）**

Run:
```
cmake --build build/vs-x64 --config Debug --target tFrameCache
ctest --test-dir build/vs-x64 -C Debug -R FrameCache --output-on-failure
```
Expected: `FrameCache` 测试 Passed（4 个槽）。

- [ ] **Step 5: IDocumentSession + DocumentSession 加 setCacheBudget**

`core/include/janus/core/IDocumentSession.h`：在 `prefetch(...)` 声明之后加：
```cpp
    // 运行时调整预读缓存预算（总字节 / 单帧上限字节）。追加式保持 ABI。
    virtual void setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) = 0;
```
`core/src/DocumentSession.h`：在 `void prefetch(...) override;` 之后加：
```cpp
    void setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) override;
```
`core/src/DocumentSession.cpp`：在 `prefetch(...)` 实现之后加：
```cpp
void DocumentSession::setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) {
    m_cache.setBudget(maxBytes, maxEntryBytes);
}
```

- [ ] **Step 6: 全量构建（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 构建成功；5 个测试全过（含 FrameCache 新槽、DocumentSession 不回归）。

- [ ] **Step 7: Commit**
```bash
git add core/include/janus/core/FrameCache.h core/include/janus/core/IDocumentSession.h \
        core/src/DocumentSession.h core/src/DocumentSession.cpp tests/FrameCacheTest.cpp
git commit -m "feat(core): runtime-adjustable frame cache budget (setBudget/setCacheBudget)

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 2: MemorySettingsDialog

**Files:** Create `ui/src/MemorySettingsDialog.h`, `ui/src/MemorySettingsDialog.cpp`; Modify `ui/CMakeLists.txt`

- [ ] **Step 1: 创建 `ui/src/MemorySettingsDialog.h`**
```cpp
#pragma once

#include <QDialog>
#include <QString>

class QRadioButton;
class QSpinBox;

namespace janus::ui {

// 内存优化设置：3 预设 + 自定义；返回 preset/budgetMB/maxMP。
class MemorySettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit MemorySettingsDialog(QWidget* parent = nullptr);

    void    setValues(const QString& preset, int budgetMB, int maxMP);
    QString preset()   const;   // "low" | "balanced" | "performance" | "custom"
    int     budgetMB() const;
    int     maxMP()    const;

private:
    void syncEnabled();

    QRadioButton* m_low         = nullptr;
    QRadioButton* m_balanced    = nullptr;
    QRadioButton* m_performance = nullptr;
    QRadioButton* m_custom      = nullptr;
    QSpinBox*     m_budget      = nullptr;
    QSpinBox*     m_maxmp       = nullptr;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 创建 `ui/src/MemorySettingsDialog.cpp`**
```cpp
#include "MemorySettingsDialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
struct PresetVals { int mb; int mp; };
PresetVals valuesFor(const QString& preset) {
    if (preset == QLatin1String("low"))         return {128, 16};
    if (preset == QLatin1String("performance")) return {512, 64};
    return {256, 32};   // balanced
}
}  // namespace

MemorySettingsDialog::MemorySettingsDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("内存优化设置"));

    m_low         = new QRadioButton(QStringLiteral("省内存（缓存 128 MB，单图上限 16 MP）"), this);
    m_balanced    = new QRadioButton(QStringLiteral("平衡（缓存 256 MB，单图上限 32 MP）"), this);
    m_performance = new QRadioButton(QStringLiteral("流畅（缓存 512 MB，单图上限 64 MP）"), this);
    m_custom      = new QRadioButton(QStringLiteral("自定义"), this);

    m_budget = new QSpinBox(this);
    m_budget->setRange(64, 4096);
    m_budget->setSingleStep(64);
    m_budget->setSuffix(QStringLiteral(" MB"));
    m_maxmp = new QSpinBox(this);
    m_maxmp->setRange(4, 256);
    m_maxmp->setSuffix(QStringLiteral(" MP"));

    auto* customRow = new QHBoxLayout;
    customRow->addSpacing(20);
    customRow->addWidget(new QLabel(QStringLiteral("缓存"), this));
    customRow->addWidget(m_budget);
    customRow->addSpacing(12);
    customRow->addWidget(new QLabel(QStringLiteral("单图上限"), this));
    customRow->addWidget(m_maxmp);
    customRow->addStretch();

    auto* tip = new QLabel(
        QStringLiteral("超过“单图上限”的图不进缓存，改走异步加载（不卡，但翻页有短暂加载）。"), this);
    tip->setWordWrap(true);
    tip->setStyleSheet(QStringLiteral("color:#888;"));

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* lay = new QVBoxLayout(this);
    lay->addWidget(m_low);
    lay->addWidget(m_balanced);
    lay->addWidget(m_performance);
    lay->addWidget(m_custom);
    lay->addLayout(customRow);
    lay->addWidget(tip);
    lay->addWidget(box);

    for (QRadioButton* r : {m_low, m_balanced, m_performance, m_custom})
        connect(r, &QRadioButton::toggled, this, &MemorySettingsDialog::syncEnabled);

    m_balanced->setChecked(true);
    syncEnabled();
}

void MemorySettingsDialog::syncEnabled() {
    const bool custom = m_custom->isChecked();
    m_budget->setEnabled(custom);
    m_maxmp->setEnabled(custom);
    if (!custom) {
        const PresetVals v = valuesFor(preset());
        m_budget->setValue(v.mb);
        m_maxmp->setValue(v.mp);
    }
}

void MemorySettingsDialog::setValues(const QString& preset, int budgetMB, int maxMP) {
    if (preset == QLatin1String("low"))              m_low->setChecked(true);
    else if (preset == QLatin1String("performance")) m_performance->setChecked(true);
    else if (preset == QLatin1String("custom"))      m_custom->setChecked(true);
    else                                             m_balanced->setChecked(true);
    if (preset == QLatin1String("custom")) {
        m_budget->setValue(budgetMB);
        m_maxmp->setValue(maxMP);
    }
    syncEnabled();
}

QString MemorySettingsDialog::preset() const {
    if (m_low->isChecked())         return QStringLiteral("low");
    if (m_performance->isChecked()) return QStringLiteral("performance");
    if (m_custom->isChecked())      return QStringLiteral("custom");
    return QStringLiteral("balanced");
}

int MemorySettingsDialog::budgetMB() const { return m_budget->value(); }
int MemorySettingsDialog::maxMP()    const { return m_maxmp->value(); }

}  // namespace janus::ui
```

- [ ] **Step 3: ui/CMakeLists.txt 登记新源**

`_sources` 增加（在 `src/MainWindow.cpp` 之前）：
```cmake
    src/MemorySettingsDialog.cpp
    src/MemorySettingsDialog.h
```

- [ ] **Step 4: 构建 janus-ui（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target janus-ui
```
Expected: 编译链接成功（对话框暂未被使用）。

- [ ] **Step 5: Commit**
```bash
git add ui/src/MemorySettingsDialog.h ui/src/MemorySettingsDialog.cpp ui/CMakeLists.txt
git commit -m "feat(ui): MemorySettingsDialog (presets + custom)

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 3: MainWindow 设置菜单 + 应用

**Files:** Modify `ui/include/janus/ui/MainWindow.h`, `ui/src/MainWindow.cpp`

- [ ] **Step 1: MainWindow.h 加成员/槽/helper**

在 private slots 区（`void onActionAbout();` 之后）加：
```cpp
    void onMemorySettings();
```
在私有方法区（`void rebuildRecentMenu();` 之后）加：
```cpp
    void applyMemoryBudgetFromConfig();
```
在成员区（`QMenu* m_helpMenu = nullptr;` 之前）加：
```cpp
    QMenu*  m_settingsMenu = nullptr;
```

- [ ] **Step 2: MainWindow.cpp 加 include**

在 `#include "ThumbnailModel.h"` 之后加：
```cpp
#include "MemorySettingsDialog.h"
```

- [ ] **Step 3: buildMenus 插入「设置」菜单**

把 `buildMenus()` 开头创建菜单这段：
```cpp
    m_fileMenu   = menuBar()->addMenu(QStringLiteral("文件(&F)"));
    m_viewMenu   = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    m_pluginMenu = menuBar()->addMenu(QStringLiteral("插件(&P)"));
    m_helpMenu   = menuBar()->addMenu(QStringLiteral("帮助(&H)"));
```
替换为：
```cpp
    m_fileMenu     = menuBar()->addMenu(QStringLiteral("文件(&F)"));
    m_viewMenu     = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    m_pluginMenu   = menuBar()->addMenu(QStringLiteral("插件(&P)"));
    m_settingsMenu = menuBar()->addMenu(QStringLiteral("设置(&S)"));
    m_helpMenu     = menuBar()->addMenu(QStringLiteral("帮助(&H)"));

    auto* memAct = m_settingsMenu->addAction(QStringLiteral("内存优化设置..."));
    connect(memAct, &QAction::triggered, this, &MainWindow::onMemorySettings);
```

- [ ] **Step 4: 构造末尾启动应用**

把构造函数末尾这段：
```cpp
    buildMenus();
    rebuildRecentMenu();
    wireBusSubscriptions();
    wireCommandRegistry();
}
```
替换为：
```cpp
    buildMenus();
    rebuildRecentMenu();
    wireBusSubscriptions();
    wireCommandRegistry();
    applyMemoryBudgetFromConfig();
}
```

- [ ] **Step 5: 加 helper 与槽实现**

在 `MainWindow::onActionAbout()` 实现之后加：
```cpp
void MainWindow::applyMemoryBudgetFromConfig() {
    if (!m_ctx || !m_ctx->config() || !m_ctx->document()) return;
    const int mb = m_ctx->config()->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt();
    const int mp = m_ctx->config()->get(QStringLiteral("memory/maxFrameMP"), 32).toInt();
    m_ctx->document()->setCacheBudget(qint64(mb) * 1048576, qint64(mp) * 4000000);
}

void MainWindow::onMemorySettings() {
    if (!m_ctx || !m_ctx->config()) return;
    auto* cfg = m_ctx->config();
    MemorySettingsDialog dlg(this);
    dlg.setValues(cfg->get(QStringLiteral("memory/preset"), QStringLiteral("balanced")).toString(),
                  cfg->get(QStringLiteral("memory/cacheBudgetMB"), 256).toInt(),
                  cfg->get(QStringLiteral("memory/maxFrameMP"), 32).toInt());
    if (dlg.exec() == QDialog::Accepted) {
        cfg->set(QStringLiteral("memory/preset"), dlg.preset());
        cfg->set(QStringLiteral("memory/cacheBudgetMB"), dlg.budgetMB());
        cfg->set(QStringLiteral("memory/maxFrameMP"), dlg.maxMP());
        cfg->sync();
        applyMemoryBudgetFromConfig();
    }
}
```

- [ ] **Step 6: 全量构建（绿）**

Run:
```
cmake --build build/vs-x64 --config Debug
```
Expected: 全部目标编译链接成功，`JanusPic.exe` 更新。

- [ ] **Step 7: 冒烟启动**

Run（PowerShell）:
```
$p = Start-Process "D:\Code\JanusPic\build\vs-x64\bin\Debug\JanusPic.exe" -PassThru
Start-Sleep -Seconds 3
if ($p.HasExited) { "CRASHED exit=$($p.ExitCode)" } else { "OK no crash"; Stop-Process -Id $p.Id -Force }
```
Expected: `OK no crash`。

- [ ] **Step 8: Commit**
```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(ui): Settings menu + memory optimization dialog wiring

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 4: 端到端手动验收

**Files:** 无（运行验证，对照规格 §9）

- [ ] **Step 1: 回归测试**

Run:
```
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 5 个测试全过。

- [ ] **Step 2: 运行应用并逐条核对**

启动 `build\vs-x64\bin\Debug\JanusPic.exe`：
- [ ] 菜单栏有「设置 → 内存优化设置…」，打开对话框回显当前设置（默认「平衡」）。
- [ ] 选「省内存/平衡/流畅」→ 数值框随之变化并禁用；选「自定义」→ 可编辑。
- [ ] 确定后即时生效：用 `build\sample-images\` 大图浏览，从「流畅」切「省内存」内存随之下降。
- [ ] 重启应用，设置保持上次选择。
- [ ] 取消对话框不改动设置。

- [ ] **Step 3:（如有微调）补提交**
```bash
git add -A
git commit -m "test: memory settings acceptance tweaks

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Self-Review（编写者自查结论）
- **规格覆盖**：§4.1 FrameCache.setBudget→T1；§4.2 IDocumentSession/DocumentSession.setCacheBudget→T1；§4.3 MemorySettingsDialog→T2；§4.4 MainWindow 菜单/应用/对话框→T3；§5 数据流→T3(启动 helper + 槽)；§6 边界→T3(默认值/取消/换算)；§7 测试→T1 + T4 手动；§8 文件→各任务；§9 验收→T4。无遗漏。
- **占位符**：无 TBD/TODO；代码步骤完整。
- **类型一致性**：`FrameCache::setBudget(qint64,qint64)`；`IDocumentSession::setCacheBudget(qint64,qint64)`；`MemorySettingsDialog::{setValues,preset,budgetMB,maxMP}`；`MainWindow::{onMemorySettings,applyMemoryBudgetFromConfig,m_settingsMenu}`；config 键 `memory/preset|cacheBudgetMB|maxFrameMP`；换算 `MB×1048576`/`MP×4000000` 全程一致。
