# 底部缩略图条（切片 2）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 给 JanusPic 加一个底部停靠、可隐藏的缩略图条：异步加载缩略图、点击跳转、与左右翻页双向高亮同步。

**Architecture:** core 的 `IDirectoryNavigator` 暴露 `entries()` 有序列表；ui 新增 `ThumbnailLoader`（线程池复用内核解码）+ `ThumbnailModel`（QAbstractListModel + QCache LRU）；`MainWindow` 用底部 `QDockWidget` 承载 `QListView`，在 `document.opened` 时同步选中并居中滚动。

**Tech Stack:** C++20 / Qt 6.10.1（Widgets/Core/Gui/Test）/ CMake（VS 2022）。规格：`docs/superpowers/specs/2026-05-22-thumbnail-strip-design.md`。

> 提交沿用切片1 约定：分支开发，提交信息以 `Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>` 结尾。

---

## 文件结构总览

**新增**
- `ui/src/ThumbnailLoader.h` / `.cpp` — 后台缩略图解码（QThreadPool，复用 `IImageSourceRegistry`）
- `ui/src/ThumbnailModel.h` / `.cpp` — QAbstractListModel + QCache LRU + 懒加载

**修改**
- `core/include/janus/core/IDirectoryNavigator.h`（+`entries()`、+`<QStringList>`）
- `core/src/DirectoryNavigator.h`（+`entries()` 实现）
- `ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`（dock + view + model + sync + 持久化）
- `ui/CMakeLists.txt`（登记新源）
- `tests/DirectoryNavigatorTest.cpp`（+`entries()` 用例）

**命令**：配置 `cmake --preset vs-x64`；构建 `cmake --build build/vs-x64 --config Debug`；测试 `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`。

---

## Task 0: 分支与规格入库

**Files:** 无新增（git 操作 + 已存在的 spec/plan）

- [ ] **Step 1: 从 master 建分支**

```bash
cd D:/Code/JanusPic
git checkout master
git checkout -b feat/thumbnail-strip
```

- [ ] **Step 2: 提交规格与计划文档**

```bash
git add docs/superpowers/specs/2026-05-22-thumbnail-strip-design.md docs/superpowers/plans/2026-05-22-thumbnail-strip.md
git commit -m "docs: thumbnail strip slice spec + plan

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 1: DirectoryNavigator 暴露 entries()

**Files:**
- Modify: `tests/DirectoryNavigatorTest.cpp`, `core/include/janus/core/IDirectoryNavigator.h`, `core/src/DirectoryNavigator.h`

- [ ] **Step 1: 加失败测试用例**

在 `tests/DirectoryNavigatorTest.cpp` 的 `private slots:` 块末尾（`missingSeedFallsBackToFirst();` 之后）加一行：
```cpp
    void exposesEntriesInOrder();
```
并在 `missingSeedFallsBackToFirst()` 实现之后、`int main(` 之前加实现：
```cpp
void DirectoryNavigatorTest::exposesEntriesInOrder() {
    QTemporaryDir tmp; QDir dir(tmp.path());
    touch(dir, "img10.png"); touch(dir, "img2.png"); touch(dir, "img1.png");
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("NavTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* nav = navFor(ctx);
    QVERIFY(nav->setCurrent(dir.absoluteFilePath("img1.png")));
    QStringList names;
    for (const QString& p : nav->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("img1.png"),
                                 QStringLiteral("img2.png"),
                                 QStringLiteral("img10.png")}));
}
```

- [ ] **Step 2: 构建测试，确认失败（红）**

Run:
```
cmake --build build/vs-x64 --config Debug --target tDirectoryNavigator
```
Expected: 编译失败——`IDirectoryNavigator` 无成员 `entries`。

- [ ] **Step 3: 接口追加 entries()**

`core/include/janus/core/IDirectoryNavigator.h`：把顶部 `#include <QString>` 改为：
```cpp
#include <QString>
#include <QStringList>
```
并在接口最后一个方法 `virtual int count() const = 0;` 之后追加：
```cpp

    // --- appended (keep new methods below this line for ABI stability) ---
    virtual QStringList entries() const = 0;   // 有序绝对路径快照
```

- [ ] **Step 4: 实现 entries()**

`core/src/DirectoryNavigator.h`：在 `int count() const override { return int(m_entries.size()); }` 之后追加：
```cpp
    QStringList entries() const override { return m_entries; }
```

