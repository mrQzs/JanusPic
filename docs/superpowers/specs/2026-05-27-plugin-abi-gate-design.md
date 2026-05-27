# 插件 ABI 加载门禁设计

> 状态：自驱设计，2026-05-27

## 1. 背景

PRD/架构要求插件接口以 `abi: janus-plugin-1.x` 版本化；`JANUS_PLUGIN_EXPORT` 已导出 `janus_plugin_abi()`，但加载器此前只隐式接受 `manifest_version==1`，未校验 manifest ABI 与二进制 ABI。

这会让旧 DLL、错误 DLL 或缺少 ABI 入口的 DLL 进入 `create()` / `initialize()` 路径，放大 ABI 不兼容风险。

## 2. 决策

| 决策 | 结论 | 理由 |
|------|------|------|
| 当前支持范围 | 只接受 `janus-plugin-1.x` | 与现有 `JANUS_PLUGIN_EXPORT`、sample manifest 保持一致 |
| manifest gate | 加载 DLL 前检查 `PluginMetadata.abi` | 低成本快速拒绝明显不兼容插件 |
| binary gate | DLL load 后、create 前解析 `janus_plugin_abi()` | 避免构造不兼容插件对象 |
| mismatch 行为 | `PluginState::Error` + 明确 error 文本 | 与现有加载失败路径一致，便于 UI/日志展示 |
| 测试方式 | 构建真实测试插件 DLL | 覆盖 `QLibrary::resolve` 和真实导出符号，而不是 mock 字符串 |

## 3. 行为矩阵

| 场景 | manifest ABI | binary ABI | 期望 |
|------|--------------|------------|------|
| 兼容插件 | `janus-plugin-1.x` | `janus-plugin-1.x` | 初始化成功 |
| 缺 ABI 入口 | `janus-plugin-1.x` | 无 `janus_plugin_abi` | 拒载，Error |
| 二进制 ABI 不兼容 | `janus-plugin-1.x` | `janus-plugin-2.x` | 拒载，Error |
| manifest ABI 不兼容 | 非 `janus-plugin-1.x` | 不加载 DLL | 拒载，Error |

## 4. 后续边界

- 多 minor/major 兼容策略后续再设计，不在本切片猜测。
- ABI 降级运行需要服务协商和能力探测，不能只靠字符串比较解决。
- 拓扑排序、懒加载、子进程插件仍按插件框架后续切片推进。

## 5. 验证

- `ctest --test-dir build/vs-x64 -C Debug -R PluginManager --output-on-failure`
- `ctest --test-dir build/vs-x64-opencv -C Debug -R PluginManager --output-on-failure`
- `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`
- `ctest --test-dir build/vs-x64-opencv -C Debug --output-on-failure`
