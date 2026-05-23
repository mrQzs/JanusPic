# 鸟瞰图浮层（切片 3c）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在 `ImageView` 视口右下角加一个半透明鸟瞰浮层：自动显隐、画当前可见视口矩形、点击/拖动平移主视图，可经 View 菜单/Ctrl+B 启用。

**Architecture:** 新 `AerialOverlay`（QWidget，child of `viewport()`）做纯几何 + 绘制 + 鼠标；`ImageView` 持有它并在缩放/平移/换图时驱动 `updateOverlay()`；`MainWindow` 加 View 菜单切换 + 持久化。

**Tech Stack:** C++20 / Qt 6.10.1（Widgets/Core/Gui/Test）/ CMake。规格：`docs/superpowers/specs/2026-05-22-aerial-overlay-design.md`。

> 提交以 `Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>` 结尾。

---

## 文件结构总览
**新增**：`ui/src/AerialOverlay.{h,cpp}`、`tests/AerialOverlayTest.cpp`
**修改**：`ui/src/ImageView.{h,cpp}`、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`、`ui/CMakeLists.txt`、`tests/CMakeLists.txt`

**命令**：配置 `cmake --preset vs-x64`；构建 `cmake --build build/vs-x64 --config Debug`；测试 `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`。

---

## Task 0: 分支与规格入库
- [ ] **Step 1: 建分支**
```bash
cd D:/Code/JanusPic
git checkout master
git checkout -b feat/aerial-overlay
```
- [ ] **Step 2: 提交 spec + plan**
```bash
git add docs/superpowers/specs/2026-05-22-aerial-overlay-design.md docs/superpowers/plans/2026-05-22-aerial-overlay.md
git commit -m "docs: aerial overlay slice spec + plan

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 1: AerialOverlay 控件 + 坐标换算单测