- [ ] **Step 5: 构建并跑测试（绿）**

Run:
```
cmake --build build/vs-x64 --config Debug
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 构建成功；`DirectoryNavigator`、`RecentFiles` 测试均 Passed（导航测试现 9 个槽）。

- [ ] **Step 6: Commit**

```bash
git add core/include/janus/core/IDirectoryNavigator.h core/src/DirectoryNavigator.h tests/DirectoryNavigatorTest.cpp
git commit -m "feat(core): expose DirectoryNavigator::entries() for thumbnail strip

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 2: ThumbnailLoader（后台解码）

**Files:**
- Create: `ui/src/ThumbnailLoader.h`, `ui/src/ThumbnailLoader.cpp`
- Modify: `ui/CMakeLists.txt`

> UI/异步组件无自动化测试，门槛为"能编译"，真实行为在 Task 5 手动验收。

- [ ] **Step 1: 创建 `ui/src/ThumbnailLoader.h`**

```cpp
#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>

class QImage;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// 后台缩略图解码器：复用内核图像源注册表，在线程池里解码 + 降采样，
// 经队列连接把结果发回 GUI 线程。在飞请求去重。
class ThumbnailLoader : public QObject {
    Q_OBJECT
public:
    explicit ThumbnailLoader(janus::core::IImageSourceRegistry* registry,
                             QObject* parent = nullptr);
    ~ThumbnailLoader() override;

    void request(const QString& path, int edgePx);   // GUI 线程调用
    void clearPending();                              // 清空在飞登记（换目录）

signals:
    void ready(const QString& path, const QImage& thumb);

private:
    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QThreadPool                        m_pool;
    QSet<QString>                      m_inFlight;   // 仅 GUI 线程访问
};

}  // namespace janus::ui
```

- [ ] **Step 2: 创建 `ui/src/ThumbnailLoader.cpp`**

```cpp
#include "ThumbnailLoader.h"

#include "janus/core/IImageSource.h"

#include <QImage>

namespace janus::ui {

ThumbnailLoader::ThumbnailLoader(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QObject(parent), m_registry(registry) {
    m_pool.setMaxThreadCount(4);
}

ThumbnailLoader::~ThumbnailLoader() {
    m_pool.clear();
    m_pool.waitForDone();   // 等在跑的任务结束后再析构成员（任务里 invokeMethod 仅投递事件）
}

void ThumbnailLoader::clearPending() { m_inFlight.clear(); }

void ThumbnailLoader::request(const QString& path, int edgePx) {
    if (path.isEmpty() || !m_registry) return;
    if (m_inFlight.contains(path)) return;
    m_inFlight.insert(path);

    auto* registry = m_registry;
    const int edge  = edgePx;
    const QString p = path;

    m_pool.start([this, registry, p, edge]() {
        QImage thumb;
        if (auto stream = registry->open(p)) {
            const QImage full = stream->readFrame(0);
            if (!full.isNull())
                thumb = full.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        QMetaObject::invokeMethod(this, [this, p, thumb]() {
            m_inFlight.remove(p);
            if (!thumb.isNull()) emit ready(p, thumb);
        }, Qt::QueuedConnection);
    });
}

}  // namespace janus::ui
```

- [ ] **Step 3: ui/CMakeLists.txt 登记新源（含 Task 3 的 model，一次加全）**

把 `_sources` 改为：
```cmake
set(_sources
    src/ImageView.cpp
    src/ImageView.h
    src/ThumbnailLoader.cpp
    src/ThumbnailLoader.h
    src/ThumbnailModel.cpp
    src/ThumbnailModel.h
    src/MainWindow.cpp
)
```

> 注：本步已登记 `ThumbnailModel.*`（Task 3 创建）。Task 2 只构建到 ThumbnailLoader 为止——若此时构建整个 janus-ui 会因 ThumbnailModel 源缺失失败，故 Task 2 不单独构建 janus-ui，留到 Task 3 一起构建。本步仅改 CMake。

- [ ] **Step 4: Commit**

