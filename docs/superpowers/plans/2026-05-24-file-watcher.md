# 目录文件监控（切片 4）Implementation Plan

**Goal:** 给 `DirectoryNavigator` 加 `refresh()`，UI 用 `QFileSystemWatcher` 监控当前目录，外部增删改图片立即同步到导航列表 + 缩略图条；当前文件被删则自动跳邻居或清空。

**Architecture:** core 接口 append `refresh()` + 新 topic `directory.changed`；UI 由 `MainWindow` 持 watcher + 200ms 防抖 timer，触发 `nav->refresh()` 后按"当前路径仍在/已删/列表空"分流处理。

**Tech Stack:** C++20 / Qt 6.10.1（Core/Widgets/Test）/ CMake。规格：`docs/superpowers/specs/2026-05-24-file-watcher-design.md`。

> 提交以 `Co-Authored-By: Claude Opus 4.7 (1M context) <noreply@anthropic.com>` 结尾。

---

## 文件结构总览
**新增**：`tests/FileWatcherE2ETest.cpp`
**修改**：`core/include/janus/core/IDirectoryNavigator.h`、`core/include/janus/core/IDocumentSession.h`、`core/src/DirectoryNavigator.{h,cpp}`、`tests/DirectoryNavigatorTest.cpp`、`ui/include/janus/ui/MainWindow.h`、`ui/src/MainWindow.cpp`、`tests/CMakeLists.txt`

**命令**：构建 `cmake --build build/vs-x64 --config Debug`；测试 `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`。

---

## Task 0: 分支与规格入库
- 已建分支 `feat/file-watcher`
- 提交 spec + plan → 进入 T1

## Task 1: DirectoryNavigator.refresh() + 单测
- 接口加 `virtual bool refresh() = 0;`（追加在 entries() 之后）
- 实现按规格 §4.1
- `DirectoryNavigatorTest` 加用例 `refreshTracksCurrentAndRescans`：建临时目录，制造增删，断言行为
- 构建 + 跑 `ctest -R DirectoryNavigator`

## Task 2: UI watcher 接入
- IDocumentSession.h 加 `topics::kDirectoryChanged`
- MainWindow.h：成员 `m_dirWatcher`、`m_dirRefreshTimer`、`m_watchedDir`，槽 `onDirectoryChanged`，helper `watchCurrentDir`
- MainWindow.cpp：构造连 watcher → timer → 槽；`openPath` 成功后调 `watchCurrentDir`；槽按规格 §4.3 分支处理
- 构建 janus-ui，无错

## Task 3: 端到端测试
- `tests/FileWatcherE2ETest.cpp`：`MainWindow` + offscreen + `QTemporaryDir`
- 三个测试：
  1. `addingFileShowsInThumbnails` — 打开 a，写 d.png → 等 navigator count == 4
  2. `deletingNonCurrentRemovesIt` — 删 c → 等 count == 3，currentPath 不变
  3. `deletingCurrentJumpsToNeighbor` — 删 a（当前）→ 等 currentPath != a 且 count == 3
- 注册到 `tests/CMakeLists.txt` offscreen 组

## Task 4: 全量构建 + ctest + Codex review + 合并
- 全量 `cmake --build` 绿
- `ctest --output-on-failure` 全过
- Codex `review --background --base master --scope branch`
- 处理反馈
- `git checkout master && git merge --ff-only feat/file-watcher`
- `git branch -d feat/file-watcher`
