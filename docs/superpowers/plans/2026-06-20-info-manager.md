# 信息与管理对话框三屏合并 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把 `ImagePropertiesDialog` / `RecentHistoryDialog` / `PluginManagerDialog` 三个内核对话框合并为单一 `InfoManagerDialog`（左轨 + 堆叠三页），分组逻辑抽成可测纯函数 `InfoManagerModel`。

**Architecture:** 先建纯函数层 `InfoManagerModel`（属性分组 / 历史分桶 / 插件分 tier，离线可测，无 I/O），再建薄视图 `InfoManagerDialog`（`QListWidget` 轨 + `QStackedWidget` 三页，复用既有 `HistogramView`），最后 `MainWindow` 三处菜单改为打开统一对话框并删除旧三类。每页/每函数独立 TDD，离屏 QPA。

**Tech Stack:** Qt 6.10 Widgets（C++20，MSVC）、QtTest、CMake（`build/vs-x64-opencv`）。设计源 `design_handoff_januspic/JanusPic 信息与管理对话框.html` + `info.js`；spec：`docs/superpowers/specs/2026-06-20-info-manager-design.md`。

---

## 文件结构

| 文件 | 职责 |
|---|---|
| `ui/src/InfoManagerModel.h/.cpp`（新） | 纯函数 + 数据结构：`groupImageProperties`/`deriveTags`/`formatFileSize`/`historyBucketOf`/`groupRecent`/`groupPluginsByTier`/`pluginStateText` |
| `ui/src/InfoManagerDialog.h/.cpp`（新） | `QDialog`：左轨 + 堆叠三页；属性/历史/插件页装配；`openRequested`/`clearHistoryRequested` 信号 |
| `tests/InfoManagerModelTest.cpp`（新） | `tInfoManagerModel`：纯函数单测（appless） |
| `tests/InfoManagerDialogTest.cpp`（新） | `tInfoManagerDialog`：控件单测（offscreen，含 `FakePluginManager`） |
| `ui/src/MainWindow.cpp` `ui/include/janus/ui/MainWindow.h`（改） | `openInfoManager` + 三槽改造 |
| `ui/CMakeLists.txt`（改） | `_sources` 增二删六 |
| `tests/CMakeLists.txt`（改） | 注册二、删二旧 |
| `ui/src/{ImagePropertiesDialog,RecentHistoryDialog,PluginManagerDialog}.{h,cpp}` + 二旧测试（删） | 合并后移除（`ImageHistogram.{h,cpp}` 保留复用） |

---

## Task 1: InfoManagerModel — 属性分组 + 标签 + 体积格式化

**Files:**
- Create: `ui/src/InfoManagerModel.h`, `ui/src/InfoManagerModel.cpp`
- Test: `tests/InfoManagerModelTest.cpp`
- Modify: `tests/CMakeLists.txt`, `ui/CMakeLists.txt`

- [ ] **Step 1: 写失败测试** `tests/InfoManagerModelTest.cpp`

```cpp
#include "InfoManagerModel.h"
#include <QtTest>

using namespace janus;

class InfoManagerModelTest : public QObject {
    Q_OBJECT
private slots:
    void groupProps_basicAlwaysPresent();
    void groupProps_exifGroups();
    void groupProps_emptyGroupsOmitted();
    void deriveTags_formatAndGps();
    void formatFileSize_units();
};

void InfoManagerModelTest::groupProps_basicAlwaysPresent() {
    core::ImageMetadata meta;   // 空
    const auto g = ui::groupImageProperties(QStringLiteral("a.jpg"), meta);
    QCOMPARE(g.size(), 1);
    QCOMPARE(g[0].title, QStringLiteral("基本"));
    QVERIFY(!g[0].rows.isEmpty());
    QCOMPARE(g[0].rows[0].key, QStringLiteral("文件名"));
    QCOMPARE(g[0].rows[0].value, QStringLiteral("a.jpg"));
}

void InfoManagerModelTest::groupProps_exifGroups() {
    core::ImageMetadata meta;
    meta.hasExif = true;
    meta.all.push_back({core::ExifGroup::Camera, 0x010F, QStringLiteral("Make"), QStringLiteral("SONY")});
    meta.all.push_back({core::ExifGroup::Gps, 0x0002, QStringLiteral("GPSLatitude"), QStringLiteral("60N")});
    const auto g = ui::groupImageProperties(QStringLiteral("a.jpg"), meta);
    QCOMPARE(g.first().title, QStringLiteral("基本"));
    QStringList titles; for (const auto& x : g) titles << x.title;
    QVERIFY(titles.contains(QStringLiteral("相机")));
    QVERIFY(titles.contains(QStringLiteral("GPS")));
    for (const auto& x : g)
        if (x.title == QStringLiteral("相机"))
            QCOMPARE(x.rows[0].key, QStringLiteral("相机制造商"));
}

void InfoManagerModelTest::groupProps_emptyGroupsOmitted() {
    core::ImageMetadata meta; meta.hasExif = true;
    meta.all.push_back({core::ExifGroup::Camera, 0x0110, QStringLiteral("Model"), QStringLiteral("A7")});
    const auto g = ui::groupImageProperties(QStringLiteral("a.jpg"), meta);
    QStringList titles; for (const auto& x : g) titles << x.title;
    QVERIFY(!titles.contains(QStringLiteral("镜头")));
    QVERIFY(!titles.contains(QStringLiteral("GPS")));
    QVERIFY(!titles.contains(QStringLiteral("杂项")));
}

void InfoManagerModelTest::deriveTags_formatAndGps() {
    core::ImageMetadata meta; meta.gpsLatitude = QStringLiteral("60N");
    const auto t = ui::deriveTags(meta, QStringLiteral("photo.JPG"));
    QVERIFY(t.contains(QStringLiteral("JPEG")));
    QVERIFY(t.contains(QStringLiteral("含 GPS")));
    core::ImageMetadata bare;
    const auto t2 = ui::deriveTags(bare, QStringLiteral("x.png"));
    QVERIFY(t2.contains(QStringLiteral("PNG")));
    QVERIFY(!t2.contains(QStringLiteral("含 GPS")));
}

void InfoManagerModelTest::formatFileSize_units() {
    QCOMPARE(ui::formatFileSize(512), QStringLiteral("512 B"));
    QCOMPARE(ui::formatFileSize(1536), QStringLiteral("1.5 KB"));
    QCOMPARE(ui::formatFileSize(4009754), QStringLiteral("3.8 MB"));
}

QTEST_APPLESS_MAIN(InfoManagerModelTest)
#include "InfoManagerModelTest.moc"
```