```bash
git add ui/src/ThumbnailLoader.h ui/src/ThumbnailLoader.cpp ui/CMakeLists.txt
git commit -m "feat(ui): ThumbnailLoader — async thumbnail decode via image-source registry

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 3: ThumbnailModel（QAbstractListModel + LRU）

**Files:**
- Create: `ui/src/ThumbnailModel.h`, `ui/src/ThumbnailModel.cpp`

- [ ] **Step 1: 创建 `ui/src/ThumbnailModel.h`**

```cpp
#pragma once

#include <QAbstractListModel>
#include <QCache>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QStringList>

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

class ThumbnailLoader;

// 缩略图列表模型：懒加载（data 触发 ThumbnailLoader），QCache LRU 限内存。
class ThumbnailModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit ThumbnailModel(janus::core::IImageSourceRegistry* registry,
                            QObject* parent = nullptr);

    void    setPaths(const QStringList& paths);   // 仅当与现列表不同才 reset
    QString pathAt(int row) const;

    int      rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;

private slots:
    void onReady(const QString& path, const QImage& thumb);

private:
    QStringList                       m_paths;
    ThumbnailLoader*                  m_loader = nullptr;
    mutable QCache<QString, QPixmap>  m_cache;       // LRU，计数上限
    mutable QSet<QString>             m_requested;    // 在飞（已请求未交付）
    int                               m_edge = 96;
};

}  // namespace janus::ui
```

- [ ] **Step 2: 创建 `ui/src/ThumbnailModel.cpp`**

```cpp
#include "ThumbnailModel.h"
#include "ThumbnailLoader.h"

#include <QImage>

namespace janus::ui {

ThumbnailModel::ThumbnailModel(janus::core::IImageSourceRegistry* registry, QObject* parent)
    : QAbstractListModel(parent),
      m_loader(new ThumbnailLoader(registry, this)),
      m_cache(512) {
    connect(m_loader, &ThumbnailLoader::ready, this, &ThumbnailModel::onReady);
}

void ThumbnailModel::setPaths(const QStringList& paths) {
    if (paths == m_paths) return;
    beginResetModel();
    m_paths = paths;
    m_requested.clear();
    if (m_loader) m_loader->clearPending();
    endResetModel();
}

QString ThumbnailModel::pathAt(int row) const {
    return (row >= 0 && row < m_paths.size()) ? m_paths.at(row) : QString();
}

int ThumbnailModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : int(m_paths.size());
}

QVariant ThumbnailModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_paths.size())
        return {};
    const QString& path = m_paths.at(index.row());

    switch (role) {
    case Qt::DecorationRole:
        if (QPixmap* pm = m_cache.object(path)) return *pm;
        if (!m_requested.contains(path)) {
            m_requested.insert(path);
            m_loader->request(path, m_edge);
        }
        return {};   // 占位（空白格）
    case Qt::ToolTipRole:
        return path;
    default:
        return {};
    }
}

void ThumbnailModel::onReady(const QString& path, const QImage& thumb) {
    m_requested.remove(path);                  // 交付后移除；将来若被 LRU 淘汰可重新请求
    if (thumb.isNull()) return;
    m_cache.insert(path, new QPixmap(QPixmap::fromImage(thumb)));
    const int row = int(m_paths.indexOf(path));
    if (row >= 0) {
        const QModelIndex idx = index(row);
        emit dataChanged(idx, idx, {Qt::DecorationRole});
    }
}

}  // namespace janus::ui
```

- [ ] **Step 3: 构建 janus-ui（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target janus-ui
```
Expected: `janus-ui` 编译链接成功（ThumbnailModel/Loader 已编入，尚未被 MainWindow 使用）。

- [ ] **Step 4: Commit**

```bash
git add ui/src/ThumbnailModel.h ui/src/ThumbnailModel.cpp
git commit -m "feat(ui): ThumbnailModel — lazy list model with LRU pixmap cache

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 4: MainWindow 接入缩略图条

**Files:**
- Modify: `ui/include/janus/ui/MainWindow.h`, `ui/src/MainWindow.cpp`

- [ ] **Step 1: MainWindow.h 加成员与方法**

在 `class ImageView;` 那行之后加前置声明：
```cpp
class ImageView;
class ThumbnailModel;
```
在私有方法区 `void rebuildRecentMenu();` 之后加：
```cpp
    void syncThumbnails();
