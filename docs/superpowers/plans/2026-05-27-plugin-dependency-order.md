# 切片 11：插件依赖拓扑排序

**Goal:** 让 `PluginManager` 在加载插件时按 `depends_on` 先加载依赖，并在缺失依赖、循环依赖或依赖初始化失败时拒绝 dependent。

## 范围

- `plugin-sdk/src/PluginManager.cpp`
  - 对扫描出的 `PluginEntry` 建立 id → index 映射。
  - 对 `depends_on` 执行 DFS 拓扑排序。
  - 缺失依赖标记 `PluginState::Error`。
  - 循环依赖涉及的插件标记 `PluginState::Error`。
  - 初始化前二次确认所有依赖已成功 `Initialized`，避免依赖 ABI/加载/初始化失败后 dependent 继续启动。
- `tests/PluginManagerTest.cpp` + `tests/fixtures/plugins/*`
  - 覆盖依赖先于 dependent 初始化、缺失依赖、循环依赖。

## 非范围

- 不做懒加载。
- 不做可选依赖。
- 不做版本范围依赖。
- 不做子进程插件依赖解析。

## 验收标准

1. consumer/provider 两个插件即使扫描顺序是 consumer 在前，也能因拓扑排序而成功加载。
2. 缺失依赖插件不初始化，状态为 Error。
3. 循环依赖双方均不初始化，状态为 Error。
4. 默认 Debug 全量测试通过。
5. OpenCV Debug 全量测试通过。
