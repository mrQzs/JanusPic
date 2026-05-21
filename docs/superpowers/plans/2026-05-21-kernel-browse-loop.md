# 内核浏览闭环（切片 1）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 零插件下把 JanusPic 内核做成一个顺手的日常看图器——打开文件/文件夹后用方向键浏览整个文件夹，滚轮指针锚定缩放、拖拽平移，适应/实际/全屏，并记住最近文件。

**Architecture:** 在现有微内核脚手架上：core 新增 `DirectoryNavigator`（目录游标）与 `RecentFiles`（MRU），`ICoreContext` 追加 `navigator()`；ui 用 `QGraphicsView` 子类 `ImageView` 替换 `QLabel` 画布并实现 `IPyramidViewer`；`MainWindow` 接入导航/缩放/全屏/拖放。纯逻辑用 Qt Test 单测，UI 走手动验收。

**Tech Stack:** C++20 / Qt 6.10.1（Core/Gui/Widgets/Test）/ CMake（VS 2022 生成器）/ 本地 `3rdparty/`。规格见 `docs/superpowers/specs/2026-05-21-kernel-browse-loop-design.md`。

> **提交说明**：本仓库尚无任何 commit，且 `3rdparty/` 未被 `.gitignore` 排除。各任务的 **Commit 步骤假定已完成 Task 0（git 基线）**。若你暂不入库，跳过每个任务的 Commit 步骤即可，其余照常执行、构建、验收。

---

## 文件结构总览

**新增**
- `core/include/janus/core/IDirectoryNavigator.h` — 目录浏览游标接口（导出）
- `core/src/DirectoryNavigator.h` / `.cpp` — 实现（私有，构造注入 `IImageSourceRegistry*`）
- `core/include/janus/core/RecentFiles.h` + `core/src/RecentFiles.cpp` — MRU 最近文件（导出）
- `ui/src/ImageView.h` / `.cpp` — `QGraphicsView` 画布，实现 `IPyramidViewer`（私有于 ui）
- `tests/CMakeLists.txt`、`tests/DirectoryNavigatorTest.cpp`、`tests/RecentFilesTest.cpp`

**修改**
- `core/include/janus/core/ICoreContext.h`（+`navigator()`）、`core/src/CoreContext.cpp`（持有并实现）
- `core/CMakeLists.txt`、`ui/CMakeLists.txt`、根 `CMakeLists.txt`（+Test 组件、+`enable_testing()`、+`add_subdirectory(tests)`）
- `ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`（画布替换 + 动作 + 拖放）

**常用命令**（VS 多配置，Debug）
- 配置：`cmake --preset vs-x64`
- 全量构建：`cmake --build build/vs-x64 --config Debug`
- 构建单目标：`cmake --build build/vs-x64 --config Debug --target <target>`
- 跑测试：`ctest --test-dir build/vs-x64 -C Debug --output-on-failure`

---

## Task 0:（可选）Git 基线

**Files:**
- Modify: `.gitignore`

- [ ] **Step 1: 排除大体积预编译依赖**

把 `3rdparty/` 追加到 `.gitignore` 末尾（其余预编译产物已在内）：

```gitignore
3rdparty/
```

- [ ] **Step 2: 建立初始提交**

```bash
cd D:/Code/JanusPic
git add -A
git commit -m "chore: initial commit of JanusPic v2 scaffold

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

预期：首个提交建立；`git status` 显示干净（`3rdparty/`、`build/` 被忽略）。

> 若你希望把 `.agents/ .gemini/ .claude/ _bmad/ _bmad-output/` 也排除，自行追加到 `.gitignore` 后再提交。

---

## Task 1: DirectoryNavigator + 接入 `ICoreContext::navigator()`

**Files:**
- Create: `core/include/janus/core/IDirectoryNavigator.h`
- Create: `core/src/DirectoryNavigator.h`, `core/src/DirectoryNavigator.cpp`
- Modify: `core/include/janus/core/ICoreContext.h`, `core/src/CoreContext.cpp`, `core/CMakeLists.txt`
- Modify: `CMakeLists.txt`（根：+Test、enable_testing、add_subdirectory）
- Create: `tests/CMakeLists.txt`, `tests/DirectoryNavigatorTest.cpp`

- [ ] **Step 1: 根 CMake 加 Test 组件与 tests 子目录**

`CMakeLists.txt`：把 `find_package(Qt6 ...)` 一行改为含 `Test`：

```cmake
find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Widgets Test)
```

并在 `add_subdirectory(plugins)` 之后追加：

```cmake
enable_testing()
add_subdirectory(tests)
```

- [ ] **Step 2: 创建 `tests/CMakeLists.txt`**

```cmake
# Qt Test 单元测试（纯逻辑）。测试 exe 输出到 bin/<config>，与 windeployqt
# 部署的 Qt DLL 及 janus-*.dll 同目录，故全量构建后可直接 ctest。
add_executable(tDirectoryNavigator DirectoryNavigatorTest.cpp)
target_link_libraries(tDirectoryNavigator PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DirectoryNavigator COMMAND tDirectoryNavigator)

add_executable(tRecentFiles RecentFilesTest.cpp)
target_link_libraries(tRecentFiles PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME RecentFiles COMMAND tRecentFiles)
```

> 注意：本任务先只让 `tDirectoryNavigator` 通过；`tRecentFiles.cpp` 在 Task 2 创建。为让本任务可配置，**本步先只写 `tDirectoryNavigator` 那两行 + add_test**，`tRecentFiles` 的两段在 Task 2 再补。

实际本步写入：

```cmake
add_executable(tDirectoryNavigator DirectoryNavigatorTest.cpp)
target_link_libraries(tDirectoryNavigator PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DirectoryNavigator COMMAND tDirectoryNavigator)
```

- [ ] **Step 3: 写失败测试 `tests/DirectoryNavigatorTest.cpp`**

```cpp
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

using namespace janus;

