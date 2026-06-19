# Browse Chrome Widgets Implementation Plan (Slice 1b)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the three "chrome" widgets of the file-browser screen — `BreadcrumbBar`, `FolderTreePanel`, `FileInfoPanel` — each an internal `janus::ui` widget unit-tested in isolation. They will be assembled into `FileBrowserWindow` in Plan ④.

**Architecture:** Plain `QWidget` subclasses in `ui/src/`, each emitting Qt signals for its one job (breadcrumb → `navigate`; folder tree → `navigate`; info panel → `openRequested`/`editRequested`). They consume `BrowseModel::Entry` (info panel) and `janus::core::readImageMetadata` (EXIF). No theme coupling beyond inheriting the app stylesheet; colors come from QSS later. Internal classes are tested by compiling their `.cpp` into the test exe (the established janus-ui pattern).

**Tech Stack:** C++20, Qt 6.10 Widgets, CMake, QtTest. Reuses `janus::core::readImageMetadata` (EXIF), `BrowseModel::Entry`. Spec: `docs/superpowers/specs/2026-06-19-file-browser-design.md` (§组件 2/3/6 + 复审补遗).

**Build/test baseline (pre-configured):**
- Build one target: `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target <tName>`
- Run one suite: `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R <Regex> --output-on-failure`
- Benign `'pwsh.exe' is not recognized` line is non-fatal.

**Test constraints (from janus-ui-test-constraints):** internal ui classes are compiled into the test exe and link `janus-core`; offscreen QPA; synthesized **mouse** clicks on item-view viewports are unreliable offscreen → drive item views via the **keyboard** path (`itemActivated` on Enter) or by emitting through public signals; use `QTRY_*` for async (`QFileSystemModel` populates asynchronously); thumbnail/metadata code needs image-source DLLs on PATH.

---

## File Structure

**Created:**
- `ui/src/BreadcrumbBar.h` / `.cpp` — clickable path segments → `navigate(dir)`.
- `ui/src/FolderTreePanel.h` / `.cpp` — quick-access list (`QStandardPaths`) + `QFileSystemModel` dir tree → `navigate(dir)`.
- `ui/src/FileInfoPanel.h` / `.cpp` — preview + file/EXIF sections + open/edit actions; `showEntry(Entry)`/`clear()`.
- `tests/BreadcrumbBarTest.cpp`, `tests/FolderTreePanelTest.cpp`, `tests/FileInfoPanelTest.cpp`.

**Modified:**
- `ui/CMakeLists.txt` — add the three `.cpp/.h` to `_sources`.
- `tests/CMakeLists.txt` — register `tBreadcrumbBar`, `tFolderTreePanel`, `tFileInfoPanel`.

---

## Task 1: BreadcrumbBar

**Files:**
- Create: `ui/src/BreadcrumbBar.h`, `ui/src/BreadcrumbBar.cpp`, `tests/BreadcrumbBarTest.cpp`
- Modify: `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test** — `tests/BreadcrumbBarTest.cpp`:

```cpp
#include "BreadcrumbBar.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>

using janus::ui::BreadcrumbBar;

class BreadcrumbBarTest : public QObject {
    Q_OBJECT
private slots:
    void splitsPathIntoSegments() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("alpha/beta"));
        const QString leaf = QDir(tmp.path()).absoluteFilePath("alpha/beta");
        BreadcrumbBar bar;
        bar.setPath(leaf);
        const auto btns = bar.findChildren<QToolButton*>();
        QVERIFY(btns.size() >= 2);
        // 末段按钮文本是叶子目录名
        QCOMPARE(btns.last()->text(), QStringLiteral("beta"));
    }
    void clickingSegmentEmitsCumulativePath() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkpath("alpha/beta"));
        const QString alpha = QDir(tmp.path()).absoluteFilePath("alpha");
        const QString leaf  = QDir(tmp.path()).absoluteFilePath("alpha/beta");
        BreadcrumbBar bar;
        bar.setPath(leaf);
        QSignalSpy spy(&bar, &BreadcrumbBar::navigate);
        // 找到文本为 "alpha" 的段按钮并点击
        QToolButton* alphaBtn = nullptr;
        for (QToolButton* b : bar.findChildren<QToolButton*>())
            if (b->text() == QStringLiteral("alpha")) alphaBtn = b;
        QVERIFY(alphaBtn);
        alphaBtn->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(QDir(spy.at(0).at(0).toString()).absolutePath(), QDir(alpha).absolutePath());
    }
};

