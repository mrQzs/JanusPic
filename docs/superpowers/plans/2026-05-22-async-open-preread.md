# 异步打开 + 翻页预读（切片 3a）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把 `DocumentSession` 从同步解码改为异步（加载占位、不阻塞 GUI），并预读相邻帧，使翻到已预读的图瞬间显示。

**Architecture:** 新 header-only `FrameCache`（线程安全 LRU，按字节封顶）；`DocumentSession` 改 `QObject` + `QThreadPool` 后台解码，按路径匹配处理陈旧结果，新增 `document.loading` 事件与 `prefetch()`；`MainWindow` 显示加载占位并在打开后预读 ±1。

**Tech Stack:** C++20 / Qt 6.10.1（Core/Gui/Widgets/Test）/ CMake。规格：`docs/superpowers/specs/2026-05-22-async-open-preread-design.md`。

> 提交以 `Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>` 结尾。

---

## 文件结构总览
**新增**：`core/include/janus/core/FrameCache.h`（header-only）；`tests/FrameCacheTest.cpp`、`tests/DocumentSessionTest.cpp`
**修改**：`core/include/janus/core/IDocumentSession.h`（+prefetch、+loading topic、+`<QStringList>`）、`core/src/DocumentSession.{h,cpp}`（异步重做）、`core/CMakeLists.txt`、`ui/src/ImageView.{h,cpp}`（+setPlaceholder）、`ui/src/MainWindow.cpp`（loading 订阅 + 预读）、`tests/CMakeLists.txt`

**命令**：配置 `cmake --preset vs-x64`；构建 `cmake --build build/vs-x64 --config Debug`；测试 `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`。

---

## Task 0: 分支与规格入库

