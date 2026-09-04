# Windows Shell 与 Explorer 缩略图集成

## 交付边界

JanusPic 的 Windows 高频入口分成两个互相隔离的组件：

- 安装器写入 per-user 静态 Shell verb，为图片、已关联格式、文件夹及文件夹背景提供“使用 JanusPic 打开/浏览”。命令始终使用带引号的绝对 `{app}\JanusPic.exe` 和 Shell 提供的 `%1`/`%V`，不经过 `cmd.exe`、PowerShell 或中间脚本。
- `JanusPicThumbnailProvider.dll` 是仅依赖 Win32/WIC 的 64 位 in-proc COM server，实现 `IInitializeWithStream + IThumbnailProvider`。它不链接 Qt、JanusPic Core、插件 SDK，不访问网络、不创建进程，也不加载 JanusPic 插件。Windows 默认的缩略图进程隔离保持启用。

Windows 11 会按照系统策略把传统静态 verb 放在“显示更多选项”中；当前版本没有为了进入新版一级菜单而引入带应用身份的稀疏 MSIX 包或额外 `IExplorerCommand` 代码。

## 缩略图安全约束

Provider 只接受 Shell 传入的只读 `IStream`，且有以下 fail-closed 限制：

- 编码流必须可查询大小，范围为 1 byte 至 256 MiB；
- 只读取第 0 帧，不解释路径、不自行打开文件；
- 源图单边不超过 100,000 px、总像素不超过 100,000,000；
- Shell 请求边长在内部钳制到 2048 px（仍返回合规的较小结果），输出总像素上限 4 MiPixel；
- WIC 直接缩放到目标边界，再拷贝到固定大小的 top-down PBGRA DIB；
- COM 禁止聚合，实例按 Apartment 模型注册，引用计数和 server lock 使用原子变量。

解码器来自系统 WIC 编解码器目录。因此某扩展只有在机器安装了相应 WIC codec 时才能生成缩略图；解码失败会把 HRESULT 返回 Shell，不回退到 JanusPic 的 Qt/插件解码链。SVG 没有注册到本 Provider，因为 Windows 没有保证存在安全的系统 SVG WIC decoder。

## 注册、升级与卸载

安装器中的“资源管理器缩略图”任务默认不勾选，并且只在原生 x64 Windows 上显示；ARM64 Windows 虽可模拟运行主程序，但 ARM64 Explorer 不能加载 x64 COM DLL。对每种格式，安装时先查询合并后的 64 位 `HKCR`，包括扩展键、`SystemFileAssociations\.<ext>` 和当前 ProgID 的格式专用处理器。用户明确选择该任务后，JanusPic 可以取代通用 `SystemFileAssociations\image` fallback，否则在典型 Windows 上该任务不会产生任何实际注册：

1. 已有扩展/ProgID 专用 thumbnail handler：跳过，绝不覆盖；
2. 只有通用 image fallback、完全没有 handler，或已是 JanusPic CLSID：写入 `HKCU\Software\Classes`；
3. 卸载/取消任务：只有当前 HKCU 默认值仍等于 JanusPic CLSID 才删除，并且仅清理空父键。

CLSID 与 Approved 值属于 JanusPic 独占键，可由 Inno Setup 正常移除。整个流程不需要管理员权限，不调用 `regsvr32`，也不修改 HKLM。

## 构建与验证

目标 `janus-thumbnail-provider` 必须跟随 Release 构建、部署和 Authenticode 签名。`tThumbnailProvider` 动态加载最终 DLL 并验证：

- 错误 CLSID 被拒绝、COM 聚合被拒绝；
- 写模式流被拒绝、同一实例不能重复初始化；
- 内存 BMP 经 WIC 生成尺寸/alpha 正确的 `HBITMAP`；
- 所有对象释放后 `DllCanUnloadNow` 返回 `S_OK`。

发布打包还应断言 `JanusPicThumbnailProvider.dll` 存在且 Authenticode 签名与主程序发布者一致。