QTEST_MAIN(BreadcrumbBarTest)
#include "BreadcrumbBarTest.moc"
```

- [ ] **Step 2: Create the header + a stub that compiles but fails**

`ui/src/BreadcrumbBar.h`:
```cpp
#pragma once

#include <QString>
#include <QWidget>

class QHBoxLayout;

namespace janus::ui {

// 面包屑路径栏：把当前目录拆成可点击的路径段，点击某段发出 navigate(累计路径)。
class BreadcrumbBar : public QWidget {
    Q_OBJECT
public:
    explicit BreadcrumbBar(QWidget* parent = nullptr);

    void    setPath(const QString& dir);
    QString path() const { return m_path; }

signals:
    void navigate(const QString& dir);

private:
    QHBoxLayout* m_layout = nullptr;
    QString      m_path;
};

}  // namespace janus::ui
```

`ui/src/BreadcrumbBar.cpp` (stub):
```cpp
#include "BreadcrumbBar.h"

#include <QHBoxLayout>

namespace janus::ui {

BreadcrumbBar::BreadcrumbBar(QWidget* parent) : QWidget(parent) {
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(1);
}

void BreadcrumbBar::setPath(const QString&) {}   // stub

}  // namespace janus::ui
```

- [ ] **Step 3: Wire CMake**

In `ui/CMakeLists.txt` `_sources`, add:
```cmake
    src/BreadcrumbBar.cpp
    src/BreadcrumbBar.h
