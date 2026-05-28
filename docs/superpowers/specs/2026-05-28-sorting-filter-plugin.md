# P01 排序与筛选插件实现设计

> 状态：已完成（2026-05-28）
> 范围：`com.janus.sorting` 插件、目录导航排序/筛选视图、缩略图栏 UI 扩展点

## 目标

当前 JanusPic 只能按 `DirectoryNavigator` 默认自然文件名顺序浏览当前目录。P01 要交付一个真正由插件提供的排序与筛选控件：用户可以在缩略图栏上方选择排序方式、升降序，并按文件名过滤当前目录；左右键翻页、缩略图点击、状态栏计数和目录刷新都必须使用同一份过滤后的可见列表。

## 范围

### In

- `DirectoryNavigator` 维护原始目录快照和当前可见快照。
- 支持排序键：文件名自然排序、修改时间、文件大小。
- 支持升序/降序。
- 支持文件名包含过滤，大小写不敏感；空过滤恢复全量。
- `entries()/count()/index()/next()/previous()/currentPath()` 均基于当前可见快照。
- 提供 `unfilteredCount()`，用于状态栏展示过滤后/总数。
- `MainWindow` 注册一个窄 UI 服务，允许插件把工具条控件挂到缩略图栏顶部。
- 新增 `plugins/sorting`，插件加载后向缩略图栏挂载排序/筛选控件，并把设置持久化到 `ConfigStore`。

### Out

- 不做正则/通配符搜索；P04 文件名搜索另开切片。
- 不做递归子文件夹搜索。
- 不做收藏、评分、EXIF 字段排序。
- 不做缩略图尺寸调节。

## 关键设计

- 排序/筛选放在 `DirectoryNavigator`，而不是只做 UI 层代理模型。这样翻页、缩略图、文件监控刷新和预读都自然共享同一份可见列表。
- `MainWindow` 不知道 P01 业务规则，只提供 `IThumbnailStripUiService::addControl/removeControl/refresh` 这类 UI 挂载能力。
- 应用启动顺序改为先构造 `MainWindow` 并注册 UI 服务，再加载插件。否则插件初始化时看不到 UI 服务，菜单命令监听也会错过已注册命令。
- 插件只依赖公开 core/ui/plugin SDK，不 include `MainWindow` 私有头。

## 实现记录

- `DirectoryNavigator` 已拆分为原始快照 `m_allEntries` 和可见快照 `m_entries`，排序、过滤、刷新、翻页统一走可见快照。
- `MainWindow` 缩略图栏改为 host + controls + list 结构，并注册 `IThumbnailStripUiService` 给插件使用。
- `plugins/sorting` 已实现真实插件 `com.janus.sorting`，加载后挂载排序下拉框、降序开关和文件名筛选框。
- 插件设置持久化到 `plugins/sorting/sortMode`、`plugins/sorting/descending`、`plugins/sorting/filter`。
- 状态栏在过滤时展示可见数/总数，缩略图模型随插件服务刷新。
- 新增 `SortingPluginUi` 集成测试，覆盖真实插件加载、控件挂载、排序、筛选、缩略图模型同步和配置持久化。

## 验收

1. 打开含多张图片的文件夹，默认仍按自然文件名排序。
2. 切换为修改时间或大小排序后，缩略图栏顺序、左右键翻页和状态栏位置同步变化。
3. 输入文件名过滤后，缩略图栏只显示匹配项；当前图片不匹配时自动跳到第一个匹配项。
4. 清空过滤后恢复全量列表。
5. 目录新增/删除文件后，当前排序/过滤规则仍然保留。
6. 重启后恢复上次排序键、方向和过滤文本。
7. Release OpenCV 配置下全量测试通过。

## 验证

- `cmake --build build/vs-x64-opencv --config Release`
- `ctest --test-dir build/vs-x64-opencv -C Release --output-on-failure`
- 结果：15/15 通过。
