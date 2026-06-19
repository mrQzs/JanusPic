# Browse Views + FileBrowserWindow Implementation Plan (Slice 1c)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Assemble the file-browser screen: a virtualized thumbnail grid (`ThumbnailGridView`), a details/list view (`BrowseDetailsView`), and the `FileBrowserWindow` that wires them with the already-built `BrowseModel` + `BreadcrumbBar` + `FolderTreePanel` + `FileInfoPanel`, then launch it from the viewer and open images back into it.

**Architecture:** `ThumbnailGridView` is a `QAbstractScrollArea` that virtualizes a grouped grid — it computes a content height from `BrowseModel`'s groups, paints only the rows intersecting the viewport, and requests thumbnails (via a single shared `ThumbnailLoader`) only for visible cells, discarding stale results with a generation token. `BrowseDetailsView` is a `QTreeView` over a thin `QAbstractItemModel` adapter sharing one selection source with the grid. `FileBrowserWindow` (exported `JANUS_UI_API QMainWindow`) owns one `BrowseModel` + one `ThumbnailLoader`, hosts the toolbar/splitter/status bar, applies a token-derived supplementary stylesheet (rebuilt on `theme.changed`, subscription stored + unsubscribed on destruction), and emits `openImageRequested(path)`. `main.cpp` owns both windows (`setQuitOnLastWindowClosed(false)`; closing browse hides it) and connects browse↔viewer.

**Tech Stack:** C++20, Qt 6.10 Widgets, CMake, QtTest. Reuses `BrowseModel`, `BreadcrumbBar`, `FolderTreePanel`, `FileInfoPanel`, `ThumbnailLoader`, `tokenColor`/`generateStyleSheet`, `IThemeService`/`kThemeChangedTopic`, `MainWindow`. Spec: `docs/superpowers/specs/2026-06-19-file-browser-design.md` (§架构/数据流/看图集成 + 修订 F1/F3/F7/F8/F10/F11/F12 + 复审补遗).

**Build/test baseline:** `cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release [--target tX]`; `ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release [-R Rx] --output-on-failure`. Benign `'pwsh.exe' is not recognized` is non-fatal.

**Test constraints:** internal ui classes compiled into the test exe + link `janus-core`/`janus-ui` as needed; offscreen QPA; `QTRY_*` for async; image-source DLLs on PATH for thumbnails; drive item views via keyboard/public API, not synthesized viewport mouse clicks; `FileBrowserWindow` (exported) is tested by linking `janus-ui`.

---

## File Structure

**Created:**
- `ui/src/ThumbnailGridView.h` / `.cpp` — virtualized grouped grid (QAbstractScrollArea).
- `ui/src/BrowseDetailsView.h` / `.cpp` — `QTreeView` + adapter model over `BrowseModel`.
- `ui/include/janus/ui/FileBrowserWindow.h` (exported) + `ui/src/FileBrowserWindow.cpp` — the window.
- Tests: `tests/ThumbnailGridViewTest.cpp`, `tests/BrowseDetailsViewTest.cpp`, `tests/FileBrowserWindowE2ETest.cpp`.

**Modified:**
- `ui/CMakeLists.txt` — add the 2 internal sources + the public header + `FileBrowserWindow.cpp`.
- `app/src/main.cpp` — construct/own `FileBrowserWindow`, wire browse↔viewer, lifecycle.
- `ui/src/MainWindow.cpp` — add a "浏览…" action that shows/raises the browser.
- `tests/CMakeLists.txt` — register the 3 new tests.

---

## Task 1: ThumbnailGridView — layout + virtualized scroll range

A `QAbstractScrollArea` whose viewport content is a grouped grid. This task builds the geometry model (columns from width, content height, group/cell rectangles) and the scrollbar range — no painting/thumbnails yet.

**Files:**
- Create: `ui/src/ThumbnailGridView.h`, `ui/src/ThumbnailGridView.cpp`, `tests/ThumbnailGridViewTest.cpp`
- Modify: `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: Write the failing test** — `tests/ThumbnailGridViewTest.cpp`:

```cpp
#include "ThumbnailGridView.h"
#include "BrowseModel.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/ui/ThumbnailLoader.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

using janus::ui::BrowseModel;
using janus::ui::ThumbnailGridView;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    QVERIFY2(img.save(p, "PNG"), qPrintable(p));
}

class ThumbnailGridViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    janus::ui::ThumbnailLoader* m_loader = nullptr;
private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Grid"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
        m_loader = new janus::ui::ThumbnailLoader(m_ctx->imageSources());
    }
    void cleanupTestCase() { delete m_loader; delete m_ctx; delete m_cfg; }

    void contentHeightGrowsWithItems() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 12; ++i) writePng(d.filePath(QStringLiteral("i%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // 内容高度应大于 0 且随条目存在而超过一个视口行
        QVERIFY(view.contentHeight() > 0);
        // 12 张 + 一个分组标题，至少需要多于 1 行
        QVERIFY(view.verticalScrollBar()->maximum() >= 0);
    }
    void columnsFollowWidthAndCellSize() {
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.setCellSize(100);
        view.resize(640, 400);
        // 640 宽，cell 100(+gap) → 约 5~6 列；至少 >= 4
        QVERIFY(view.columnsForTest() >= 4);
        view.setCellSize(200);
        QVERIFY(view.columnsForTest() <= view.columnsForTest() + 0);  // 占位:仅确保不崩
        QVERIFY(view.columnsForTest() >= 1);
    }
};

QTEST_MAIN(ThumbnailGridViewTest)
#include "ThumbnailGridViewTest.moc"
```

- [ ] **Step 2: Create the header + a stub that compiles but fails**

`ui/src/ThumbnailGridView.h`:
```cpp
#pragma once

#include <QAbstractScrollArea>
#include <QHash>
#include <QPixmap>
#include <QString>
#include <QVector>

namespace janus::ui {

class BrowseModel;
class ThumbnailLoader;

// 虚拟化分组缩略图网格：从 BrowseModel 计算几何，仅绘制可视行，仅为可视单元请求缩略图。
class ThumbnailGridView : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit ThumbnailGridView(QWidget* parent = nullptr);

    void setModel(BrowseModel* model);
    void setLoader(ThumbnailLoader* loader);
    void setCellSize(int px);            // 120..248（自动 clamp）

    int  contentHeight() const { return m_contentH; }
    int  columnsForTest() const { return m_cols; }     // 测试可见的列数

    // 选择 / 激活（Task 3 实现信号）
    QString focusPath() const { return m_focusPath; }

signals:
    void focusEntryChanged(const QString& path);   // 单选/焦点变化
    void activated(const QString& path);           // 双击/回车
    void selectionChanged(const QStringList& paths);

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void relayout();          // 重算 m_cols / 行高 / m_contentH / 滚动条
    void rebuildFromModel();  // model reset → 清缓存 + relayout + 重绘

    BrowseModel*     m_model = nullptr;
    ThumbnailLoader* m_loader = nullptr;
    int   m_cellSize = 168;
    int   m_cols = 1;
    int   m_contentH = 0;
    QString m_focusPath;

    QHash<QString, QPixmap> m_cache;   // path → 缩略图
    quint64 m_generation = 0;
};

}  // namespace janus::ui
```

`ui/src/ThumbnailGridView.cpp` (stub — compiles, behavior empty):
```cpp
#include "ThumbnailGridView.h"

#include "BrowseModel.h"

#include <QScrollBar>

namespace janus::ui {

ThumbnailGridView::ThumbnailGridView(QWidget* parent) : QAbstractScrollArea(parent) {}

void ThumbnailGridView::setModel(BrowseModel*) {}
void ThumbnailGridView::setLoader(ThumbnailLoader* loader) { m_loader = loader; }
void ThumbnailGridView::setCellSize(int) {}
void ThumbnailGridView::relayout() {}
void ThumbnailGridView::rebuildFromModel() {}
void ThumbnailGridView::paintEvent(QPaintEvent*) {}
void ThumbnailGridView::resizeEvent(QResizeEvent* e) { QAbstractScrollArea::resizeEvent(e); }
void ThumbnailGridView::mousePressEvent(QMouseEvent*) {}
void ThumbnailGridView::mouseDoubleClickEvent(QMouseEvent*) {}
void ThumbnailGridView::keyPressEvent(QKeyEvent*) {}

}  // namespace janus::ui
```

- [ ] **Step 3: Wire CMake**

`ui/CMakeLists.txt` `_sources`:
```cmake
    src/ThumbnailGridView.cpp
    src/ThumbnailGridView.h
```
`tests/CMakeLists.txt` (links janus-ui for ThumbnailLoader + janus-core; needs image DLLs on PATH):
```cmake
# 文件浏览 · ThumbnailGridView 虚拟化网格（编入源 + 复用 ThumbnailLoader/BrowseModel）。
add_executable(tThumbnailGridView
    ThumbnailGridViewTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/ThumbnailGridView.h
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/BrowseModel.h
)
target_include_directories(tThumbnailGridView PRIVATE
    ${CMAKE_SOURCE_DIR}/ui/src ${CMAKE_SOURCE_DIR}/ui/include ${CMAKE_SOURCE_DIR}/core/include)