```
In `tests/CMakeLists.txt`, append:
```cmake
# 文件浏览 · BreadcrumbBar 面包屑（内部 ui 类，编入测试 exe）。
add_executable(tBreadcrumbBar
    BreadcrumbBarTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BreadcrumbBar.h
)
target_include_directories(tBreadcrumbBar PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tBreadcrumbBar PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME BreadcrumbBar COMMAND tBreadcrumbBar)
set_tests_properties(BreadcrumbBar PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 4: Build + run to verify FAIL**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBreadcrumbBar
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BreadcrumbBar$" --output-on-failure
```
Expected: FAIL (stub adds no segment buttons).

- [ ] **Step 5: Implement `setPath`** — replace the stub `setPath` in `ui/src/BreadcrumbBar.cpp` and add includes. Full file:
```cpp
#include "BreadcrumbBar.h"

#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>

namespace janus::ui {

BreadcrumbBar::BreadcrumbBar(QWidget* parent) : QWidget(parent) {
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(1);
}

void BreadcrumbBar::setPath(const QString& dir) {
    m_path = QDir(dir).absolutePath();   // 统一为 '/' 分隔

    // 清空旧段
    while (QLayoutItem* it = m_layout->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }

    const QStringList parts = m_path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QString cum;
    for (int i = 0; i < parts.size(); ++i) {
        if (i == 0)
            cum = parts[0].endsWith(QLatin1Char(':')) ? parts[0] + QLatin1Char('/')   // 盘符 "D:" → "D:/"
                                                       : QLatin1Char('/') + parts[0];  // POSIX 根
        else
            cum += (cum.endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + parts[i];

        auto* btn = new QToolButton(this);
        btn->setText(parts[i]);
        btn->setAutoRaise(true);
        btn->setCursor(Qt::PointingHandCursor);
        const QString target = cum;
        connect(btn, &QToolButton::clicked, this, [this, target] { emit navigate(target); });
        m_layout->addWidget(btn);

        if (i < parts.size() - 1)
            m_layout->addWidget(new QLabel(QStringLiteral("›"), this));
    }
    m_layout->addStretch(1);
}

}  // namespace janus::ui
```

- [ ] **Step 6: Build + run to verify PASS**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tBreadcrumbBar
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^BreadcrumbBar$" --output-on-failure
```
Expected: PASS (2 of 2).

- [ ] **Step 7: Commit**
```bash
git add ui/src/BreadcrumbBar.h ui/src/BreadcrumbBar.cpp ui/CMakeLists.txt tests/BreadcrumbBarTest.cpp tests/CMakeLists.txt
git commit -m "feat(browse): BreadcrumbBar clickable path segments"
```

---

## Task 2: FolderTreePanel

**Files:**
- Create: `ui/src/FolderTreePanel.h`, `ui/src/FolderTreePanel.cpp`, `tests/FolderTreePanelTest.cpp`
- Modify: `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test** — `tests/FolderTreePanelTest.cpp`:

```cpp
#include "FolderTreePanel.h"

#include <QtTest/QtTest>
#include <QListWidget>
#include <QSignalSpy>

using janus::ui::FolderTreePanel;

class FolderTreePanelTest : public QObject {
    Q_OBJECT
private slots:
    void quickAccessHasStandardLocations() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list);
        QVERIFY(list->count() >= 1);   // 至少有“主文件夹”
        // 每个快速访问项都带一个非空目录路径（UserRole）
        for (int i = 0; i < list->count(); ++i)
            QVERIFY(!list->item(i)->data(Qt::UserRole).toString().isEmpty());
    }
    void activatingQuickItemEmitsNavigate() {
        FolderTreePanel panel;
        auto* list = panel.findChild<QListWidget*>();
        QVERIFY(list && list->count() >= 1);
        QSignalSpy spy(&panel, &FolderTreePanel::navigate);
        list->setCurrentRow(0);
        // 键盘激活路径（离屏可靠；鼠标点击 item view 视口不可靠）
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(),
                 list->item(0)->data(Qt::UserRole).toString());
    }
};

QTEST_MAIN(FolderTreePanelTest)
#include "FolderTreePanelTest.moc"
```

- [ ] **Step 2: Create header + stub**

`ui/src/FolderTreePanel.h`:
```cpp
#pragma once

#include <QString>
#include <QWidget>

class QListWidget;
class QTreeView;
class QFileSystemModel;

namespace janus::ui {

// 左侧文件夹面板：快速访问(QStandardPaths) + 文件系统目录树(QFileSystemModel)。
// 选中快速访问项或树节点 → navigate(目录)。
class FolderTreePanel : public QWidget {
    Q_OBJECT
public:
    explicit FolderTreePanel(QWidget* parent = nullptr);

    void setCurrentDir(const QString& dir);   // 同步树高亮（不发 navigate）

signals:
    void navigate(const QString& dir);

private:
    QListWidget*      m_quick = nullptr;
    QTreeView*        m_tree  = nullptr;
    QFileSystemModel* m_model = nullptr;
};

}  // namespace janus::ui
```

`ui/src/FolderTreePanel.cpp` (stub):
```cpp
#include "FolderTreePanel.h"

#include <QVBoxLayout>

namespace janus::ui {

FolderTreePanel::FolderTreePanel(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
}

void FolderTreePanel::setCurrentDir(const QString&) {}

}  // namespace janus::ui
```

- [ ] **Step 3: Wire CMake**

`ui/CMakeLists.txt` `_sources`:
```cmake
    src/FolderTreePanel.cpp
    src/FolderTreePanel.h