namespace {
void touch(const QDir& dir, const QString& name) {
    QFile f(dir.absoluteFilePath(name));
    f.open(QIODevice::WriteOnly);
    f.write("x");
    f.close();
}
core::IDirectoryNavigator* navFor(core::CoreContext& ctx) { return ctx.navigator(); }
}  // namespace

class DirectoryNavigatorTest : public QObject {
    Q_OBJECT
private slots:
    void scansSortsAndPages();
    void wrapsAroundBothWays();
    void locatesSeedFile();
    void emptyFolderReturnsFalse();
};

void DirectoryNavigatorTest::scansSortsAndPages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    touch(dir, "img10.png"); touch(dir, "img2.png"); touch(dir, "img1.png");
    touch(dir, "notes.txt");   // 非图片，应被过滤

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    base::Logger& log = base::Logger::instance();
    core::CoreContext ctx(&log, &cfg);
    ctx.registerBuiltinImageSources();

    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("img1.png")));
    QCOMPARE(nav->count(), 3);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("img1.png"));
    QCOMPARE(QFileInfo(nav->next()).fileName(),        QStringLiteral("img2.png"));
    QCOMPARE(QFileInfo(nav->next()).fileName(),        QStringLiteral("img10.png"));
}

void DirectoryNavigatorTest::wrapsAroundBothWays() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "b.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("a.png")));
    QCOMPARE(QFileInfo(nav->previous()).fileName(), QStringLiteral("b.png")); // 环绕到末
    QCOMPARE(QFileInfo(nav->next()).fileName(),     QStringLiteral("a.png")); // 环绕回首
}

void DirectoryNavigatorTest::locatesSeedFile() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "a.png"); touch(dir, "b.png"); touch(dir, "c.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("b.png")));
    QCOMPARE(nav->index(), 1);
    QCOMPARE(QFileInfo(nav->currentPath()).fileName(), QStringLiteral("b.png"));
}

void DirectoryNavigatorTest::emptyFolderReturnsFalse() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "readme.txt");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(!nav->setCurrent(dir.absoluteFilePath("readme.txt")));
    QCOMPARE(nav->count(), 0);
    QCOMPARE(nav->index(), -1);
    QVERIFY(nav->next().isEmpty());
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DirectoryNavigatorTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "DirectoryNavigatorTest.moc"
```

- [ ] **Step 4: 配置并构建测试，确认失败（红）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tDirectoryNavigator
```
Expected: 编译失败——`janus/core/IDirectoryNavigator.h` 不存在、`ctx.navigator()` 不是成员。

- [ ] **Step 5: 创建接口 `core/include/janus/core/IDirectoryNavigator.h`**

```cpp
#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>

namespace janus::core {

// 目录浏览游标：对某图片所在文件夹建立排序后的可显示图片列表，提供前后翻页（环绕）。
// 列表为 setCurrent 时刻的快照（无文件监控，属后续切片）。
class JANUS_CORE_API IDirectoryNavigator {
public:
    virtual ~IDirectoryNavigator() = default;

    // 以 seedPath（文件或目录）为基准扫描所在目录、建立列表并定位游标。
    // seed 为文件则定位到它；为目录则定位首张。返回是否至少有一张可显示图片。
    virtual bool    setCurrent(const QString& seedPath) = 0;
    virtual QString next()        = 0;   // 移到下一张并返回其路径（环绕）；空列表返回 {}
    virtual QString previous()    = 0;
    virtual QString first()       = 0;
    virtual QString last()        = 0;
    virtual QString currentPath() const = 0;
    virtual int     index()       const = 0;   // 当前游标下标；空列表为 -1
    virtual int     count()       const = 0;
};

}  // namespace janus::core
```

- [ ] **Step 6: 创建 `core/src/DirectoryNavigator.h`**

```cpp
#pragma once

#include "janus/core/IDirectoryNavigator.h"

#include <QStringList>

namespace janus::core {

class IImageSourceRegistry;

class DirectoryNavigator final : public IDirectoryNavigator {
public:
    explicit DirectoryNavigator(IImageSourceRegistry* registry);

    bool    setCurrent(const QString& seedPath) override;
    QString next()        override;
    QString previous()    override;
    QString first()       override;
    QString last()        override;
    QString currentPath() const override;
    int     index()       const override { return m_index; }
    int     count()       const override { return int(m_entries.size()); }

private:
    void rescan(const QString& dirPath);

    IImageSourceRegistry* m_registry = nullptr;
    QStringList           m_entries;   // 已排序的绝对路径
    int                   m_index = -1;
};

}  // namespace janus::core
```

- [ ] **Step 7: 创建 `core/src/DirectoryNavigator.cpp`**

```cpp
#include "DirectoryNavigator.h"

#include "janus/core/IImageSource.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace janus::core {

DirectoryNavigator::DirectoryNavigator(IImageSourceRegistry* registry)
    : m_registry(registry) {}

bool DirectoryNavigator::setCurrent(const QString& seedPath) {
    const QFileInfo info(seedPath);
    QString dirPath;
    QString targetFile;   // 绝对路径；seed 为目录时为空
    if (info.isDir()) {
        dirPath = info.absoluteFilePath();
    } else {
        dirPath    = info.absolutePath();
        targetFile = info.absoluteFilePath();
    }

    rescan(dirPath);
    if (m_entries.isEmpty()) { m_index = -1; return false; }

    if (targetFile.isEmpty()) {
        m_index = 0;                       // 目录 seed -> 首张
    } else {
        m_index = 0;                       // 找不到则回退首张
        for (int i = 0; i < m_entries.size(); ++i) {
            if (QString::compare(m_entries.at(i), targetFile, Qt::CaseInsensitive) == 0) {
                m_index = i; break;
            }
        }
    }
    return true;
}

void DirectoryNavigator::rescan(const QString& dirPath) {
    m_entries.clear();
    m_index = -1;

    const QStringList exts = m_registry ? m_registry->supportedExtensions() : QStringList{};
    QStringList filters;
    for (const QString& e : exts) {
        const QString pat = QStringLiteral("*.") + e.toLower();
        if (!filters.contains(pat)) filters << pat;
    }
    if (filters.isEmpty()) return;

    const QFileInfoList files =
        QDir(dirPath).entryInfoList(filters, QDir::Files, QDir::NoSort);

    QStringList paths;
    paths.reserve(files.size());
    for (const QFileInfo& fi : files) paths << fi.absoluteFilePath();

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(paths.begin(), paths.end(),
              [&collator](const QString& a, const QString& b) {
                  return collator.compare(QFileInfo(a).fileName(),
                                          QFileInfo(b).fileName()) < 0;
              });
    m_entries = std::move(paths);
}

QString DirectoryNavigator::currentPath() const {
    if (m_index < 0 || m_index >= int(m_entries.size())) return {};
    return m_entries.at(m_index);
}

QString DirectoryNavigator::next() {
    if (m_entries.isEmpty()) return {};
    m_index = (m_index + 1) % int(m_entries.size());
    return currentPath();
}

QString DirectoryNavigator::previous() {
    if (m_entries.isEmpty()) return {};
    const int n = int(m_entries.size());
    m_index = (m_index - 1 + n) % n;
    return currentPath();
}

QString DirectoryNavigator::first() {
    if (m_entries.isEmpty()) return {};
    m_index = 0;
    return currentPath();
}

QString DirectoryNavigator::last() {
    if (m_entries.isEmpty()) return {};
    m_index = int(m_entries.size()) - 1;
    return currentPath();
}

}  // namespace janus::core
```