```
在成员区 `ImageView* m_view = nullptr;` 之后加：
```cpp
    QDockWidget*                              m_thumbDock  = nullptr;
    class QListView*                          m_thumbView  = nullptr;
    ThumbnailModel*                           m_thumbModel = nullptr;
```
并在顶部 `class QMenu;` 附近加：
```cpp
class QMenu;
class QDockWidget;
```

- [ ] **Step 2: MainWindow.cpp 加 include**

在 `#include "ImageView.h"` 之后加：
```cpp
#include "ThumbnailModel.h"
```
在 `#include "janus/core/RecentFiles.h"` 之后加：
```cpp
#include "janus/base/ConfigStore.h"
```
在 `#include <QDropEvent>` 之后加：
```cpp
#include <QDockWidget>
#include <QListView>
```

- [ ] **Step 3: 构造函数中创建缩略图条（在 buildMenus() 之前）**

把构造函数里这一段：
```cpp
    statusBar()->showMessage(QStringLiteral("就绪 — 打开图片或文件夹 (Ctrl+O)"));

    if (m_ctx && m_ctx->config())
        m_recent = std::make_unique<janus::core::RecentFiles>(m_ctx->config(), 5);

    buildMenus();
```
替换为：
```cpp
    statusBar()->showMessage(QStringLiteral("就绪 — 打开图片或文件夹 (Ctrl+O)"));

    if (m_ctx && m_ctx->config())
        m_recent = std::make_unique<janus::core::RecentFiles>(m_ctx->config(), 5);

    // 底部缩略图条
    m_thumbModel = new ThumbnailModel(m_ctx ? m_ctx->imageSources() : nullptr, this);
    m_thumbView  = new QListView(this);
    m_thumbView->setModel(m_thumbModel);
    m_thumbView->setViewMode(QListView::IconMode);
    m_thumbView->setFlow(QListView::LeftToRight);
    m_thumbView->setWrapping(false);
    m_thumbView->setMovement(QListView::Static);
    m_thumbView->setIconSize(QSize(96, 96));
    m_thumbView->setFixedHeight(140);
    m_thumbView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_thumbView->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_thumbView->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_thumbView->setUniformItemSizes(true);
    connect(m_thumbView, &QListView::clicked, this, [this](const QModelIndex& idx) {
        if (idx.isValid()) openPath(m_thumbModel->pathAt(idx.row()));
    });

    m_thumbDock = new QDockWidget(QStringLiteral("缩略图栏"), this);
    m_thumbDock->setObjectName(QStringLiteral("thumbnailDock"));
    m_thumbDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea);
    m_thumbDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    m_thumbDock->setWidget(m_thumbView);
    addDockWidget(Qt::BottomDockWidgetArea, m_thumbDock);

    const bool thumbVisible = (m_ctx && m_ctx->config())
        ? m_ctx->config()->get(QStringLiteral("ui/thumbStripVisible"), true).toBool()
        : true;
    m_thumbDock->setVisible(thumbVisible);
    connect(m_thumbDock, &QDockWidget::visibilityChanged, this, [this](bool v) {
        if (m_ctx && m_ctx->config())
            m_ctx->config()->set(QStringLiteral("ui/thumbStripVisible"), v);
    });

    buildMenus();
```

- [ ] **Step 4: buildMenus() 视图菜单加切换项**

把 `buildMenus()` 末尾这段：
```cpp
    m_viewMenu->addSeparator();
    auto* fsAct = m_viewMenu->addAction(QStringLiteral("全屏"));
    fsAct->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fsAct, &QAction::triggered, this, &MainWindow::onActionFullScreen);
    addAction(fsAct);
```
替换为：
```cpp
    m_viewMenu->addSeparator();
    if (m_thumbDock) {
        QAction* toggleThumb = m_thumbDock->toggleViewAction();
        toggleThumb->setText(QStringLiteral("缩略图栏(&T)"));
        toggleThumb->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_T));
        m_viewMenu->addAction(toggleThumb);
        addAction(toggleThumb);
    }

    m_viewMenu->addSeparator();
    auto* fsAct = m_viewMenu->addAction(QStringLiteral("全屏"));
    fsAct->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fsAct, &QAction::triggered, this, &MainWindow::onActionFullScreen);
    addAction(fsAct);
```

- [ ] **Step 5: onDocumentEvent 打开分支末尾同步缩略图**

