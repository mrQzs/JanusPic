# 命令面板（Command Palette）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为 JanusPic 看图态新增 `Ctrl+K` 命令面板：实时遍历菜单栏 QAction 作单一命令源、混合分类、模糊搜索、键盘导航、最近执行（MRU 持久化），随当前主题取色。

**Architecture:** 纯逻辑（打分/排序/分类/MRU/菜单遍历）切成 `CommandPaletteModel` 自由函数，无可变 static，直接单测。`CommandPalette` 是 `MainWindow` 子控件浮层（覆盖整窗 + scrim），用 `QListWidget` + 自绘 `QStyledItemDelegate` 还原设计。`MainWindow` 负责唤出、构建命令目录、MRU 读写。

**Tech Stack:** Qt 6.10 Widgets（MSVC，Windows）；CMake + VS 2022 build dir `build/vs-x64-opencv`；Qt Test（offscreen QPA）。

参考规格：`docs/superpowers/specs/2026-06-20-command-palette-design.md`。设计稿：`design_handoff_januspic/JanusPic 命令面板.html` / `palette.js` / `palette.css`。

---

## 文件结构

- `ui/src/CommandPaletteModel.h` / `.cpp` — 纯逻辑：`PaletteCommand` 结构、`fuzzyScore`、`rankCommands`、`mapCategory`、`pushRecent`、`cleanCommandTitle`、`collectCommandsFromMenuBar`。
- `ui/src/CommandPalette.h` / `.cpp` — 浮层视图 + 自绘 delegate（非导出内部类）。
- `tests/CommandPaletteTest.cpp` — 纯逻辑 + 视图（offscreen）。
- 改 `ui/CMakeLists.txt`（`_sources` 加两对源）、`tests/CMakeLists.txt`（注册 `tCommandPalette`）。
- 改 `ui/include/janus/ui/MainWindow.h` / `ui/src/MainWindow.cpp`（Ctrl+K、菜单项、`onCommandPalette`、`buildPaletteCommands`、MRU、成员）。

构建/测试基线：
- 构建：`cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tCommandPalette]`
- 测试：`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R CommandPalette] --output-on-failure`（良性 `'pwsh.exe' is not recognized` 非致命）。

---

## Task 1: CommandPaletteModel — 打分 / 排序 / 分类 / MRU / 标题清洗

**Files:**
- Create: `ui/src/CommandPaletteModel.h`
- Create: `ui/src/CommandPaletteModel.cpp`
- Create: `tests/CommandPaletteTest.cpp`
- Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 写头文件**（先放纯逻辑声明，菜单遍历 Task 2 再加）

Create `ui/src/CommandPaletteModel.h`:

```cpp
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

class QAction;

namespace janus::ui {

// 命令面板的一条命令（来自菜单栏 QAction 投影）。
struct PaletteCommand {
    QString  id;                 // 插件命令注册表 id；内置动作合成 "builtin/<菜单>/<标题>"
    QString  title;              // 清洗后的可读标题
    QString  category;           // 设计分类（经 mapCategory）
    QString  shortcut;           // QKeySequence::NativeText
    bool     enabled = true;     // 对应 QAction::isEnabled()
    QAction* action  = nullptr;  // 执行时 trigger()
};

// 供 QList::indexOf 用（按 id + action 唯一标识一条命令）。
inline bool operator==(const PaletteCommand& a, const PaletteCommand& b) {
    return a.id == b.id && a.action == b.action;
}

// 移植 palette.js::score：前缀(1000) > 子串(800-idx) > 子序列(200) > 不匹配(-1)。
// 空查询返回 0；大小写无关。
int fuzzyScore(const QString& query, const QString& title);

// 过滤 score<0，按 score 降序（stable）。
QList<PaletteCommand> rankCommands(const QString& query, const QList<PaletteCommand>& all);

// id 前缀 → 设计分类；未命中回退到 fallbackMenuTitle。
QString mapCategory(const QString& id, const QString& fallbackMenuTitle);

// MRU：去重 + 置顶 + 截断到 cap。返回新表。
QStringList pushRecent(QStringList mru, const QString& id, int cap);

// 去 & 助记符、去尾部 "..."/"…" 与首尾空白。
QString cleanCommandTitle(const QString& raw);

}  // namespace janus::ui
```

- [ ] **Step 2: 写失败测试**

Create `tests/CommandPaletteTest.cpp`:

```cpp
#include "CommandPaletteModel.h"

#include <QtTest/QtTest>

using namespace janus::ui;

class CommandPaletteTest : public QObject {
    Q_OBJECT
private slots:
    void fuzzyScore_tiers() {
        QCOMPARE(fuzzyScore(QString(), QStringLiteral("调色")), 0);          // 空查询
        QVERIFY(fuzzyScore(QStringLiteral("调"), QStringLiteral("调色")) == 1000);  // 前缀
        const int sub = fuzzyScore(QStringLiteral("色"), QStringLiteral("调色"));
        QVERIFY(sub > 0 && sub < 1000);                                     // 子串
        QVERIFY(fuzzyScore(QStringLiteral("zoom"), QStringLiteral("zoom in")) == 1000);
        QVERIFY(fuzzyScore(QStringLiteral("ZI"), QStringLiteral("zoom in")) == 200); // 子序列(大小写无关)
        QVERIFY(fuzzyScore(QStringLiteral("xyz"), QStringLiteral("调色")) < 0);       // 不匹配
    }
    void rankCommands_filtersAndSorts() {
        QList<PaletteCommand> all;
        all.append({"a", QStringLiteral("调色"),   {}, {}, true, nullptr});
        all.append({"b", QStringLiteral("色调曲线"), {}, {}, true, nullptr});
        all.append({"c", QStringLiteral("裁剪"),   {}, {}, true, nullptr});
        const auto r = rankCommands(QStringLiteral("调"), all);
        QCOMPARE(r.size(), 2);                                  // 裁剪被过滤
        QCOMPARE(r.first().id, QStringLiteral("a"));            // 前缀命中排首
    }
    void mapCategory_prefixAndFallback() {
        QCOMPARE(mapCategory(QStringLiteral("com.janus.geometry.rotate180"), QStringLiteral("插件")),
                 QStringLiteral("几何变换"));
        QCOMPARE(mapCategory(QStringLiteral("com.janus.color-adjust.dialog"), QStringLiteral("插件")),
                 QStringLiteral("调整"));
        QCOMPARE(mapCategory(QStringLiteral("com.janus.sorting.controls"), QStringLiteral("插件")),
                 QStringLiteral("工具"));
        QCOMPARE(mapCategory(QStringLiteral("builtin/视图/适应窗口"), QStringLiteral("视图")),
                 QStringLiteral("视图"));                       // 兜底
    }
    void pushRecent_dedupTopCap() {
        QStringList m;
        m = pushRecent(m, QStringLiteral("a"), 3);
        m = pushRecent(m, QStringLiteral("b"), 3);
        m = pushRecent(m, QStringLiteral("a"), 3);              // 去重置顶
        QCOMPARE(m, (QStringList{QStringLiteral("a"), QStringLiteral("b")}));
        m = pushRecent(m, QStringLiteral("c"), 3);
        m = pushRecent(m, QStringLiteral("d"), 3);              // 超 cap 截断
        QCOMPARE(m.size(), 3);
        QCOMPARE(m.first(), QStringLiteral("d"));
    }
    void cleanCommandTitle_strips() {
        QCOMPARE(cleanCommandTitle(QStringLiteral("打开(&O)...")), QStringLiteral("打开"));
        QCOMPARE(cleanCommandTitle(QStringLiteral("属性(&I)…")),   QStringLiteral("属性"));
        QCOMPARE(cleanCommandTitle(QStringLiteral("适应窗口")),    QStringLiteral("适应窗口"));
    }
};

QTEST_MAIN(CommandPaletteTest)
#include "CommandPaletteTest.moc"
```