- [ ] **Step 2: 写 `InfoManagerModel.h`（完整头，含本任务用到的属性/标签/体积声明；历史/插件结构在 Task 2/3 追加）**

```cpp
#pragma once

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

namespace janus::ui {

// ---- 属性 ----
struct PropertyRow   { QString key; QString value; bool mono = false; };
struct PropertyGroup { QString title; QVector<PropertyRow> rows; };
// 「基本」组恒在且文件名为首行；其余按 ExifGroup 五组，空组不产出。
QVector<PropertyGroup> groupImageProperties(const QString& fileName,
                                            const janus::core::ImageMetadata& meta);
// 可派生标签：格式（扩展名大写，JPG→JPEG）+「含 GPS」。
QStringList deriveTags(const janus::core::ImageMetadata& meta, const QString& fileName);
// 字节 → "512 B" / "1.5 KB" / "3.8 MB" / "2.0 GB"（纯格式化）。
QString formatFileSize(qint64 bytes);

}  // namespace janus::ui
```

- [ ] **Step 3: 写 `InfoManagerModel.cpp`（属性/标签/体积实现 + 迁入的 `friendlyLabel`）**

```cpp
#include "InfoManagerModel.h"

#include <QFileInfo>

namespace janus::ui {

namespace {

// 自 ImagePropertiesDialog 迁入：已知 tag → 中文标签；GPS 与 IFD0 tag 号空间重叠，先按组判。
QString friendlyLabel(const janus::core::ExifEntryInfo& e) {
    using janus::core::ExifGroup;
    if (e.group == ExifGroup::Gps) {
        switch (e.tag) {
        case 0x0002: return QStringLiteral("GPS 纬度");
        case 0x0004: return QStringLiteral("GPS 经度");
        default:     return e.key;
        }
    }
    switch (e.tag) {
    case 0x010F: return QStringLiteral("相机制造商");
    case 0x0110: return QStringLiteral("相机型号");
    case 0x0112: return QStringLiteral("方向");
    case 0x0131: return QStringLiteral("软件");
    case 0x9003: return QStringLiteral("拍摄时间");
    case 0x829A: return QStringLiteral("曝光时间");
    case 0x829D: return QStringLiteral("光圈");
    case 0x8827: return QStringLiteral("ISO");
    case 0x920A: return QStringLiteral("焦距");
    case 0xA432: return QStringLiteral("镜头规格");
    case 0xA433: return QStringLiteral("镜头制造商");
    case 0xA434: return QStringLiteral("镜头型号");
    default:     return e.key;
    }
}

}  // namespace

QVector<PropertyGroup> groupImageProperties(const QString& fileName,
                                            const janus::core::ImageMetadata& meta) {
    using janus::core::ExifGroup;
    struct Section { ExifGroup group; const char16_t* title; };
    static constexpr Section kSections[] = {
        {ExifGroup::Basic,  u"基本"},
        {ExifGroup::Camera, u"相机"},
        {ExifGroup::Lens,   u"镜头"},
        {ExifGroup::Gps,    u"GPS"},
        {ExifGroup::Misc,   u"杂项"},
    };
    QVector<PropertyGroup> groups;
    for (const auto& sec : kSections) {
        PropertyGroup g;
        g.title = QString::fromUtf16(sec.title);
        if (sec.group == ExifGroup::Basic)
            g.rows.push_back({QStringLiteral("文件名"), fileName, false});
        if (!meta.isEmpty()) {
            for (const auto& e : meta.all) {
                if (e.group != sec.group) continue;
                g.rows.push_back({friendlyLabel(e), e.value, true});
            }
        }
        if (!g.rows.isEmpty())
            groups.push_back(g);
    }
    return groups;
}

QStringList deriveTags(const janus::core::ImageMetadata& meta, const QString& fileName) {
    QStringList tags;
    const QString suffix = QFileInfo(fileName).suffix().toUpper();
    if (!suffix.isEmpty())
        tags << (suffix == QStringLiteral("JPG") ? QStringLiteral("JPEG") : suffix);
    if (!meta.gpsLatitude.isEmpty() || !meta.gpsLongitude.isEmpty())
        tags << QStringLiteral("含 GPS");
    return tags;
}

QString formatFileSize(qint64 bytes) {
    constexpr double K = 1024.0;
    if (bytes < static_cast<qint64>(K)) return QStringLiteral("%1 B").arg(bytes);
    double v = bytes / K;
    if (v < K) return QStringLiteral("%1 KB").arg(v, 0, 'f', 1);
    v /= K;
    if (v < K) return QStringLiteral("%1 MB").arg(v, 0, 'f', 1);
    v /= K;
    return QStringLiteral("%1 GB").arg(v, 0, 'f', 1);
}

}  // namespace janus::ui
```

- [ ] **Step 4: 注册测试 + 入库源**

`tests/CMakeLists.txt` 末尾追加：
```cmake
# 信息与管理 · 纯函数模型（属性分组/历史分桶/插件分 tier）。
add_executable(tInfoManagerModel
    InfoManagerModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
)
target_include_directories(tInfoManagerModel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tInfoManagerModel PRIVATE
    janus::janus-core janus::janus-plugin-sdk Qt6::Test)
add_test(NAME InfoManagerModel COMMAND tInfoManagerModel)
set_tests_properties(InfoManagerModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

`ui/CMakeLists.txt` `_sources` 内（紧跟 `ImageHistogram.h` 之后）加：
```cmake
    src/InfoManagerModel.cpp
    src/InfoManagerModel.h
```

- [ ] **Step 5: 构建并跑（先看红再看绿）**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tInfoManagerModel`
（首次会自动 reconfigure 以拾取新 target）
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R InfoManagerModel --output-on-failure`
Expected: 5 用例 PASS（良性 `'pwsh.exe'` 非致命）。

- [ ] **Step 6: 提交**

```bash
git add ui/src/InfoManagerModel.h ui/src/InfoManagerModel.cpp tests/InfoManagerModelTest.cpp tests/CMakeLists.txt ui/CMakeLists.txt
git commit -m "feat(info): InfoManagerModel 属性分组/标签/体积格式化纯函数 + tInfoManagerModel"
```

---

## Task 2: InfoManagerModel — 历史分桶（4 桶）

**Files:** Modify `ui/src/InfoManagerModel.h/.cpp`, `tests/InfoManagerModelTest.cpp`

- [ ] **Step 1: 追加失败测试**（`InfoManagerModelTest` 私有槽 + 实现）

声明加：
```cpp
    void historyBucket_boundaries();
    void groupRecent_orderingAndSkip();