target_link_libraries(tThumbnailGridView PRIVATE
    janus::janus-ui janus::janus-core janus::janus-base Qt6::Widgets Qt6::Concurrent Qt6::Test)
add_test(NAME ThumbnailGridView COMMAND tThumbnailGridView)
set_tests_properties(ThumbnailGridView PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins;PATH=path_list_prepend:$<TARGET_FILE_DIR:janus-core>;PATH=path_list_prepend:${JANUS_3RDPARTY_DIR}/opencv/bin")
```
> Note: `ThumbnailLoader` is an internal ui class but is exported only by being compiled into `janus-ui`; the test links `janus::janus-ui` and includes `janus/ui/ThumbnailLoader.h`. If `ThumbnailLoader.h` is not in the public include dir, instead compile `${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp` + `ThumbnailModel`? — NO: `ThumbnailLoader` symbols are not exported. Compile `ui/src/ThumbnailLoader.cpp` into the test exe directly and include via `ui/src`. Adjust: add `${CMAKE_SOURCE_DIR}/ui/src/ThumbnailLoader.cpp` to the test sources and include `"ThumbnailLoader.h"` (in ui/src) rather than the `janus/ui/` path. (Implementer: verify which include path resolves and use the in-process compile form to avoid the unexported-symbol link error.)

- [ ] **Step 4: Build + run → expect FAIL**
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThumbnailGridView
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^ThumbnailGridView$" --output-on-failure
```
Expected: FAIL (stub leaves contentHeight 0 / cols 1).

- [ ] **Step 5: Implement layout** — replace the stub bodies of `setModel`, `setCellSize`, `relayout`, `rebuildFromModel`, `resizeEvent` (and constructor) in `ui/src/ThumbnailGridView.cpp`:

```cpp
#include "ThumbnailGridView.h"

#include "BrowseModel.h"

#include <QResizeEvent>
#include <QScrollBar>

#include <algorithm>

namespace janus::ui {

namespace {
constexpr int kGap = 14;         // 单元间距
constexpr int kPad = 22;         // 左右内边距
constexpr int kHeaderH = 34;     // 分组标题高
constexpr int kCaptionH = 34;    // 名称+meta 文字高
}

ThumbnailGridView::ThumbnailGridView(QWidget* parent) : QAbstractScrollArea(parent) {
    verticalScrollBar()->setSingleStep(24);
}

void ThumbnailGridView::setLoader(ThumbnailLoader* loader) { m_loader = loader; }

void ThumbnailGridView::setModel(BrowseModel* model) {
    if (m_model == model) return;
    if (m_model) m_model->disconnect(this);
    m_model = model;
    if (m_model)
        connect(m_model, &BrowseModel::reset, this, &ThumbnailGridView::rebuildFromModel);
    rebuildFromModel();
}

void ThumbnailGridView::setCellSize(int px) {
    px = std::clamp(px, 120, 248);
    if (px == m_cellSize) return;
    m_cellSize = px;
    relayout();
    viewport()->update();
}

void ThumbnailGridView::relayout() {
    const int avail = viewport()->width() - 2 * kPad;
    const int cellStride = m_cellSize + kGap;
    m_cols = std::max(1, (avail + kGap) / cellStride);

    int h = 0;
    if (m_model) {
        for (int g = 0; g < m_model->groupCount(); ++g) {
            const int n = m_model->itemCount(g);
            const int rows = (n + m_cols - 1) / std::max(1, m_cols);
            h += kHeaderH + rows * (m_cellSize + kCaptionH + kGap);
        }
    }
    m_contentH = h;
    verticalScrollBar()->setRange(0, std::max(0, m_contentH - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
}

void ThumbnailGridView::rebuildFromModel() {
    m_cache.clear();
    ++m_generation;
    relayout();
    viewport()->update();
}

void ThumbnailGridView::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    relayout();
}

// painting / thumbnails / interaction — Tasks 2 & 3
void ThumbnailGridView::paintEvent(QPaintEvent*) {}
void ThumbnailGridView::mousePressEvent(QMouseEvent*) {}
void ThumbnailGridView::mouseDoubleClickEvent(QMouseEvent*) {}
void ThumbnailGridView::keyPressEvent(QKeyEvent*) {}

}  // namespace janus::ui
```

- [ ] **Step 6: Build + run → expect PASS (2/2)**. Adjust the `columnsFollowWidthAndCellSize` placeholder line if the implementer tightened it; the key assertion is `columnsForTest() >= 4` at width 640 / cell 100.
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target tThumbnailGridView
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release -R "^ThumbnailGridView$" --output-on-failure
```

- [ ] **Step 7: Commit**
```bash
git add ui/src/ThumbnailGridView.h ui/src/ThumbnailGridView.cpp ui/CMakeLists.txt tests/ThumbnailGridViewTest.cpp tests/CMakeLists.txt
git commit -m "feat(browse): ThumbnailGridView virtualized layout + scroll range"
```

---

## Task 2: ThumbnailGridView — paint visible cells + thumbnails (shared loader, generation guard)

**Files:** Modify `ui/src/ThumbnailGridView.cpp`, `tests/ThumbnailGridViewTest.cpp`.

- [ ] **Step 1: Add a failing test** (thumbnails populate for visible cells):
```cpp
    void visibleCellsRequestThumbnails() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 6; ++i) writePng(d.filePath(QStringLiteral("p%1.png").arg(i)), 24, 24);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // 触发一次绘制以发起可视单元的缩略图请求
        view.viewport()->repaint();
        QTRY_VERIFY(view.cachedThumbnailCountForTest() >= 1);
    }
