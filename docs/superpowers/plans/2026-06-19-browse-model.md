# BrowseModel Implementation Plan (Slice 1a)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build `janus::ui::BrowseModel` — the data engine behind the file-browser screen: it asynchronously scans a directory into folders + supported images, computes grouped/sorted/filtered views, and exposes a Loading/Ready/Empty/Error state machine. It is the single data source the grid, details view, info panel, and status bar will consume.

**Architecture:** A `QObject` (not a `QAbstractItemModel` — it exposes a grouped accessor API that both the custom grid and a later adapter use). Directory scanning runs off the GUI thread via `QtConcurrent::run` + `QFutureWatcher`, guarded by a monotonic generation counter so a directory change cancels stale results. Image-vs-other classification reuses the kernel's `IImageSourceRegistry::supportedExtensions()`; pixel dimensions come from `QImageReader::size()` (header read, no full decode); size/mtime from `QFileInfo`. Sort/group/search run in-memory on the GUI thread over the scan snapshot (cheap), so changing sort/group/search does NOT rescan.

**Tech Stack:** C++20, Qt 6.10.1 (Widgets + **Concurrent**), CMake, QtTest. Reuses `janus::core::IImageSourceRegistry`. Spec: `docs/superpowers/specs/2026-06-19-file-browser-design.md` (§组件 BrowseModel + 修订 F2/F5/F8 + 复审补遗「新点1 状态机信号」、F5a 升降序).

**Build/test baseline (pre-configured):**
- Build one target: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target <tName>`
- Run one suite: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R <Regex> --output-on-failure`
- A benign `'pwsh.exe' is not recognized` line in build output is non-fatal.

**Dependency note:** `BrowseModel` uses `QtConcurrent`, which is the separate `Qt6::Concurrent` module — not currently in the project's `find_package`. Task 1 adds it.

---

## File Structure

**Created:**
- `ui/src/BrowseModel.h` — `BrowseModel` class: enums (`State`/`Kind`/`GroupMode`/`SortMode`), `Entry` struct, async scan + grouped accessors.
- `ui/src/BrowseModel.cpp` — implementation (scan worker, generation guard, in-memory group/sort/search).
- `tests/BrowseModelTest.cpp` — unit tests over a temp fixture dir (real PNGs + subdirs), async via `QTRY_*`.

**Modified:**
- `CMakeLists.txt` (root) — add `Concurrent` to the Qt6 `find_package` components.
- `ui/CMakeLists.txt` — link `Qt6::Concurrent`; add `src/BrowseModel.h/.cpp` to `_sources`.
- `tests/CMakeLists.txt` — register `tBrowseModel` (compiles `BrowseModel.cpp` in-process per the ui/src test pattern; links `janus-core` for the registry + `Qt6::Concurrent`).

---

## Task 1: Wire Qt6::Concurrent + create BrowseModel skeleton (compiles, stubbed)

Establish the header/API and build wiring so later tasks are pure TDD on behavior.

**Files:**
- Modify: `CMakeLists.txt`
- Modify: `ui/CMakeLists.txt`
- Create: `ui/src/BrowseModel.h`
- Create: `ui/src/BrowseModel.cpp`

- [ ] **Step 1: Add `Concurrent` to the root Qt6 find_package**

In `CMakeLists.txt`, change the line:
```cmake
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Sql Test)
```
to:
```cmake
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Sql Test Concurrent)
```

- [ ] **Step 2: Create `ui/src/BrowseModel.h`**