```
实现加：
```cpp
void InfoManagerModelTest::historyBucket_boundaries() {
    using ui::HistoryBucket;
    const QDate today(2026, 6, 20);
    auto at = [](int y, int m, int d) { return QDateTime(QDate(y, m, d), QTime(12, 0)); };
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 20), today), HistoryBucket::Today);
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 19), today), HistoryBucket::Yesterday);
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 17), today), HistoryBucket::ThisWeek);  // 3 天
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 12), today), HistoryBucket::Earlier);   // 8 天
    QCOMPARE(ui::historyBucketOf(QDateTime(), today), HistoryBucket::Earlier);       // 无效
    QCOMPARE(ui::historyBucketOf(at(2026, 6, 21), today), HistoryBucket::Today);     // 未来
}

void InfoManagerModelTest::groupRecent_orderingAndSkip() {
    const QDate today(2026, 6, 20);
    QList<core::RecentEntry> e;
    e.push_back({QStringLiteral("D:/a.jpg"), QDateTime(QDate(2026, 6, 20), QTime(14, 22))});
    e.push_back({QString(),                  QDateTime(QDate(2026, 6, 20), QTime(10, 0))});  // 空 path → 跳过
    e.push_back({QStringLiteral("D:/b.jpg"), QDateTime(QDate(2026, 6, 12), QTime(9, 0))});
    const auto g = ui::groupRecent(e, today);
    QCOMPARE(g.size(), 2);
    QCOMPARE(g[0].title, QStringLiteral("今天"));
    QCOMPARE(g[1].title, QStringLiteral("更早"));
    QCOMPARE(g[0].rows.size(), 1);
    QCOMPARE(g[0].rows[0].fileName, QStringLiteral("a.jpg"));
    QCOMPARE(g[0].rows[0].timeText, QStringLiteral("14:22"));
}
```

- [ ] **Step 2: `InfoManagerModel.h` 追加历史声明**（`// ---- 属性 ----` 块之后）

```cpp
// ---- 历史 ----
enum class HistoryBucket { Today, Yesterday, ThisWeek, Earlier };
struct HistoryRow   { QString path; QString fileName; QString timeText; };  // 纯：不含 size（widget 即时取）
struct HistoryGroup { HistoryBucket bucket; QString title; QVector<HistoryRow> rows; };
// 4 桶对齐设计：days<=0 今天 / ==1 昨天 / 2..7 本周 / 其余及无效 更早。
HistoryBucket historyBucketOf(const QDateTime& when, const QDate& today);
QVector<HistoryGroup> groupRecent(const QList<janus::core::RecentEntry>& entries, const QDate& today);
```

- [ ] **Step 3: `InfoManagerModel.cpp` 追加历史实现**（匿名命名空间内加 `histTimeText`，文件末尾命名空间内加两函数）

匿名命名空间内：
```cpp
QString histTimeText(const QDateTime& dt, HistoryBucket b) {
    if (!dt.isValid()) return {};
    switch (b) {
    case HistoryBucket::Today:
    case HistoryBucket::Yesterday: return dt.toString(QStringLiteral("HH:mm"));
    case HistoryBucket::ThisWeek:  return dt.toString(QStringLiteral("ddd HH:mm"));
    case HistoryBucket::Earlier:   return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    }
    return {};
}
```
命名空间内：
```cpp
HistoryBucket historyBucketOf(const QDateTime& when, const QDate& today) {
    if (!when.isValid()) return HistoryBucket::Earlier;
    const qint64 days = when.date().daysTo(today);
    if (days <= 0) return HistoryBucket::Today;       // 含异常未来
    if (days == 1) return HistoryBucket::Yesterday;
    if (days <= 7) return HistoryBucket::ThisWeek;
    return HistoryBucket::Earlier;
}

QVector<HistoryGroup> groupRecent(const QList<janus::core::RecentEntry>& entries,
                                  const QDate& today) {
    struct Def { HistoryBucket bucket; const char16_t* title; };
    static constexpr Def kDefs[] = {
        {HistoryBucket::Today,     u"今天"},
        {HistoryBucket::Yesterday, u"昨天"},
        {HistoryBucket::ThisWeek,  u"本周"},
        {HistoryBucket::Earlier,   u"更早"},
    };
    QVector<HistoryGroup> groups;
    for (const auto& def : kDefs) {
        HistoryGroup g;
        g.bucket = def.bucket;
        g.title = QString::fromUtf16(def.title);
        for (const auto& e : entries) {
            if (e.path.isEmpty()) continue;
            if (historyBucketOf(e.lastOpened, today) != def.bucket) continue;
            HistoryRow row;
            row.path = e.path;
            row.fileName = QFileInfo(e.path).fileName();
            row.timeText = histTimeText(e.lastOpened, def.bucket);
            g.rows.push_back(row);
        }
        if (!g.rows.isEmpty())
            groups.push_back(g);
    }
    return groups;
}
```

- [ ] **Step 4: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tInfoManagerModel`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R InfoManagerModel --output-on-failure`
Expected: 7 用例 PASS。

- [ ] **Step 5: 提交**

```bash
git add ui/src/InfoManagerModel.h ui/src/InfoManagerModel.cpp tests/InfoManagerModelTest.cpp
git commit -m "feat(info): InfoManagerModel 历史 4 桶分组（今天/昨天/本周/更早）"
```

---

## Task 3: InfoManagerModel — 插件分 tier

**Files:** Modify `ui/src/InfoManagerModel.h/.cpp`, `tests/InfoManagerModelTest.cpp`

- [ ] **Step 1: 追加失败测试**