- [ ] **Step 3: 注册测试目标**

In `tests/CMakeLists.txt`, append after the `tSettingsDialog` block (around line 842):

```cmake
# 命令面板（纯逻辑 + 视图，编入源；offscreen）。
add_executable(tCommandPalette
    CommandPaletteTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPaletteModel.h
)
target_include_directories(tCommandPalette PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tCommandPalette PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Test)
add_test(NAME CommandPalette COMMAND tCommandPalette)
set_tests_properties(CommandPalette PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 4: 跑测试，确认失败（链接/编译错误）**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette`
Expected: FAIL — `CommandPaletteModel.cpp` 不存在 / 未定义符号。

- [ ] **Step 5: 写实现**

Create `ui/src/CommandPaletteModel.cpp`:

```cpp
#include "CommandPaletteModel.h"

#include <algorithm>

namespace janus::ui {

int fuzzyScore(const QString& query, const QString& title) {
    const QString q = query.trimmed().toLower();
    if (q.isEmpty()) return 0;
    const QString t = title.toLower();
    if (t.startsWith(q)) return 1000;
    const int idx = t.indexOf(q);
    if (idx >= 0) return 800 - idx;
    int qi = 0;
    for (int i = 0; i < t.size() && qi < q.size(); ++i)
        if (t.at(i) == q.at(qi)) ++qi;
    return qi == q.size() ? 200 : -1;
}

QList<PaletteCommand> rankCommands(const QString& query, const QList<PaletteCommand>& all) {
    QList<QPair<int, PaletteCommand>> scored;
    scored.reserve(all.size());
    for (const auto& c : all) {
        const int s = fuzzyScore(query, c.title);
        if (s >= 0) scored.append({s, c});
    }
    std::stable_sort(scored.begin(), scored.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    QList<PaletteCommand> out;
    out.reserve(scored.size());
    for (const auto& p : scored) out.append(p.second);
    return out;
}

QString mapCategory(const QString& id, const QString& fallbackMenuTitle) {
    struct Rule { const char* prefix; const char* cat; };
    static const Rule kRules[] = {
        {"com.janus.geometry",     "几何变换"},
        {"com.janus.color-adjust", "调整"},
        {"com.janus.resize",       "调整"},
        {"com.janus.filters",      "调整"},
        {"com.janus.auto-enhance", "调整"},
        {"com.janus.mosaic",       "标注 · 修饰"},
        {"com.janus.watermark",    "标注 · 修饰"},
        {"com.janus.frame",        "标注 · 修饰"},
        {"com.janus.annotation",   "标注 · 修饰"},
        {"com.janus.redeye",       "标注 · 修饰"},
        {"com.janus.favorites",    "工具"},
        {"com.janus.keybindings",  "工具"},
        {"com.janus.magnifier",    "工具"},
        {"com.janus.sorting",      "工具"},
    };
    for (const auto& r : kRules)
        if (id.startsWith(QLatin1String(r.prefix)))
            return QString::fromUtf8(r.cat);
    return fallbackMenuTitle;
}

QStringList pushRecent(QStringList mru, const QString& id, int cap) {
    if (id.isEmpty()) return mru;
    mru.removeAll(id);
    mru.prepend(id);
    while (mru.size() > cap) mru.removeLast();
    return mru;
}

QString cleanCommandTitle(const QString& raw) {
    QString s = raw;
    // 去单个 & 助记符（保留 "&&" 字面量）。
    QString out;
    out.reserve(s.size());
    for (int i = 0; i < s.size(); ++i) {
        if (s.at(i) == QLatin1Char('&')) {
            if (i + 1 < s.size() && s.at(i + 1) == QLatin1Char('&')) { out += QLatin1Char('&'); ++i; }
            continue;
        }
        out += s.at(i);
    }
    out = out.trimmed();
    while (out.endsWith(QStringLiteral("..."))) out.chop(3);
    while (out.endsWith(QChar(0x2026))) out.chop(1);   // …
    return out.trimmed();
}

}  // namespace janus::ui
```

- [ ] **Step 6: 跑测试，确认通过**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CommandPalette --output-on-failure`
Expected: PASS（5 用例）。

- [ ] **Step 7: Commit**

```bash
git add ui/src/CommandPaletteModel.h ui/src/CommandPaletteModel.cpp tests/CommandPaletteTest.cpp tests/CMakeLists.txt
git commit -m "feat(palette): 命令面板纯逻辑（打分/排序/分类/MRU/标题清洗）+ 单测"
```

---

## Task 2: collectCommandsFromMenuBar — 菜单栏遍历投影

**Files:**
- Modify: `ui/src/CommandPaletteModel.h`（加声明）
- Modify: `ui/src/CommandPaletteModel.cpp`（加实现）
- Modify: `tests/CommandPaletteTest.cpp`（加用例）

- [ ] **Step 1: 加声明**

In `ui/src/CommandPaletteModel.h`, add includes + declaration:

```cpp
#include <QHash>
#include <QSet>

