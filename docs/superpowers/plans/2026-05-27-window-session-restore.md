# 窗口与会话恢复（切片 9）Implementation Plan

**Goal:** 让主窗口在重启后恢复基础上下文：窗口几何、dock 布局、最后打开文件。
**Architecture:** `MainWindow` 使用现有 `IConfigStore` 保存 Qt 原生 geometry/state；成功打开文档时保存最后文件；构造完成后异步恢复最后文件。设计见 `docs/superpowers/specs/2026-05-27-window-session-restore-design.md`。
**Tech Stack:** C++20 / Qt 6.10.1 / Qt Widgets / Qt Test。

---

## 文件结构总览

**新增**
- `tests/MainWindowSessionTest.cpp`

**修改**
- `ui/include/janus/ui/MainWindow.h`
- `ui/src/MainWindow.cpp`
- `tests/CMakeLists.txt`
- `docs/PRD-产品需求文档.md`
- `docs/技术架构文档.md`

---

## Task 1: 保存窗口状态

- `MainWindow::closeEvent()` 调用 `saveWindowSession()`。
- 保存 `ui/windowGeometry = saveGeometry()`。
- 保存 `ui/windowState = saveState(kWindowStateVersion)`。

## Task 2: 恢复窗口状态

- 构造末尾调用 `restoreWindowSession()`。
- 先 `restoreGeometry()`，再 `restoreState(version)`。
- 保留已有缩略图条可见状态读取，作为没有完整 window state 时的兼容路径。

## Task 3: 最后文件恢复

- `document.opened` 事件处理时写入 `session/lastDocument`。
- 构造末尾用 `QTimer::singleShot(0, ...)` 调用 `restoreLastDocument()`。
- 文件仍存在则 `openPath(path)`。
- 文件不存在则清理配置并跳过。

## Task 4: 自动化测试

- `MainWindowSessionTest::savesAndRestoresWindowLayout()`：隐藏缩略图 dock，关闭窗口，验证 geometry/state 写入并恢复 dock 隐藏。
- `MainWindowSessionTest::restoresLastDocumentOnStartup()`：打开图片，验证最后文件写入，新窗口自动恢复。
- `MainWindowSessionTest::dropsMissingLastDocument()`：缺失文件不打开并清理配置。

## 验收标准

- 默认 Debug 构建通过。
- 默认 Debug 全量测试通过。
- OpenCV Debug 构建通过。
- OpenCV Debug 全量测试通过。
- 文档明确缩放/旋转恢复仍待后续。