声明加：
```cpp
    void groupPlugins_byTier();
    void pluginStateText_map();
```
实现加：
```cpp
void InfoManagerModelTest::groupPlugins_byTier() {
    QList<plugin::PluginEntry> e;
    plugin::PluginEntry a;
    a.metadata.id = QStringLiteral("P13"); a.metadata.name = QStringLiteral("调色");
    a.metadata.version = QStringLiteral("2.5.0"); a.metadata.tier = 1;
    a.enabled = true; a.state = plugin::PluginState::Active;
    plugin::PluginEntry b;
    b.metadata.id = QStringLiteral("P01"); b.metadata.name = QStringLiteral("排序");
    b.metadata.tier = 0; b.enabled = true; b.state = plugin::PluginState::Active;
    e << a << b;
    const auto g = ui::groupPluginsByTier(e);
    QCOMPARE(g.size(), 2);
    QCOMPARE(g[0].tier, 0);
    QCOMPARE(g[0].title, QStringLiteral("Tier 0"));
    QCOMPARE(g[0].rows[0].name, QStringLiteral("排序"));
    QCOMPARE(g[1].tier, 1);
    QCOMPARE(g[1].rows[0].id, QStringLiteral("P13"));
    QCOMPARE(g[1].rows[0].statusText, QStringLiteral("运行中"));
}

void InfoManagerModelTest::pluginStateText_map() {
    QCOMPARE(ui::pluginStateText(plugin::PluginState::Error), QStringLiteral("错误"));
    QCOMPARE(ui::pluginStateText(plugin::PluginState::Initialized), QStringLiteral("已启用"));
}
```

- [ ] **Step 2: `InfoManagerModel.h` 追加插件声明**

```cpp
// ---- 插件 ----
struct PluginRow {
    QString id, name, version, author, category, statusText, error, libraryPath;
    bool enabled = false;
};
struct PluginGroup { int tier = 0; QString title; QVector<PluginRow> rows; };
// 按 metadata.tier 升序分组（QMap 保证），组内保序；标题 "Tier N"。
QVector<PluginGroup> groupPluginsByTier(const QList<janus::plugin::PluginEntry>& entries);
// PluginState → 中文（自 PluginManagerDialog 迁入）。
QString pluginStateText(janus::plugin::PluginState state);
```

- [ ] **Step 3: `InfoManagerModel.cpp` 追加插件实现**（顶部加 `#include <QMap>`）

```cpp
QString pluginStateText(janus::plugin::PluginState state) {
    using janus::plugin::PluginState;
    switch (state) {
    case PluginState::Unloaded:    return QStringLiteral("未加载");
    case PluginState::Loaded:      return QStringLiteral("已加载");
    case PluginState::Initialized: return QStringLiteral("已启用");
    case PluginState::Active:      return QStringLiteral("运行中");
    case PluginState::Error:       return QStringLiteral("错误");
    }
    return QStringLiteral("未知");
}

QVector<PluginGroup> groupPluginsByTier(const QList<janus::plugin::PluginEntry>& entries) {
    QMap<int, PluginGroup> byTier;   // key 升序
    for (const auto& e : entries) {
        PluginGroup& g = byTier[e.metadata.tier];
        g.tier = e.metadata.tier;
        if (g.title.isEmpty())
            g.title = QStringLiteral("Tier %1").arg(e.metadata.tier);
        PluginRow row;
        row.id          = e.metadata.id;
        row.name        = e.metadata.name.isEmpty() ? e.metadata.id : e.metadata.name;
        row.version     = e.metadata.version;
        row.author      = e.metadata.author;
        row.category    = e.metadata.category;
        row.statusText  = pluginStateText(e.state);
        row.error       = e.error;
        row.libraryPath = e.libraryPath;
        row.enabled     = e.enabled;
        g.rows.push_back(row);
    }
    QVector<PluginGroup> groups;
    for (auto it = byTier.cbegin(); it != byTier.cend(); ++it)
        groups.push_back(it.value());
    return groups;
}
```

- [ ] **Step 4: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tInfoManagerModel`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R InfoManagerModel --output-on-failure`
Expected: 9 用例 PASS。

- [ ] **Step 5: 提交**

```bash
git add ui/src/InfoManagerModel.h ui/src/InfoManagerModel.cpp tests/InfoManagerModelTest.cpp
git commit -m "feat(info): InfoManagerModel 插件按 tier 分组 + 状态文本"
```

---

## Task 4: InfoManagerDialog — 容器 + 属性页（历史/插件页占位）

**Files:**
- Create: `ui/src/InfoManagerDialog.h`, `ui/src/InfoManagerDialog.cpp`, `tests/InfoManagerDialogTest.cpp`
- Modify: `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 写失败测试** `tests/InfoManagerDialogTest.cpp`（本任务 4 用例）

```cpp
#include "InfoManagerDialog.h"
#include "ImageHistogram.h"

#include <QtTest>
#include <QLabel>
#include <QListWidget>
#include <QStackedWidget>

using namespace janus;

class InfoManagerDialogTest : public QObject {
    Q_OBJECT
private slots:
    void initialPage_history();
    void rail_switchesStack();
    void properties_withImage();
    void properties_noImage();
};

void InfoManagerDialogTest::initialPage_history() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QStringLiteral("a.jpg"), meta, QImage(), {}, nullptr,
                              ui::InfoManagerDialog::Page::History);
    auto* stack = dlg.findChild<QStackedWidget*>(QStringLiteral("infoStack"));
    QVERIFY(stack);
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("infoHistoryPage"));
}

void InfoManagerDialogTest::rail_switchesStack() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QStringLiteral("a.jpg"), meta, QImage(), {}, nullptr,
                              ui::InfoManagerDialog::Page::Properties);
    auto* rail = dlg.findChild<QListWidget*>(QStringLiteral("infoRail"));
    auto* stack = dlg.findChild<QStackedWidget*>(QStringLiteral("infoStack"));
    QVERIFY(rail && stack);
    rail->setCurrentRow(2);
    QCOMPARE(stack->currentWidget()->objectName(), QStringLiteral("infoPluginsPage"));
}

void InfoManagerDialogTest::properties_withImage() {
    QImage img(16, 16, QImage::Format_RGB32); img.fill(Qt::red);
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QStringLiteral("a.jpg"), meta, img, {}, nullptr,
                              ui::InfoManagerDialog::Page::Properties);
    auto* histo = dlg.findChild<ui::HistogramView*>();
    QVERIFY(histo);
    QVERIFY(histo->histogram().total > 0);
    auto* dims = dlg.findChild<QLabel*>(QStringLiteral("propDims"));
    QVERIFY(dims && dims->text().contains(QStringLiteral("16 × 16")));
    auto* aside = dlg.findChild<QWidget*>(QStringLiteral("propAside"));
    QVERIFY(aside && !aside->isHidden());
}

