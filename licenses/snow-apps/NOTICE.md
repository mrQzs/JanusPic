# Snow 源码移植与来源

来源项目：[mg-chao/snow-apps](https://github.com/mg-chao/snow-apps)。

固定提交：`4079db7160efcf9dff2c4ba413131dbe74659bb2`（2026-10-18）。

移植及修改日期：2026-10-19。下列源文件按 GPL-3.0-or-later 使用，完整许可见 [GPL-3.0-or-later.txt](GPL-3.0-or-later.txt)。保留上游 [Snow Image Viewer 版权声明](snow_image_viewer-COPYRIGHT.txt) 和 [Snow Shot 版权声明](snow_shot-COPYRIGHT.txt)。

| JanusPic 文件 | 固定版本上游文件 | 移植和修改范围 |
| --- | --- | --- |
| `plugins/resize/src/EncodedArtifact.h`、`EncodedArtifact.cpp` | [encoded_artifact.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/editing/encoded_artifact.h)、[encoded_artifact.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/editing/encoded_artifact.cpp) | 共享临时产物所有权、1 MiB 分块复制及短写处理；改用 Qt 文件 API，增加 QSaveFile 原子提交，不依赖 Snow 的图像库。 |
| `ui/src/SettingsSearchIndex.h` | [settingssearchindex.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/presentation/settings/settingssearchindex.cpp) | Unicode 规范化、多词匹配和字段权重；适配现有设置行、分组、选项及跨页定位，不引入 Ant Design Qt 或整套设置注册框架。 |
| `ui/include/janus/ui/DailyToolbarLayout.h` | [screenshottoolbarlayoutmodel.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/presentation/screenshottoolbarlayoutmodel.h) | 保留 Snow 的可见／隐藏工具布局模型、顺序调整、去重和旧配置规范化；改为 Qt `QStringList`／`QVariantMap`，并约束日常看图的必达入口。 |
| `ui/include/janus/ui/ClipboardFileCache.h`、`ui/src/ClipboardFileCache.cpp` | [clipboardfilecache.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/storage/clipboardfilecache.h)、[clipboardfilecache.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/storage/clipboardfilecache.cpp) | 保留带锁导出目录、RAII 临时目录、完成产物保留和按创建时间过期回收；适配 JanusPic 剪贴板图片导入，使用 Qt `QTemporaryDir`／`QLockFile`。 |
| `plugins/keybindings/src/ShortcutBinding.h`、`ShortcutBinding.cpp` | [shortcutbinding.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/include/snow_shot/shortcuts/shortcutbinding.h)、[shortcutbinding.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_shot/src/shortcuts/shortcutbinding.cpp) | 移植可移植文本规范化、跨平台修饰键别名和单键校验；接入现有 KeybindingsStore 的覆盖及冲突比较，不引入 Snow 的 macOS 物理键层。 |
| `ui/include/janus/ui/WindowsShareController.h`、`ui/src/WindowsShareController.cpp` | [windows_share.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/platform/windows_share.h)、[windows_share.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/platform/windows_share.cpp) | 移植 Windows Runtime DataTransferManager 分享契约、异步 StorageFile 数据填充和请求生命周期；改用 JanusPic 主窗口与当前文件路径，非 Windows 平台安全返回不可用。 |
| `core/include/janus/core/SystemThumbnailer.h`、`core/src/SystemThumbnailer.cpp` | [system_thumbnail.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/decoding/system_thumbnail.h)、[system_thumbnail.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/decoding/system_thumbnail.cpp) | 移植 Windows Shell `IShellItemImageFactory` 真缩略图回退、尺寸限制和 DIB alpha 规范化；复用 JanusPic COM 守卫，接入 `ThumbnailLoader` 的普通解码失败路径，非 Windows 平台安全返回空图。 |
| `ui/include/janus/ui/WindowsOpenWithController.h`、`ui/src/WindowsOpenWithController.cpp` | [windows_open_with.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/platform/windows_open_with.h)、[windows_open_with.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/platform/windows_open_with.cpp) | 移植 `SHOpenWithDialog` 应用选择器与 `OAIF_EXEC` 行为；加入当前文件存在性、HRESULT 本地化错误和非 Windows `QDesktopServices` 回退，供文件菜单、更多菜单、画布右键和错误状态使用。 |
| `ui/include/janus/ui/WindowsFileExplorerController.h`、`ui/src/WindowsFileExplorerController.cpp` | [windows_file_explorer.h](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/platform/windows_file_explorer.h)、[windows_file_explorer.cpp](https://github.com/mg-chao/snow-apps/blob/4079db7160efcf9dff2c4ba413131dbe74659bb2/snow_image_viewer/src/platform/windows_file_explorer.cpp) | 移植异步 Shell 定位流程（STA COM、`SHParseDisplayName`、PIDL RAII 与 `SHOpenFolderAndSelectItems`）；加入失败路径守卫、异步结果回传和非 Windows 文件夹回退，替换主窗口原有 `explorer.exe /select` 直调。 |

版权：Snow Image Viewer © 2026 mg-chao；Snow Shot © 2025–2026 mg-chao。JanusPic 的适配修改注明于对应文件。原始源码在上述固定链接可查；修改后的对应源码是本仓库列出的文件。组合程序的分发说明见根目录 `LICENSING.md`。

标注“复制图片”和 Windows OCR 状态恢复仅参考 Snow 的工作流程，在 JanusPic 现有图层引擎与 WinRT 后端上独立实现，没有复制这两个模块的 Snow 源码。没有引入 Snow 的品牌、图标、Rust 服务、Paddle 模型或联网表格识别。

本说明不替代对应源码提供义务。发布二进制时必须提供与该二进制相符的完整对应源码及必要的构建脚本，而不能仅提供上游链接。