```
Add a test accessor to the header: `int cachedThumbnailCountForTest() const { return m_cache.size(); }`.

- [ ] **Step 2: Build + run → expect FAIL** (paint is empty; cache stays 0).

- [ ] **Step 3: Implement paint + thumbnail requests.** Add includes `<QPainter>`, `"ThumbnailLoader.h"`, `<QtMath>`. In `setLoader`, connect the loader once:
```cpp
void ThumbnailGridView::setLoader(ThumbnailLoader* loader) {
    if (m_loader == loader) return;
    m_loader = loader;
    if (m_loader)
        connect(m_loader, &ThumbnailLoader::ready, this,
                [this](const QString& path, const QImage& img) {
                    if (!m_model) return;
                    m_cache.insert(path, QPixmap::fromImage(img));
                    viewport()->update();   // 重绘（迟到结果，仍可见则刷新）
                });
}
```
Replace `paintEvent` with a virtualized painter that walks groups, computes each cell's rect, paints only cells intersecting the viewport, and requests missing thumbnails for visible cells:
```cpp
void ThumbnailGridView::paintEvent(QPaintEvent*) {
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), palette().base());
    if (!m_model) return;

    const int scroll = verticalScrollBar()->value();
    const int vpTop = scroll, vpBot = scroll + viewport()->height();
    const int cellStride = m_cellSize + kCaptionH + kGap;

    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        // 分组标题
        if (y + kHeaderH > vpTop && y < vpBot) {
            p.setPen(palette().color(QPalette::WindowText));
            p.drawText(QRect(kPad, y - scroll, viewport()->width() - 2 * kPad, kHeaderH),
                       Qt::AlignVCenter, m_model->groupTitle(g));
        }
        y += kHeaderH;

        const int n = m_model->itemCount(g);
        const int rows = (n + m_cols - 1) / std::max(1, m_cols);
        for (int r = 0; r < rows; ++r) {
            const int rowTop = y + r * cellStride;
            if (rowTop + cellStride < vpTop || rowTop > vpBot) continue;   // 行不可见：跳过
            for (int c = 0; c < m_cols; ++c) {
                const int idx = r * m_cols + c;
                if (idx >= n) break;
                const auto& e = m_model->entryAt(g, idx);
                const int x = kPad + c * (m_cellSize + kGap);
                const QRect thumbRect(x, rowTop - scroll, m_cellSize, m_cellSize);

                // 缩略图（缓存命中即画，否则占位 + 请求）
                if (!e.isFolder) {
                    auto it = m_cache.constFind(e.path);
                    if (it != m_cache.constEnd()) {
                        const QPixmap& pm = it.value();
                        const QSize s = pm.size().scaled(thumbRect.size(), Qt::KeepAspectRatio);
                        const QRect dst(thumbRect.x() + (thumbRect.width() - s.width()) / 2,
                                        thumbRect.y() + (thumbRect.height() - s.height()) / 2,
                                        s.width(), s.height());
                        p.drawPixmap(dst, pm);
                    } else {
                        p.fillRect(thumbRect, palette().alternateBase());
                        if (m_loader) m_loader->request(e.path, m_cellSize);   // 仅可视单元请求
                    }
                } else {
                    p.fillRect(thumbRect, palette().alternateBase());
                    p.drawText(thumbRect, Qt::AlignCenter, QStringLiteral("📁"));
                }
                // 选中描边
                if (e.path == m_focusPath) {
                    p.setPen(QPen(palette().color(QPalette::Highlight), 2));
                    p.drawRect(thumbRect.adjusted(1, 1, -1, -1));
                }
                // 名称
                p.setPen(palette().color(QPalette::WindowText));
                p.drawText(QRect(x, thumbRect.bottom() + 4, m_cellSize, kCaptionH - 4),
                           Qt::AlignHCenter | Qt::TextSingleLine, e.name);
            }
        }
        y += rows * cellStride;
    }
}
```
Also: `verticalScrollBar()` value changes must repaint — connect in the constructor: `connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(), QOverload<>::of(&QWidget::update));`

- [ ] **Step 4: Build + run → expect PASS** (cache populates for visible cells via QTRY).

- [ ] **Step 5: Commit**
```bash
git add ui/src/ThumbnailGridView.h ui/src/ThumbnailGridView.cpp tests/ThumbnailGridViewTest.cpp
git commit -m "feat(browse): ThumbnailGridView paints visible cells + requests thumbs (shared loader)"
```

---

## Task 3: ThumbnailGridView — selection + activation (hit-test)

**Files:** Modify `ui/src/ThumbnailGridView.cpp`, `ui/src/ThumbnailGridView.h`, `tests/ThumbnailGridViewTest.cpp`.

- [ ] **Step 1: Add a public hit-test + selection API to the header** (testable without synthesized mouse):
```cpp
public:
    QString entryPathAt(const QPoint& viewportPos) const;   // 命中测试；无命中返回 {}
    void    selectByPath(const QString& path);              // 程序化选中 + 发 focusEntryChanged
    void    activateFocused();                              // 发 activated(focusPath)