void InfoManagerDialogTest::properties_noImage() {
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, nullptr,
                              ui::InfoManagerDialog::Page::Properties);
    auto* aside = dlg.findChild<QWidget*>(QStringLiteral("propAside"));
    QVERIFY(aside);
    QVERIFY(aside->isHidden());
}

QTEST_MAIN(InfoManagerDialogTest)
#include "InfoManagerDialogTest.moc"
```

- [ ] **Step 2: 写 `InfoManagerDialog.h`**

```cpp
#pragma once

#include "janus/core/ImageMetadata.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/PluginManager.h"

#include <QDialog>
#include <QImage>
#include <QList>

class QListWidget;
class QStackedWidget;

namespace janus::ui {

class InfoManagerDialog final : public QDialog {
    Q_OBJECT
public:
    enum class Page { Properties = 0, History = 1, Plugins = 2 };

    InfoManagerDialog(const QString& fileName,
                      const janus::core::ImageMetadata& meta,
                      const QImage& image,
                      const QList<janus::core::RecentEntry>& recent,
                      janus::plugin::IPluginManager* plugins,
                      Page initialPage = Page::Properties,
                      QWidget* parent = nullptr);

signals:
    void openRequested(const QString& path);
    void clearHistoryRequested();

private:
    QWidget* buildPropertiesPage(const QString& fileName,
                                 const janus::core::ImageMetadata& meta,
                                 const QImage& image);
    QWidget* buildHistoryPage(const QList<janus::core::RecentEntry>& recent);
    QWidget* buildPluginsPage(janus::plugin::IPluginManager* plugins);

    QListWidget*    m_rail = nullptr;
    QStackedWidget* m_stack = nullptr;
};

}  // namespace janus::ui
```

- [ ] **Step 3: 写 `InfoManagerDialog.cpp`（构造 + 属性页实现；历史/插件页本任务返回带正确 objectName 的占位 widget）**

```cpp
#include "InfoManagerDialog.h"

#include "ImageHistogram.h"
#include "InfoManagerModel.h"

#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace janus::ui {

InfoManagerDialog::InfoManagerDialog(const QString& fileName,
                                     const janus::core::ImageMetadata& meta,
                                     const QImage& image,
                                     const QList<janus::core::RecentEntry>& recent,
                                     janus::plugin::IPluginManager* plugins,
                                     Page initialPage,
                                     QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("信息与管理"));
    resize(760, 520);

    auto* root = new QVBoxLayout(this);
    auto* body = new QHBoxLayout;

    m_rail = new QListWidget(this);
    m_rail->setObjectName(QStringLiteral("infoRail"));
    m_rail->setFixedWidth(150);
    m_rail->addItem(QStringLiteral("属性"));
    m_rail->addItem(QStringLiteral("浏览历史"));
    m_rail->addItem(QStringLiteral("插件管理"));
    body->addWidget(m_rail);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("infoStack"));
    m_stack->addWidget(buildPropertiesPage(fileName, meta, image));  // 0
    m_stack->addWidget(buildHistoryPage(recent));                    // 1
    m_stack->addWidget(buildPluginsPage(plugins));                   // 2
    body->addWidget(m_stack, 1);

    root->addLayout(body, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    connect(m_rail, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_rail->setCurrentRow(static_cast<int>(initialPage));
}

QWidget* InfoManagerDialog::buildPropertiesPage(const QString& fileName,
                                                const janus::core::ImageMetadata& meta,
                                                const QImage& image) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPropertiesPage"));
    auto* body = new QHBoxLayout(page);

    // aside
    auto* aside = new QWidget(page);
    aside->setObjectName(QStringLiteral("propAside"));
    aside->setFixedWidth(196);
    auto* col = new QVBoxLayout(aside);
    auto* thumb = new QLabel(aside);
    thumb->setObjectName(QStringLiteral("propThumb"));
    thumb->setAlignment(Qt::AlignCenter);
    auto* name = new QLabel(fileName, aside);
    name->setObjectName(QStringLiteral("propName"));
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignCenter);
    auto* dims = new QLabel(aside);
    dims->setObjectName(QStringLiteral("propDims"));
    dims->setAlignment(Qt::AlignCenter);
    auto* histLbl = new QLabel(QStringLiteral("直方图 · RGB"), aside);
    auto* histo = new HistogramView(aside);
    auto* tags = new QLabel(aside);
    tags->setObjectName(QStringLiteral("propTags"));
    tags->setWordWrap(true);
    col->addWidget(thumb);
    col->addWidget(name);
    col->addWidget(dims);
    col->addWidget(histLbl);
    col->addWidget(histo);
    col->addWidget(tags);
    col->addStretch(1);

    if (image.isNull()) {
        aside->setVisible(false);
    } else {
        const QImage t = image.scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        thumb->setPixmap(QPixmap::fromImage(t));
        const double mp = double(image.width()) * double(image.height()) / 1.0e6;
        dims->setText(QStringLiteral("%1 × %2（%3 MP）")
                          .arg(image.width()).arg(image.height()).arg(mp, 0, 'f', 1));
        histo->setImage(image);
        tags->setText(deriveTags(meta, fileName).join(QStringLiteral(" · ")));
    }
    body->addWidget(aside);

    // main
    auto* scroll = new QScrollArea(page);
    scroll->setObjectName(QStringLiteral("propMain"));
    scroll->setWidgetResizable(true);
    auto* inner = new QWidget;
    auto* vbox = new QVBoxLayout(inner);
    if (image.isNull())
        vbox->addWidget(new QLabel(QStringLiteral("无打开图像"), inner));
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (const auto& g : groupImageProperties(fileName, meta)) {
        auto* head = new QLabel(g.title, inner);
        QFont f = head->font(); f.setBold(true); head->setFont(f);
        vbox->addWidget(head);
        auto* form = new QFormLayout;
        for (const auto& r : g.rows) {
            auto* v = new QLabel(r.value, inner);
            if (r.mono) v->setFont(mono);
            v->setTextInteractionFlags(Qt::TextSelectableByMouse);
            form->addRow(r.key, v);
        }
        vbox->addLayout(form);
    }
    vbox->addStretch(1);
    scroll->setWidget(inner);
    body->addWidget(scroll, 1);
    return page;
}