把 `onDocumentEvent` 里 opened 分支这段：
```cpp
        m_zoom = m_view->zoom();
        updateStatus();
        setWindowTitle(QStringLiteral("%1 — JanusPic").arg(QFileInfo(path).fileName()));
```
替换为：
```cpp
        m_zoom = m_view->zoom();
        updateStatus();
        syncThumbnails();
        setWindowTitle(QStringLiteral("%1 — JanusPic").arg(QFileInfo(path).fileName()));
```

- [ ] **Step 6: 加 syncThumbnails() 实现**

在 `MainWindow::updateStatus()` 实现之后加：
```cpp
void MainWindow::syncThumbnails() {
    auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
    if (!nav || !m_thumbModel || !m_thumbView) return;
    m_thumbModel->setPaths(nav->entries());
    const int idx = nav->index();
    if (idx >= 0 && idx < m_thumbModel->rowCount()) {
        const QModelIndex mi = m_thumbModel->index(idx);
        m_thumbView->setCurrentIndex(mi);
        m_thumbView->scrollTo(mi, QAbstractItemView::PositionAtCenter);
    }
}
```

- [ ] **Step 7: 全量构建（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
```
Expected: 全部目标编译链接成功，`JanusPic.exe` 更新。

- [ ] **Step 8: 冒烟启动**

Run（PowerShell）:
```
$p = Start-Process "D:\Code\JanusPic\build\vs-x64\bin\Debug\JanusPic.exe" -PassThru
Start-Sleep -Seconds 3
if ($p.HasExited) { "CRASHED exit=$($p.ExitCode)" } else { "OK no crash"; Stop-Process -Id $p.Id -Force }
```
Expected: `OK no crash`。

- [ ] **Step 9: Commit**

```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(ui): bottom thumbnail strip dock with nav sync + persistence

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 5: 端到端手动验收

**Files:** 无（运行验证，对照规格 §10）

- [ ] **Step 1: 回归测试**

Run:
```
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: `DirectoryNavigator`、`RecentFiles` 均 Passed（无回归）。

- [ ] **Step 2: 运行应用并逐条核对**

启动 `build\vs-x64\bin\Debug\JanusPic.exe`，用 `build\sample-images\`（必要时多放几张图）核对：
- [ ] 打开文件夹 → 底部缩略图条出现，缩略图**逐步异步浮现**，UI 不卡。
- [ ] `←/→` 翻页 → 条内当前项**高亮 + 居中滚动**同步。
- [ ] 点击某缩略图 → 主视图跳转，高亮随之更新。
- [ ] Ctrl+T / 视图菜单"缩略图栏" → 显隐切换；重启应用保持上次显隐。
- [ ] 多图滚动流畅；长时间浏览内存不无限增长（LRU）。
- [ ] 损坏/非常规图 → 该格空白占位，不崩。

- [ ] **Step 3:（如有微调）补提交**

```bash
git add -A
git commit -m "fix(ui): thumbnail strip acceptance tweaks

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Self-Review（编写者自查结论）

- **规格覆盖**：§4.1 entries→T1；§4.2 ThumbnailLoader→T2；§4.3 ThumbnailModel→T3；§4.4 MainWindow(dock/sync/toggle/persist)→T4；§5 数据流→T4(Step3-6)；§6 线程缓存→T2/T3；§7 错误边界→T2(失败不发 ready)/T3(占位、换目录 clearPending)；§8 测试→T1 + T5 手动；§9 文件→各任务；§10 验收→T5。无遗漏。
- **占位符**：无 TBD/TODO；代码步骤均为完整代码与命令。
- **类型一致性**：`entries()`→QStringList；`ThumbnailLoader::{request,clearPending,ready}`；`ThumbnailModel::{setPaths,pathAt,rowCount,data,onReady}`；`MainWindow::syncThumbnails` 与成员 `m_thumbDock/m_thumbView/m_thumbModel` 全程一致。
- **构建顺序坑**：ui/CMakeLists 在 T2 一次性登记 loader+model 两源，故 T2 不构建 janus-ui（model 源未创建），到 T3 才整体构建——已在 T2 Step3 注明。
- **线程安全**：`m_inFlight`/`m_requested` 仅 GUI 线程访问；worker 仅用 registry（已确认线程安全）与局部 stream；`~ThumbnailLoader` 先 clear+waitForDone 再析构。