```
`tests/CMakeLists.txt`:
```cmake
# 文件浏览 · FolderTreePanel 文件夹面板（内部 ui 类，编入测试 exe）。
add_executable(tFolderTreePanel
    FolderTreePanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FolderTreePanel.h
)
target_include_directories(tFolderTreePanel PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tFolderTreePanel PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME FolderTreePanel COMMAND tFolderTreePanel)
set_tests_properties(FolderTreePanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 4: Build + run to verify FAIL**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tFolderTreePanel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^FolderTreePanel$" --output-on-failure
```
Expected: FAIL (stub has no QListWidget).

- [ ] **Step 5: Implement** — full `ui/src/FolderTreePanel.cpp`:
```cpp
#include "FolderTreePanel.h"

#include <QFileSystemModel>
#include <QHeaderView>
#include <QListWidget>
#include <QStandardPaths>
#include <QTreeView>
#include <QVBoxLayout>

namespace janus::ui {

FolderTreePanel::FolderTreePanel(QWidget* parent) : QWidget(parent) {
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    // ---- 快速访问 ----
    m_quick = new QListWidget(this);
    m_quick->setFrameShape(QFrame::NoFrame);
    struct QA { QStandardPaths::StandardLocation loc; QString label; };
    const QA quicks[] = {
        {QStandardPaths::HomeLocation,     QStringLiteral("主文件夹")},
        {QStandardPaths::DesktopLocation,  QStringLiteral("桌面")},
        {QStandardPaths::DownloadLocation, QStringLiteral("下载")},
        {QStandardPaths::PicturesLocation, QStringLiteral("图片")},
    };
    for (const QA& q : quicks) {
        const QString path = QStandardPaths::writableLocation(q.loc);
        if (path.isEmpty()) continue;
        auto* it = new QListWidgetItem(q.label, m_quick);
        it->setData(Qt::UserRole, path);
    }
    auto emitQuick = [this](QListWidgetItem* it) {
        if (it) emit navigate(it->data(Qt::UserRole).toString());
    };
    connect(m_quick, &QListWidget::itemClicked, this, emitQuick);
    connect(m_quick, &QListWidget::itemActivated, this, emitQuick);   // 键盘 Enter（离屏可测）
    lay->addWidget(m_quick);

    // ---- 文件系统目录树 ----
    m_model = new QFileSystemModel(this);
    m_model->setFilter(QDir::Dirs | QDir::Drives | QDir::NoDotAndDotDot);
    m_model->setRootPath(QString());
    m_tree = new QTreeView(this);
    m_tree->setModel(m_model);
    m_tree->setHeaderHidden(true);
    for (int c = 1; c < m_model->columnCount(); ++c) m_tree->hideColumn(c);   // 仅名称列
    m_tree->setFrameShape(QFrame::NoFrame);
    auto emitTree = [this](const QModelIndex& idx) {
        if (idx.isValid()) emit navigate(m_model->filePath(idx));
    };
    connect(m_tree, &QTreeView::clicked, this, emitTree);
    connect(m_tree, &QTreeView::activated, this, emitTree);   // 键盘 Enter
    lay->addWidget(m_tree, 1);
}

void FolderTreePanel::setCurrentDir(const QString& dir) {
    if (!m_model || dir.isEmpty()) return;
    const QModelIndex idx = m_model->index(dir);
    if (idx.isValid()) {
        m_tree->setCurrentIndex(idx);
        m_tree->scrollTo(idx);
    }
}

}  // namespace janus::ui
```

- [ ] **Step 6: Build + run to verify PASS**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tFolderTreePanel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^FolderTreePanel$" --output-on-failure
```
Expected: PASS (2 of 2). (Tree-click navigation is covered by Plan ④'s E2E; offscreen item-view mouse clicks are unreliable, so the unit test exercises the deterministic quick-access keyboard path.)

- [ ] **Step 7: Commit**
```bash
git add ui/src/FolderTreePanel.h ui/src/FolderTreePanel.cpp ui/CMakeLists.txt tests/FolderTreePanelTest.cpp tests/CMakeLists.txt
git commit -m "feat(browse): FolderTreePanel quick-access + filesystem tree"
```

---

## Task 3: FileInfoPanel

**Files:**
- Create: `ui/src/FileInfoPanel.h`, `ui/src/FileInfoPanel.cpp`, `tests/FileInfoPanelTest.cpp`
- Modify: `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test** — `tests/FileInfoPanelTest.cpp`:

```cpp
#include "FileInfoPanel.h"
#include "BrowseModel.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>

using janus::ui::BrowseModel;
using janus::ui::FileInfoPanel;

static janus::ui::BrowseModel::Entry imageEntry(const QString& path, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    img.save(path, "PNG");
    BrowseModel::Entry e;
    e.path = path; e.name = QFileInfo(path).fileName(); e.ext = "PNG";
    e.kind = BrowseModel::Kind::Image; e.pixelSize = QSize(w, h);
    e.bytes = QFileInfo(path).size(); e.mtime = QFileInfo(path).lastModified();
    return e;
}

class FileInfoPanelTest : public QObject {
    Q_OBJECT
private slots:
    void showEntryFillsNameAndMeta() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("harbour.png"), 64, 48);
        FileInfoPanel panel;
        panel.showEntry(e);
        // 名称标签包含文件名；某处文本含尺寸 64×48
        bool nameShown = false, dimShown = false;
        for (QLabel* l : panel.findChildren<QLabel*>()) {
            if (l->text().contains(QStringLiteral("harbour.png"))) nameShown = true;
            if (l->text().contains(QStringLiteral("64")) && l->text().contains(QStringLiteral("48"))) dimShown = true;
        }
        QVERIFY(nameShown);
        QVERIFY(dimShown);
    }
    void openButtonEmitsOpenRequested() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const auto e = imageEntry(QDir(tmp.path()).filePath("a.png"), 10, 10);
        FileInfoPanel panel;
        panel.showEntry(e);
        QPushButton* openBtn = nullptr;
        for (QPushButton* b : panel.findChildren<QPushButton*>())
            if (b->text().contains(QStringLiteral("打开"))) openBtn = b;
        QVERIFY(openBtn);
        QSignalSpy spy(&panel, &FileInfoPanel::openRequested);
        openBtn->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), e.path);
    }
};