- [ ] **Step 1: 建分支**
```bash
cd D:/Code/JanusPic
git checkout master
git checkout -b feat/async-preread
```
- [ ] **Step 2: 提交 spec + plan**
```bash
git add docs/superpowers/specs/2026-05-22-async-open-preread-design.md docs/superpowers/plans/2026-05-22-async-open-preread.md
git commit -m "docs: async open + preread slice spec + plan

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 1: FrameCache（线程安全 LRU，按字节封顶）

**Files:** Create `core/include/janus/core/FrameCache.h`, `tests/FrameCacheTest.cpp`; Modify `core/CMakeLists.txt`, `tests/CMakeLists.txt`

- [ ] **Step 1: 在 tests/CMakeLists.txt 追加测试目标**

在 `tDirectoryNavigator ... add_test` 块之后、`set_tests_properties(... DirectoryNavigator RecentFiles ...)` 之前加：
```cmake
add_executable(tFrameCache FrameCacheTest.cpp)
target_link_libraries(tFrameCache PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME FrameCache COMMAND tFrameCache)
```
并把已有那行 `set_tests_properties(DirectoryNavigator RecentFiles PROPERTIES ...)` 改为包含 FrameCache：
```cmake
set_tests_properties(DirectoryNavigator RecentFiles FrameCache PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 2: 写失败测试 `tests/FrameCacheTest.cpp`**
```cpp
#include "janus/core/FrameCache.h"

#include <QtTest>
#include <QCoreApplication>
#include <QImage>

using namespace janus::core;

class FrameCacheTest : public QObject {
    Q_OBJECT
private slots:
    void putGetContainsClear();
    void evictsByByteCap();
};

void FrameCacheTest::putGetContainsClear() {
    FrameCache c;
    QVERIFY(!c.contains(QStringLiteral("a")));
    QVERIFY(c.get(QStringLiteral("a")).isNull());

    QImage img(10, 10, QImage::Format_RGB32);
    img.fill(Qt::red);
    c.put(QStringLiteral("a"), img);
    QVERIFY(c.contains(QStringLiteral("a")));
    QCOMPARE(c.get(QStringLiteral("a")).size(), QSize(10, 10));

    c.clear();
    QVERIFY(!c.contains(QStringLiteral("a")));
}

void FrameCacheTest::evictsByByteCap() {
    FrameCache c(1024 * 1024);   // 1MB 上限
    for (int i = 0; i < 10; ++i) {
        QImage im(320, 320, QImage::Format_ARGB32);  // ~0.4MB/张
        im.fill(Qt::blue);
        c.put(QString::number(i), im);
    }
    int present = 0;
    for (int i = 0; i < 10; ++i)
        if (c.contains(QString::number(i))) ++present;
    QVERIFY(present < 10);   // 触发淘汰
    QVERIFY(present >= 1);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    FrameCacheTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "FrameCacheTest.moc"
```

- [ ] **Step 3: 配置构建，确认失败（红）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tFrameCache
```
Expected: 编译失败——`janus/core/FrameCache.h` 不存在。

- [ ] **Step 4: 创建 `core/include/janus/core/FrameCache.h`**
```cpp
#pragma once

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QString>

#include <algorithm>

namespace janus::core {

// 线程安全的解码帧 LRU 缓存，按字节封顶（cost 以 KB 计）。Header-only：
// 被 core 内部与测试各自内联使用，无需导出符号。
class FrameCache {
public:
    explicit FrameCache(qint64 maxBytes = 512LL * 1024 * 1024)
        : m_cache(int(std::max<qint64>(1, maxBytes / 1024))) {}

    QImage get(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        const QImage* p = m_cache.object(path);
        return p ? *p : QImage();
    }

    bool contains(const QString& path) const {
        QMutexLocker lock(&m_mutex);
        return m_cache.contains(path);
    }

    void put(const QString& path, const QImage& img) {
        if (img.isNull()) return;
        const int costKb = int(std::max<qsizetype>(1, img.sizeInBytes() / 1024));
        QMutexLocker lock(&m_mutex);
        m_cache.insert(path, new QImage(img), costKb);
    }

    void clear() {
        QMutexLocker lock(&m_mutex);
        m_cache.clear();
    }

private:
    mutable QMutex          m_mutex;
    QCache<QString, QImage> m_cache;
};

}  // namespace janus::core
```

- [ ] **Step 5: core/CMakeLists.txt 登记公共头**

在 `_public_headers` 列表中（`IDirectoryNavigator.h` 那行附近）加：
```cmake
    include/janus/core/FrameCache.h
```

- [ ] **Step 6: 构建并测试（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tFrameCache
ctest --test-dir build/vs-x64 -C Debug -R FrameCache --output-on-failure
```
Expected: `FrameCache` 测试 Passed（2 个槽）。

- [ ] **Step 7: Commit**
```bash
git add core/include/janus/core/FrameCache.h core/CMakeLists.txt tests/FrameCacheTest.cpp tests/CMakeLists.txt
git commit -m "feat(core): FrameCache — thread-safe byte-capped LRU for decoded frames

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 2: DocumentSession 异步化 + prefetch

**Files:** Modify `core/include/janus/core/IDocumentSession.h`, `core/src/DocumentSession.h`, `core/src/DocumentSession.cpp`; Create `tests/DocumentSessionTest.cpp`; Modify `tests/CMakeLists.txt`

- [ ] **Step 1: 追加 DocumentSession 测试目标**

`tests/CMakeLists.txt` 加：
```cmake
add_executable(tDocumentSession DocumentSessionTest.cpp)
target_link_libraries(tDocumentSession PRIVATE janus::janus-core janus::janus-base Qt6::Test)
add_test(NAME DocumentSession COMMAND tDocumentSession)
```
并把 PATH 那行扩展为含 DocumentSession：
```cmake
set_tests_properties(DirectoryNavigator RecentFiles FrameCache DocumentSession PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${JANUS_QT_ROOT}/bin")
```

- [ ] **Step 2: 写失败测试 `tests/DocumentSessionTest.cpp`**
```cpp
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantMap>

using namespace janus;

namespace {
QString makePng(const QDir& dir, const QString& name) {
    QImage src(120, 80, QImage::Format_RGB32);
    src.fill(Qt::darkCyan);
    const QString p = dir.absoluteFilePath(name);
    src.save(p, "PNG");
    return p;
}
}  // namespace

class DocumentSessionTest : public QObject {
    Q_OBJECT
private slots:
    void asyncOpenEmitsLoadingThenOpened();
    void prefetchedOpenHitsCacheNoLoading();
};

void DocumentSessionTest::asyncOpenEmitsLoadingThenOpened() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makePng(dir, QStringLiteral("a.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    int loading = 0, opened = 0;
    ctx.eventBus()->subscribe(QStringLiteral("document.loading"), [&](const QVariantMap&) { ++loading; });
    ctx.eventBus()->subscribe(QStringLiteral("document.opened"),  [&](const QVariantMap&) { ++opened; });

    QVERIFY(ctx.document()->open(png));
    QCOMPARE(loading, 1);                                  // open() 同步先发 loading
    QVERIFY(ctx.document()->currentImage().isNull());      // 解码尚未完成
    QTRY_VERIFY_WITH_TIMEOUT(opened == 1, 5000);           // 异步解码完成 -> opened
    QVERIFY(!ctx.document()->currentImage().isNull());
}

void DocumentSessionTest::prefetchedOpenHitsCacheNoLoading() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makePng(dir, QStringLiteral("b.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DocTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ctx.document()->prefetch({png});
    QTest::qWait(800);   // 让预读后台解码完成（小 PNG，足够）

    int loading = 0, opened = 0;
    ctx.eventBus()->subscribe(QStringLiteral("document.loading"), [&](const QVariantMap&) { ++loading; });
    ctx.eventBus()->subscribe(QStringLiteral("document.opened"),  [&](const QVariantMap&) { ++opened; });

    QVERIFY(ctx.document()->open(png));
    QCOMPARE(opened, 1);     // 命中缓存：同步即 opened
    QCOMPARE(loading, 0);    // 不发 loading
    QVERIFY(!ctx.document()->currentImage().isNull());
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DocumentSessionTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "DocumentSessionTest.moc"
```

- [ ] **Step 3: 构建测试，确认失败（红）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug --target tDocumentSession
```
Expected: 编译失败——`IDocumentSession` 无 `prefetch`（且 `document.loading` 仅是字符串，测试可编译但当前同步实现下 `loading` 计数为 0 / `currentImage` 非空，行为不符）。实际本步关键红点：`prefetch` 未声明导致编译错误。

- [ ] **Step 4: `IDocumentSession.h` 加 prefetch + loading topic**

顶部 include 增：
```cpp
#include <QStringList>
```
接口体内、`currentImage()` 之后追加：
```cpp

    // 后台预解码给定路径到帧缓存（不改变当前文档、不发事件）。追加式保持 ABI。
    virtual void prefetch(const QStringList& paths) = 0;
```
`topics` 命名空间内加：
```cpp
inline constexpr auto kDocumentLoading = "document.loading";  // payload: {"path": QString}
```

- [ ] **Step 5: 重写 `core/src/DocumentSession.h`**
```cpp
#pragma once

#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/FrameCache.h"

#include <QObject>
#include <QSet>
#include <QThreadPool>

namespace janus::base   { class ILogger; }
namespace janus::plugin { class IEventBus; }

namespace janus::core {

class DocumentSession final : public QObject, public IDocumentSession {
    Q_OBJECT
public:
    DocumentSession(IImageSourceRegistry*        registry,
                    janus::plugin::IEventBus*    bus,
                    janus::base::ILogger*        logger);
    ~DocumentSession() override;

    bool    open(const QString& filePath) override;   // 受理即 true（解码成败走事件）
    void    close() override;
    bool    isOpen() const noexcept override { return !m_currentPath.isEmpty(); }
    QString currentPath() const override { return m_currentPath; }
    QImage  currentImage() const override { return m_currentImage; }
    void    prefetch(const QStringList& paths) override;

private:
    void   requestDecode(const QString& path);                 // 缓存/在飞去重后提交 worker
    void   onFrameReady(const QString& path, const QImage& img); // GUI 线程
    QImage decode(const QString& path) const;                  // worker 安全

    IImageSourceRegistry*        m_registry = nullptr;
    janus::plugin::IEventBus*    m_bus      = nullptr;
    janus::base::ILogger*        m_logger   = nullptr;
    QString                      m_currentPath;
    QImage                       m_currentImage;
    FrameCache                   m_cache;
    QThreadPool                  m_pool;
    QSet<QString>                m_inFlight;   // 仅 GUI 线程访问
};

}  // namespace janus::core
```

- [ ] **Step 6: 重写 `core/src/DocumentSession.cpp`**
```cpp
#include "DocumentSession.h"

#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QVariantMap>

namespace janus::core {

namespace { constexpr auto kLogCat = "janus.core.document"; }

DocumentSession::DocumentSession(IImageSourceRegistry*     registry,
                                 janus::plugin::IEventBus* bus,
                                 janus::base::ILogger*     logger)
    : m_registry(registry), m_bus(bus), m_logger(logger) {
    m_pool.setMaxThreadCount(2);   // 当前图 + 预读
}

DocumentSession::~DocumentSession() {
    m_pool.clear();
    m_pool.waitForDone();
}

QImage DocumentSession::decode(const QString& path) const {
    if (!m_registry) return {};
    auto stream = m_registry->open(path);
    if (!stream) return {};
    return stream->readFrame(0);
}

void DocumentSession::requestDecode(const QString& path) {
    if (path.isEmpty()) return;
    if (m_cache.contains(path) || m_inFlight.contains(path)) return;
    m_inFlight.insert(path);
    const QString p = path;
    m_pool.start([this, p]() {
        const QImage img = decode(p);
        QMetaObject::invokeMethod(this, [this, p, img]() { onFrameReady(p, img); },
                                  Qt::QueuedConnection);
    });
}

void DocumentSession::onFrameReady(const QString& path, const QImage& img) {
    m_inFlight.remove(path);
    if (!img.isNull()) m_cache.put(path, img);

    if (path != m_currentPath) return;   // 预读 / 陈旧结果：静默

    if (img.isNull()) {
        if (m_logger) m_logger->warn(kLogCat, QStringLiteral("decode failed: %1").arg(path));
        if (m_bus)
            m_bus->publish(topics::kDocumentError,
                           {{QStringLiteral("path"), path},
                            {QStringLiteral("message"), QStringLiteral("decode failed")}});
        return;
    }
    m_currentImage = img;
    if (m_logger) m_logger->info(kLogCat, QStringLiteral("opened %1").arg(path));
    if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), path}});
}

bool DocumentSession::open(const QString& filePath) {
    if (filePath.isEmpty() || !m_registry) return false;
    m_currentPath = filePath;

    if (const QImage cached = m_cache.get(filePath); !cached.isNull()) {
        m_currentImage = cached;
        if (m_bus) m_bus->publish(topics::kDocumentOpened, {{QStringLiteral("path"), filePath}});
        return true;
    }

    m_currentImage = QImage();
    if (m_bus) m_bus->publish(topics::kDocumentLoading, {{QStringLiteral("path"), filePath}});
    requestDecode(filePath);
    return true;
}

void DocumentSession::prefetch(const QStringList& paths) {
    for (const QString& p : paths) requestDecode(p);
}

void DocumentSession::close() {
    if (!isOpen()) return;
    m_currentPath.clear();
    m_currentImage = QImage();
    if (m_bus) m_bus->publish(topics::kDocumentClosed, {});
}

}  // namespace janus::core
```

- [ ] **Step 7: 构建并测试（绿）**

Run:
```
cmake --preset vs-x64
cmake --build build/vs-x64 --config Debug
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: 全量构建成功；`FrameCache`、`DocumentSession` 测试通过；既有测试（DirectoryNavigator/RecentFiles/MainWindowThumb）不回归。

- [ ] **Step 8: Commit**
```bash
git add core/include/janus/core/IDocumentSession.h core/src/DocumentSession.h core/src/DocumentSession.cpp \
        tests/DocumentSessionTest.cpp tests/CMakeLists.txt
git commit -m "feat(core): async DocumentSession with frame prefetch + document.loading

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 3: ImageView 加载占位

**Files:** Modify `ui/src/ImageView.h`, `ui/src/ImageView.cpp`

- [ ] **Step 1: ImageView.h 加 setPlaceholder + 成员**

在前置声明区（`class QWheelEvent;` 附近）加：
```cpp
class QLabel;
```
`public:` 区 `void clearImage();` 之后加：
```cpp
    void setPlaceholder(const QString& text);   // 显示居中提示（如“加载中…”），清空当前图
```
私有成员区（`QGraphicsPixmapItem* m_item ...` 附近）加：
```cpp
    QLabel* m_placeholder = nullptr;
```

- [ ] **Step 2: ImageView.cpp 实现**

顶部 include 加：
```cpp
#include <QLabel>
```
构造函数末尾（`setFrameShape(...)` 之后）加：
```cpp
    m_placeholder = new QLabel(viewport());
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setStyleSheet(QStringLiteral("color:#888; background:transparent; font-size:15px;"));
    m_placeholder->hide();
```
`setImage(...)` 开头（设置 pixmap 之前）加：
```cpp
    if (m_placeholder) m_placeholder->hide();
```
新增方法（放在 `clearImage()` 实现之后）：
```cpp
void ImageView::setPlaceholder(const QString& text) {
    clearImage();
    if (!m_placeholder) return;
    m_placeholder->setText(text);
    m_placeholder->setGeometry(viewport()->rect());
    m_placeholder->show();
    m_placeholder->raise();
}
```
`resizeEvent(...)` 内（`QGraphicsView::resizeEvent(e);` 之后）加：
```cpp
    if (m_placeholder && m_placeholder->isVisible())
        m_placeholder->setGeometry(viewport()->rect());
```

- [ ] **Step 3: 构建 janus-ui（绿）**

Run:
```
cmake --build build/vs-x64 --config Debug --target janus-ui
```
Expected: 编译链接成功。

- [ ] **Step 4: Commit**
```bash
git add ui/src/ImageView.h ui/src/ImageView.cpp
git commit -m "feat(ui): ImageView loading placeholder overlay

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 4: MainWindow 接入加载态 + 预读

**Files:** Modify `ui/src/MainWindow.cpp`

- [ ] **Step 1: 订阅 document.loading**

在 `wireBusSubscriptions()` 里，已有三条 `bus->subscribe(...kDocumentOpened/Closed/Error...)` 之后加一条：
```cpp
    bus->subscribe(QString::fromUtf8(janus::core::topics::kDocumentLoading),
                   forward(QString::fromUtf8(janus::core::topics::kDocumentLoading)));
```

- [ ] **Step 2: onDocumentEvent 处理 loading + 打开后预读**

把 `onDocumentEvent` 的 opened 分支这段：
```cpp
        m_zoom = m_view->zoom();
        updateStatus();
        syncThumbnails();
        setWindowTitle(QStringLiteral("%1 — JanusPic").arg(QFileInfo(path).fileName()));
```
替换为：
```cpp
        m_zoom = m_view->zoom();
        updateStatus();
        syncThumbnails();
        setWindowTitle(QStringLiteral("%1 — JanusPic").arg(QFileInfo(path).fileName()));
        // 预读相邻帧，使后续 ←/→ 翻页瞬间显示
        if (auto* nav = m_ctx ? m_ctx->navigator() : nullptr) {
            const QStringList all = nav->entries();
            const int n = all.size();
            if (n > 1) {
                const int idx = nav->index();
                QStringList around{all.at((idx - 1 + n) % n), all.at((idx + 1) % n)};
                around.removeAll(path);
                around.removeDuplicates();
                if (m_ctx->document()) m_ctx->document()->prefetch(around);
            }
        }
```
并在 closed 分支之前（opened `}` 之后）加 loading 分支：
```cpp
    } else if (topic == QString::fromUtf8(topics::kDocumentLoading)) {
        const QString path = payload.value(QStringLiteral("path")).toString();
        m_view->setPlaceholder(QStringLiteral("加载中…"));
        statusBar()->showMessage(QStringLiteral("正在加载: %1").arg(QFileInfo(path).fileName()));
```

- [ ] **Step 3: 全量构建（绿）**

Run:
```
cmake --build build/vs-x64 --config Debug
```
Expected: 全部目标编译链接成功，`JanusPic.exe` 更新。

- [ ] **Step 4: 冒烟启动**

Run（PowerShell）:
```
$p = Start-Process "D:\Code\JanusPic\build\vs-x64\bin\Debug\JanusPic.exe" -PassThru
Start-Sleep -Seconds 3
if ($p.HasExited) { "CRASHED exit=$($p.ExitCode)" } else { "OK no crash"; Stop-Process -Id $p.Id -Force }
```
Expected: `OK no crash`。

- [ ] **Step 5: Commit**
```bash
git add ui/src/MainWindow.cpp
git commit -m "feat(ui): show loading placeholder + prefetch neighbors on open

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Task 5: 端到端手动验收

**Files:** 无（运行验证，对照规格 §9）

- [ ] **Step 1: 回归测试**

Run:
```
ctest --test-dir build/vs-x64 -C Debug --output-on-failure
```
Expected: DirectoryNavigator / RecentFiles / FrameCache / DocumentSession / MainWindowThumb 全过。

- [ ] **Step 2: 运行应用并逐条核对**

启动 `build\vs-x64\bin\Debug\JanusPic.exe`，用 `build\sample-images\`（或自己的大图/TIF 文件夹）：
- [ ] 打开较大图：先显示 **“加载中…”不卡**，解码完显示图。
- [ ] ←/→ 翻页：翻到**已预读的邻居瞬间显示**（无加载闪烁）；快速连翻最终停在正确的图。
- [ ] 损坏/无法解码的图：状态栏报错、不崩不卡。
- [ ] 长时间浏览，内存不无限上涨。

- [ ] **Step 3:（如有微调）补提交**
```bash
git add -A
git commit -m "test: async open + preread acceptance tweaks

Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>"
```

---

## Self-Review（编写者自查结论）
- **规格覆盖**：§4.1 FrameCache→T1；§4.2 DocumentSession 异步→T2；§4.3 prefetch/loading topic→T2;§4.4 ImageView 占位→T3；§4.5 MainWindow 接入→T4；§5 数据流→T4；§6 并发/边界→T2(path 匹配/inflight/失败静默)；§7 测试→T1/T2 + T5 手动；§8 文件→各任务；§9 验收→T5。无遗漏。
- **占位符**：无 TBD/TODO；代码步骤均完整。
- **类型一致性**：`FrameCache::{get,put,contains,clear}`；`DocumentSession::{open,prefetch,requestDecode,onFrameReady,decode}`；`IDocumentSession::prefetch`；`topics::kDocumentLoading`；`ImageView::setPlaceholder` 全程一致。
- **要点**：`DocumentSession` 改 QObject 后由全局 AUTOMOC 处理（头在 core/CMakeLists 的 SOURCES 中）；`open()` 返回值语义变为“是否受理”，MainWindow 既有 `!open()` 守卫对解码失败不再触发（失败走 document.error→状态栏，符合预期）。