class QMenu;
class QMenuBar;
```

并在 `cleanCommandTitle` 声明后追加：

```cpp
// 遍历菜单栏 QAction 树，投影为命令列表。
//   idByAction   : 插件命令 QAction*→id 反向表（内置动作不在表内）
//   excludeMenus : 不递归进入的子菜单（最近文件、快速另存输出目录…）
//   excludeActions : 跳过的叶子动作（命令面板自身）
// 规则：跳过分隔符；遇子菜单递归（excludeMenus 除外）；叶子动作产出一条命令；
//       category = mapCategory(id, 顶层菜单清洗标题)。
QList<PaletteCommand> collectCommandsFromMenuBar(
    QMenuBar* bar,
    const QHash<QAction*, QString>& idByAction,
    const QSet<QMenu*>& excludeMenus,
    const QSet<QAction*>& excludeActions);
```

- [ ] **Step 2: 写失败测试**

In `tests/CommandPaletteTest.cpp`, add includes at top:

```cpp
#include <QAction>
#include <QMenu>
#include <QMenuBar>
```

并加用例：

```cpp
    void collect_flattensAndExcludes() {
        QMenuBar bar;
        QMenu* file = bar.addMenu(QStringLiteral("文件(&F)"));
        QAction* open = file->addAction(QStringLiteral("打开(&O)..."));
        file->addSeparator();
        QMenu* recent = file->addMenu(QStringLiteral("最近文件(&R)"));   // 排除其内容
        recent->addAction(QStringLiteral("C:/a.png"));
        QMenu* plug = bar.addMenu(QStringLiteral("插件(&P)"));
        QAction* color = plug->addAction(QStringLiteral("调色..."));
        QAction* self = plug->addAction(QStringLiteral("命令面板..."));  // 排除自身

        QHash<QAction*, QString> ids;
        ids.insert(color, QStringLiteral("com.janus.color-adjust.dialog"));
        QSet<QMenu*> exMenus{recent};
        QSet<QAction*> exActions{self};

        const auto cmds = collectCommandsFromMenuBar(&bar, ids, exMenus, exActions);
        // 期望：打开（内置/文件）+ 调色（调整）。排除最近文件项、子菜单父项、命令面板自身。
        QCOMPARE(cmds.size(), 2);
        QStringList titles;
        for (const auto& c : cmds) titles << c.title;
        QVERIFY(titles.contains(QStringLiteral("打开")));
        QVERIFY(titles.contains(QStringLiteral("调色")));
        QVERIFY(!titles.contains(QStringLiteral("命令面板")));
        for (const auto& c : cmds) {
            if (c.title == QStringLiteral("打开")) {
                QCOMPARE(c.category, QStringLiteral("文件"));
                QCOMPARE(c.id, QStringLiteral("builtin/文件/打开"));   // 内置合成 id
                QCOMPARE(c.action, open);
            } else {
                QCOMPARE(c.category, QStringLiteral("调整"));
                QCOMPARE(c.id, QStringLiteral("com.janus.color-adjust.dialog"));
            }
        }
    }
```

- [ ] **Step 3: 跑测试，确认失败**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette`
Expected: FAIL — `collectCommandsFromMenuBar` 未定义。

- [ ] **Step 4: 写实现**

In `ui/src/CommandPaletteModel.cpp`, add includes:

```cpp
#include <QAction>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
```

并在文件末尾 `}  // namespace` 前追加：

```cpp
namespace {
void collectFromMenu(QMenu* menu, const QString& topTitle,
                     const QHash<QAction*, QString>& idByAction,
                     const QSet<QMenu*>& excludeMenus,
                     const QSet<QAction*>& excludeActions,
                     QList<PaletteCommand>& out) {
    const auto actions = menu->actions();
    for (QAction* a : actions) {
        if (a->isSeparator()) continue;
        if (excludeActions.contains(a)) continue;
        if (QMenu* sub = a->menu()) {
            if (excludeMenus.contains(sub)) continue;
            collectFromMenu(sub, topTitle, idByAction, excludeMenus, excludeActions, out);
            continue;   // 子菜单父项本身不作命令
        }
        PaletteCommand c;
        c.title = cleanCommandTitle(a->text());
        if (c.title.isEmpty()) continue;
        const auto it = idByAction.constFind(a);
        c.id = (it != idByAction.constEnd())
                   ? it.value()
                   : QStringLiteral("builtin/%1/%2").arg(topTitle, c.title);
        c.category = mapCategory(c.id, topTitle);
        c.shortcut = a->shortcut().toString(QKeySequence::NativeText);
        c.enabled  = a->isEnabled();
        c.action   = a;
        out.append(c);
    }
}
}  // namespace

QList<PaletteCommand> collectCommandsFromMenuBar(
    QMenuBar* bar,
    const QHash<QAction*, QString>& idByAction,
    const QSet<QMenu*>& excludeMenus,
    const QSet<QAction*>& excludeActions) {
    QList<PaletteCommand> out;
    if (!bar) return out;
    const auto tops = bar->actions();
    for (QAction* topAct : tops) {
        QMenu* top = topAct->menu();
        if (!top || excludeMenus.contains(top)) continue;
        const QString topTitle = cleanCommandTitle(topAct->text());
        collectFromMenu(top, topTitle, idByAction, excludeMenus, excludeActions, out);
    }
    return out;
}
```

- [ ] **Step 5: 跑测试，确认通过**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CommandPalette --output-on-failure`
Expected: PASS（6 用例）。

- [ ] **Step 6: Commit**

```bash
git add ui/src/CommandPaletteModel.h ui/src/CommandPaletteModel.cpp tests/CommandPaletteTest.cpp
git commit -m "feat(palette): 菜单栏 QAction 树投影为命令目录（排除分隔符/子菜单/最近文件/自身）"
```

---

## Task 3: CommandPalette 视图 — 构造 + setCommands + 空查询分组 + delegate + 主题

**Files:**
- Create: `ui/src/CommandPalette.h`
- Create: `ui/src/CommandPalette.cpp`
- Modify: `ui/CMakeLists.txt`
- Modify: `tests/CMakeLists.txt`（把 `CommandPalette.cpp` 编入 `tCommandPalette`）
- Modify: `tests/CommandPaletteTest.cpp`（加视图用例）

- [ ] **Step 1: 写头文件**

Create `ui/src/CommandPalette.h`:

```cpp
#pragma once

#include "CommandPaletteModel.h"

#include <QColor>
#include <QList>
#include <QStringList>
#include <QWidget>

class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

// 看图态命令面板浮层：MainWindow 的子控件，覆盖整窗 + scrim。内部类（非导出）。
class CommandPalette : public QWidget {
    Q_OBJECT
public:
    explicit CommandPalette(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);

