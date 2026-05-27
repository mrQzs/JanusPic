# 窗口与会话恢复（切片 9）实现设计
> 状态：自驱设计，2026-05-27
> 上游：PRD §4.4 `FR-SS-1` 会话自动恢复
> 前序：`ConfigStore`、`RecentFiles`、缩略图条可见状态、鸟瞰图开关已可持久化
> 范围：先恢复主窗口几何、停靠布局和最后打开文件，不扩展到缩放/旋转

## 1. 目标

让 JanusPic 重启后恢复基础工作上下文：

- 关闭主窗口时保存 `saveGeometry()`。
- 关闭主窗口时保存 `saveState()`，覆盖缩略图 dock 可见/停靠状态。
- 成功打开文档后保存 `session/lastDocument`。
- 新 `MainWindow` 启动后恢复窗口几何和 dock 布局。
- 新 `MainWindow` 事件循环开始后自动打开仍存在的最后文件。
- 最后文件不存在时清理配置，避免启动时报错。

## 2. 范围

### In
- `ui/src/MainWindow.cpp`
- `ui/include/janus/ui/MainWindow.h`
- `tests/MainWindowSessionTest.cpp`
- PRD/架构状态更新

### Out
- 不恢复缩放模式/缩放倍率。
- 不恢复旋转；当前旋转能力本身尚未进入内核。
- 不实现跨设备配置同步。
- 不新增 JSON 配置轨。

## 3. 设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 存储位置 | 继续使用 `IConfigStore` | 已有 QSettings 基础，不引入新配置系统 |
| D2 布局恢复 | `restoreGeometry()` + `restoreState(version)` | Qt 原生支持窗口和 dock 布局，少维护自定义 schema |
| D3 自动打开时机 | `QTimer::singleShot(0, ...)` | 构造完成、订阅和菜单初始化后再打开，避免事件链缺失 |
| D4 最后文件失效 | 清理配置并静默跳过 | 避免临时文件/已删除文件导致启动弹错 |
| D5 缩略图可见状态 | 让 `saveState()` 作为布局恢复主路径 | 保留既有 `ui/thumbStripVisible` 兼容路径 |

## 4. 验收标准

1. 关闭窗口会写入 `ui/windowGeometry` 与 `ui/windowState`。
2. 新窗口会恢复已隐藏的缩略图 dock。
3. 成功打开文件会写入 `session/lastDocument`。
4. 新窗口启动后会自动打开仍存在的最后文件。
5. 最后文件缺失时清理 `session/lastDocument` 且不打开文档。