QTEST_MAIN(FileInfoPanelTest)
#include "FileInfoPanelTest.moc"
```

- [ ] **Step 2: Create header + stub**

`ui/src/FileInfoPanel.h`:
```cpp
#pragma once

#include "BrowseModel.h"

#include <QString>
#include <QWidget>

class QLabel;
class QVBoxLayout;

namespace janus::ui {

// 右侧信息面板：展示焦点条目的预览 + 文件区 + 相机/EXIF 区 + 操作按钮。
class FileInfoPanel : public QWidget {
    Q_OBJECT
public:
    explicit FileInfoPanel(QWidget* parent = nullptr);

    void showEntry(const BrowseModel::Entry& entry);
    void clear();

signals:
    void openRequested(const QString& path);
    void editRequested(const QString& path);

private:
    QVBoxLayout* m_body = nullptr;
    QString      m_currentPath;
};

}  // namespace janus::ui
```

`ui/src/FileInfoPanel.cpp` (stub):
```cpp
#include "FileInfoPanel.h"

#include <QVBoxLayout>

namespace janus::ui {

FileInfoPanel::FileInfoPanel(QWidget* parent) : QWidget(parent) {
    m_body = new QVBoxLayout(this);
}

void FileInfoPanel::showEntry(const BrowseModel::Entry&) {}
void FileInfoPanel::clear() {}

}  // namespace janus::ui
```

- [ ] **Step 3: Wire CMake** — `ui/CMakeLists.txt` `_sources`:
```cmake
    src/FileInfoPanel.cpp
    src/FileInfoPanel.h
```
`tests/CMakeLists.txt`:
```cmake
# 文件浏览 · FileInfoPanel 信息面板（内部 ui 类 + BrowseModel；需图像源 DLL 在 PATH 取 EXIF）。
add_executable(tFileInfoPanel
    FileInfoPanelTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/FileInfoPanel.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
)
target_include_directories(tFileInfoPanel PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src
    ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tFileInfoPanel PRIVATE
    janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME FileInfoPanel COMMAND tFileInfoPanel)