- [ ] **Step 8: `ICoreContext` 追加 `navigator()`**

`core/include/janus/core/ICoreContext.h`：在 `class IDocumentSession;` 旁加前置声明，并在 `imageSources()` 后加一行：

前置声明区改为：
```cpp
class IDocumentSession;
class IImageSourceRegistry;
class IDirectoryNavigator;
```
方法区在 `imageSources()` 之后追加：
```cpp
    virtual IDirectoryNavigator*  navigator()    const noexcept = 0;
```

- [ ] **Step 9: `CoreContext` 持有并实现 `navigator()`**

`core/src/CoreContext.cpp`：

顶部 include 区加：
```cpp
#include "DirectoryNavigator.h"
```
（与现有 `#include "DocumentSession.h"` 等并列）

`struct CoreContext::Impl` 内、在 `ImageSourceRegistry imageSources;` 之后加：
```cpp
    DirectoryNavigator navigator{&imageSources};
```
（必须在 `imageSources` 之后声明，保证构造顺序）

在 `IImageSourceRegistry* CoreContext::imageSources() ...` 那行之后追加实现：
```cpp
IDirectoryNavigator*  CoreContext::navigator()    const noexcept { return &m_impl->navigator; }
```

并在 `core/include/janus/core/CoreContext.h` 的方法声明区，于 `imageSources()` 声明之后加：
```cpp
    IDirectoryNavigator*  navigator()    const noexcept override;
```
（同时确认 `CoreContext.h` 顶部已有 `#include "janus/core/ICoreContext.h"`，`IDirectoryNavigator` 由该头前置声明引入；无需额外 include）

- [ ] **Step 10: core/CMakeLists.txt 登记新文件**

把新文件加入对应列表：

`_public_headers` 增加：
```cmake
    include/janus/core/IDirectoryNavigator.h
```
`_sources` 增加：
```cmake
    src/DirectoryNavigator.cpp
    src/DirectoryNavigator.h
```

- [ ] **Step 11: 构建并跑测试（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
ctest --test-dir build/vs-x64 -C Debug -R DirectoryNavigator --output-on-failure
```
Expected: 全量构建成功；`DirectoryNavigator` 测试 `Passed`（4 个槽全过）。

- [ ] **Step 12: Commit**

```bash
git add CMakeLists.txt tests/CMakeLists.txt tests/DirectoryNavigatorTest.cpp \
        core/include/janus/core/IDirectoryNavigator.h \
        core/include/janus/core/ICoreContext.h core/include/janus/core/CoreContext.h \
        core/src/DirectoryNavigator.h core/src/DirectoryNavigator.cpp \
        core/src/CoreContext.cpp core/CMakeLists.txt
git commit -m "feat(core): directory navigator + ICoreContext::navigator()

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 2: RecentFiles（MRU 最近文件）

**Files:**
- Create: `core/include/janus/core/RecentFiles.h`, `core/src/RecentFiles.cpp`
- Modify: `core/CMakeLists.txt`
- Create: `tests/RecentFilesTest.cpp`; Modify: `tests/CMakeLists.txt`

- [ ] **Step 1: 在 `tests/CMakeLists.txt` 追加 RecentFiles 测试目标**

文件末尾追加：
```cmake
add_executable(tRecentFiles RecentFilesTest.cpp)
target_link_libraries(tRecentFiles PRIVATE
    janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME RecentFiles COMMAND tRecentFiles)
```

- [ ] **Step 2: 写失败测试 `tests/RecentFilesTest.cpp`**

```cpp
#include "janus/core/RecentFiles.h"
#include "janus/base/ConfigStore.h"

#include <QtTest>
#include <QCoreApplication>
#include <QHash>
#include <QStringList>
#include <QVariant>

using namespace janus;

namespace {
// 内存版 IConfigStore，隔离测试不碰真实 QSettings。
class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& def) const override { return m.value(k, def); }
    void     set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void     remove(const QString& k) override { m.remove(k); }
    void     sync() override {}
private:
    QHash<QString, QVariant> m;
};
}  // namespace

class RecentFilesTest : public QObject {
    Q_OBJECT
private slots:
    void prependsAndDedupes();
    void capsToMax();
    void clearEmpties();
};

void RecentFilesTest::prependsAndDedupes() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    recent.add(QStringLiteral("C:/img/a.png"));
    recent.add(QStringLiteral("C:/img/b.png"));
    recent.add(QStringLiteral("C:/img/a.png"));   // 重复 -> 置顶且去重
    const QStringList items = recent.items();
    QCOMPARE(items.size(), 2);
    QVERIFY(items.first().endsWith(QStringLiteral("a.png")));
    QVERIFY(items.at(1).endsWith(QStringLiteral("b.png")));
}

void RecentFilesTest::capsToMax() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 3);
    recent.add(QStringLiteral("C:/1.png"));
    recent.add(QStringLiteral("C:/2.png"));
    recent.add(QStringLiteral("C:/3.png"));
    recent.add(QStringLiteral("C:/4.png"));
    const QStringList items = recent.items();
    QCOMPARE(items.size(), 3);
    QVERIFY(items.first().endsWith(QStringLiteral("4.png")));
    QVERIFY(!items.join(QLatin1Char(';')).contains(QStringLiteral("1.png")));
}

void RecentFilesTest::clearEmpties() {
    FakeConfig cfg;
    core::RecentFiles recent(&cfg, 5);
    recent.add(QStringLiteral("C:/x.png"));
    recent.clear();
    QVERIFY(recent.items().isEmpty());
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    RecentFilesTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "RecentFilesTest.moc"
```