```cpp
#pragma once

#include <QDateTime>
#include <QObject>
#include <QSize>
#include <QString>
#include <QVector>

template <typename T> class QFutureWatcher;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// 文件浏览数据引擎：异步扫描目录 → 文件夹 + 受支持图片，按分组/排序/搜索给出视图，
// 暴露 Loading/Ready/Empty/Error 状态机。网格/详情/信息面板/状态栏的唯一数据源。
class BrowseModel : public QObject {
    Q_OBJECT
public:
    enum class State { Loading, Ready, Empty, Error };
    Q_ENUM(State)
    enum class Kind { Folder, Image, Raw, Gif };
    Q_ENUM(Kind)
    enum class GroupMode { Date, Name };
    Q_ENUM(GroupMode)
    enum class SortMode { Name, Date, Size, Type };
    Q_ENUM(SortMode)

    struct Entry {
        QString   path;
        QString   name;
        bool      isFolder = false;
        Kind      kind = Kind::Image;
        QString   ext;            // 大写无点，如 "JPG"/"ARW"；文件夹为空
        QSize     pixelSize;      // 图片像素尺寸；文件夹/读取失败为无效 QSize
        qint64    bytes = 0;
        QDateTime mtime;
        int       childCount = 0; // 文件夹的直接条目数
    };

    explicit BrowseModel(janus::core::IImageSourceRegistry* registry,
                         QObject* parent = nullptr);
    ~BrowseModel() override;

    void setDirectory(const QString& dir);          // 启动异步扫描
    void setGroupMode(GroupMode mode);              // 重新分组（不重扫）
    void setSort(SortMode mode, bool descending);   // 重新排序（不重扫）
    void setSearch(const QString& text);            // 子串过滤名称（图片+文件夹，不重扫）

    State    state() const { return m_state; }
    QString  currentDir() const { return m_dir; }
    GroupMode groupMode() const { return m_groupMode; }
    SortMode  sortMode() const { return m_sortMode; }
    bool      sortDescending() const { return m_descending; }

    int          groupCount() const { return m_groups.size(); }
    QString      groupTitle(int group) const;
    int          itemCount(int group) const;
    const Entry& entryAt(int group, int row) const;   // 越界返回静态空 Entry

    int    totalImages() const;
    int    totalFolders() const;
    qint64 totalBytes() const;   // 图片字节合计

signals:
    void stateChanged(janus::ui::BrowseModel::State state, const QString& detail);
    void reset();   // 分组结构重建：视图须刷新

private:
    struct ScanResult {
        QString        dir;
        quint64        generation = 0;
        bool           ok = false;
        QString        error;
        QVector<Entry> folders;
        QVector<Entry> images;
    };
    struct Group { QString title; QVector<Entry> rows; };

    void onScanFinished();
    void rebuildGroups();
    void setState(State s, const QString& detail);
    static ScanResult scan(janus::core::IImageSourceRegistry* registry,
                           const QString& dir, quint64 generation);

    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QString   m_dir;
    State     m_state = State::Empty;
    GroupMode m_groupMode = GroupMode::Date;
    SortMode  m_sortMode  = SortMode::Date;
    bool      m_descending = true;          // 日期默认降序
    QString   m_search;

    QVector<Entry> m_folders;   // 扫描快照（未排序）
    QVector<Entry> m_images;
    QVector<Group> m_groups;    // 计算出的视图

    QFutureWatcher<ScanResult>* m_watcher = nullptr;
    quint64 m_generation = 0;
};

}  // namespace janus::ui
```

- [ ] **Step 3: Create a stubbed `ui/src/BrowseModel.cpp` (compiles; behavior empty)**

```cpp
#include "BrowseModel.h"

#include "janus/core/IImageSource.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImageReader>
#include <QtConcurrent>

namespace janus::ui {

namespace {
const BrowseModel::Entry kEmptyEntry{};
}

BrowseModel::BrowseModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_registry(registry),
      m_watcher(new QFutureWatcher<ScanResult>(this)) {
    connect(m_watcher, &QFutureWatcherBase::finished, this, &BrowseModel::onScanFinished);
}

BrowseModel::~BrowseModel() = default;

void BrowseModel::setDirectory(const QString&) {}
void BrowseModel::setGroupMode(GroupMode) {}
void BrowseModel::setSort(SortMode, bool) {}
void BrowseModel::setSearch(const QString&) {}

QString BrowseModel::groupTitle(int) const { return {}; }
int     BrowseModel::itemCount(int) const { return 0; }
const BrowseModel::Entry& BrowseModel::entryAt(int, int) const { return kEmptyEntry; }
int     BrowseModel::totalImages() const { return 0; }
int     BrowseModel::totalFolders() const { return 0; }
qint64  BrowseModel::totalBytes() const { return 0; }

void BrowseModel::onScanFinished() {}
void BrowseModel::rebuildGroups() {}
void BrowseModel::setState(State, const QString&) {}
BrowseModel::ScanResult BrowseModel::scan(janus::core::IImageSourceRegistry*, const QString&, quint64) { return {}; }

}  // namespace janus::ui
```