**Files:** Create `ui/src/AerialOverlay.h`, `ui/src/AerialOverlay.cpp`, `tests/AerialOverlayTest.cpp`; Modify `ui/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 在 tests/CMakeLists.txt 追加测试目标 + offscreen 平台**

在 `add_test(NAME MainWindowThumb COMMAND tMainWindowThumb)` 之后加：
```cmake
add_executable(tAerialOverlay
    AerialOverlayTest.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.cpp
    ${CMAKE_SOURCE_DIR}/ui/src/AerialOverlay.h
)
target_include_directories(tAerialOverlay PRIVATE ${CMAKE_SOURCE_DIR}/ui/src)
target_link_libraries(tAerialOverlay PRIVATE Qt6::Widgets Qt6::Test)
add_test(NAME AerialOverlay COMMAND tAerialOverlay)
set_tests_properties(AerialOverlay PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin;QT_QPA_PLATFORM=set:offscreen;QT_PLUGIN_PATH=set:${JANUS_QT_ROOT}/plugins")
```

- [ ] **Step 2: 写失败测试 `tests/AerialOverlayTest.cpp`**
```cpp
#include "AerialOverlay.h"

#include <QtTest>
#include <QApplication>
#include <QImage>

using namespace janus::ui;

class AerialOverlayTest : public QObject {
    Q_OBJECT
private slots:
    void overlayToImageMapsLinearly();
    void emptyOverlayReturnsZero();
};

void AerialOverlayTest::overlayToImageMapsLinearly() {
    AerialOverlay ov;
    QImage preview(180, 120, QImage::Format_RGB32);
    preview.fill(Qt::black);
    ov.setImageData(preview, QSize(1800, 1200));

    QCOMPARE(ov.overlayToImage(QPoint(0, 0)),     QPointF(0, 0));
    QCOMPARE(ov.overlayToImage(QPoint(180, 120)), QPointF(1800, 1200));
    QCOMPARE(ov.overlayToImage(QPoint(90, 60)),   QPointF(900, 600));
}

void AerialOverlayTest::emptyOverlayReturnsZero() {
    AerialOverlay ov;
    QCOMPARE(ov.overlayToImage(QPoint(10, 10)), QPointF(0, 0));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    AerialOverlayTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "AerialOverlayTest.moc"
```

- [ ] **Step 3: 配置构建测试，确认失败（红）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tAerialOverlay
```
Expected: 编译失败——`AerialOverlay.h` 不存在。

- [ ] **Step 4: 创建 `ui/src/AerialOverlay.h`**
```cpp
#pragma once

#include <QWidget>
#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSize>

namespace janus::ui {

// 鸟瞰浮层：右下角小窗，显示当前图缩略 + 视口矩形；点击/拖动派 centerRequested(image 坐标)。
class AerialOverlay : public QWidget {
    Q_OBJECT
public:
    explicit AerialOverlay(QWidget* parent = nullptr);

    void    setImageData(const QImage& preview, QSize imageSize);   // 自动 resize widget 到 preview.size()
    void    setVisibleRectInImage(const QRectF& rectInImage);
    QPointF overlayToImage(QPoint local) const;

signals:
    void centerRequested(QPointF imagePos);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    QImage m_preview;          // 缩略副本（KeepAspectRatio, max 边 180）
    QSize  m_imageSize;        // 全图原始尺寸
    QRectF m_visibleInImage;   // 当前可见区（image 坐标）
};

}  // namespace janus::ui
```

- [ ] **Step 5: 创建 `ui/src/AerialOverlay.cpp`**
```cpp
#include "AerialOverlay.h"

#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>

namespace janus::ui {

AerialOverlay::AerialOverlay(QWidget* parent) : QWidget(parent) {
    setCursor(Qt::CrossCursor);
    setFocusPolicy(Qt::NoFocus);                  // 不抢键盘焦点
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
}

void AerialOverlay::setImageData(const QImage& preview, QSize imageSize) {
    m_preview   = preview;
    m_imageSize = imageSize;
    if (!m_preview.isNull()) resize(m_preview.size());
    update();
}

void AerialOverlay::setVisibleRectInImage(const QRectF& rectInImage) {
    m_visibleInImage = rectInImage;
    update();
}

QPointF AerialOverlay::overlayToImage(QPoint local) const {
    if (m_preview.isNull() || m_imageSize.isEmpty()) return {};
    const qreal sx = qreal(m_imageSize.width())  / m_preview.width();
    const qreal sy = qreal(m_imageSize.height()) / m_preview.height();
    return {local.x() * sx, local.y() * sy};
}

void AerialOverlay::paintEvent(QPaintEvent*) {
    if (m_preview.isNull() || m_imageSize.isEmpty()) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), QColor(0, 0, 0, 140));                              // 半透明背景
    p.drawImage(QRect(QPoint(0, 0), m_preview.size()), m_preview);          // 缩略
    p.setPen(QPen(QColor(0, 0, 0, 200), 1));
    p.drawRect(rect().adjusted(0, 0, -1, -1));                              // 外边框
    if (!m_visibleInImage.isEmpty()) {
        const qreal sx = qreal(m_preview.width())  / m_imageSize.width();
        const qreal sy = qreal(m_preview.height()) / m_imageSize.height();
        const QRectF box(m_visibleInImage.x() * sx, m_visibleInImage.y() * sy,
                         m_visibleInImage.width() * sx, m_visibleInImage.height() * sy);
        p.setPen(QPen(QColor(255, 200, 0, 220), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);                                                    // 视口矩形
    }
}

void AerialOverlay::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton)
        emit centerRequested(overlayToImage(e->pos()));
}

void AerialOverlay::mouseMoveEvent(QMouseEvent* e) {
    if (e->buttons() & Qt::LeftButton)
        emit centerRequested(overlayToImage(e->pos()));
}

}  // namespace janus::ui
```

- [ ] **Step 6: ui/CMakeLists.txt 登记新源**

`_sources` 增加（在 `src/MemorySettingsDialog.h` 之后、`src/MainWindow.cpp` 之前）：
```cmake
    src/AerialOverlay.cpp
    src/AerialOverlay.h
```

- [ ] **Step 7: 构建并测试（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tAerialOverlay
ctest --test-dir build/vs-x64 -C Debug -R AerialOverlay --output-on-failure
```
Expected: `AerialOverlay` 测试 Passed（2 个槽）。

- [ ] **Step 8: Commit**
```bash
git add ui/src/AerialOverlay.h ui/src/AerialOverlay.cpp tests/AerialOverlayTest.cpp \
        ui/CMakeLists.txt tests/CMakeLists.txt
git commit -m "feat(ui): AerialOverlay widget (preview + viewport rect + click navigation)

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 2: ImageView 接入鸟瞰浮层

**Files:** Modify `ui/src/ImageView.h`, `ui/src/ImageView.cpp`

- [ ] **Step 1: ImageView.h 加前置声明、方法、成员、override**

在 `namespace janus::ui {` 之后、`class ImageView final ...` 之前加：
```cpp
class AerialOverlay;
```
公有方法区，在 `void setPlaceholder(const QString& text);` 之后加：
```cpp
    void setOverlayEnabled(bool on);
    bool overlayEnabled() const;
```
保护方法区，在 `void resizeEvent(QResizeEvent* e) override;` 之后加：
```cpp
    void scrollContentsBy(int dx, int dy) override;
```
私有方法区，在 `void refit();` 之后加：
```cpp
    void updateOverlay();
```
成员区，在 `QLabel*              m_placeholder = nullptr;` 之后加：
```cpp
    AerialOverlay*       m_overlay        = nullptr;
    bool                 m_overlayEnabled = true;
```

- [ ] **Step 2: ImageView.cpp 加 include + ctor 创建/连线**

在 `#include "ImageView.h"` 之后加：
```cpp
#include "AerialOverlay.h"
```
把构造函数末尾这段（创建 placeholder 之后）：
```cpp
    m_placeholder = new QLabel(viewport());
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setStyleSheet(QStringLiteral("color:#888; background:transparent; font-size:15px;"));
    m_placeholder->hide();
}
```
替换为：
```cpp
    m_placeholder = new QLabel(viewport());
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setStyleSheet(QStringLiteral("color:#888; background:transparent; font-size:15px;"));
    m_placeholder->hide();

    m_overlay = new AerialOverlay(viewport());
    m_overlay->hide();
    connect(m_overlay, &AerialOverlay::centerRequested, this,
            [this](QPointF imagePos) { centerOn(imagePos); });
    connect(this, &ImageView::zoomChanged, this, &ImageView::updateOverlay);
}
```

- [ ] **Step 3: setImage 末尾设 overlay 数据**

把 `setImage` 这段：
```cpp
void ImageView::setImage(const QImage& img) {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap::fromImage(img));
    m_scene->setSceneRect(m_item->boundingRect());
    const QSize vp = viewport()->size();
    if (!img.isNull() && (img.width() > vp.width() || img.height() > vp.height()))
        fitToWindow();
    else
        actualSize();
}
```
替换为：
```cpp
void ImageView::setImage(const QImage& img) {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap::fromImage(img));
    m_scene->setSceneRect(m_item->boundingRect());
    if (m_overlay) {
        if (!img.isNull())
            m_overlay->setImageData(img.scaled(180, 180, Qt::KeepAspectRatio,
                                               Qt::SmoothTransformation), img.size());
        else
            m_overlay->setImageData({}, {});
    }
    const QSize vp = viewport()->size();
    if (!img.isNull() && (img.width() > vp.width() || img.height() > vp.height()))
        fitToWindow();   // 触发 zoomChanged -> updateOverlay
    else
        actualSize();    // 触发 zoomChanged -> updateOverlay
}
```

- [ ] **Step 4: clearImage / resizeEvent 末尾更新 overlay**

把 `clearImage` 这段：
```cpp
void ImageView::clearImage() {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap());
    m_scene->setSceneRect(QRectF());
}
```
替换为：
```cpp
void ImageView::clearImage() {
    if (m_placeholder) m_placeholder->hide();
    m_item->setPixmap(QPixmap());
    m_scene->setSceneRect(QRectF());
    updateOverlay();
}
```
把 `resizeEvent` 这段：
```cpp
void ImageView::resizeEvent(QResizeEvent* e) {
    QGraphicsView::resizeEvent(e);
    if (m_mode == Mode::Fit) refit();
    if (m_placeholder && m_placeholder->isVisible())
        m_placeholder->setGeometry(viewport()->rect());
}
```
替换为：
```cpp
void ImageView::resizeEvent(QResizeEvent* e) {
    QGraphicsView::resizeEvent(e);
    if (m_mode == Mode::Fit) refit();
    if (m_placeholder && m_placeholder->isVisible())
        m_placeholder->setGeometry(viewport()->rect());
    updateOverlay();
}
```

- [ ] **Step 5: 加 scrollContentsBy / setOverlayEnabled / overlayEnabled / updateOverlay 实现**

在 `void ImageView::resizeEvent(QResizeEvent* e)` 实现之后加：
```cpp
void ImageView::scrollContentsBy(int dx, int dy) {
    QGraphicsView::scrollContentsBy(dx, dy);
    updateOverlay();
}

bool ImageView::overlayEnabled() const { return m_overlayEnabled; }

void ImageView::setOverlayEnabled(bool on) {
    if (m_overlayEnabled == on) return;
    m_overlayEnabled = on;
    updateOverlay();
}

void ImageView::updateOverlay() {
    if (!m_overlay) return;
    if (!m_overlayEnabled || !m_item || m_item->pixmap().isNull()) {
        m_overlay->hide();
        return;
    }
    const QRectF imageRect(QPointF(0, 0), m_item->pixmap().size());
    const QRectF vis = mapToScene(viewport()->rect()).boundingRect();
    if (vis.contains(imageRect)) {
        m_overlay->hide();
        return;
    }
    m_overlay->setVisibleRectInImage(vis.intersected(imageRect));
    const int margin = 12;
    const QSize vp = viewport()->size();
    const QSize os = m_overlay->size();
    m_overlay->move(vp.width()  - os.width()  - margin,
                    vp.height() - os.height() - margin);
    m_overlay->show();
    m_overlay->raise();
}
```

- [ ] **Step 6: 全量构建（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 全部目标编译链接成功；6 个测试全过（既有 5 + 新 AerialOverlay）。

- [ ] **Step 7: Commit**
```bash
git add ui/src/ImageView.h ui/src/ImageView.cpp
git commit -m "feat(ui): wire AerialOverlay into ImageView (auto show/hide, click-pan)

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 3: MainWindow 视图菜单切换 + 持久化

**Files:** Modify `ui/include/janus/ui/MainWindow.h`, `ui/src/MainWindow.cpp`

- [ ] **Step 1: MainWindow.h 加成员/槽/helper**

私有 slots 区，在 `void onMemorySettings();` 之后加：
```cpp
    void onOverlayToggled(bool on);
```
私有方法区，在 `void applyMemoryBudgetFromConfig();` 之后加：
```cpp
    void applyOverlayFromConfig();
```
成员区，在 `qreal                                     m_zoom       = 1.0;` 之前加：
```cpp
    QAction*                                  m_overlayAct = nullptr;
```
若 `class QAction;` 尚未前置声明，在 `class QListView;` 那行附近加：
```cpp
class QAction;
```

- [ ] **Step 2: MainWindow.cpp 在 buildMenus 视图菜单加切换**

把 `buildMenus()` 末尾的全屏块前面的 thumb toggle 段：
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

    m_overlayAct = m_viewMenu->addAction(QStringLiteral("鸟瞰图(&O)"));
    m_overlayAct->setCheckable(true);
    m_overlayAct->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_B));
    connect(m_overlayAct, &QAction::toggled, this, &MainWindow::onOverlayToggled);
    addAction(m_overlayAct);

    m_viewMenu->addSeparator();
    auto* fsAct = m_viewMenu->addAction(QStringLiteral("全屏"));
```

- [ ] **Step 3: 构造末尾启动应用**

把构造函数末尾这段：
```cpp
    buildMenus();
    rebuildRecentMenu();
    wireBusSubscriptions();
    wireCommandRegistry();
    applyMemoryBudgetFromConfig();
}
```
替换为：
```cpp
    buildMenus();
    rebuildRecentMenu();
    wireBusSubscriptions();
    wireCommandRegistry();
    applyMemoryBudgetFromConfig();
    applyOverlayFromConfig();
}
```

- [ ] **Step 4: 加 helper + 槽实现**

在 `MainWindow::onMemorySettings()` 实现之后加：
```cpp
void MainWindow::applyOverlayFromConfig() {
    if (!m_view || !m_overlayAct) return;
    const bool enabled = (m_ctx && m_ctx->config())
        ? m_ctx->config()->get(QStringLiteral("ui/overlayEnabled"), true).toBool()
        : true;
    QSignalBlocker blocker(m_overlayAct);
    m_overlayAct->setChecked(enabled);
    m_view->setOverlayEnabled(enabled);
}

void MainWindow::onOverlayToggled(bool on) {
    if (m_view) m_view->setOverlayEnabled(on);
    if (m_ctx && m_ctx->config()) {
        m_ctx->config()->set(QStringLiteral("ui/overlayEnabled"), on);
        m_ctx->config()->sync();
    }
}
```
在 `#include <QPointer>` 之后加（QSignalBlocker 头）：
```cpp
#include <QSignalBlocker>
```

- [ ] **Step 5: 全量构建（绿）**

Run:
```
cmake --build build/vs-x64 --config Debug
```
Expected: 全部目标编译链接成功，`JanusPic.exe` 更新。

- [ ] **Step 6: 冒烟启动**

Run（PowerShell）:
```
$p = Start-Process "D:\Code\JanusPic\build\vs-x64\bin\Debug\JanusPic.exe" -PassThru
Start-Sleep -Seconds 3
if ($p.HasExited) { "CRASHED exit=$($p.ExitCode)" } else { "OK no crash"; Stop-Process -Id $p.Id -Force }
```
Expected: `OK no crash`。

- [ ] **Step 7: Commit**
```bash
git add ui/include/janus/ui/MainWindow.h ui/src/MainWindow.cpp
git commit -m "feat(ui): View menu Aerial overlay toggle (Ctrl+B) + persistence

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 4: 端到端手动验收 + Codex 审核

**Files:** 无（运行验证 + 派 Codex）

- [ ] **Step 1: 回归测试**

Run:
```
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 6 个测试全过。

- [ ] **Step 2: 派 Codex 分支审核（后台）**

Run:
```
node "C:/Users/MrQzs/.claude/plugins/cache/openai-codex/codex/1.0.4/scripts/codex-companion.mjs" review --background --base master --scope branch
```
Expected: 输出 `Command running in background with ID: <id>`；后台跑约 ~10 分钟。

- [ ] **Step 3: 运行应用并逐条核对**

启动 `build\vs-x64\bin\Debug\JanusPic.exe`，用 `build\sample-images\` 大图：
- [ ] 打开 `4-huge.png` → 默认适应窗口 → 鸟瞰浮层**隐藏**。
- [ ] 缩到「实际大小」（Ctrl+1）或继续滚轮放大使图溢出 → 浮层**自动出现在右下角**，矩形指出当前可见区。
- [ ] 拖动主图 / 滚轮缩放 → 浮层矩形**随之移动 / 大小变化**。
- [ ] 点击/按住拖 overlay → 主视图**中心跳到对应位置**。
- [ ] **Ctrl+B**（或视图菜单「鸟瞰图」）切换启用；关闭后即使溢出也不显示。
- [ ] **重启**应用 → 启用状态保留。
- [ ] 切到小图 / Ctrl+0 适应 → 浮层自动隐藏。

- [ ] **Step 4: 处理 Codex 反馈**

收到完成通知后：
```
node "C:/Users/MrQzs/.claude/plugins/cache/openai-codex/codex/1.0.4/scripts/codex-companion.mjs" status --all --json
```
找到 `review-*` job 的 id，用 `result <id>` 取报告；逐条研判（参考 `superpowers:receiving-code-review`），合理 fix 并补回归测试。

- [ ] **Step 5:（如有微调）补提交**
```bash
git add -A
git commit -m "fix(ui): aerial overlay acceptance/codex tweaks

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Self-Review（编写者自查结论）
- **规格覆盖**：§4.1 AerialOverlay→T1；§4.2 ImageView 集成→T2（ctor+setImage+clearImage+resizeEvent+scrollContentsBy+updateOverlay+setOverlayEnabled）；§4.3 MainWindow 菜单+config→T3；§5 数据流→T2+T3；§6 边界→T2(updateOverlay 显隐规则)；§7 测试→T1（overlayToImage）+ T4 手动；§8 文件→各任务；§9 验收→T4。无遗漏。
- **占位符**：无 TBD/TODO；代码步骤含完整代码与命令。
- **类型一致性**：`AerialOverlay::{setImageData,setVisibleRectInImage,overlayToImage,centerRequested}`；`ImageView::{setOverlayEnabled,overlayEnabled,updateOverlay,scrollContentsBy}`；`MainWindow::{onOverlayToggled,applyOverlayFromConfig,m_overlayAct}`；config 键 `ui/overlayEnabled` 全程一致；overlay 缩略 max 边 180px 一致。