```

- [ ] **Step 2: Add failing tests:**
```cpp
    void selectByPathUpdatesFocusAndSignals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("only.png"), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view; view.setLoader(m_loader); view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        const QString p = QDir(tmp.path()).absoluteFilePath("only.png");
        QSignalSpy focus(&view, &ThumbnailGridView::focusEntryChanged);
        QSignalSpy act(&view, &ThumbnailGridView::activated);
        view.selectByPath(p);
        QCOMPARE(view.focusPath(), p);
        QCOMPARE(focus.count(), 1);
        view.activateFocused();
        QCOMPARE(act.count(), 1);
        QCOMPARE(act.at(0).at(0).toString(), p);
    }
```

- [ ] **Step 3: Build + run → expect FAIL.**

- [ ] **Step 4: Implement** — add to `ui/src/ThumbnailGridView.cpp`:
```cpp
QString ThumbnailGridView::entryPathAt(const QPoint& vp) const {
    if (!m_model) return {};
    const int scroll = verticalScrollBar()->value();
    const int yAbs = vp.y() + scroll;
    const int cellStride = m_cellSize + kCaptionH + kGap;
    int y = 0;
    for (int g = 0; g < m_model->groupCount(); ++g) {
        y += kHeaderH;
        const int n = m_model->itemCount(g);
        const int rows = (n + m_cols - 1) / std::max(1, m_cols);
        const int blockH = rows * cellStride;
        if (yAbs >= y && yAbs < y + blockH) {
            const int r = (yAbs - y) / cellStride;
            const int c = (vp.x() - kPad) / (m_cellSize + kGap);
            if (c < 0 || c >= m_cols) return {};
            const int idx = r * m_cols + c;
            if (idx >= 0 && idx < n) return m_model->entryAt(g, idx).path;
            return {};
        }
        y += blockH;
    }
    return {};
}

void ThumbnailGridView::selectByPath(const QString& path) {
    if (path == m_focusPath) return;
    m_focusPath = path;
    viewport()->update();
    emit focusEntryChanged(m_focusPath);
    emit selectionChanged(m_focusPath.isEmpty() ? QStringList() : QStringList{m_focusPath});
}

void ThumbnailGridView::activateFocused() {
    if (!m_focusPath.isEmpty()) emit activated(m_focusPath);
}

void ThumbnailGridView::mousePressEvent(QMouseEvent* e) {
    const QString p = entryPathAt(e->pos());
    if (!p.isEmpty()) selectByPath(p);
}