- [ ] **Step 4: Wire CMake (ui lib + Concurrent)**

In `ui/CMakeLists.txt`, add to `_sources`:
```cmake
    src/BrowseModel.cpp
    src/BrowseModel.h
```
and add `Qt6::Concurrent` to the module's `PUBLIC_LINKS` (the `janus_add_module(janus-ui ... PUBLIC_LINKS Qt6::Widgets ...)` call):
```cmake
    PUBLIC_LINKS   Qt6::Widgets Qt6::Concurrent janus::janus-core janus::janus-plugin-sdk janus::janus-base
```

- [ ] **Step 5: Build janus-ui to confirm it compiles**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target janus-ui
```
Expected: builds clean (CMake reconfigures to pick up Concurrent + new sources).

- [ ] **Step 6: Commit**

```bash
git add CMakeLists.txt ui/CMakeLists.txt ui/src/BrowseModel.h ui/src/BrowseModel.cpp
git commit -m "feat(browse): BrowseModel skeleton + Qt6::Concurrent wiring"
```

---

## Task 2: Async scan → folders + images + state machine

**Files:**
- Create: `tests/BrowseModelTest.cpp`
- Modify: `tests/CMakeLists.txt`
- Modify: `ui/src/BrowseModel.cpp`

- [ ] **Step 1: Write the failing test (scan a temp dir; assert totals + Ready state)**

Create `tests/BrowseModelTest.cpp`:

```cpp
#include "BrowseModel.h"

#include "janus/core/CoreContext.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

using janus::ui::BrowseModel;

// 在临时目录写真实小 PNG + 子目录，作为可复用夹具。
static void writePng(const QString& path, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::gray);
    QVERIFY2(img.save(path, "PNG"), qPrintable(path));
}

class BrowseModelTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;

private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"),
                                             QStringLiteral("BrowseModel"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() { delete m_ctx; delete m_cfg; }

    void scanListsFoldersAndImages() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("sub1")); QVERIFY(d.mkdir("sub2"));
        writePng(d.filePath("a.png"), 40, 30);
        writePng(d.filePath("b.png"), 20, 20);
        QFile notes(d.filePath("notes.txt")); QVERIFY(notes.open(QIODevice::WriteOnly)); notes.write("x"); notes.close();

        BrowseModel m(m_ctx->imageSources());
        QSignalSpy spy(&m, &BrowseModel::reset);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QVERIFY(spy.count() >= 1);
        QCOMPARE(m.totalFolders(), 2);   // sub1, sub2
        QCOMPARE(m.totalImages(), 2);    // a.png, b.png — notes.txt excluded
    }

    void emptyFolderReportsEmpty() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Empty);
        QCOMPARE(m.totalFolders(), 0);
        QCOMPARE(m.totalImages(), 0);
    }

    void invalidDirReportsError() {
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(QStringLiteral("Z:/no/such/dir/in/this/universe"));
        QTRY_COMPARE(m.state(), BrowseModel::State::Error);
    }
};

QTEST_MAIN(BrowseModelTest)
#include "BrowseModelTest.moc"
```

- [ ] **Step 2: Register the test (compiles BrowseModel.cpp in-process)**

In `tests/CMakeLists.txt`, append:
```cmake
# 文件浏览 · BrowseModel 数据引擎（内部 ui 类，编入测试 exe；需图像源 DLL 在 PATH）。
add_executable(tBrowseModel
    BrowseModelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
)
target_include_directories(tBrowseModel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tBrowseModel PRIVATE
    janus::janus-core janus::janus-base Qt6::Gui Qt6::Concurrent Qt6::Test)
