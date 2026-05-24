# 目录文件监控（切片 4）实现设计

> 状态：自驱设计（2026-05-24）
> 上游：`docs/PRD-产品需求文档.md` §4 内核「浏览」域 「文件夹自动扫描 + 文件监控（异步 QFileSystemWatcher）」
> 前序：切片 1 浏览闭环、切片 2 缩略图条、切片 3a 异步预读、切片 3b 内存设置、切片 3c 鸟瞰图浮层
> 范围：内核「浏览」域 —— 当前目录的实时增删改感知

---

## 1. 背景与目标

`DirectoryNavigator` 在 `setCurrent` 时刻扫描一次目录后即冻结快照。用户在 JanusPic 浏览时若外部进程（资源管理器、相机自动入库、保存对话框）增删改了图片，需要手动重开才能感知。本切片用 `QFileSystemWatcher` 给当前目录加上异步文件监控：

- **新增图片** → 自动出现在导航列表 + 缩略图条
- **删除图片** → 从列表消失；若是当前图，自动跳到原位置上的邻居（无邻居则清空 + 提示）
- **重命名/外部覆盖** → 路径与 mtime 变化都视作内容变化，列表与缩略图刷新

## 2. 范围

### In（本切片交付）
- `IDirectoryNavigator::refresh()`（接口末尾追加，ABI 兼容）：重扫当前目录、保留游标在原 `currentPath` 上（若已删除则取最近邻居）
- `IDocumentSession.h` 加 topic `directory.changed`（payload 空，订阅方仅触发 UI 同步）
- `MainWindow` 持有 `QFileSystemWatcher`：`setCurrent` 成功后切监听目录；`directoryChanged` 信号防抖 200ms → `nav->refresh()` → 视当前路径变化决定是否调 `openCurrent()`、然后 `syncThumbnails()`
- 端到端 Qt Test：临时目录 + 真实 `MainWindow`，覆盖新增/删除/当前删除三场景

### Out（YAGNI）
- 单文件 `addPath(path)` 监控（mtime/size 变化触发主图重读）—— 留待"图片热重载"独立切片
- 跨目录监控 / 递归监控
- 监控阈值（Qt 默认上限 256 路径，本切片只监听 1 个目录，无需处理）
- 网络盘 / Windows USN Journal 优化

## 3. 关键设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 监控位置 | ✅ UI 层（`MainWindow`）持有 watcher | core 不依赖 Qt UI 信号槽传播给上层；UI 已是 navigator 唯一调用方 |
| D2 防抖 | ✅ `QTimer` 单次 200ms | 文件保存常多次触发 `directoryChanged`（ext4 / NTFS 都会），合并以免一次保存触发 N 次 rescan |
| D3 当前删除策略 | ✅ 跳到 refresh 后**原 index 位置**（即旧邻居）；列表空 → 清画布 + 状态栏提示 | 比"跳第一张"少惊跳；与多数看图器（Honeyview/IrfanView）惯例一致 |
| D4 refresh 接口 | ✅ `bool refresh()`：返回当前 path 是否仍存在 | 调用方据此决定是否需 reopen；语义比 `void` 清晰 |
| D5 事件总线 | ✅ 加 `directory.changed` topic | 未来 P03 排序插件 / P04 搜索插件可订阅；保持"core 通过 EventBus 通信"一致风格 |

## 4. 组件与接口

### 4.1 core — `IDirectoryNavigator::refresh()`
```cpp
// IDirectoryNavigator.h 末尾追加（ABI append-only）
virtual bool refresh() = 0;   // 重扫当前目录，游标尽量保留在原 currentPath（已删除则取邻居）；
                              // 返回原 currentPath 是否仍存在
```
`DirectoryNavigator::refresh()` 实现：
- 若 `m_index < 0`（空状态）→ 直接返回 false
- 记录 `oldPath = m_entries[m_index]` 与 `oldIdx = m_index`
- 调既有 `rescan(QFileInfo(oldPath).absolutePath())`
- `newIdx = m_entries.indexOf(oldPath)`
- 若 `newIdx >= 0`：`m_index = newIdx`，返回 true
- 否则：`m_index = std::clamp(oldIdx, 0, count()-1)`（列表空则 -1），返回 false

### 4.2 core — 新事件 topic
```cpp
// IDocumentSession.h，与 kDocumentLoading 同处声明
namespace topics {
    inline constexpr auto kDirectoryChanged = "directory.changed";  // payload {} 空
}
```
本切片 core 不主动发该事件（监控在 UI 侧触发 refresh），但保留 topic 给 UI 发布、未来插件订阅。

### 4.3 ui — `MainWindow` 监控接入
- 新成员：`QFileSystemWatcher* m_dirWatcher = nullptr;`、`QTimer* m_dirRefreshTimer = nullptr;`、`QString m_watchedDir;`
- 构造末尾：
  - `m_dirWatcher = new QFileSystemWatcher(this);`
  - `m_dirRefreshTimer = new QTimer(this);` `setSingleShot(true)`、`setInterval(200)`
  - `connect(m_dirWatcher, &QFileSystemWatcher::directoryChanged, m_dirRefreshTimer, qOverload<>(&QTimer::start));`
  - `connect(m_dirRefreshTimer, &QTimer::timeout, this, &MainWindow::onDirectoryChanged);`