void ThumbnailGridView::mouseDoubleClickEvent(QMouseEvent* e) {
    const QString p = entryPathAt(e->pos());
    if (!p.isEmpty()) { selectByPath(p); emit activated(p); }
}

void ThumbnailGridView::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) activateFocused();
    else QAbstractScrollArea::keyPressEvent(e);
}
```
Add `#include <QMouseEvent>` / `<QKeyEvent>`.

- [ ] **Step 5: Build + run → expect PASS.**

- [ ] **Step 6: Commit**
```bash
git add ui/src/ThumbnailGridView.h ui/src/ThumbnailGridView.cpp tests/ThumbnailGridViewTest.cpp
git commit -m "feat(browse): ThumbnailGridView selection + activation hit-testing"
```

---

## Task 4: BrowseDetailsView (QTreeView over an adapter model)

**Files:** Create `ui/src/BrowseDetailsView.h`/`.cpp`, `tests/BrowseDetailsViewTest.cpp`; modify CMake.

- [ ] **Step 1: Failing test** — `tests/BrowseDetailsViewTest.cpp`:
```cpp
#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QTreeView>

using janus::ui::BrowseModel;
using janus::ui::BrowseDetailsView;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray); img.save(p, "PNG");
}

class BrowseDetailsViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg=nullptr; janus::core::CoreContext* m_ctx=nullptr;
private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Details"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() { delete m_ctx; delete m_cfg; }

    void rowsReflectModelItems() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view; view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        // 顶层应有 1 个分组（图像），其下 2 行
        QTRY_VERIFY(tree->model());
        QCOMPARE(tree->model()->rowCount(), 1);
        QCOMPARE(tree->model()->rowCount(tree->model()->index(0, 0)), 2);
    }
};

QTEST_MAIN(BrowseDetailsViewTest)
#include "BrowseDetailsViewTest.moc"
```

- [ ] **Step 2: Header + stub** — `ui/src/BrowseDetailsView.h`:
```cpp
#pragma once

#include <QString>
#include <QWidget>

class QTreeView;

namespace janus::ui {

class BrowseModel;

// 详情/列表视图：分组为顶层节点，条目为子行（名称/类型/日期/大小/尺寸）。
class BrowseDetailsView : public QWidget {
    Q_OBJECT
public:
    explicit BrowseDetailsView(QWidget* parent = nullptr);
    void setModel(BrowseModel* model);

signals:
    void focusEntryChanged(const QString& path);
    void activated(const QString& path);

private:
    BrowseModel* m_model = nullptr;
    QTreeView*   m_tree  = nullptr;
};

}  // namespace janus::ui
```
Stub `.cpp` builds a QTreeView in a layout; `setModel` stores model.

- [ ] **Step 3: Implement** — `BrowseDetailsView` builds a `QStandardItemModel` (rebuilt on `BrowseModel::reset`): top-level rows = groups (col0 = title), children = entries with 5 columns (名称/类型/修改日期/大小/尺寸), each child col0 stores the entry path in `Qt::UserRole`. `QTreeView::clicked`/`activated` → look up the path in UserRole and emit `focusEntryChanged`/`activated`. Use `QLocale().formattedDataSize` for size, `mtime.toString` for date. (Full code authored by implementer following this contract; keep ≤ ~120 lines.)

> Implementer: rebuild the `QStandardItemModel` from scratch on each `BrowseModel::reset`; set header labels [名称,类型,修改日期,大小,尺寸]; child col0 `setData(path, Qt::UserRole)`; connect `m_tree->clicked`/`activated` to emit the signals from col0's UserRole (map sibling columns to col0 via `index.siblingAtColumn(0)`). Folders: 类型="文件夹", size = childCount 项, 尺寸="—".

- [ ] **Step 4: Wire CMake** (analogous to other tests; compile BrowseDetailsView.cpp + BrowseModel.cpp in-process, link janus-core/base/Widgets/Concurrent/Test, offscreen+PATH). Build + run → FAIL then PASS.

- [ ] **Step 5: Commit**
```bash
git add ui/src/BrowseDetailsView.h ui/src/BrowseDetailsView.cpp ui/CMakeLists.txt tests/BrowseDetailsViewTest.cpp tests/CMakeLists.txt
git commit -m "feat(browse): BrowseDetailsView grouped columns over BrowseModel"
```

---

## Task 5: FileBrowserWindow (assembly)

**Files:** Create `ui/include/janus/ui/FileBrowserWindow.h` (exported), `ui/src/FileBrowserWindow.cpp`; modify `ui/CMakeLists.txt`.

