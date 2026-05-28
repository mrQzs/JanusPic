# 简易插件管理系统

> 状态：已完成（2026-05-28）
> 范围：宿主插件管理入口、插件启用配置、插件列表对话框

## 目标

提供一个最小可用的插件管理界面，让用户能在 `插件(&P)` 菜单中查看当前扫描到的插件，并控制插件是否在下次启动时加载。

## 设计

- `PluginManager` 保留扫描和加载职责，并新增 `enabled` 状态。
- 启用状态持久化到 `plugins/enabled/<plugin-id>`。
- `loadAll()` 跳过被禁用的插件，不把禁用视为错误。
- `MainWindow` 的 `插件(&P)` 菜单新增 `插件管理...`。
- `PluginManagerDialog` 显示启用、插件名、版本、状态、作者、ID 和库路径。
- 第一版不做热卸载/热加载。用户保存启用状态后，下次启动生效，避免 Windows DLL 卸载和插件 UI 生命周期风险。

## 验证

- `cmake --build build/vs-x64-opencv --config Release --target tPluginManager tMainWindowSession JanusPic`
- `ctest --test-dir build/vs-x64-opencv -C Release -R "PluginManager|MainWindowSession" --output-on-failure`
- `ctest --test-dir build/vs-x64-opencv -C Release --output-on-failure --timeout 60`
- 结果：15/15 通过。