- `openPath(path)` 成功后（即 `nav->setCurrent` 返回 true 的分支）调用新私有 helper `watchCurrentDir()`：
  ```cpp
  void MainWindow::watchCurrentDir() {
      auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
      if (!nav) return;
      const QString dir = QFileInfo(nav->currentPath()).absolutePath();
      if (dir.isEmpty() || dir == m_watchedDir) return;
      if (!m_watchedDir.isEmpty()) m_dirWatcher->removePath(m_watchedDir);
      m_watchedDir = dir;
      m_dirWatcher->addPath(dir);
  }
  ```
- 新槽 `onDirectoryChanged()`：
  ```cpp
  void MainWindow::onDirectoryChanged() {
      auto* nav = m_ctx ? m_ctx->navigator() : nullptr;
      if (!nav) return;
      const bool stillThere = nav->refresh();
      syncThumbnails();
      if (m_ctx->eventBus())
          m_ctx->eventBus()->publish(janus::core::topics::kDirectoryChanged, {});
      if (!stillThere) {
          if (nav->count() == 0) {
              // 当前文件被删 + 目录空 → 清画布
              if (m_view) m_view->clearImage();
              if (auto* doc = m_ctx->document()) doc->close();
              statusBar()->showMessage(QStringLiteral("当前文件已删除，目录已空"));
          } else {
              // 重开 refresh 后游标对应的路径
              openCurrent();
          }
      } else {
          // 列表可能涨/缩，状态栏 N/M 需更新
          updateStatus();
      }
  }
  ```
- `~MainWindow`：默认析构即可（`m_dirWatcher` 是 child，自动销毁）

## 5. 数据流
- 外部增删改文件 → `QFileSystemWatcher::directoryChanged(dir)` → 200ms 防抖 → `onDirectoryChanged` → `nav->refresh()` →
  - 当前路径还在：`syncThumbnails` + `updateStatus`
  - 当前路径没了 + 列表有内容：`syncThumbnails` + `openCurrent`（→ 异步打开新当前 → opened 事件回流再 sync）
  - 当前路径没了 + 列表空：`clearImage` + `doc->close` + 提示

## 6. 边界
- 监控目录不存在（手动删父目录）→ Qt watcher 自动停止该路径，下一次切目录由 `watchCurrentDir` 重新订阅
- 大目录刷新（数千文件）→ `rescan` 已有 `QCollator` 数字感知排序，开销可控；若实测过慢留待后续切片
- 同一会话连开多个目录 → `watchCurrentDir` 在切换时 `removePath` 旧目录，避免泄漏
- 未打开任何文件时（启动态）→ 不监控，正常 setCurrent 后才监控

## 7. 测试
- **Qt Test** `DirectoryNavigatorTest::refreshTracksCurrentAndRescans`：
  - 临时目录建 a/b/c.png，setCurrent a → 删除 b 文件后 `refresh()` → entries 应为 [a,c]、index 仍指向 a、返回 true
  - 删除 a 后 `refresh()` → 返回 false、index 钳到 0（指向 b 或 c）
  - 全删后 `refresh()` → 返回 false、count()==0、index==-1
- **端到端** `tests/FileWatcherE2ETest.cpp`：用 `MainWindow` + offscreen，触发真实 `QFileSystemWatcher` 路径，覆盖文件新增/删除/当前删除自动跳邻居三场景（容忍 200ms 防抖 + 文件系统事件落地的异步性，用 `QTRY_VERIFY_WITH_TIMEOUT`）

## 8. 受影响文件
**新增**：`tests/FileWatcherE2ETest.cpp`
**修改**：
- `core/include/janus/core/IDirectoryNavigator.h`（+`refresh()`）
- `core/include/janus/core/IDocumentSession.h`（+`kDirectoryChanged` topic）
- `core/src/DirectoryNavigator.h`、`core/src/DirectoryNavigator.cpp`（+`refresh()` 实现）
- `tests/DirectoryNavigatorTest.cpp`（+refresh 用例）
- `ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`（+watcher、+timer、+`onDirectoryChanged` 槽、+`watchCurrentDir`）
- `tests/CMakeLists.txt`（+tFileWatcherE2E）

## 9. 验收标准
1. 在 JanusPic 打开 `D:/imgs/a.png`，资源管理器往 `D:/imgs/` 拖入 `d.png` → **缩略图条立刻多出 d**（≤300ms 反馈）。
2. 资源管理器删除 `D:/imgs/c.png`（非当前图）→ 缩略图条 c 消失、状态栏 N/M 更新。
3. 资源管理器删除当前显示的 `D:/imgs/a.png` → 主视图自动切到原位置邻居（缩略图条同步高亮）。
4. 当前目录文件全删 → 主画布清空、状态栏提示"当前文件已删除，目录已空"；不崩。
5. 切到另一个目录后，原目录的增删改不再触发刷新（不泄漏监听）。
6. `DirectoryNavigator::refresh()` 单测通过；既有测试不回归；构建绿；ctest 全过。