- [ ] **Step 3: 配置并构建测试，确认失败（红）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tRecentFiles
```
Expected: 编译失败——`janus/core/RecentFiles.h` 不存在。

- [ ] **Step 4: 创建 `core/include/janus/core/RecentFiles.h`**

```cpp
#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>
#include <QStringList>

namespace janus::base { class IConfigStore; }

namespace janus::core {

// 最近文件 MRU 列表，持久化到 IConfigStore（默认上限 5）。
class JANUS_CORE_API RecentFiles {
public:
    explicit RecentFiles(janus::base::IConfigStore* config,
                         int maxItems = 5,
                         QString key = QStringLiteral("recentFiles"));

    void        add(const QString& path);   // 规范化 -> 置顶 -> 去重(忽略大小写) -> 截断 -> 持久化
    QStringList items() const;               // 由近到远
    void        clear();

private:
    janus::base::IConfigStore* m_config = nullptr;
    int                        m_max = 5;
    QString                    m_key;
};

}  // namespace janus::core
```

- [ ] **Step 5: 创建 `core/src/RecentFiles.cpp`**

```cpp
#include "janus/core/RecentFiles.h"

#include "janus/base/ConfigStore.h"

#include <QDir>
#include <QFileInfo>

#include <utility>

namespace janus::core {

namespace {
QString normalize(const QString& path) {
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}
}  // namespace

RecentFiles::RecentFiles(janus::base::IConfigStore* config, int maxItems, QString key)
    : m_config(config), m_max(maxItems > 0 ? maxItems : 5), m_key(std::move(key)) {}

QStringList RecentFiles::items() const {
    if (!m_config) return {};
    return m_config->get(m_key, QStringList{}).toStringList();
}

void RecentFiles::add(const QString& path) {
    if (!m_config || path.isEmpty()) return;
    const QString norm = normalize(path);

    QStringList list = items();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (QString::compare(normalize(list.at(i)), norm, Qt::CaseInsensitive) == 0)
            list.removeAt(i);
    }
    list.prepend(norm);
    while (list.size() > m_max) list.removeLast();

    m_config->set(m_key, list);
    m_config->sync();
}

void RecentFiles::clear() {
    if (!m_config) return;
    m_config->remove(m_key);
    m_config->sync();
}

}  // namespace janus::core
```

- [ ] **Step 6: core/CMakeLists.txt 登记新文件**

`_public_headers` 增加：
```cmake
    include/janus/core/RecentFiles.h
```
`_sources` 增加：
```cmake
    src/RecentFiles.cpp
```

- [ ] **Step 7: 构建并跑测试（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 构建成功；`DirectoryNavigator` 与 `RecentFiles` 两个测试均 `Passed`。

- [ ] **Step 8: Commit**

```bash
git add core/include/janus/core/RecentFiles.h core/src/RecentFiles.cpp \
        core/CMakeLists.txt tests/CMakeLists.txt tests/RecentFilesTest.cpp
git commit -m "feat(core): recent files MRU list

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 3: ImageView（QGraphicsView 画布，实现 IPyramidViewer）

**Files:**
- Create: `ui/src/ImageView.h`, `ui/src/ImageView.cpp`
- Modify: `ui/CMakeLists.txt`

> UI 类无自动化测试，本任务以「能编译、不崩」为门槛，真实交互在 Task 5 手动验收。

- [ ] **Step 1: 创建 `ui/src/ImageView.h`**

```cpp
#pragma once

#include "janus/core/IPyramidViewer.h"

#include <QGraphicsView>

class QGraphicsScene;
class QGraphicsPixmapItem;
class QImage;
class QResizeEvent;
class QWheelEvent;

namespace janus::ui {

// 看图画布：QGraphicsView + 单个 pixmap item。滚轮指针锚定缩放、拖拽平移。
class ImageView final : public QGraphicsView, public janus::core::IPyramidViewer {
    Q_OBJECT
public:
    explicit ImageView(QWidget* parent = nullptr);
    ~ImageView() override;

    void setImage(const QImage& img);   // 替换当前图，按默认模式（大于视口->适应，否则 1:1）
    void clearImage();

    // IPyramidViewer
    QSize   imageSize() const noexcept override;
    qreal   zoom()      const noexcept override;
    void    setZoom(qreal factor)       override;
    QPointF center()    const noexcept  override;
    void    setCenter(QPointF pt)       override;

public slots:
    void fitToWindow();   // 模式 -> Fit
    void actualSize();    // 模式 -> Actual（1:1）
    void zoomIn();        // 模式 -> Free
    void zoomOut();

signals:
    void zoomChanged(qreal factor);

protected:
    void wheelEvent(QWheelEvent* e)   override;
    void resizeEvent(QResizeEvent* e) override;

private:
    enum class Mode { Fit, Actual, Free };
    void setAbsoluteScale(qreal s);   // 围绕视图中心，钳制到 [kMin,kMax]
    void zoomBy(qreal factor);        // 围绕视图中心相对缩放
    void refit();                     // fitInView + 同步 m_scale

    QGraphicsScene*      m_scene = nullptr;
    QGraphicsPixmapItem* m_item  = nullptr;
    Mode                 m_mode  = Mode::Fit;
    qreal                m_scale = 1.0;

    static constexpr qreal kMin  = 0.02;
    static constexpr qreal kMax  = 64.0;
    static constexpr qreal kStep = 1.25;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 创建 `ui/src/ImageView.cpp`**

```cpp
#include "ImageView.h"