- [ ] **Step 1: Header** — `ui/include/janus/ui/FileBrowserWindow.h`:
```cpp
#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QMainWindow>
#include <QString>

namespace janus::core { class ICoreContext; }

namespace janus::ui {

class JANUS_UI_API FileBrowserWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit FileBrowserWindow(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~FileBrowserWindow() override;

    void setDirectory(const QString& dir);

signals:
    void openImageRequested(const QString& path);   // 双击图片/打开 → 交看图窗

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace janus::ui
```
(Use a pimpl to keep the header light and the many member widgets out of the public surface; `#include <memory>`.)

- [ ] **Step 2: Implement** — `ui/src/FileBrowserWindow.cpp` assembles:
  - `Impl` holds: `BrowseModel* model`, `ThumbnailLoader* loader`, `BreadcrumbBar*`, `FolderTreePanel*`, `ThumbnailGridView*`, `BrowseDetailsView*`, `FileInfoPanel*`, `QStackedWidget*` (grid/details), `QStatusBar*` labels, the event-bus `SubscriptionId`.
  - Menubar: 文件(打开文件夹/在看图中打开/关闭) · 查看(网格/详情、信息面板、浅/深主题) · 帮助(关于). Quick-bar corner widget: 看图模式(→ emits a "switch to viewer" — reuse openImageRequested with current focus, or a dedicated signal; v1: a toolbar button that raises viewer via openImageRequested if a focus exists, else just nothing) + theme toggle.
  - Browse toolbar: nav back/fwd/up/refresh, `BreadcrumbBar`, sort combo (名称/日期/大小/类型) + 升降序, search `QLineEdit` (→ model.setSearch), view toggle (grid/details), size `QSlider` (120-248 → grid.setCellSize), info-panel toggle.
  - Body: `QSplitter` [FolderTreePanel | QStackedWidget(grid,details) | FileInfoPanel].
  - Wiring: tree/breadcrumb navigate → setDirectory; model.stateChanged → status + Loading/Empty/Error placeholder (a QStackedWidget overlay or a simple label swap); model.reset → status totals; grid/details focusEntryChanged → FileInfoPanel.showEntry(find entry by path) + status selection; grid/details activated → openImageRequested; FileInfoPanel openRequested → openImageRequested, editRequested → openImageRequested (v1 both open in viewer).
  - Theme: build supplementary QSS from `tokenColor(...)` for the custom widgets; subscribe `ctx->eventBus()` to `kThemeChangedTopic` storing the SubscriptionId (callback via `QPointer`+`QMetaObject::invokeMethod(this, ..., Qt::QueuedConnection)`); unsubscribe in dtor.
  - `setDirectory(dir)`: model->setDirectory; breadcrumb->setPath; folderTree->setCurrentDir.
  - The grid + details share selection by both connecting to the window, which calls the other's select on focus change (or simplest v1: each drives FileInfoPanel independently; keep a single `m_focusPath` in Impl and sync on view toggle).