add_test(NAME BrowseModel COMMAND tBrowseModel)
set_tests_properties(BrowseModel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
```

- [ ] **Step 3: Build + run to verify it FAILS**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBrowseModel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BrowseModel$" --output-on-failure
```
Expected: FAIL — stub stays `Empty`, never reaches `Ready`/`Error`; totals are 0.

- [ ] **Step 4: Implement scan + state machine**

Replace the stub bodies in `ui/src/BrowseModel.cpp` for `setDirectory`, `onScanFinished`, `setState`, `scan`, and the totals/`rebuildGroups` (groups filled here; titles/sort refined in Task 3). Use EXACTLY:

```cpp
namespace {
const BrowseModel::Entry kEmptyEntry{};

BrowseModel::Kind kindForExt(const QString& extUpper) {
    static const QStringList raw = {"ARW","CR2","CR3","NEF","DNG","RAF","ORF","RW2","PEF","SRW"};
    if (extUpper == "GIF") return BrowseModel::Kind::Gif;
    if (raw.contains(extUpper)) return BrowseModel::Kind::Raw;
    return BrowseModel::Kind::Image;
}
}  // namespace
```

```cpp
void BrowseModel::setState(State s, const QString& detail) {
    if (s == m_state && detail.isEmpty()) return;
    m_state = s;
    emit stateChanged(m_state, detail);
}

void BrowseModel::setDirectory(const QString& dir) {
    m_dir = dir;
    const quint64 gen = ++m_generation;   // 作废上一次扫描
    setState(State::Loading, {});
    m_folders.clear(); m_images.clear(); m_groups.clear();
    emit reset();
    auto* reg = m_registry;
    m_watcher->setFuture(QtConcurrent::run([reg, dir, gen] { return scan(reg, dir, gen); }));
}

BrowseModel::ScanResult BrowseModel::scan(janus::core::IImageSourceRegistry* registry,
                                          const QString& dir, quint64 generation) {
    ScanResult r; r.dir = dir; r.generation = generation;
    QDir d(dir);
    if (!d.exists()) { r.ok = false; r.error = QStringLiteral("目录不存在或无法访问"); return r; }

    QSet<QString> imgExt;
    if (registry)
        for (const QString& e : registry->supportedExtensions())
            imgExt.insert(e.toUpper());

    const auto items = d.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                       QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& fi : items) {
        Entry e;
        e.path  = fi.absoluteFilePath();
        e.name  = fi.fileName();
        e.mtime = fi.lastModified();
        if (fi.isDir()) {
            e.isFolder = true;
            e.kind = Kind::Folder;
            e.childCount = QDir(e.path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).size();
            r.folders.push_back(e);
        } else {
            e.ext = fi.suffix().toUpper();
            if (!imgExt.contains(e.ext)) continue;   // 非受支持图片：跳过
            e.kind  = kindForExt(e.ext);
            e.bytes = fi.size();
            e.pixelSize = QImageReader(e.path).size();   // 读头不整解
            r.images.push_back(e);
        }
    }
    r.ok = true;
    return r;
}

void BrowseModel::onScanFinished() {
    const ScanResult r = m_watcher->result();
    if (r.generation != m_generation) return;   // 过期结果丢弃（F8）
    if (!r.ok) { setState(State::Error, r.error); m_groups.clear(); emit reset(); return; }
    m_folders = r.folders;
    m_images  = r.images;
    rebuildGroups();
    setState(m_groups.isEmpty() ? State::Empty : State::Ready, {});
    emit reset();
}

int    BrowseModel::totalImages()  const { return m_images.size(); }
int    BrowseModel::totalFolders() const { return m_folders.size(); }
qint64 BrowseModel::totalBytes()   const {
    qint64 t = 0; for (const Entry& e : m_images) t += e.bytes; return t;
}
```

And a minimal `rebuildGroups()` (Task 3 expands grouping/sort/search; for now: folders group + single images group, so Task 2 tests pass):

```cpp
void BrowseModel::rebuildGroups() {
    m_groups.clear();
    if (!m_folders.isEmpty()) m_groups.push_back({QStringLiteral("文件夹"), m_folders});
    if (!m_images.isEmpty())  m_groups.push_back({QStringLiteral("图像"),  m_images});
}
```

Also implement the accessors:
```cpp
QString BrowseModel::groupTitle(int group) const {
    return (group >= 0 && group < m_groups.size()) ? m_groups[group].title : QString();
}
int BrowseModel::itemCount(int group) const {
    return (group >= 0 && group < m_groups.size()) ? m_groups[group].rows.size() : 0;
}
const BrowseModel::Entry& BrowseModel::entryAt(int group, int row) const {
    if (group < 0 || group >= m_groups.size()) return kEmptyEntry;
    const auto& rows = m_groups[group].rows;
    return (row >= 0 && row < rows.size()) ? rows[row] : kEmptyEntry;
}
```

Remove the now-duplicated stub definitions of these functions (keep one definition each). Keep the `#include` block and ctor from Task 1.

- [ ] **Step 5: Build + run to verify it PASSES**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBrowseModel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BrowseModel$" --output-on-failure
```
Expected: PASS (3 of 3): `scanListsFoldersAndImages`, `emptyFolderReportsEmpty`, `invalidDirReportsError`.

- [ ] **Step 6: Commit**

```bash
git add tests/BrowseModelTest.cpp tests/CMakeLists.txt ui/src/BrowseModel.cpp
git commit -m "feat(browse): async directory scan + Loading/Ready/Empty/Error state"
```

---

## Task 3: Grouping (date/name), sort, search

**Files:**
- Modify: `tests/BrowseModelTest.cpp`
- Modify: `ui/src/BrowseModel.cpp`

- [ ] **Step 1: Add failing tests for grouping/sort/search**

Add these slots to `BrowseModelTest` (before the closing `};`). They set file mtimes so date-bucketing is deterministic:

```cpp
    void foldersAlwaysFirstAndNameSorted() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("zeta")); QVERIFY(d.mkdir("alpha"));
        writePng(d.filePath("img.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setSort(BrowseModel::SortMode::Name, false);
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.groupTitle(0), QStringLiteral("文件夹"));
        // 文件夹恒按名称升序，与图片排序无关
        QCOMPARE(m.entryAt(0, 0).name, QStringLiteral("alpha"));
        QCOMPARE(m.entryAt(0, 1).name, QStringLiteral("zeta"));
    }

    void nameSortDescendingImages() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("c.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setSort(BrowseModel::SortMode::Name, true);   // 降序
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const int g = m.groupCount() - 1;   // 最后一组为图像
        QCOMPARE(m.groupTitle(g), QStringLiteral("图像"));
        QCOMPARE(m.entryAt(g, 0).name, QStringLiteral("c.png"));
        QCOMPARE(m.entryAt(g, 2).name, QStringLiteral("a.png"));
    }

    void dateGroupingBuckets() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("today.png"), 10, 10);
        writePng(d.filePath("old.png"), 10, 10);
        const QDateTime now = QDateTime::currentDateTime();
        QFile f1(d.filePath("today.png")); QVERIFY(f1.open(QIODevice::ReadWrite));
        f1.setFileTime(now, QFileDevice::FileModificationTime); f1.close();
        QFile f2(d.filePath("old.png")); QVERIFY(f2.open(QIODevice::ReadWrite));
        f2.setFileTime(now.addDays(-30), QFileDevice::FileModificationTime); f2.close();
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Date);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        // 至少出现「今天」与「更早」两个日期分组
        QStringList titles;
        for (int g = 0; g < m.groupCount(); ++g) titles << m.groupTitle(g);
        QVERIFY(titles.contains(QStringLiteral("今天")));
        QVERIFY(titles.contains(QStringLiteral("更早")));
    }

    void searchFiltersByName() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("harbour.png"), 10, 10);
        writePng(d.filePath("forest.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setSearch(QStringLiteral("har"));   // 子串，大小写不敏感
        int shown = 0;
        for (int g = 0; g < m.groupCount(); ++g) shown += m.itemCount(g);
        QCOMPARE(shown, 1);   // 仅 harbour.png
    }
```

- [ ] **Step 2: Build + run to verify the new tests FAIL**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBrowseModel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BrowseModel$" --output-on-failure
```
Expected: FAIL — the minimal `rebuildGroups()` ignores sort/search and only emits a single "图像" group (no date buckets, no folder sort guarantee, no filter).

- [ ] **Step 3: Implement full `rebuildGroups()` (sort + group + search)**

Replace `rebuildGroups()` in `ui/src/BrowseModel.cpp` with EXACTLY:

```cpp
namespace {
bool passesSearch(const BrowseModel::Entry& e, const QString& q) {
    return q.isEmpty() || e.name.contains(q, Qt::CaseInsensitive);
}

QString dateBucket(const QDateTime& mtime, const QDateTime& now) {
    const QDate t = now.date();
    const QDate d = mtime.date();
    if (d == t) return QStringLiteral("今天");
    if (d == t.addDays(-1)) return QStringLiteral("昨天");
    if (d > t.addDays(-7)) return QStringLiteral("本周");
    return QStringLiteral("更早");
}
}  // namespace

void BrowseModel::rebuildGroups() {
    m_groups.clear();

    // 文件夹恒按名称升序（与图片排序方向无关）。
    auto byName = [](const Entry& a, const Entry& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    };

    // 文件夹组（恒名称升序 + 过滤）
    QVector<Entry> folders;
    for (const Entry& e : m_folders) if (passesSearch(e, m_search)) folders.push_back(e);
    std::sort(folders.begin(), folders.end(), byName);
    if (!folders.isEmpty()) m_groups.push_back({QStringLiteral("文件夹"), folders});

    // 图片：先过滤，再按 SortMode 排序（方向用 stable + reverse 处理）
    QVector<Entry> imgs;
    for (const Entry& e : m_images) if (passesSearch(e, m_search)) imgs.push_back(e);
    auto lessImg = [&](const Entry& a, const Entry& b) {
        switch (m_sortMode) {
            case SortMode::Date: return a.mtime < b.mtime;
            case SortMode::Size: return a.bytes < b.bytes;
            case SortMode::Type: {
                const int t = a.ext.compare(b.ext, Qt::CaseInsensitive);
                return (t != 0) ? (t < 0) : byName(a, b);
            }
            case SortMode::Name:
            default: return byName(a, b);
        }
    };
    std::stable_sort(imgs.begin(), imgs.end(), lessImg);
    if (m_descending) std::reverse(imgs.begin(), imgs.end());

    if (m_groupMode == GroupMode::Date) {
        const QDateTime now = QDateTime::currentDateTime();
        // 桶顺序：今天 / 昨天 / 本周 / 更早（缺则跳过）
        const QStringList order = {QStringLiteral("今天"), QStringLiteral("昨天"),
                                   QStringLiteral("本周"), QStringLiteral("更早")};
        QHash<QString, QVector<Entry>> buckets;
        for (const Entry& e : imgs) buckets[dateBucket(e.mtime, now)].push_back(e);
        for (const QString& b : order)
            if (buckets.contains(b)) m_groups.push_back({b, buckets.value(b)});
    } else {
        if (!imgs.isEmpty()) m_groups.push_back({QStringLiteral("图像"), imgs});
    }
}
```

The final `rebuildGroups()` contains exactly: `byName`, the folder filter+sort, `lessImg`, the image filter+sort+`std::reverse`, and the group assembly (date buckets or single "图像" group).

- [ ] **Step 4: Implement `setGroupMode`/`setSort`/`setSearch` (re-group, no rescan)**

Replace those three stubs in `ui/src/BrowseModel.cpp` with:

```cpp
void BrowseModel::setGroupMode(GroupMode mode) {
    if (mode == m_groupMode) return;
    m_groupMode = mode;
    if (m_state == State::Ready || m_state == State::Empty) { rebuildGroups(); emit reset(); }
}
void BrowseModel::setSort(SortMode mode, bool descending) {
    if (mode == m_sortMode && descending == m_descending) return;
    m_sortMode = mode; m_descending = descending;
    if (m_state == State::Ready || m_state == State::Empty) { rebuildGroups(); emit reset(); }
}
void BrowseModel::setSearch(const QString& text) {
    if (text == m_search) return;
    m_search = text;
    if (m_state == State::Ready || m_state == State::Empty) { rebuildGroups(); emit reset(); }
}
```

> Note: `setSort`/`setGroupMode`/`setSearch` set state BEFORE the first scan completes simply by storing the field; the Task-3 tests call them before `setDirectory`, so the values are already in place when `onScanFinished()` calls `rebuildGroups()`.

- [ ] **Step 5: Build + run to verify ALL pass**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBrowseModel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BrowseModel$" --output-on-failure
```
Expected: PASS (7 of 7).

- [ ] **Step 6: Commit**

```bash
git add tests/BrowseModelTest.cpp ui/src/BrowseModel.cpp
git commit -m "feat(browse): folders-first, date/name grouping, sort + substring search"
```

---

## Task 4: Stale-scan guard regression + full gate

**Files:**
- Modify: `tests/BrowseModelTest.cpp`

- [ ] **Step 1: Add a failing-safe test that a fast directory switch lands on the LAST dir**

Add this slot:

```cpp
    void rapidSwitchKeepsLastDirectory() {
        QTemporaryDir a, b; QVERIFY(a.isValid()); QVERIFY(b.isValid());
        writePng(QDir(a.path()).filePath("a.png"), 10, 10);
        writePng(QDir(b.path()).filePath("b1.png"), 10, 10);
        writePng(QDir(b.path()).filePath("b2.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(a.path());
        m.setDirectory(b.path());   // 立刻切到 b，作废 a 的扫描
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.currentDir(), b.path());
        QCOMPARE(m.totalImages(), 2);   // b 的两张，a 的过期结果被丢弃
    }
```

- [ ] **Step 2: Build + run — expect PASS (the generation guard from Task 2 already handles this)**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBrowseModel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BrowseModel$" --output-on-failure
```
Expected: PASS (8 of 8). The `if (r.generation != m_generation) return;` guard in `onScanFinished()` (Task 2) discards the stale `a` result. If this FAILS, the generation guard is broken — fix `onScanFinished`, do not weaken the test.

> Note: `QFutureWatcher::setFuture` replaces the watched future, so only the latest scan's `finished` is observed in practice; the generation check is the belt-and-suspenders guard the spec (F8) requires and this test locks it.

- [ ] **Step 3: Full regression**

Run:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure
```
Expected: all suites pass (existing 62 + `BrowseModel`).

- [ ] **Step 4: Commit**

```bash
git add tests/BrowseModelTest.cpp
git commit -m "test(browse): lock stale-scan generation guard on rapid directory switch"
```

---

## Self-Review (completed by plan author)

**1. Spec coverage:** §组件 BrowseModel(条目字段、setDirectory/setGroupMode/setSort/setSearch、分组规则、文件夹优先)→ Tasks 2–3 ✓. F2 异步扫描(QtConcurrent off-GUI + Loading)→ Task 2 ✓. 新点1 状态机信号 `stateChanged(State, detail)` → Task 2 ✓. F5 排序枚举 `SortMode{Name,Date,Size,Type}` + F5a 升降序(date 默认降序)→ Task 3 ✓. F5b 搜索仅 Substring → Task 3 `setSearch` ✓. F8 失效结果防护(generation)→ Tasks 2,4 ✓. 空/错误态(F4 的数据侧)→ Task 2 (Empty/Error) ✓. 像素尺寸用 QImageReader::size() (R2) → Task 2 `scan` ✓. (视图占位 UI 属 Plan ④;本 plan 只做数据侧状态。)

**2. Placeholder scan:** 无 TBD/TODO;每步含完整代码与命令;最终 `rebuildGroups()` 只含 `byName` + folder filter/sort + `lessImg` + image filter/sort/reverse + 分组装配,无草稿残留。

**3. 类型一致性:** `Entry`/`State`/`Kind`/`GroupMode`/`SortMode` 在 .h 定义,测试与 .cpp 一致使用;`stateChanged` 签名带完整限定 `janus::ui::BrowseModel::State`(`Q_ENUM` 已声明;QtConcurrent 结果经 `QFutureWatcher` 在 GUI 线程交付,无需手动 qRegisterMetaType)。`scan` 为 static、仅用入参(registry/dir/generation),不触 GUI——线程安全。
