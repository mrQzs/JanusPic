# Breakpad handler（切片 8）实现设计
> 状态：自驱设计，2026-05-27
> 上游：PRD §4.4 `FR-RB-1` 崩溃转储；NFR §6.2 `NFR-R-2`
> 前序：Breakpad 已在 `JanusThirdParty.cmake` 中生成 `janus::breakpad`
> 范围：基础设施可靠性地基，把 Breakpad 从“库接线”推进为应用启动时真实安装 handler

## 1. 目标

新增 `janus::base::CrashHandler`：

- 由 `JanusPic` 启动入口早期调用 `installCrashHandler()`。
- 默认 dump 目录为 `QStandardPaths::AppLocalDataLocation/crashes`，不可用时回退到临时目录。
- Release 配置安装 Breakpad `ExceptionHandler`，生成 `.dmp`。
- Debug 配置保留同一 API，但走 no-op，因为本地 `3rdparty/breakpad` 只有 Release CRT 静态库，直接 Debug 链接会有 MSVC 运行库/迭代器级别冲突风险。
- 提供 `writeDiagnosticMinidump()` 用于自动化验证 Release dump 写入路径。

## 2. 范围

### In
- `base/include/janus/base/CrashHandler.h`
- `base/src/CrashHandler.cpp`
- `app/src/main.cpp` 启动时安装 crash handler 并记录日志
- `tests/CrashHandlerTest.cpp`
- PRD/架构状态更新

### Out
- 不做崩溃上传服务。
- 不做符号上传/符号化。
- 不实现 out-of-process crash server。
- 不补子进程插件崩溃隔离；该能力属于后续 PluginIPC/Job Object/AppContainer。

## 3. 设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 模块归属 | `janus-base` | 崩溃处理是基础设施，不属于 UI/core/plugin-sdk 业务层 |
| D2 公共 API | 不暴露 Breakpad 类型 | 后续若切换 Crashpad，不影响 app 调用方 |
| D3 生命周期 | 进程级 static handler，安装一次 | Breakpad 要求安装 handler 生命周期整洁，启动早期安装最稳 |
| D4 Debug 策略 | Debug no-op，Release 真安装 | 本地 Breakpad 只有 Release 静态库，避免 Debug CRT 冲突 |
| D5 异常回调 | 真实异常不吞，diagnostic dump 可返回成功 | 满足“写 dmp 后主进程退出”的需求，同时允许测试手动 dump |

## 4. 验收标准

1. 默认 Debug 构建通过，`CrashHandlerTest` 通过。
2. Release 构建通过，`CrashHandlerTest` 能写出 diagnostic `.dmp`。
3. OpenCV Debug 配置全量测试通过。
4. `JanusPic` 启动时调用 `installCrashHandler()` 并记录启用/禁用状态。
5. 文档明确 Debug no-op 是本地依赖约束，不代表 Release 崩溃转储不可用。

