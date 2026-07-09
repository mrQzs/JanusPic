# 切片 10：插件 ABI 加载门禁

**Goal:** 让 `PluginManager` 真正消费插件二进制导出的 `janus_plugin_abi()`，在插件初始化前拒绝 ABI 缺失或不兼容的 DLL。

## 范围

- `plugin-sdk/src/PluginManager.cpp`
  - manifest `abi` 必须为当前支持的 `janus-plugin-2.0`。
  - DLL 必须导出 `janus_plugin_abi` / `janus_plugin_create` / `janus_plugin_destroy`。
  - 二进制 ABI 必须与 manifest ABI 一致，且属于当前支持范围。
  - ABI 缺失、不匹配、返回 null 均标记 `PluginState::Error`，不调用 `create()` / `initialize()`。
- `tests/PluginManagerTest.cpp` + `tests/fixtures/plugins/*`
  - 用真实测试插件 DLL 覆盖兼容 ABI、缺失 ABI 入口、不兼容二进制 ABI 三条路径。
- `docs/PRD-产品需求文档.md` / `docs/技术架构文档.md`
  - 同步插件框架、ABI 稳定性、测试数量和路线图状态。

## 非范围

- 不做多 ABI 版本协商或降级策略。
- 不做 `depends_on` 拓扑排序。
- 不做 lazy 插件懒加载。
- 不做 sub-process 插件加载。

## 验收标准

1. compatible test plugin 可被 `PluginManager` 初始化。
2. 缺少 `janus_plugin_abi()` 的插件被拒载，`PluginEntry.error` 明确包含 `janus_plugin_abi`。
3. manifest ABI 与 binary ABI 不一致的插件被拒载，`PluginEntry.error` 明确包含 ABI mismatch。
4. 默认 Debug 全量测试通过。
5. OpenCV Debug 全量测试通过。