#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QResizeEvent>
#include <QTransform>
#include <QWheelEvent>

#include <algorithm>

namespace janus::ui {

ImageView::ImageView(QWidget* parent) : QGraphicsView(parent) {
    m_scene = new QGraphicsScene(this);
    m_item  = m_scene->addPixmap(QPixmap());
    setScene(m_scene);

    setRenderHint(QPainter::SmoothPixmapTransform, true);
    setRenderHint(QPainter::Antialiasing, true);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setAlignment(Qt::AlignCenter);
    setBackgroundRole(QPalette::Dark);
    setFrameShape(QFrame::NoFrame);
}

ImageView::~ImageView() = default;

void ImageView::setImage(const QImage& img) {
    m_item->setPixmap(QPixmap::fromImage(img));
    m_scene->setSceneRect(m_item->boundingRect());
    const QSize vp = viewport()->size();
    if (!img.isNull() && (img.width() > vp.width() || img.height() > vp.height()))
        fitToWindow();
    else
        actualSize();
}

void ImageView::clearImage() {
    m_item->setPixmap(QPixmap());
    m_scene->setSceneRect(QRectF());
}

QSize ImageView::imageSize() const noexcept {
    return m_item ? m_item->pixmap().size() : QSize();
}

qreal ImageView::zoom() const noexcept { return m_scale; }

QPointF ImageView::center() const noexcept {
    return mapToScene(viewport()->rect().center());
}

void ImageView::setCenter(QPointF pt) { centerOn(pt); }

void ImageView::setAbsoluteScale(qreal s) {
    s = std::clamp(s, kMin, kMax);
    const auto saved = transformationAnchor();
    setTransformationAnchor(QGraphicsView::AnchorViewCenter);
    QTransform t; t.scale(s, s);
    setTransform(t);
    setTransformationAnchor(saved);
    m_scale = s;
    emit zoomChanged(m_scale);
}

void ImageView::zoomBy(qreal factor) { setAbsoluteScale(m_scale * factor); }

void ImageView::refit() {
    if (!m_item || m_item->pixmap().isNull()) return;
    fitInView(m_item, Qt::KeepAspectRatio);
    m_scale = transform().m11();
    emit zoomChanged(m_scale);
}

void ImageView::fitToWindow() { m_mode = Mode::Fit;    refit(); }
void ImageView::actualSize()  { m_mode = Mode::Actual; setAbsoluteScale(1.0); }
void ImageView::zoomIn()      { m_mode = Mode::Free;   zoomBy(kStep); }
void ImageView::zoomOut()     { m_mode = Mode::Free;   zoomBy(1.0 / kStep); }

void ImageView::setZoom(qreal factor) { m_mode = Mode::Free; setAbsoluteScale(factor); }

void ImageView::wheelEvent(QWheelEvent* e) {
    if (!m_item || m_item->pixmap().isNull()) { QGraphicsView::wheelEvent(e); return; }
    const int dy = e->angleDelta().y();
    if (dy == 0) { QGraphicsView::wheelEvent(e); return; }

    qreal factor = dy > 0 ? kStep : 1.0 / kStep;
    const qreal target = std::clamp(m_scale * factor, kMin, kMax);
    factor = target / m_scale;                 // 钳制后的实际增量
    if (qFuzzyCompare(factor, qreal(1.0))) { e->accept(); return; }

    m_mode = Mode::Free;
    scale(factor, factor);                     // 相对缩放 + AnchorUnderMouse => 指针锚定
    m_scale = transform().m11();
    emit zoomChanged(m_scale);
    e->accept();
}

void ImageView::resizeEvent(QResizeEvent* e) {
    QGraphicsView::resizeEvent(e);
    if (m_mode == Mode::Fit) refit();
}

}  // namespace janus::ui
```

- [ ] **Step 3: ui/CMakeLists.txt 登记新文件**

`_sources` 增加：
```cmake
    src/ImageView.cpp
    src/ImageView.h
```

- [ ] **Step 4: 构建（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target janus-ui
```
Expected: `janus-ui` 编译链接成功（ImageView 暂未被引用，仅验证可编译）。

- [ ] **Step 5: Commit**

```bash
git add ui/src/ImageView.h ui/src/ImageView.cpp ui/CMakeLists.txt
git commit -m "feat(ui): QGraphicsView image canvas implementing IPyramidViewer

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 4: MainWindow 接入（画布 + 导航 + 最近 + 全屏 + 拖放）

**Files:**
- Modify: `ui/include/janus/ui/MainWindow.h`（整体替换）
- Modify: `ui/src/MainWindow.cpp`（整体替换）

- [ ] **Step 1: 整体替换 `ui/include/janus/ui/MainWindow.h`**

```cpp
#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QHash>
#include <QMainWindow>
#include <QString>

#include <memory>

class QMenu;

namespace janus::core   { class ICoreContext; class RecentFiles; }
namespace janus::plugin { struct Command; }

namespace janus::ui {

class ImageView;

class JANUS_UI_API MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private slots:
    void onActionOpen();
    void onActionOpenFolder();
    void onActionFullScreen();
    void onActionAbout();

    void onNavNext();
    void onNavPrev();
    void onNavFirst();
    void onNavLast();

    void onPluginCommand(QString commandId);                  // queued from any thread
    void onDocumentEvent(QString topic, QVariantMap payload); // queued from any thread
    void onZoomChanged(qreal factor);

private:
    void buildMenus();
    void wireBusSubscriptions();
    void wireCommandRegistry();
    void openPath(const QString& path);   // setCurrent + openCurrent
    void openCurrent();                   // open navigator()->currentPath()
    void updateStatus();
    void rebuildRecentMenu();
    QMenu* ensureMenuForAnchor(const QString& anchor);