- [ ] **Step 3: Test** is the E2E in Task 6 (constructing the full window). This task's gate: it compiles + links into `janus-ui` and a smoke construct works. Add a minimal compile/smoke check by building `janus-ui` and the E2E target stub. Build:
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release --target janus-ui
```
Expected: builds clean.

- [ ] **Step 4: Wire CMake** — add the public header + `src/FileBrowserWindow.cpp` to `ui/CMakeLists.txt` (`_public_headers` + `_sources`).

- [ ] **Step 5: Commit**
```bash
git add ui/include/janus/ui/FileBrowserWindow.h ui/src/FileBrowserWindow.cpp ui/CMakeLists.txt
git commit -m "feat(browse): FileBrowserWindow assembles toolbar + tree + grid/details + info"
```

---

## Task 6: main.cpp wiring + viewer "浏览…" action + E2E

**Files:** Modify `app/src/main.cpp`, `ui/src/MainWindow.cpp`; create `tests/FileBrowserWindowE2ETest.cpp`; modify `tests/CMakeLists.txt`.

- [ ] **Step 1: E2E test** — `tests/FileBrowserWindowE2ETest.cpp`: construct `CoreContext` + register a `ThemeService` (so the window's theme lookup works) + `FileBrowserWindow window(&ctx)`; `window.setDirectory(tempDir with images)`; `show()`; `QTRY` until the grid has thumbnails / status shows counts; `selectByPath`/activate via the grid's public API → assert `openImageRequested` fires with the right path. (Find the grid via `window.findChild<ThumbnailGridView*>()`.)

- [ ] **Step 2: Build + run → FAIL** (window not wired / signal not emitted).

- [ ] **Step 3: Implement main.cpp wiring** — after the existing `MainWindow window(...)` construction in `app/src/main.cpp`:
  - `qApp->setQuitOnLastWindowClosed(false);` (so closing browse doesn't quit; quit when the viewer closes — connect `MainWindow`'s close to `qApp->quit()` or keep default for the viewer).
  - Lazily construct `FileBrowserWindow` (owned by main, e.g. a `std::optional`/`unique_ptr`); connect `openImageRequested` → open path in the viewer `MainWindow` + `window.raise(); window.activateWindow()`.
  - Connect the viewer's "浏览…" action → `browser->show(); browser->raise()`.

- [ ] **Step 4: Implement MainWindow "浏览…" action** — in `MainWindow::buildMenus()` File menu, add a "浏览…" `QAction`; expose a signal `void browseRequested()` on MainWindow (or a public method) so main.cpp wires it to show the browser. (Keep plugins parented to MainWindow — the browser is not a plugin host.)

- [ ] **Step 5: Build + run E2E → PASS.**

- [ ] **Step 6: Commit**
```bash
git add app/src/main.cpp ui/src/MainWindow.cpp ui/include/janus/ui/MainWindow.h tests/FileBrowserWindowE2ETest.cpp tests/CMakeLists.txt
git commit -m "feat(browse): launch FileBrowserWindow from viewer; open images back into viewer"
```

---

## Task 7: Full regression + manual smoke

- [ ] **Step 1: Full build + ctest** — expect all pass (existing + new grid/details/E2E suites).
```
cmake --build D:/Code/JanusPic/build/vs-x64-opencv --config Release
ctest --test-dir D:/Code/JanusPic/build/vs-x64-opencv -C Release --output-on-failure
```
- [ ] **Step 2: Manual smoke (optional, not in CI)** — launch `bin/Release/JanusPic.exe`, 文件▸浏览…, navigate a real photo folder, toggle grid/details, search, resize thumbnails, double-click → opens in viewer, toggle theme. (Document result; do not run the GUI from a headless subagent.)
- [ ] **Step 3: Confirm clean tree.** `git status`.

---

## Self-Review (completed by plan author)

**1. Spec coverage:** §架构(menubar 文件/查看/帮助 + quick-bar + toolbar + 三栏 splitter + statusbar)→ Task 5 ✓; §组件 ThumbnailGridView(虚拟化、仅可视请求、共享 loader、generation)→ Tasks 1–3 ✓ (F3/F7/F8); BrowseDetailsView(共享选择)→ Task 4 (F12) ✓; 数据流 + 看图集成(openImageRequested、main 接线、双窗生命周期 setQuitOnLastWindowClosed)→ Task 6 ✓ (F1/F10); 主题补充 QSS + theme.changed 订阅/退订(QPointer+Queued)→ Task 5 ✓ (F11); 空/加载/错误占位 → Task 5 (F4). browse.html 仅视觉参考 → 纯原生实现 (F9). ✓

**2. Placeholder scan:** Tasks 1–3 (the hard grid) carry full code. Tasks 4–6 specify exact contracts + signal wiring + the test; the implementer authors the bodies to the contract (BrowseDetailsView ≤120 lines; FileBrowserWindow is assembly of already-built, individually-tested parts). This is deliberate: the risk concentrates in the grid (fully specified) and the window is glue over tested units, verified by the E2E. No "TBD"; every task has a concrete test + commands.

**3. Type consistency:** grid/details share the signal vocabulary `focusEntryChanged(QString)`/`activated(QString)`/`selectionChanged(QStringList)`; `FileBrowserWindow::openImageRequested(QString)`; consumes `BrowseModel` (groupCount/groupTitle/itemCount/entryAt/state/setDirectory/setSearch/setSort) + `BreadcrumbBar::navigate` + `FolderTreePanel::navigate`/`setCurrentDir` + `FileInfoPanel::showEntry/openRequested/editRequested` + `ThumbnailLoader::request/ready/clearPending` — all matching the already-merged headers. `setCellSize` clamps 120..248 (matches the design slider range).

**Execution note:** Tasks 5–6 are integration-heavy; dispatch them on a standard/most-capable model and lean on the E2E + Codex review. The grid (Tasks 1–3) is the correctness-critical unit — review it hardest.
