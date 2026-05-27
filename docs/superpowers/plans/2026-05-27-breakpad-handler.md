# Breakpad handler（切片 8）Implementation Plan

**Goal:** 把 Breakpad 从“CMake 已接线”推进到“应用启动时安装 handler，Release 可生成 `.dmp`”。
**Architecture:** `janus-base` 提供 `CrashHandler` 进程级 API；`JanusPic` 启动早期安装；Debug 因本地 Breakpad Release-only 静态库走 no-op；Release 使用 Breakpad `ExceptionHandler`。设计见 `docs/superpowers/specs/2026-05-27-breakpad-handler-design.md`。
**Tech Stack:** C++20 / Qt 6.10.1 / Breakpad / Qt Test / CMake。

---

## 文件结构总览

**新增**
- `base/include/janus/base/CrashHandler.h`
- `base/src/CrashHandler.cpp`
- `tests/CrashHandlerTest.cpp`

**修改**
- `base/CMakeLists.txt`
- `app/src/main.cpp`
- `tests/CMakeLists.txt`
- `docs/PRD-产品需求文档.md`
- `docs/技术架构文档.md`

---

## Task 1: 基础设施 API

- 新增 `CrashHandlerStatus`。
- 新增 `defaultCrashDumpDirectory()`。
- 新增 `installCrashHandler()`。
- 新增 `isCrashHandlerInstalled()`。
- 新增 `writeDiagnosticMinidump()`。

## Task 2: Breakpad 接入

- `janus-base` 在 `JANUS_HAS_BREAKPAD AND WIN32` 时仅对非 Debug 配置定义 `JANUS_HAS_BREAKPAD=1` 并链接 `janus::breakpad`。
- Release 创建 `google_breakpad::ExceptionHandler`。
- Debug 不链接 Breakpad，返回 unavailable/no-op 状态。
- Breakpad 回调对 diagnostic dump 返回成功；对真实异常不吞异常，允许主进程按未处理崩溃退出。

## Task 3: App 启动安装

- `app/src/main.cpp` 创建 logger 后调用 `installCrashHandler()`。
- 记录 dump 目录或禁用原因。

## Task 4: 测试与文档

- `CrashHandlerTest` 覆盖默认目录、非法目录、安装创建目录、Release diagnostic dump。
- 更新 PRD/架构状态、测试数量、依赖状态。
- 验证：
  - `cmake --build build/vs-x64 --config Debug`
  - `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`
  - `cmake --build build/vs-x64 --config Release`
  - `ctest --test-dir build/vs-x64 -C Release -R CrashHandler --output-on-failure`
  - `cmake --build build/vs-x64-opencv --config Debug`
  - `ctest --test-dir build/vs-x64-opencv -C Debug --output-on-failure`

## 验收标准

- Debug 默认配置全量测试通过。
- Release `CrashHandlerTest` 通过并验证 `.dmp` 写入路径。
- OpenCV Debug 配置全量测试通过。
- 文档明确剩余工作：崩溃上传/符号化、子进程插件崩溃隔离。