QWidget* InfoManagerDialog::buildHistoryPage(const QList<janus::core::RecentEntry>&) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoHistoryPage"));
    return page;   // Task 5 填充
}

QWidget* InfoManagerDialog::buildPluginsPage(janus::plugin::IPluginManager*) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPluginsPage"));
    return page;   // Task 6 填充
}

}  // namespace janus::ui
```

- [ ] **Step 4: 注册测试 + 入库源**

`ui/CMakeLists.txt` `_sources` 内（紧跟 `InfoManagerModel.h` 之后）加：
```cmake
    src/InfoManagerDialog.cpp
    src/InfoManagerDialog.h
```
`tests/CMakeLists.txt` 追加：
```cmake
# 信息与管理 · 统一对话框（轨 + 堆叠三页；offscreen）。
add_executable(tInfoManagerDialog
    InfoManagerDialogTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerDialog.h
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/InfoManagerModel.h
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ImageHistogram.h
)
target_include_directories(tInfoManagerDialog PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tInfoManagerDialog PRIVATE
    janus::janus-core janus::janus-plugin-sdk Qt6::Widgets Qt6::Test)
add_test(NAME InfoManagerDialog COMMAND tInfoManagerDialog)
set_tests_properties(InfoManagerDialog PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>")
```

- [ ] **Step 5: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tInfoManagerDialog`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R InfoManagerDialog --output-on-failure`
Expected: 4 用例 PASS。

- [ ] **Step 6: 提交**

```bash
git add ui/src/InfoManagerDialog.h ui/src/InfoManagerDialog.cpp tests/InfoManagerDialogTest.cpp ui/CMakeLists.txt tests/CMakeLists.txt
git commit -m "feat(info): InfoManagerDialog 容器 + 属性页（左轨/堆叠/直方图复用）"
```

---

## Task 5: InfoManagerDialog — 历史页 + 打开/清空信号

**Files:** Modify `ui/src/InfoManagerDialog.cpp`, `tests/InfoManagerDialogTest.cpp`

- [ ] **Step 1: 追加失败测试**（顶部加 `#include <QTreeWidget>`、`#include <QTreeWidgetItem>`、`#include <QPushButton>`、`#include <QSignalSpy>`）

声明加：
```cpp
    void history_openEmitsPath();
    void history_clearEmits();
```
实现加：
```cpp
void InfoManagerDialogTest::history_openEmitsPath() {
    core::ImageMetadata meta;
    QList<core::RecentEntry> recent;
    recent.push_back({QStringLiteral("D:/photos/a.jpg"), QDateTime::currentDateTime()});
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), recent, nullptr,
                              ui::InfoManagerDialog::Page::History);
    dlg.show();
    auto* rail = dlg.findChild<QListWidget*>(QStringLiteral("infoRail"));
    rail->setCurrentRow(1);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
    QVERIFY(tree);
    QTreeWidgetItem* fileItem = nullptr;
    for (int i = 0; i < tree->topLevelItemCount() && !fileItem; ++i)
        if (tree->topLevelItem(i)->childCount() > 0)
            fileItem = tree->topLevelItem(i)->child(0);
    QVERIFY(fileItem);
    QSignalSpy spy(&dlg, &ui::InfoManagerDialog::openRequested);
    QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
                       tree->visualItemRect(fileItem).center());
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.first().first().toString(), QStringLiteral("D:/photos/a.jpg"));
}

void InfoManagerDialogTest::history_clearEmits() {
    core::ImageMetadata meta;
    QList<core::RecentEntry> recent;
    recent.push_back({QStringLiteral("D:/photos/a.jpg"), QDateTime::currentDateTime()});
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), recent, nullptr,
                              ui::InfoManagerDialog::Page::History);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("histList"));
    auto* clear = dlg.findChild<QPushButton*>(QStringLiteral("histClear"));
    QVERIFY(tree && clear);
    QSignalSpy spy(&dlg, &ui::InfoManagerDialog::clearHistoryRequested);
    clear->click();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(tree->topLevelItemCount(), 0);
}
```

- [ ] **Step 2: 实现 `buildHistoryPage`**（替换 Task 4 的占位；`.cpp` 顶部加 `#include <QHeaderView>`、`#include <QPushButton>`、`#include <QTreeWidget>`、`#include <QTreeWidgetItem>`、`#include <QFileInfo>`）

```cpp
QWidget* InfoManagerDialog::buildHistoryPage(const QList<janus::core::RecentEntry>& recent) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoHistoryPage"));
    auto* v = new QVBoxLayout(page);

    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("histList"));
    tree->setColumnCount(2);
    tree->setHeaderLabels({QStringLiteral("文件"), QStringLiteral("最近打开")});
    tree->setRootIsDecorated(true);
    tree->setUniformRowHeights(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    v->addWidget(tree, 1);

    for (const auto& g : groupRecent(recent, QDate::currentDate())) {
        auto* gi = new QTreeWidgetItem(tree);
        gi->setText(0, g.title);
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);
        QFont f = gi->font(0); f.setBold(true); gi->setFont(0, f);
        gi->setExpanded(true);
        for (const auto& r : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            const qint64 sz = QFileInfo(r.path).size();   // widget 侧即时取（不存在→0）
            it->setText(0, sz > 0 ? QStringLiteral("%1   (%2)").arg(r.fileName, formatFileSize(sz))
                                  : r.fileName);
            it->setText(1, r.timeText);
            it->setToolTip(0, r.path);
            it->setData(0, Qt::UserRole, r.path);
        }
    }

    auto* clear = new QPushButton(QStringLiteral("清空历史"), page);
    clear->setObjectName(QStringLiteral("histClear"));
    v->addWidget(clear, 0, Qt::AlignLeft);

    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
        const QString p = it->data(0, Qt::UserRole).toString();
        if (p.isEmpty()) return;   // 组头/占位
        emit openRequested(p);
        accept();
    });
    connect(clear, &QPushButton::clicked, this, [this, tree]() {
        emit clearHistoryRequested();
        tree->clear();
    });
    return page;
}
```

- [ ] **Step 3: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tInfoManagerDialog`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R InfoManagerDialog --output-on-failure`
Expected: 6 用例 PASS。

- [ ] **Step 4: 提交**

```bash
git add ui/src/InfoManagerDialog.cpp tests/InfoManagerDialogTest.cpp
git commit -m "feat(info): 历史页（按桶分组 + 双击打开/清空信号）"
```

---

## Task 6: InfoManagerDialog — 插件页 + 即时启停

**Files:** Modify `ui/src/InfoManagerDialog.cpp`, `tests/InfoManagerDialogTest.cpp`

- [ ] **Step 1: 追加失败测试**（顶部加 `#include <QCheckBox>`；文件内 `using namespace janus;` 之后加 `FakePluginManager`）

匿名命名空间（紧跟 `using namespace janus;`）：
```cpp
namespace {
class FakePluginManager : public plugin::IPluginManager {
public:
    QList<plugin::PluginEntry> m_entries;
    QString lastId; bool lastEnabled = false; int calls = 0;
    void scan(const QString&) override {}
    int  loadAll() override { return 0; }
    void unloadAll() override {}
    QList<plugin::PluginEntry> entries() const override { return m_entries; }
    void setPluginEnabled(const QString& id, bool en) override { lastId = id; lastEnabled = en; ++calls; }
    bool isPluginEnabled(const QString& id) const override {
        for (const auto& e : m_entries) if (e.metadata.id == id) return e.enabled;
        return false;
    }
};
}  // namespace
```
声明加：
```cpp
    void plugins_toggleAppliesImmediately();
    void plugins_groupedByTier();
```
实现加：
```cpp
void InfoManagerDialogTest::plugins_toggleAppliesImmediately() {
    FakePluginManager mgr;
    plugin::PluginEntry a;
    a.metadata.id = QStringLiteral("P13"); a.metadata.name = QStringLiteral("调色");
    a.metadata.tier = 1; a.enabled = true; a.state = plugin::PluginState::Active;
    mgr.m_entries << a;
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, &mgr,
                              ui::InfoManagerDialog::Page::Plugins);
    QCheckBox* sw = nullptr;
    for (auto* b : dlg.findChildren<QCheckBox*>())
        if (b->property("pluginId").toString() == QStringLiteral("P13")) sw = b;
    QVERIFY(sw);
    QVERIFY(sw->isChecked());
    sw->setChecked(false);
    QCOMPARE(mgr.calls, 1);
    QCOMPARE(mgr.lastId, QStringLiteral("P13"));
    QCOMPARE(mgr.lastEnabled, false);
}

void InfoManagerDialogTest::plugins_groupedByTier() {
    FakePluginManager mgr;
    plugin::PluginEntry a;
    a.metadata.id = QStringLiteral("P01"); a.metadata.tier = 0;
    a.enabled = true; a.state = plugin::PluginState::Active;
    plugin::PluginEntry b;
    b.metadata.id = QStringLiteral("P13"); b.metadata.tier = 1;
    b.enabled = true; b.state = plugin::PluginState::Active;
    mgr.m_entries << a << b;
    core::ImageMetadata meta;
    ui::InfoManagerDialog dlg(QString(), meta, QImage(), {}, &mgr,
                              ui::InfoManagerDialog::Page::Plugins);
    auto* tree = dlg.findChild<QTreeWidget*>(QStringLiteral("plugList"));
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 2);
}
```

- [ ] **Step 2: 实现 `buildPluginsPage`**（替换 Task 4 占位；`.cpp` 顶部加 `#include <QCheckBox>`）

```cpp
QWidget* InfoManagerDialog::buildPluginsPage(janus::plugin::IPluginManager* plugins) {
    auto* page = new QWidget(this);
    page->setObjectName(QStringLiteral("infoPluginsPage"));
    auto* v = new QVBoxLayout(page);
    v->addWidget(new QLabel(QStringLiteral("切换启停将在下次启动生效。"), page));

    auto* tree = new QTreeWidget(page);
    tree->setObjectName(QStringLiteral("plugList"));
    tree->setColumnCount(3);
    tree->setHeaderLabels({QStringLiteral("插件"), QStringLiteral("状态"), QStringLiteral("启用")});
    tree->setRootIsDecorated(true);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    v->addWidget(tree, 1);

    const auto groups = plugins ? groupPluginsByTier(plugins->entries())
                                : QVector<PluginGroup>{};
    for (const auto& g : groups) {
        auto* gi = new QTreeWidgetItem(tree);
        gi->setText(0, g.title);
        gi->setFirstColumnSpanned(true);
        gi->setFlags(Qt::ItemIsEnabled);
        QFont f = gi->font(0); f.setBold(true); gi->setFont(0, f);
        gi->setExpanded(true);
        for (const auto& r : g.rows) {
            auto* it = new QTreeWidgetItem(gi);
            it->setText(0, r.version.isEmpty()
                ? QStringLiteral("%1  [%2]").arg(r.name, r.id)
                : QStringLiteral("%1  [%2]  v%3").arg(r.name, r.id, r.version));
            it->setText(1, r.statusText);
            if (!r.error.isEmpty()) it->setToolTip(1, r.error);
            auto* sw = new QCheckBox(tree);
            sw->setChecked(r.enabled);
            sw->setProperty("pluginId", r.id);
            tree->setItemWidget(it, 2, sw);
            const QString id = r.id;
            connect(sw, &QCheckBox::toggled, this, [plugins, id](bool on) {
                if (plugins) plugins->setPluginEnabled(id, on);
            });
        }
    }
    return page;
}
```

- [ ] **Step 3: 构建并跑**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tInfoManagerDialog`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R InfoManagerDialog --output-on-failure`
Expected: 8 用例 PASS。

- [ ] **Step 4: 提交**

```bash
git add ui/src/InfoManagerDialog.cpp tests/InfoManagerDialogTest.cpp
git commit -m "feat(info): 插件页（按 tier 分组 + 开关即时落地 setPluginEnabled）"
```

---

## Task 7: MainWindow 接线到统一对话框

**Files:** Modify `ui/include/janus/ui/MainWindow.h`, `ui/src/MainWindow.cpp`

- [ ] **Step 1: `MainWindow.h` 私有方法区加声明**（在 `void rebuildRecentMenu();` 附近）

```cpp
    void openInfoManager(int initialPage);   // 0=属性 1=历史 2=插件
```

- [ ] **Step 2: `MainWindow.cpp` 改 include**

删除三行：
```cpp
#include "ImagePropertiesDialog.h"
#include "PluginManagerDialog.h"
#include "RecentHistoryDialog.h"
```
新增一行（与其它对话框 include 同处）：
```cpp
#include "InfoManagerDialog.h"
```

- [ ] **Step 3: 替换三槽实现 + 新增 `openInfoManager`**

把 `onRecentHistory`（约 907-918）、`onPluginManager`（约 1032-1035）、`onImageProperties`（约 1253-1259）三处函数体整体替换为：

```cpp
void MainWindow::onRecentHistory()   { openInfoManager(1); }
void MainWindow::onPluginManager()   { openInfoManager(2); }
void MainWindow::onImageProperties() { openInfoManager(0); }

void MainWindow::openInfoManager(int initialPage) {
    auto* doc = m_ctx ? m_ctx->document() : nullptr;
    QString fileName;
    QImage  image;
    if (doc && doc->isOpen()) {
        fileName = QFileInfo(doc->currentPath()).fileName();
        image    = doc->currentImage();
    }
    const QList<janus::core::RecentEntry> recent =
        m_recent ? m_recent->entries() : QList<janus::core::RecentEntry>{};

    InfoManagerDialog dlg(fileName, m_currentMeta, image, recent, m_pluginManager,
                          static_cast<InfoManagerDialog::Page>(initialPage), this);
    connect(&dlg, &InfoManagerDialog::openRequested, this,
            [this](const QString& p) { openPath(p); });
    connect(&dlg, &InfoManagerDialog::clearHistoryRequested, this, [this]() {
        if (m_recent) m_recent->clear();
        rebuildRecentMenu();
    });
    dlg.exec();
}
```

> 注：`onImageProperties` 原有「无图早退」去掉——无图时属性页自显占位，其它入口仍可用。

- [ ] **Step 4: 全量构建 + 全量回归**（确认旧三类虽仍在 `_sources` 但已无人引用，链接通过；新路径生效）

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿（含既有 `tImagePropertiesDialog`/`tRecentHistoryDialog`，本任务尚未删）。

- [ ] **Step 5: 提交**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(info): MainWindow 三菜单接入统一 InfoManagerDialog（定位对应页）"
```

---

## Task 8: 删除旧三对话框与旧测试

**Files:** Delete 6 源文件 + 2 测试文件；Modify `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 删源文件**

```bash
git rm ui/src/ImagePropertiesDialog.h ui/src/ImagePropertiesDialog.cpp \
       ui/src/RecentHistoryDialog.h ui/src/RecentHistoryDialog.cpp \
       ui/src/PluginManagerDialog.h ui/src/PluginManagerDialog.cpp \
       tests/ImagePropertiesDialogTest.cpp tests/RecentHistoryDialogTest.cpp
```

- [ ] **Step 2: `ui/CMakeLists.txt` `_sources` 删六行**

```cmake
    src/ImagePropertiesDialog.cpp
    src/ImagePropertiesDialog.h
    src/PluginManagerDialog.cpp
    src/PluginManagerDialog.h
    src/RecentHistoryDialog.cpp
    src/RecentHistoryDialog.h
```
（`ImageHistogram.{cpp,h}` 保留。）

- [ ] **Step 3: `tests/CMakeLists.txt` 删两块**

删 `tImagePropertiesDialog` 整块（`add_executable(tImagePropertiesDialog ...)` 到其 `add_test(NAME ImagePropertiesDialog ...)`，含 P07 注释）；删 `tRecentHistoryDialog` 整块（`add_executable(tRecentHistoryDialog ...)` 到其 `add_test`，含 P09 注释）。

- [ ] **Step 4: 全量构建 + 全量回归**

Run: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release`
Run: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure`
Expected: 全绿；`ImagePropertiesDialog`/`RecentHistoryDialog` 测试已消失，`InfoManagerModel`/`InfoManagerDialog` 在列。

- [ ] **Step 5: 提交**

```bash
git add ui/CMakeLists.txt tests/CMakeLists.txt
git commit -m "refactor(info): 删除已合并的属性/历史/插件三对话框及旧测试"
```

---

## Self-Review

**1. Spec coverage（逐条核对 spec → 任务）**
- `InfoManagerModel` 三组纯函数 → Task 1（属性/标签/体积）、Task 2（历史）、Task 3（插件）✓
- `InfoManagerDialog` 轨+堆叠+属性页 → Task 4；历史页+信号 → Task 5；插件页+即时落地 → Task 6 ✓
- MainWindow 三入口定位对应页 + 历史 open/clear 接线 → Task 7 ✓
- 删三旧类 + 测试迁移（覆盖移到 `tInfoManagerModel`/`tInfoManagerDialog`）→ Task 8 ✓
- v1 deferred（主题/GPS 地图/缩略图/插件描述/抽屉/收藏页）→ 计划内均未实现，符合 ✓

**2. Placeholder 扫描**：无 TBD/TODO；每个 code step 给完整代码；CMake 片段为可直接粘贴文本。Task 4 的历史/插件页为「带正确 objectName 的占位 widget」是**有意的增量桩**（Task 5/6 替换），非占位话术。

**3. 类型一致性**：`PropertyGroup/PropertyRow`、`HistoryBucket/HistoryRow/HistoryGroup`、`PluginRow/PluginGroup`、`groupImageProperties/deriveTags/formatFileSize/historyBucketOf/groupRecent/groupPluginsByTier/pluginStateText`、`InfoManagerDialog::Page{Properties=0,History=1,Plugins=2}`、objectName（`infoRail/infoStack/infoPropertiesPage/infoHistoryPage/infoPluginsPage/propAside/propDims/propTags/histList/histClear/plugList`）在头/实现/测试/接线间一致；`openInfoManager(int)` 与三槽调用 0/1/2 对应 `Page` 枚举值。`FakePluginManager` 覆盖 `IPluginManager` 全部 6 个纯虚（scan/loadAll/unloadAll/entries/setPluginEnabled/isPluginEnabled）。

**4. 构建顺序安全**：模型（1-3）先于对话框（4-6）；对话框入 `_sources`（Task 4）后才被 MainWindow 引用（Task 7）；旧类删除（Task 8）在 MainWindow 不再引用之后——每个任务边界可编译可回归。
