# 插件依赖拓扑排序设计

> 状态：自驱设计，2026-05-27

## 1. 背景

`PluginMetadata.depends_on` 字段已经存在，但 `PluginManager::loadAll()` 此前按扫描顺序加载。插件如果依赖另一个插件注册服务或命令，扫描顺序不稳定会导致 dependent 过早初始化。

## 2. 决策

| 决策 | 结论 | 理由 |
|------|------|------|
| 排序算法 | DFS 拓扑排序 | 插件数量小，逻辑直观，可同时检测循环 |
| 错误策略 | 缺失/循环依赖标记 `PluginState::Error` | 与现有加载失败状态一致 |
| 加载前校验 | dependent 初始化前确认所有依赖已成功加载 | 防止依赖 DLL/ABI/initialize 失败后 dependent 继续启动 |
| 测试方式 | 真实测试插件 + `ServiceLocator` | provider 注册服务，consumer 初始化时查服务，能证明排序真的生效 |

## 3. 行为矩阵

| 场景 | 输入 | 期望 |
|------|------|------|
| 正常依赖 | consumer depends_on provider，扫描顺序 consumer 在前 | provider 先初始化，consumer 后初始化 |
| 缺失依赖 | depends_on 不存在的 id | dependent Error，不加载 DLL |
| 循环依赖 | A depends_on B，B depends_on A | A/B 均 Error |
| 依赖加载失败 | 依赖存在但 ABI/加载/initialize 失败 | dependent Error |

## 4. 后续边界

- 版本化依赖表达式另开切片设计。
- 懒加载会改变“启动时全量初始化”模型，届时需要复用当前拓扑解析但延迟执行。
- 子进程插件的依赖排序要结合 IPC host 生命周期再补。

## 5. 验证

- `ctest --test-dir build/vs-x64 -C Debug -R PluginManager --output-on-failure`
- `ctest --test-dir build/vs-x64-opencv -C Debug -R PluginManager --output-on-failure`
- `ctest --test-dir build/vs-x64 -C Debug --output-on-failure`
- `ctest --test-dir build/vs-x64-opencv -C Debug --output-on-failure`