    janus::core::ICoreContext*               m_ctx        = nullptr;
    ImageView*                               m_view       = nullptr;
    QMenu*                                   m_fileMenu   = nullptr;
    QMenu*                                   m_recentMenu = nullptr;
    QMenu*                                   m_viewMenu   = nullptr;
    QMenu*                                   m_pluginMenu = nullptr;
    QMenu*                                   m_helpMenu   = nullptr;
    QHash<QString, QMenu*>                   m_anchorMenus;
    std::unique_ptr<janus::core::RecentFiles> m_recent;
    qreal                                    m_zoom       = 1.0;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 整体替换 `ui/src/MainWindow.cpp`**

```cpp
#include "janus/ui/MainWindow.h"

#include "ImageView.h"

#include "janus/core/ICoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/RecentFiles.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"

#include <QAction>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QStatusBar>
#include <QStringList>
#include <QVariantMap>

namespace janus::ui {

MainWindow::MainWindow(janus::core::ICoreContext* ctx, QWidget* parent)
    : QMainWindow(parent), m_ctx(ctx) {
    setWindowTitle(QStringLiteral("JanusPic"));
    resize(1200, 800);
    setAcceptDrops(true);

    m_view = new ImageView(this);
    setCentralWidget(m_view);
    connect(m_view, &ImageView::zoomChanged, this, &MainWindow::onZoomChanged);

    statusBar()->showMessage(QStringLiteral("就绪 — 打开图片或文件夹 (Ctrl+O)"));

    if (m_ctx && m_ctx->config())
        m_recent = std::make_unique<janus::core::RecentFiles>(m_ctx->config(), 5);

    buildMenus();
    rebuildRecentMenu();
    wireBusSubscriptions();
    wireCommandRegistry();
}

MainWindow::~MainWindow() = default;

void MainWindow::buildMenus() {
    m_fileMenu   = menuBar()->addMenu(QStringLiteral("文件(&F)"));
    m_viewMenu   = menuBar()->addMenu(QStringLiteral("视图(&V)"));
    m_pluginMenu = menuBar()->addMenu(QStringLiteral("插件(&P)"));
    m_helpMenu   = menuBar()->addMenu(QStringLiteral("帮助(&H)"));

    m_anchorMenus.insert(QStringLiteral("main_menu/file"),    m_fileMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/view"),    m_viewMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/plugins"), m_pluginMenu);
    m_anchorMenus.insert(QStringLiteral("main_menu/help"),    m_helpMenu);

    auto* openAct = m_fileMenu->addAction(QStringLiteral("打开(&O)..."));
    openAct->setShortcut(QKeySequence::Open);
    connect(openAct, &QAction::triggered, this, &MainWindow::onActionOpen);

    auto* openDirAct = m_fileMenu->addAction(QStringLiteral("打开文件夹(&D)..."));
    openDirAct->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    connect(openDirAct, &QAction::triggered, this, &MainWindow::onActionOpenFolder);

    m_recentMenu = m_fileMenu->addMenu(QStringLiteral("最近文件(&R)"));

    m_fileMenu->addSeparator();
    auto* quitAct = m_fileMenu->addAction(QStringLiteral("退出(&X)"));
    quitAct->setShortcut(QKeySequence::Quit);
    connect(quitAct, &QAction::triggered, this, &QWidget::close);

    // 视图 — 缩放
    auto* fitAct = m_viewMenu->addAction(QStringLiteral("适应窗口"));
    fitAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(fitAct, &QAction::triggered, m_view, &ImageView::fitToWindow);

    auto* actualAct = m_viewMenu->addAction(QStringLiteral("实际大小"));
    actualAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_1));
    connect(actualAct, &QAction::triggered, m_view, &ImageView::actualSize);

    auto* zoomInAct = m_viewMenu->addAction(QStringLiteral("放大"));
    zoomInAct->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Plus),
                             QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    connect(zoomInAct, &QAction::triggered, m_view, &ImageView::zoomIn);

    auto* zoomOutAct = m_viewMenu->addAction(QStringLiteral("缩小"));
    zoomOutAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Minus));
    connect(zoomOutAct, &QAction::triggered, m_view, &ImageView::zoomOut);

    m_viewMenu->addSeparator();

    // 视图 — 浏览（同时 addAction 到窗口，保证全屏隐藏菜单后快捷键仍生效）
    auto* prevAct = m_viewMenu->addAction(QStringLiteral("上一张"));
    prevAct->setShortcut(QKeySequence(Qt::Key_Left));
    connect(prevAct, &QAction::triggered, this, &MainWindow::onNavPrev);
    addAction(prevAct);

    auto* nextAct = m_viewMenu->addAction(QStringLiteral("下一张"));
    nextAct->setShortcut(QKeySequence(Qt::Key_Right));
    connect(nextAct, &QAction::triggered, this, &MainWindow::onNavNext);
    addAction(nextAct);

    auto* firstAct = m_viewMenu->addAction(QStringLiteral("第一张"));
    firstAct->setShortcut(QKeySequence(Qt::Key_Home));
    connect(firstAct, &QAction::triggered, this, &MainWindow::onNavFirst);
    addAction(firstAct);

    auto* lastAct = m_viewMenu->addAction(QStringLiteral("最后一张"));
    lastAct->setShortcut(QKeySequence(Qt::Key_End));
    connect(lastAct, &QAction::triggered, this, &MainWindow::onNavLast);
    addAction(lastAct);

    m_viewMenu->addSeparator();
    auto* fsAct = m_viewMenu->addAction(QStringLiteral("全屏"));
    fsAct->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fsAct, &QAction::triggered, this, &MainWindow::onActionFullScreen);
    addAction(fsAct);

    auto* escAct = new QAction(this);
    escAct->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(escAct, &QAction::triggered, this,
            [this]() { if (isFullScreen()) onActionFullScreen(); });
    addAction(escAct);

    auto* aboutAct = m_helpMenu->addAction(QStringLiteral("关于"));
    connect(aboutAct, &QAction::triggered, this, &MainWindow::onActionAbout);
}

QMenu* MainWindow::ensureMenuForAnchor(const QString& anchor) {
    if (anchor.isEmpty()) return m_pluginMenu;
    if (auto it = m_anchorMenus.constFind(anchor); it != m_anchorMenus.constEnd())
        return *it;

    const QStringList parts = anchor.split('/', Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.first() != QStringLiteral("main_menu"))
        return m_pluginMenu;

    QMenu* parent = nullptr;
    QString runningPath;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0) { runningPath = parts.first(); continue; }
        runningPath += QLatin1Char('/');
        runningPath += parts.at(i);
        if (auto it = m_anchorMenus.constFind(runningPath); it != m_anchorMenus.constEnd()) {
            parent = *it;
        } else {
            QMenu* base = parent ? parent : m_pluginMenu;
            QMenu* sub  = base->addMenu(parts.at(i));
            m_anchorMenus.insert(runningPath, sub);
            parent = sub;
        }
    }
    return parent ? parent : m_pluginMenu;
}

void MainWindow::rebuildRecentMenu() {
    if (!m_recentMenu) return;
    m_recentMenu->clear();
    const QStringList items = m_recent ? m_recent->items() : QStringList{};
    if (items.isEmpty()) {
        auto* empty = m_recentMenu->addAction(QStringLiteral("(无)"));
        empty->setEnabled(false);
        return;
    }
    int i = 1;
    for (const QString& path : items) {
        auto* act = m_recentMenu->addAction(
            QStringLiteral("&%1  %2").arg(i++).arg(QFileInfo(path).fileName()));
        act->setToolTip(path);
        connect(act, &QAction::triggered, this, [this, path]() { openPath(path); });
    }
    m_recentMenu->addSeparator();
    auto* clearAct = m_recentMenu->addAction(QStringLiteral("清除最近记录"));
    connect(clearAct, &QAction::triggered, this, [this]() {
        if (m_recent) m_recent->clear();
        rebuildRecentMenu();
    });
}

void MainWindow::openPath(const QString& path) {
    if (path.isEmpty() || !m_ctx) return;
    if (auto* nav = m_ctx->navigator()) nav->setCurrent(path);
    openCurrent();
}

void MainWindow::openCurrent() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    auto* doc = m_ctx ? m_ctx->document()  : nullptr;
    if (!nav || !doc) return;
    const QString path = nav->currentPath();
    if (path.isEmpty()) return;
    if (!doc->open(path))
        QMessageBox::warning(this, QStringLiteral("打开失败"),
                             QStringLiteral("无法解码: %1").arg(path));
}

void MainWindow::onActionOpen() {
    if (!m_ctx) return;
    QStringList pats;
    if (auto* reg = m_ctx->imageSources())
        for (const QString& e : reg->supportedExtensions())
            pats << (QStringLiteral("*.") + e);
    pats.removeDuplicates();
    const QString filter = QStringLiteral("图片 (%1);;所有文件 (*)").arg(pats.join(' '));
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("打开图片"), {}, filter);
    if (!path.isEmpty()) openPath(path);
}

void MainWindow::onActionOpenFolder() {
    if (!m_ctx) return;
    const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("打开文件夹"));
    if (dir.isEmpty()) return;
    auto* nav = m_ctx->navigator();
    if (nav && nav->setCurrent(dir))
        openCurrent();
    else
        QMessageBox::information(this, QStringLiteral("空文件夹"),
                                 QStringLiteral("该文件夹没有可显示的图片。"));
}

void MainWindow::onNavNext()  { if (auto* n = m_ctx ? m_ctx->navigator() : nullptr) { n->next();     openCurrent(); } }
void MainWindow::onNavPrev()  { if (auto* n = m_ctx ? m_ctx->navigator() : nullptr) { n->previous(); openCurrent(); } }
void MainWindow::onNavFirst() { if (auto* n = m_ctx ? m_ctx->navigator() : nullptr) { n->first();    openCurrent(); } }
void MainWindow::onNavLast()  { if (auto* n = m_ctx ? m_ctx->navigator() : nullptr) { n->last();     openCurrent(); } }

void MainWindow::onActionFullScreen() {
    if (isFullScreen()) {
        showNormal();
        menuBar()->show();
        statusBar()->show();
    } else {
        menuBar()->hide();
        statusBar()->hide();
        showFullScreen();
    }
}

void MainWindow::onActionAbout() {
    QMessageBox::about(this, QStringLiteral("关于 JanusPic"),
                       QStringLiteral("JanusPic Viewer v2.0 — 微内核 + 插件化\n"
                                      "Qt %1").arg(QT_VERSION_STR));
}

void MainWindow::wireBusSubscriptions() {
    auto* bus = m_ctx ? m_ctx->eventBus() : nullptr;
    if (!bus) return;
    QPointer<MainWindow> self(this);
    auto forward = [self](const QString& topic) {
        return [self, topic](const QVariantMap& payload) {
            if (!self) return;
            QMetaObject::invokeMethod(self.data(), "onDocumentEvent", Qt::QueuedConnection,
                                      Q_ARG(QString, topic), Q_ARG(QVariantMap, payload));
        };
    };
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentOpened),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentOpened)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentClosed),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentClosed)));
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentError),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentError)));
}

void MainWindow::wireCommandRegistry() {
    auto* reg = m_ctx ? m_ctx->commands() : nullptr;
    if (!reg) return;
    QPointer<MainWindow> self(this);
    reg->onCommandRegistered([self](const janus::plugin::Command& cmd) {
        if (!self) return;
        const QString id       = cmd.id;
        const QString title    = cmd.title.isEmpty() ? cmd.id : cmd.title;
        const QString anchor   = cmd.anchor.isEmpty() ? QStringLiteral("main_menu/plugins") : cmd.anchor;
        const QString shortcut = cmd.shortcut;
        QMetaObject::invokeMethod(self.data(), [self, id, title, anchor, shortcut]() {
            if (!self) return;
            QMenu* menu = self->ensureMenuForAnchor(anchor);
            auto* act = menu->addAction(title);
            if (!shortcut.isEmpty()) act->setShortcut(QKeySequence::fromString(shortcut));
            QObject::connect(act, &QAction::triggered, self.data(),
                             [self, id]() { self->onPluginCommand(id); });
        }, Qt::QueuedConnection);
    });
}

void MainWindow::onPluginCommand(QString commandId) {
    if (m_ctx && m_ctx->commands()) m_ctx->commands()->trigger(commandId);
}

void MainWindow::onDocumentEvent(QString topic, QVariantMap payload) {
    using namespace janus::core;
    if (topic == QString::fromUtf8(topics::kDocumentOpened)) {
        const QString path = payload.value(QStringLiteral("path")).toString();
        if (m_ctx && m_ctx->document())
            m_view->setImage(m_ctx->document()->currentImage());
        if (m_recent) { m_recent->add(path); rebuildRecentMenu(); }
        m_zoom = m_view->zoom();
        updateStatus();
        setWindowTitle(QStringLiteral("%1 — JanusPic").arg(QFileInfo(path).fileName()));
    } else if (topic == QString::fromUtf8(topics::kDocumentClosed)) {
        m_view->clearImage();
        setWindowTitle(QStringLiteral("JanusPic"));
        statusBar()->showMessage(QStringLiteral("就绪"));
    } else if (topic == QString::fromUtf8(topics::kDocumentError)) {
        const QString message = payload.value(QStringLiteral("message")).toString();
        statusBar()->showMessage(QStringLiteral("错误: %1").arg(message), 5000);
    }
}

void MainWindow::onZoomChanged(qreal factor) {
    m_zoom = factor;
    updateStatus();
}

void MainWindow::updateStatus() {
    auto* doc = m_ctx ? m_ctx->document()  : nullptr;
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!doc || !doc->isOpen()) { statusBar()->showMessage(QStringLiteral("就绪")); return; }
    const QImage img = doc->currentImage();
    const QString name = QFileInfo(doc->currentPath()).fileName();
    const int idx = nav ? nav->index() : -1;
    const int cnt = nav ? nav->count() : 0;
    const QString pos = (idx >= 0 && cnt > 0)
        ? QStringLiteral("第 %1/%2").arg(idx + 1).arg(cnt) : QString();
    statusBar()->showMessage(QStringLiteral("%1 — %2×%3 — %4 — %5%")
        .arg(name).arg(img.width()).arg(img.height()).arg(pos).arg(qRound(m_zoom * 100)));
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
    const auto urls = e->mimeData()->urls();
    if (urls.isEmpty()) return;
    const QString local = urls.first().toLocalFile();
    if (local.isEmpty()) return;
    if (QFileInfo(local).isDir()) {
        auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
        if (nav && nav->setCurrent(local)) openCurrent();
    } else {
        openPath(local);
    }
}

}  // namespace janus::ui
```

- [ ] **Step 3: 全量构建（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
```
Expected: 全部目标编译链接成功，`build/vs-x64/bin/Debug/JanusPic.exe` 更新。

- [ ] **Step 4: Commit**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(ui): browse loop in MainWindow (canvas, paging, recent, fullscreen, drop)

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 5: 端到端手动验收

**Files:** 无（仅运行验证，对照规格 §9）

- [ ] **Step 1: 启动应用**

Run:
```
build/vs-x64/bin/Debug/JanusPic.exe
```
Expected: 窗口打开，中央深色画布显示「就绪 — 打开图片或文件夹 (Ctrl+O)」状态栏；日志含 `loaded 1 plugin(s)`（sample-hello 仍加载）。

- [ ] **Step 2: 逐条核对验收标准**

准备一个含多张图片（建议命名 `img1.png img2.png img10.png`，混入一张大图与一张小图）的文件夹，依次确认：
- [ ] Ctrl+O 打开其中一张；← / → 可遍历该文件夹**全部**图片；Home/End 跳首末。
- [ ] Ctrl+Shift+O 打开文件夹直接显示首张。
- [ ] 滚轮以**指针为中心**缩放；按住左键拖拽平移；Ctrl+0 适应、Ctrl+1 实际、Ctrl+加/减 缩放。
- [ ] F11 进/退全屏（菜单栏 + 状态栏隐藏并还原）；全屏下 ← / → 仍可翻页；Esc 退出全屏。
- [ ] 文件 → 最近文件 列出已开文件（≤5），点击可重开；关闭并重启后仍在。
- [ ] 拖拽一个图片文件、或一个文件夹到窗口可打开。
- [ ] 状态栏显示 `名称 — 宽×高 — 第 N/共 M — 缩放%`，翻页/缩放时实时更新。

- [ ] **Step 3: 回归测试**

Run:
```
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: `DirectoryNavigator`、`RecentFiles` 均 `Passed`。

- [ ] **Step 4:（如启用 git）打收尾提交**

若验收中做了任何微调：
```bash
git add -A
git commit -m "test: manual acceptance fixes for browse loop slice

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Self-Review（编写者自查结论）

- **规格覆盖**：§4.1→T1、§4.2→T2、§4.3→T1(Step8-9)、§4.4→T3、§4.5→T4、§5 数据流→T4(openPath/openCurrent/onDocumentEvent)、§6 边界→T1(空目录返回 false、环绕)/T4(解码失败告警、空文件夹提示)、§7 测试→T1/T2、§8 文件与 CMake→各任务、§9 验收→T5。无遗漏。
- **占位符**：无 TBD/TODO；所有代码步骤含完整代码与命令。
- **类型一致性**：`navigator()`→`IDirectoryNavigator*`；`RecentFiles::{add,items,clear}`；`ImageView::{setImage,clearImage,fitToWindow,actualSize,zoomIn,zoomOut,zoom,setZoom,center,setCenter,imageSize,zoomChanged}`；`MainWindow::{openPath,openCurrent}` 全程签名一致。
- **已知 UI 调优点**（留待 T5 手动微调，不阻塞）：滚轮缩放手感、菜单隐藏后快捷键已用 `addAction` 兜底。