    void setCommands(const QList<PaletteCommand>& cmds);
    void setRecentIds(const QStringList& ids);
    void popup();   // 取主题色 → 覆盖整窗 → 清空查询 → 重建 → 显示 → 聚焦搜索

    // ---- 测试钩子 ----
    int     rowCountForTest() const;          // 列表总行数（含分组头）
    int     commandRowCountForTest() const;   // 可选命令行数
    QString currentTitleForTest() const;      // 当前选中命令标题（无则 ""）
    void    setQueryForTest(const QString& q);
    bool    activateCurrentForTest();         // 执行当前；有命令触发返回 true

signals:
    void commandExecuted(const QString& id);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;

private:
    void rebuild();
    void applyTheme();
    void positionPanel();
    void moveSelection(int dir);
    void selectFirstCommand();
    void executeCurrent();
    void dismiss();

    janus::core::ICoreContext* m_ctx = nullptr;
    QFrame*      m_panel  = nullptr;
    QLineEdit*   m_search = nullptr;
    QListWidget* m_list   = nullptr;
    QLabel*      m_count  = nullptr;

    QList<PaletteCommand> m_commands;
    QStringList           m_recentIds;
    QColor                m_scrim;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 写实现**

Create `ui/src/CommandPalette.cpp`:

```cpp
#include "CommandPalette.h"

#include "janus/core/ICoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QAction>
#include <QApplication>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
enum Roles {
    IsHeaderRole = Qt::UserRole + 1,
    TitleRole,
    ShortcutRole,
    MatchStartRole,
    MatchLenRole,
    CmdIndexRole,
};

// delegate 取色（applyTheme 写入 list 的动态属性 / 直接持指针）。
struct PaletteColors {
    QColor text       = QColor(0x20, 0x22, 0x26);
    QColor textFaint  = QColor(0x8a, 0x8f, 0x98);
    QColor accent     = QColor(0x1c, 0xa2, 0xc3);
    QColor accentSoft = QColor(0xe4, 0xf3, 0xf7);
    QColor onAccent   = QColor(0xff, 0xff, 0xff);
    QColor sunken     = QColor(0xf1, 0xf2, 0xf4);
    QColor hairline   = QColor(0xe2, 0xe4, 0xe8);
};

class RowDelegate : public QStyledItemDelegate {
public:
    explicit RowDelegate(const PaletteColors* c, QObject* p = nullptr)
        : QStyledItemDelegate(p), m_c(c) {}

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& idx) const override {
        return idx.data(IsHeaderRole).toBool() ? QSize(0, 28) : QSize(0, 44);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        const PaletteColors& c = *m_c;
        const QRect r = opt.rect;
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);

        if (idx.data(IsHeaderRole).toBool()) {
            p->setPen(c.textFaint);
            QFont f = opt.font; f.setBold(true); f.setPointSizeF(f.pointSizeF() * 0.82);
            p->setFont(f);
            p->drawText(r.adjusted(14, 0, -12, 0), Qt::AlignVCenter | Qt::AlignLeft,
                        idx.data(Qt::DisplayRole).toString());
            p->restore();
            return;
        }

        const bool sel      = opt.state & QStyle::State_Selected;
        const bool disabled = !(idx.flags() & Qt::ItemIsEnabled);

        if (sel) {
            QRectF bg = r.adjusted(6, 3, -6, -3);
            p->setPen(Qt::NoPen); p->setBrush(c.accentSoft);
            p->drawRoundedRect(bg, 6, 6);
            p->setBrush(c.accent);
            p->drawRoundedRect(QRectF(r.left(), r.top() + 7, 3, r.height() - 14), 1.5, 1.5);
        }

        // 图标块
        const QRect tile(r.left() + 14, r.center().y() - 15, 30, 30);
        p->setPen(QPen(c.hairline, 1));
        p->setBrush(sel ? c.accent : c.sunken);
        p->drawRoundedRect(tile, 6, 6);
        const QIcon ic = qvariant_cast<QIcon>(idx.data(Qt::DecorationRole));
        if (!ic.isNull())
            ic.paint(p, tile.adjusted(6, 6, -6, -6), Qt::AlignCenter,
                     disabled ? QIcon::Disabled : QIcon::Normal);

        // 标题（命中高亮）
        const QString title = idx.data(TitleRole).toString();
        const int ms = idx.data(MatchStartRole).toInt();
        const int ml = idx.data(MatchLenRole).toInt();
        const int textLeft = tile.right() + 12;
        const QString sc = idx.data(ShortcutRole).toString();

        QFontMetrics fm(opt.font);
        int rightReserve = 14;
        QRect scRect;
        if (!sc.isEmpty()) {
            const int sw = fm.horizontalAdvance(sc) + 16;
            scRect = QRect(r.right() - 12 - sw, r.center().y() - 11, sw, 22);
            rightReserve = sw + 22;
        }
        const QRect titleRect(textLeft, r.top(), r.right() - textLeft - rightReserve, r.height());

        const QColor base = disabled ? c.textFaint : (sel ? c.accent : c.text);
        p->setFont(opt.font);
        if (ml > 0 && ms >= 0 && ms + ml <= title.size()) {
            int x = titleRect.left();
            const int y = titleRect.center().y() + fm.ascent() / 2 - 1;
            auto draw = [&](const QString& s, const QColor& col) {
                p->setPen(col); p->drawText(x, y, s); x += fm.horizontalAdvance(s);
            };
            draw(title.left(ms), base);
            draw(title.mid(ms, ml), c.accent);
            draw(title.mid(ms + ml), base);
        } else {
            p->setPen(base);
            p->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                        fm.elidedText(title, Qt::ElideRight, titleRect.width()));
        }

        // 快捷键 kbd
        if (!sc.isEmpty()) {
            p->setPen(QPen(c.hairline, 1));
            p->setBrush(c.sunken);
            p->drawRoundedRect(scRect, 4, 4);
            p->setPen(c.textFaint);
            p->drawText(scRect, Qt::AlignCenter, sc);
        }
        p->restore();
    }

private:
    const PaletteColors* m_c;
};

PaletteColors g_colors;   // 单例色板（仅主线程读写；非计数 static，跨模块安全）
}  // namespace

CommandPalette::CommandPalette(janus::core::ICoreContext* ctx, QWidget* parent)
    : QWidget(parent), m_ctx(ctx) {
    setObjectName(QStringLiteral("commandPalette"));
    hide();

    m_panel = new QFrame(this);
    m_panel->setObjectName(QStringLiteral("cmdPalettePanel"));

    m_search = new QLineEdit(m_panel);
    m_search->setObjectName(QStringLiteral("cmdPaletteSearch"));
    m_search->setPlaceholderText(QStringLiteral("搜索命令…"));
    m_search->setClearButtonEnabled(true);

    m_list = new QListWidget(m_panel);
    m_list->setObjectName(QStringLiteral("cmdPaletteList"));
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setUniformItemSizes(false);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setItemDelegate(new RowDelegate(&g_colors, m_list));

    m_count = new QLabel(m_panel);
    m_count->setObjectName(QStringLiteral("cmdPaletteCount"));

    auto* lay = new QVBoxLayout(m_panel);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(m_search);
    lay->addWidget(m_list, 1);
    lay->addWidget(m_count);

    auto* shadow = new QGraphicsDropShadowEffect(m_panel);
    shadow->setBlurRadius(40); shadow->setOffset(0, 12);
    shadow->setColor(QColor(0, 0, 0, 90));
    m_panel->setGraphicsEffect(shadow);

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString&) { rebuild(); });
    connect(m_list, &QListWidget::itemClicked, this, [this](QListWidgetItem*) { executeCurrent(); });

    m_search->installEventFilter(this);
    if (parent) parent->installEventFilter(this);

    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (!isVisible() || !now) return;
        if (now == this || isAncestorOf(now)) return;
        dismiss();
    });
}

void CommandPalette::setCommands(const QList<PaletteCommand>& cmds) { m_commands = cmds; }
void CommandPalette::setRecentIds(const QStringList& ids)           { m_recentIds = ids; }

void CommandPalette::popup() {
    if (parentWidget()) setGeometry(parentWidget()->rect());
    applyTheme();
    m_search->blockSignals(true);
    m_search->clear();
    m_search->blockSignals(false);
    rebuild();
    show();
    raise();
    positionPanel();
    m_search->setFocus();
}

void CommandPalette::applyTheme() {
    using janus::plugin::IThemeService;
    using janus::plugin::ThemeToken;
    auto* ts = (m_ctx && m_ctx->services())
                   ? m_ctx->services()->get<IThemeService>() : nullptr;
    if (ts) {
        auto C = [&](ThemeToken t) { return ts->color(t); };
        g_colors.text       = C(ThemeToken::Text);
        g_colors.textFaint  = C(ThemeToken::TextFaint);
        g_colors.accent     = C(ThemeToken::AccentCyan);
        g_colors.accentSoft = C(ThemeToken::AccentCyanSoft);
        g_colors.onAccent   = C(ThemeToken::TextOnAccent);
        g_colors.sunken     = C(ThemeToken::SurfaceSunken);
        g_colors.hairline   = C(ThemeToken::Hairline);
        const QColor raised = C(ThemeToken::SurfaceRaised);
        const QColor stage  = C(ThemeToken::StageEdge);
        m_scrim = QColor(stage.red(), stage.green(), stage.blue(), 150);
        m_panel->setStyleSheet(QStringLiteral(
            "#cmdPalettePanel{background:%1;border:1px solid %2;border-radius:14px;}"
            "#cmdPaletteSearch{border:none;border-bottom:1px solid %2;border-radius:0;"
            "background:transparent;padding:14px 16px;font-size:18px;}"
            "#cmdPaletteList{background:transparent;border:none;}"
            "#cmdPaletteCount{color:%3;border-top:1px solid %2;padding:8px 16px;}")
            .arg(raised.name(), g_colors.hairline.name(), g_colors.textFaint.name()));
    } else {
        m_scrim = QColor(0, 0, 0, 110);
    }
}

void CommandPalette::positionPanel() {
    const int w = qBound(280, qMin(660, width() - 48), qMax(280, width() - 16));
    const int maxH = qMax(200, qMin(560, height() - 140));
    m_panel->setFixedWidth(w);
    m_panel->setMaximumHeight(maxH);
    m_panel->adjustSize();
    const int h = qMin(maxH, m_panel->height());
    m_panel->setGeometry((width() - w) / 2, 88, w, h);
}

void CommandPalette::resizeEvent(QResizeEvent*) { if (isVisible()) positionPanel(); }

void CommandPalette::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), m_scrim);
}

void CommandPalette::mousePressEvent(QMouseEvent* e) {
    if (m_panel && !m_panel->geometry().contains(e->pos())) dismiss();
    else QWidget::mousePressEvent(e);
}

void CommandPalette::dismiss() { hide(); }

namespace {
QListWidgetItem* makeHeader(const QString& title) {
    auto* it = new QListWidgetItem(title);
    it->setData(IsHeaderRole, true);
    it->setFlags(Qt::NoItemFlags);
    return it;
}
QListWidgetItem* makeRow(const PaletteCommand& c, int cmdIndex, int matchStart, int matchLen) {
    auto* it = new QListWidgetItem();
    it->setData(IsHeaderRole, false);
    it->setData(TitleRole, c.title);
    it->setData(ShortcutRole, c.shortcut);
    it->setData(MatchStartRole, matchStart);
    it->setData(MatchLenRole, matchLen);
    it->setData(CmdIndexRole, cmdIndex);
    if (c.action && !c.action->icon().isNull()) it->setData(Qt::DecorationRole, c.action->icon());
    it->setFlags(c.enabled ? (Qt::ItemIsEnabled | Qt::ItemIsSelectable) : Qt::NoItemFlags);
    return it;
}
}  // namespace

void CommandPalette::rebuild() {
    m_list->clear();
    const QString q = m_search->text().trimmed();

    if (q.isEmpty()) {
        // 最近执行
        QList<PaletteCommand> recent;
        for (const QString& id : m_recentIds)
            for (const auto& c : m_commands)
                if (c.id == id) { recent.append(c); break; }
        if (!recent.isEmpty()) {
            m_list->addItem(makeHeader(QStringLiteral("最近执行")));
            for (const auto& c : recent) {
                const int idx = m_commands.indexOf(c);
                m_list->addItem(makeRow(c, idx, -1, 0));
            }
        }
        // 其余按固定分类序
        static const char* kOrder[] = {"文件", "视图", "几何变换", "调整",
                                        "标注 · 修饰", "工具", "设置", "插件", "帮助"};
        for (const char* catC : kOrder) {
            const QString cat = QString::fromUtf8(catC);
            bool head = false;
            for (int i = 0; i < m_commands.size(); ++i) {
                if (m_commands[i].category != cat) continue;
                if (!head) { m_list->addItem(makeHeader(cat)); head = true; }
                m_list->addItem(makeRow(m_commands[i], i, -1, 0));
            }
        }
        // 兜底：未列入 kOrder 的分类
        for (int i = 0; i < m_commands.size(); ++i) {
            const QString& cat = m_commands[i].category;
            bool known = false;
            for (const char* k : kOrder) if (cat == QString::fromUtf8(k)) { known = true; break; }
            if (known) continue;
            m_list->addItem(makeRow(m_commands[i], i, -1, 0));
        }
    } else {
        const auto ranked = rankCommands(q, m_commands);
        if (ranked.isEmpty()) {
            auto* empty = makeHeader(QStringLiteral("没有匹配「%1」的命令").arg(q));
            m_list->addItem(empty);
        } else {
            m_list->addItem(makeHeader(QStringLiteral("命令结果")));
            const QString ql = q.toLower();
            for (const auto& c : ranked) {
                const int idx = m_commands.indexOf(c);
                const int ms = c.title.toLower().indexOf(ql);
                m_list->addItem(makeRow(c, idx, ms, ms >= 0 ? ql.size() : 0));
            }
        }
    }

    selectFirstCommand();
    int cmdRows = 0;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable) ++cmdRows;
    m_count->setText(QStringLiteral("%1 条命令").arg(cmdRows));
}

void CommandPalette::selectFirstCommand() {
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable) {
            m_list->setCurrentRow(i);
            return;
        }
    m_list->setCurrentRow(-1);
}

void CommandPalette::moveSelection(int dir) {
    const int n = m_list->count();
    if (n == 0) return;
    int cur = m_list->currentRow();
    if (cur < 0) cur = dir > 0 ? -1 : 0;
    for (int step = 0; step < n; ++step) {
        cur = (cur + dir + n) % n;
        if (m_list->item(cur)->flags() & Qt::ItemIsSelectable) {
            m_list->setCurrentRow(cur);
            return;
        }
    }
}

void CommandPalette::executeCurrent() {
    auto* it = m_list->currentItem();
    if (!it || !(it->flags() & Qt::ItemIsSelectable)) return;
    const int idx = it->data(CmdIndexRole).toInt();
    if (idx < 0 || idx >= m_commands.size()) return;
    const PaletteCommand c = m_commands.at(idx);
    if (!c.enabled) return;
    dismiss();
    emit commandExecuted(c.id);
    if (c.action) c.action->trigger();
}

bool CommandPalette::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_search && event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        switch (ke->key()) {
            case Qt::Key_Down:     moveSelection(1);  return true;
            case Qt::Key_Up:       moveSelection(-1); return true;
            case Qt::Key_PageDown: for (int i = 0; i < 6; ++i) moveSelection(1);  return true;
            case Qt::Key_PageUp:   for (int i = 0; i < 6; ++i) moveSelection(-1); return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:    executeCurrent(); return true;
            case Qt::Key_Escape:   dismiss();        return true;
            default: break;
        }
    }
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible()) {
        setGeometry(parentWidget()->rect());
        positionPanel();
    }
    return QWidget::eventFilter(watched, event);
}

// ---- 测试钩子 ----
int CommandPalette::rowCountForTest() const { return m_list->count(); }
int CommandPalette::commandRowCountForTest() const {
    int n = 0;
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->flags() & Qt::ItemIsSelectable) ++n;
    return n;
}
QString CommandPalette::currentTitleForTest() const {
    auto* it = m_list->currentItem();
    return (it && (it->flags() & Qt::ItemIsSelectable)) ? it->data(TitleRole).toString() : QString();
}
void CommandPalette::setQueryForTest(const QString& q) { m_search->setText(q); }
bool CommandPalette::activateCurrentForTest() {
    auto* it = m_list->currentItem();
    if (!it || !(it->flags() & Qt::ItemIsSelectable)) return false;
    executeCurrent();
    return true;
}

}  // namespace janus::ui
```

> 注：`g_colors` 是 const-after-init 的单例色板（只在主线程 applyTheme 写、paint 读，瞬时浮层无并发）——非「自增计数器」类可变 static，不触发内存记录的跨模块 static 计数器坑。delegate 通过指针共享它。

- [ ] **Step 3: 加入 ui 构建**

In `ui/CMakeLists.txt` `_sources`, after `src/SettingsDialog.h` (line ~20) add:

```cmake
    src/CommandPalette.cpp
    src/CommandPalette.h
    src/CommandPaletteModel.cpp
    src/CommandPaletteModel.h
```

- [ ] **Step 4: 把视图源编入测试目标**

In `tests/CMakeLists.txt` `tCommandPalette` 的 `add_executable` 列表里追加（在 `CommandPaletteModel.h` 行后）：

```cmake
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/CommandPalette.h
```

- [ ] **Step 5: 写失败测试（视图：空查询分组 + 最近置顶）**

In `tests/CommandPaletteTest.cpp`, add includes:

```cpp
#include "CommandPalette.h"
#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"
```

加一个最小 FakeThemeService（仿 SettingsDialogTest）与用例：

```cpp
namespace {
class FakeTheme : public janus::plugin::IThemeService {
public:
    janus::plugin::ThemeMode   mode()   const override { return janus::plugin::ThemeMode::Light; }
    janus::plugin::ThemeAccent accent() const override { return janus::plugin::ThemeAccent::Viewer; }
    void setMode(janus::plugin::ThemeMode) override {}
    void setAccent(janus::plugin::ThemeAccent) override {}
    QColor color(janus::plugin::ThemeToken) const override { return QColor(0x40, 0x40, 0x40); }
};
PaletteCommand mk(const QString& id, const QString& title, const QString& cat, bool en = true) {
    PaletteCommand c; c.id = id; c.title = title; c.category = cat; c.enabled = en; return c;
}
}  // namespace
```

并在类内加用例（用成员构造 ctx）：

```cpp
    void view_emptyQueryGroupsAndRecent() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme;
        ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        CommandPalette pal(&ctx);
        QList<PaletteCommand> cmds{
            mk("builtin/文件/打开", QStringLiteral("打开"), QStringLiteral("文件")),
            mk("com.janus.color-adjust.dialog", QStringLiteral("调色"), QStringLiteral("调整")),
            mk("com.janus.geometry.rotate90", QStringLiteral("向右旋转"), QStringLiteral("几何变换")),
        };
        pal.setCommands(cmds);
        pal.setRecentIds({QStringLiteral("com.janus.color-adjust.dialog")});
        pal.popup();

        QCOMPARE(pal.commandRowCountForTest(), 4);   // 最近(1) + 文件(1)+几何(1)+调整(1)
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("调色"));  // 最近置顶 → 首个可选
        QVERIFY(pal.rowCountForTest() > 4);          // 含分组头
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }
```

- [ ] **Step 6: 跑测试，确认失败**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette`
Expected: FAIL（首次可能链接错误直至 Step 2/3/4 完成；若代码已就位则该用例红/绿）。先确认能编译再看断言。

- [ ] **Step 7: 跑测试，确认通过**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CommandPalette --output-on-failure`
Expected: PASS（7 用例）。

- [ ] **Step 8: Commit**

```bash
git add ui/src/CommandPalette.h ui/src/CommandPalette.cpp ui/CMakeLists.txt tests/CMakeLists.txt tests/CommandPaletteTest.cpp
git commit -m "feat(palette): 命令面板浮层视图（scrim+面板+分组列表+自绘行+主题取色）"
```

---

## Task 4: 搜索过滤 + 命中高亮 + 键盘跳过禁用 + 执行信号

**Files:**
- Modify: `tests/CommandPaletteTest.cpp`（加用例；实现已在 Task 3 落地，这里以测试锁定行为）

> Task 3 的实现已含过滤/高亮/导航/执行。本任务用测试钉死「过滤」「禁用跳过」「执行触发 QAction + 发信号」三条行为；若测试暴露缺陷则回 Task 3 修实现。

- [ ] **Step 1: 写测试**

In `tests/CommandPaletteTest.cpp` add includes:

```cpp
#include <QAction>
#include <QSignalSpy>
```

加用例：

```cpp
    void view_queryFiltersAndHighlights() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme; ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        CommandPalette pal(&ctx);
        pal.setCommands({
            mk("a", QStringLiteral("调色"), QStringLiteral("调整")),
            mk("b", QStringLiteral("裁剪"), QStringLiteral("几何变换")),
        });
        pal.popup();
        pal.setQueryForTest(QStringLiteral("调"));
        QCOMPARE(pal.commandRowCountForTest(), 1);
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("调色"));
        pal.setQueryForTest(QStringLiteral("zzz"));
        QCOMPARE(pal.commandRowCountForTest(), 0);   // 空态
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }

    void view_disabledSkippedAndExecuteFires() {
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Palette"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        FakeTheme theme; ctx.services()->registerService<janus::plugin::IThemeService>(&theme);

        QAction act(QStringLiteral("调色"));
        int fired = 0;
        QObject::connect(&act, &QAction::triggered, [&fired] { ++fired; });

        PaletteCommand enabled = mk("a", QStringLiteral("调色"), QStringLiteral("调整"), true);
        enabled.action = &act;
        PaletteCommand disabled = mk("b", QStringLiteral("属性"), QStringLiteral("文件"), false);

        CommandPalette pal(&ctx);
        pal.setCommands({disabled, enabled});   // disabled 在前，验证首选跳到 enabled
        pal.popup();
        QCOMPARE(pal.currentTitleForTest(), QStringLiteral("调色"));   // 禁用项被跳过

        QSignalSpy spy(&pal, &CommandPalette::commandExecuted);
        QVERIFY(pal.activateCurrentForTest());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().toString(), QStringLiteral("a"));
        QCOMPARE(fired, 1);                       // 底层 QAction 被 trigger
        QVERIFY(!pal.isVisible());                // 执行后关闭
        ctx.services()->unregisterService<janus::plugin::IThemeService>();
    }
```

- [ ] **Step 2: 跑测试，确认通过（或暴露缺陷）**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tCommandPalette` 然后
`ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R CommandPalette --output-on-failure`
Expected: PASS（9 用例）。若 `view_disabledSkippedAndExecuteFires` 失败，回 Task 3 检查 `selectFirstCommand`/`executeCurrent`。

- [ ] **Step 3: Commit**

```bash
git add tests/CommandPaletteTest.cpp
git commit -m "test(palette): 锁定搜索过滤/命中高亮/禁用跳过/执行触发 QAction 行为"
```

---

## Task 5: MainWindow 接线 — Ctrl+K / 菜单项 / 命令目录 / MRU / 几何

**Files:**
- Modify: `ui/include/janus/ui/MainWindow.h`
- Modify: `ui/src/MainWindow.cpp`

- [ ] **Step 1: 头文件加声明**

In `ui/include/janus/ui/MainWindow.h`：
前向声明区（`class CommandPalette;` 已在 `namespace janus::ui` 内其他类旁，找 `class ImageView;` 处）追加：

```cpp
class CommandPalette;
```

`private slots:` 区加：

```cpp
    void onCommandPalette();   // Ctrl+K：唤出命令面板
```

`private:` 方法区（`buildMenus()` 旁）加：

```cpp
    void buildPaletteCommands();   // 实时遍历菜单栏 → 填充 m_palette
```

成员区（`QMenu* m_quickSaveMenu` 旁）加：

```cpp
    QMenu*          m_quickSaveDirMenu = nullptr;   // 排除出命令面板的「输出目录」子菜单
    QAction*        m_paletteAct       = nullptr;   // 命令面板自身（排除自列）
    CommandPalette* m_palette          = nullptr;   // 惰性创建
```

- [ ] **Step 2: 实现 — include + 菜单项 + 槽 + 目录 + 几何**

In `ui/src/MainWindow.cpp`：

(a) 顶部 include 区（`#include "SettingsDialog.h"` 后）加：

```cpp
#include "CommandPalette.h"
```

(b) `buildMenus()` 里把快速另存「输出目录」子菜单存成员：找
`auto* quickDirMenu = m_quickSaveMenu->addMenu(QStringLiteral("输出目录"));`
改为：

```cpp
    m_quickSaveDirMenu = m_quickSaveMenu->addMenu(QStringLiteral("输出目录"));
    auto* quickDirMenu = m_quickSaveDirMenu;
```

(c) `buildMenus()` 视图菜单末尾（`fsAct`（全屏）接线之后、函数内合适处）加命令面板入口：

```cpp
    m_viewMenu->addSeparator();
    m_paletteAct = m_viewMenu->addAction(QStringLiteral("命令面板..."));
    m_paletteAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_K));
    connect(m_paletteAct, &QAction::triggered, this, &MainWindow::onCommandPalette);
    addAction(m_paletteAct);   // 菜单未弹也生效（historyAct 先例）
```

(d) 在 `onSettings()` 实现之后追加两个方法：

```cpp
void MainWindow::buildPaletteCommands() {
    if (!m_palette) return;
    // 插件命令 QAction*→id 反向表
    QHash<QAction*, QString> idByAction;
    for (auto it = m_commandActions.constBegin(); it != m_commandActions.constEnd(); ++it)
        idByAction.insert(it.value(), it.key());
    QSet<QMenu*> exMenus;
    if (m_recentMenu)       exMenus.insert(m_recentMenu);
    if (m_quickSaveDirMenu) exMenus.insert(m_quickSaveDirMenu);
    QSet<QAction*> exActions;
    if (m_paletteAct) exActions.insert(m_paletteAct);
    m_palette->setCommands(
        collectCommandsFromMenuBar(menuBar(), idByAction, exMenus, exActions));
}

void MainWindow::onCommandPalette() {
    if (!m_ctx) return;
    if (!m_palette) {
        m_palette = new CommandPalette(m_ctx, this);
        connect(m_palette, &CommandPalette::commandExecuted, this, [this](const QString& id) {
            auto* cfg = m_ctx ? m_ctx->config() : nullptr;
            if (!cfg) return;
            QStringList mru = cfg->get(QStringLiteral("ui/palette/recentIds"), QStringList{})
                                  .toStringList();
            cfg->set(QStringLiteral("ui/palette/recentIds"), pushRecent(mru, id, 8));
        });
    }
    buildPaletteCommands();
    auto* cfg = m_ctx->config();
    const QStringList mru = cfg
        ? cfg->get(QStringLiteral("ui/palette/recentIds"), QStringList{}).toStringList()
        : QStringList{};
    m_palette->setRecentIds(mru);
    m_palette->popup();
}
```

> `collectCommandsFromMenuBar` / `pushRecent` 来自 `CommandPalette.h`（含 `CommandPaletteModel.h`）。`ConfigStore::get` 必须带默认值（见 [[janus-build-verify]]）。

- [ ] **Step 3: 构建全量，确认编译通过**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Expected: 成功（良性 `'pwsh.exe' is not recognized` 非致命）。

- [ ] **Step 4: 跑全量测试，确认无回归**

Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（含 `CommandPalette` 与既有 E2E）。

- [ ] **Step 5: Commit**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(palette): MainWindow 接入命令面板（Ctrl+K + 视图菜单 + 实时命令目录 + MRU 持久化）"
```

---

## Task 6: PRD 进度更新 + 收尾

**Files:**
- Modify: `docs/PRD-产品需求文档.md`

- [ ] **Step 1: §7.2 切片表加一行**

在 `docs/PRD-产品需求文档.md` §7.2「已落地切片」表末尾（最近的 UI 切片之后）追加一行（沿用既有格式与 ✅）：

```markdown
| 切片 NN — 命令面板（UI chrome） | CommandPalette 浮层（Ctrl+K 唤出）：实时遍历菜单栏 QAction 作单一命令源（内置+插件统一覆盖）+ id 前缀混合分类 + 模糊搜索/命中高亮 + 键盘导航 + 最近执行 MRU 持久化 + 自带主题取色；纯逻辑（打分/排序/分类/MRU/菜单投影）单测覆盖 | ✅ |
```

> 实际切片号 NN 取表中现有最大号 +1；若无统一编号则省略号段，仅留「命令面板（UI chrome）」标题。

- [ ] **Step 2: line-226 状态注（如适用）**

若 §7 line-226 附近的「当前状态」注记列举了 UI chrome 进展（主题/设置/浏览窗），在其后补「命令面板（Ctrl+K）已落地」。若该注仅讲插件 Tier 进度则跳过此步（命令面板非插件）。

- [ ] **Step 3: Commit**

```bash
git add docs/PRD-产品需求文档.md
git commit -m "docs(palette): PRD §7.2 记录命令面板切片（Ctrl+K 命令检索 + MRU）"
```

---

## Self-Review（计划作者）

**Spec coverage：**
- 命令源=实时菜单遍历 + 混合分类 → Task 2（`collectCommandsFromMenuBar`）+ Task 1（`mapCategory`）+ Task 5（`buildPaletteCommands` 组装 idByAction/exclude）。✅
- 模糊搜索 + 命中高亮 → Task 1（`fuzzyScore`/`rankCommands`）+ Task 3/4（`rebuild` 高亮 + delegate）。✅
- 最近执行 MRU 持久化 → Task 1（`pushRecent`）+ Task 3（空查询置顶）+ Task 5（config `ui/palette/recentIds` 读写）。✅
- 键盘导航（↑↓/PgUp·Dn/Enter/Esc，跳过头/禁用）→ Task 3（`moveSelection`/eventFilter）+ Task 4（测试锁定）。✅
- 触发与生命周期（Ctrl+K/Esc/scrim/失焦/执行后关闭）→ Task 3（dismiss/focusChanged/mousePress）+ Task 5（Ctrl+K 动作）。✅
- 自带主题（不改 core QSS）→ Task 3（`applyTheme` 读 IThemeService + delegate 色板）。✅
- 排除项（分隔符/子菜单/最近文件/快速另存输出目录/自身）→ Task 2（exclude 参数）+ Task 5（exMenus/exActions 填充，含 `m_quickSaveDirMenu` 成员化）。✅
- 测试切分（纯逻辑 + 视图公共 API 驱动）→ Task 1/2（纯逻辑）+ Task 3/4（视图，`...ForTest` 钩子，offscreen）。✅

**Placeholder scan：** 无 TBD；唯一占位是 Task 6 的切片号 NN（已说明取现最大号 +1），属文档编号非代码。

**Type consistency：** `PaletteCommand` 字段贯穿一致；`dismiss()`（非 `close_`）全程统一；`collectCommandsFromMenuBar`/`pushRecent`/`mapCategory`/`rankCommands` 签名在声明、实现、调用、测试一致；roles 枚举仅 `.cpp` 内部用；config 键 `ui/palette/recentIds` 在 Task 5 读写一致。

**已知风险/缓解：**
- delegate 自绘字体在 offscreen 可能无字形（见 [[janus-ui-test-constraints]]）——测试只断言行数/选中/信号/触发，不断言像素，规避。
- `g_colors` 单例 static：const-after-init、仅主线程、瞬时浮层，非计数器型，跨模块（DLL+test 各一份）互不影响行为。
- MainWindow 级唤出/快捷键未写自动化 E2E（构造 MainWindow 需全 ctx+pluginManager）——以全量构建 + 全量 ctest 无回归 + codex 审核兜底；风险逻辑已在 tCommandPalette 覆盖。