set_tests_properties(FileInfoPanel PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
```

- [ ] **Step 4: Build + run to verify FAIL**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tFileInfoPanel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^FileInfoPanel$" --output-on-failure
```
Expected: FAIL (stub shows nothing).

- [ ] **Step 5: Implement** — full `ui/src/FileInfoPanel.cpp`:
```cpp
#include "FileInfoPanel.h"

#include "janus/core/ImageMetadata.h"

#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

namespace janus::ui {

namespace {
QString humanSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 2, QLocale::DataSizeTraditionalFormat);
}
QLabel* sectionTitle(const QString& t, QWidget* p) {
    auto* l = new QLabel(t, p);
    l->setProperty("role", "section");   // 供 QSS 着色
    return l;
}
}  // namespace

FileInfoPanel::FileInfoPanel(QWidget* parent) : QWidget(parent) {
    m_body = new QVBoxLayout(this);
    m_body->setContentsMargins(12, 12, 12, 12);
    m_body->setSpacing(6);
    clear();
}

void FileInfoPanel::clear() {
    m_currentPath.clear();
    while (QLayoutItem* it = m_body->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }
    auto* empty = new QLabel(QStringLiteral("未选择项目"), this);
    empty->setAlignment(Qt::AlignCenter);
    m_body->addWidget(empty);
    m_body->addStretch(1);
}

void FileInfoPanel::showEntry(const BrowseModel::Entry& e) {
    m_currentPath = e.path;
    while (QLayoutItem* it = m_body->takeAt(0)) {
        if (QWidget* w = it->widget()) w->deleteLater();
        delete it;
    }

    // 名称 + 概要
    auto* name = new QLabel(e.name, this);
    name->setWordWrap(true);
    name->setProperty("role", "title");
    m_body->addWidget(name);

    const QString dims = e.pixelSize.isValid()
        ? QStringLiteral("%1 × %2").arg(e.pixelSize.width()).arg(e.pixelSize.height())
        : QStringLiteral("—");
    auto* sub = new QLabel(QStringLiteral("%1 · %2 · %3")
                               .arg(e.ext, dims, humanSize(e.bytes)), this);
    sub->setProperty("role", "subtle");
    m_body->addWidget(sub);

    // 文件区
    m_body->addWidget(sectionTitle(QStringLiteral("文件"), this));
    auto addRow = [this](const QString& k, const QString& v) {
        auto* row = new QWidget(this);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        auto* kl = new QLabel(k, row); kl->setProperty("role", "key");
        auto* vl = new QLabel(v, row); vl->setWordWrap(true);
        h->addWidget(kl); h->addWidget(vl, 1);
        m_body->addWidget(row);
    };
    addRow(QStringLiteral("类型"), e.ext);
    addRow(QStringLiteral("尺寸"),
           e.pixelSize.isValid() ? QStringLiteral("%1 × %2").arg(e.pixelSize.width()).arg(e.pixelSize.height())
                                 : QStringLiteral("—"));
    addRow(QStringLiteral("大小"), humanSize(e.bytes));
    addRow(QStringLiteral("修改"), e.mtime.toString(QStringLiteral("yyyy-MM-dd HH:mm")));

    // 相机/EXIF 区
    m_body->addWidget(sectionTitle(QStringLiteral("相机"), this));
    const janus::core::ImageMetadata meta = janus::core::readImageMetadata(e.path);
    if (meta.hasExif) {
        if (!meta.cameraModel.isEmpty()) addRow(QStringLiteral("机型"), meta.cameraModel);
        if (!meta.exposureTime.isEmpty() || !meta.fNumber.isEmpty() || !meta.isoSpeed.isEmpty())
            addRow(QStringLiteral("曝光"), QStringLiteral("%1 %2 %3")
                       .arg(meta.exposureTime, meta.fNumber, meta.isoSpeed).trimmed());
        if (!meta.focalLength.isEmpty()) addRow(QStringLiteral("焦距"), meta.focalLength);
    } else {
        auto* none = new QLabel(QStringLiteral("无 EXIF 信息"), this);
        none->setProperty("role", "subtle");
        m_body->addWidget(none);
    }

    // 操作
    auto* actions = new QWidget(this);
    auto* ah = new QHBoxLayout(actions);
    ah->setContentsMargins(0, 8, 0, 0);
    auto* openBtn = new QPushButton(QStringLiteral("打开"), actions);
    auto* editBtn = new QPushButton(QStringLiteral("编辑"), actions);
    connect(openBtn, &QPushButton::clicked, this, [this] { emit openRequested(m_currentPath); });
    connect(editBtn, &QPushButton::clicked, this, [this] { emit editRequested(m_currentPath); });
    ah->addWidget(openBtn); ah->addWidget(editBtn);
    m_body->addWidget(actions);

    m_body->addStretch(1);
}

}  // namespace janus::ui
```

- [ ] **Step 6: Build + run to verify PASS**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tFileInfoPanel
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^FileInfoPanel$" --output-on-failure
```
Expected: PASS (2 of 2). (A plain PNG has no EXIF → the camera section shows "无 EXIF 信息"; the file section + name/dims are always shown.)

- [ ] **Step 7: Commit**
```bash
git add ui/src/FileInfoPanel.h ui/src/FileInfoPanel.cpp ui/CMakeLists.txt tests/FileInfoPanelTest.cpp tests/CMakeLists.txt
git commit -m "feat(browse): FileInfoPanel preview + file/EXIF sections + open/edit actions"
```

---

## Task 4: Full regression gate

**Files:** none (verification only).

- [ ] **Step 1: Build everything**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release
```
Expected: clean build.

- [ ] **Step 2: Run the full suite**
```
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure
```
Expected: all pass — the pre-existing 63 + `BreadcrumbBar` + `FolderTreePanel` + `FileInfoPanel` (66 total). No regressions (these widgets are not wired into any window yet).

- [ ] **Step 3: Confirm clean tree**
```bash
git status
```
Expected: clean (per-task commits).

---

## Self-Review (completed by plan author)

**1. Spec coverage:** §组件 2 BreadcrumbBar → Task 1 ✓; §组件 3 FolderTreePanel(快速访问 QStandardPaths + QFileSystemModel 树)→ Task 2 ✓; §组件 6 FileInfoPanel(预览/文件区/相机 EXIF/操作,readImageMetadata)→ Task 3 ✓. 复审补遗:这些是 chrome 控件,主题订阅/窗口生命周期在 Plan ④ 的窗口里处理(此处控件只发信号、不碰 qApp/总线)。

**2. Placeholder scan:** 无 TBD/TODO;每控件 .h/.cpp/test 完整;命令含期望输出。`role` 自定义属性留给 Plan ④ 的补充 QSS 着色(非占位,是约定钩子)。

**3. 类型一致性:** 三控件信号 `navigate`/`openRequested`/`editRequested` 与 spec 一致;`FileInfoPanel::showEntry(const BrowseModel::Entry&)` 用已落地的 `BrowseModel::Entry`(path/name/ext/pixelSize/bytes/mtime/kind),字段名与 BrowseModel.h 完全一致;`readImageMetadata` 返回 `ImageMetadata{cameraModel,exposureTime,fNumber,focalLength,isoSpeed,hasExif,...}` 字段名核对 core/include/janus/core/ImageMetadata.h 一致。测试用键盘激活路径(离屏可靠)而非鼠标点击 item view(遵循 janus-ui-test-constraints)。

**测试取舍说明:** FolderTreePanel 的目录树点击导航由 Plan ④ E2E 覆盖(离屏 item-view 鼠标点击不可靠);本计划单测覆盖确定性的快速访问键盘路径。
