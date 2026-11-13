# 官方插件市场协议

本文件记录 Windows x64 首版实现。目录、包和签名校验代码位于 `plugin-sdk/src/PluginMarketplace.cpp`、`MarketSignature.cpp`；发布入口是 `scripts/make-plugin-market.ps1`。

客户端默认请求 `https://github.com/mrQzs/JanusPic/releases/latest/download/plugins-catalog.json` 及其 `.p7s`。这是约定的发布地址，不表示线上已经存在目录或插件包；未发布时会显示 404 对应提示。用户可以导入本地已签名目录，再为所选条目导入本地已签名包，使用相同验证流程。

## 文件协议

所有 JSON 都以原始文件字节进行独立 CMS detached 签名，签名文件名是在完整文件名后追加 `.p7s`。签名通过后才解析内容；重新排版、换行或修改编码都会改变签名字节。

| 文件 | schema 1 的字段 |
| --- | --- |
| `plugins-catalog.json` | `schema`、`generatedAt`、`expiresAt`、`entries`、可选 `revoked` |
| 目录条目 | `metadata`、`description`、`host`、`package`、可选 `maintainer`、可选 `compatibilityNote`、可选 `revoked`/`revocationReason` |
| `revoked` 条目 | 插件 `id`、可选 `version`（省略或空串表示该插件全部版本）、非空 `reason`（≤ 1024 字符） |
| `package` 描述 | HTTPS `url`、小写十六进制 SHA-256 `sha256`、原始包字节数 `size` |
| `.jplug` | `schema`、`metadata`、`description`、`host`、`files` |
| `files` 条目 | 相对 `path`、解码后字节数 `size`、解码后 SHA-256 `sha256`、规范 Base64 `data` |

`metadata` 是原始 `plugin.json` 对象；必须包含合法的 manifest 版本、插件 ID、版本、ABI、层级、加载模式、lazy 和权限/依赖等数组。包内 `plugin.json` 解析结果必须与其完全相同，目录和包中的插件元数据也必须匹配。版本为无前导零的 `x.y.z`，每段范围 0–65535。

`host` 包含 `version`、`qtVersion`、`abi`、`platform`、`buildType`，安装时全部精确匹配当前宿主。首版发布值为应用版本、实际 Qt 版本、`janus-plugin-2.3`、`windows-x64`、`Release`。仅 ABI 相同不足以跨应用或 Qt 版本安装。

包必须含根目录 `plugin.json` 和插件 ID 最后一段命名的入口 DLL，例如 `com.janus.ai-matting` 对应 `ai-matting.dll`。其余文件只允许 `json/txt/md/png/jpg/jpeg/svg/webp/qm/qss/ttf/otf/icc/icm` 资源扩展名。首版不支持额外 DLL、脚本、安装命令或 ZIP 解压。

| 限制 | 上限 |
| --- | --- |
| 原始 `.jplug` | 64 MiB |
| 全部解码后文件 | 48 MiB |
| 单文件 | 32 MiB |
| 每包文件数 | 128 |
| 原始目录 / 单份 CMS | 各 1 MiB |
| 目录条目 / 用户选择记录 | 各 256 |
| 包内相对路径 | 220 个 ASCII 字符 |

Base64 必须严格解码，并能逐字节重新编码成原字符串；目录声明的包大小/哈希和包内各文件的大小/哈希分别检查。Base64 膨胀和 JSON 元数据也占 64 MiB 原始包预算，因此实际可容纳的资源可能少于 48 MiB。

路径使用 `/` 分段；段首为字母、数字或下划线，后续只允许字母、数字、下划线、点、连字符。拒绝绝对路径、回退路径、Windows 保留设备名、尾点、大小写冲突、文件/目录前缀冲突和链接/junction。安装内容中出现清单外文件同样拒绝加载。

目录时间由发布工具写 UTC。客户端拒绝过期、生成时间超过当前时间五分钟、到期早于生成时间或有效期超过 90 天的目录；工具默认有效期 30 天。安装提交前在存储锁内再次验证当前目录及其条目，避免使用下载期间已被替换的授权。已安装包的启动验证不依赖目录仍未到期，但一旦已签名缓存目录记录了该插件版本的撤回项（`revoked`），离线状态下即使目录稍后到期，客户端仍拒绝将其作为启动候选加载，并在市场界面保留「移除用户版本」或升级到新安全版本的恢复入口。

`maintainer` 取值为 `official`（默认）或 `third-party`，市场界面据此提供来源筛选芯片与行内来源列，并在详情中明确区分「官方维护」与「经发布签名分发、由外部作者维护」。`compatibilityNote`（最长 1024 字符）用于补充特定系统环境、硬件或宿主功能说明，以纯文本呈现。

## 信任与加载

生产信任来自当前运行的 `JanusPic.exe`：先通过 Windows `WinVerifyTrust` 验证 Authenticode，再取得被信任链实际选中的叶证书。其发布者必须与编译期 `JANUS_UPDATE_PUBLISHER` 一致，默认 `JanusPic`；CMS 签名者必须与该证书的 DER SHA-256 完全相同。下载响应、目录字段和用户设置均不能指定可信发布者或证书。

CMS 还必须只有一个签名者、采用 SHA-256、具有显式 code-signing EKU、证书当前有效，并通过 Windows Authenticode 证书链策略及吊销检查。应用验证使用 Windows 正常链验证；CMS 使用已有缓存，缺少可用链/吊销状态也会失败。离线导入不会跳过这些检查。CMS 没有允许过期证书继续使用的时间戳豁免，证书轮换需协调发布应用、目录和包；仅使用另一张同名发布者证书不足以通过固定校验。

未签名开发构建不能安装正式市场包。测试以临时内存 exclusive root 和临时 CMS 验证实际密码学行为，不修改证书库、不保存私钥；该测试接口没有连接到产品环境变量、设置或 UI。

存储根为 `QStandardPaths::AppLocalDataLocation/plugin-market`，主要布局如下：

```text
catalog-current                         # 已验证目录内容 SHA-256
catalogs/<catalogSha256>/catalog.json[.p7s]
selected.json                           # schema 1，用户选择记录
packages/<id>/<version>/<hostFingerprint>/<packageSha256>/
    package.jplug[.p7s]
    content/plugin.json
    content/<entry>.dll
    content/<resources...>
```

`hostFingerprint` 为 `[version, qtVersion, abi, platform, buildType]` 紧凑 JSON 数组的 UTF-8 SHA-256。`selected.json` 的每条记录保存 `id/version/host/sha256`；`host` 是该指纹。相同插件 ID、插件版本和宿主指纹下，内容不可变；改变包内容必须提升插件版本。不同宿主指纹可保存同插件版本的兼容构建，旧宿主包不能作为当前宿主的加载候选。

安装先在同根临时目录写入并验证，重命名到最终内容目录后，以 `QSaveFile` 原子提交选择记录；跨进程修改由 `QLockFile` 串行化。安装、更新和移除均在下次启动生效，不热替换已加载 DLL。移除只撤销用户选择，保留不可变包缓存，因为另一个应用实例可能仍在使用文件。当前没有自动回收旧包缓存。

启动时和实际加载前均重新校验签名、宿主、元数据及全部文件；用户选择记录本身不授予执行信任。经过验证的用户插件只有版本高于同 ID 内置插件时才覆盖内置项；移除后恢复内置版本。插件仍为进程内代码，签名市场不提供新的插件沙箱，也不自动安装依赖。

## 发布操作

在正式签名环境构建并完成现有发布流程后，再运行市场工具。证书须位于当前用户 `My` 存储区、有私钥、当前有效且链可信，发布者要匹配构建配置；`JanusPic.exe` 必须已经由同证书有效签名。

```powershell
$releaseCertificate = '<正式代码签名证书的 40 位指纹>'
./scripts/make-release.ps1 -CertificateThumbprint $releaseCertificate
./scripts/make-plugin-market.ps1 -CertificateThumbprint $releaseCertificate
```

工具默认读取 `build/vs-x64/bin/Release`、输出到 `dist`，从 CMake 获取应用版本、从 `Qt6Core.dll` 获取 Qt 版本，并核对已签应用的版本。可用 `-BuildDir`、`-OutputDir`、`-Version`、`-QtVersion`、`-Repository`、`-ExpectedPublisher`、`-CatalogLifetimeDays`、`-PluginIds`、`-Maintainer`、`-CatalogNotesPath` 和 `-RevocationsPath` 显式配置发布内容、兼容说明与撤回清单；筛选插件会生成仅包含这些插件的新目录，不与旧目录合并。

工具保留同证书已有的有效 DLL 签名；必要时调用 `sign-windows.ps1` 签名并复验。它生成包、对包和目录做 CMS 签名，拒绝同输出目录中同名但不同内容的包。脚本只生成本地资产，不创建 Release 或上传文件。

正式发布者需将以下全部资产上传到目录条目约定的 GitHub `v<应用版本>` Release，并确保所需目录可经 `releases/latest/download` 访问：

- 每个 `JanusPic-plugin-<id>-<插件版本>-host-<应用版本>-windows-x64.jplug` 及对应 `.jplug.p7s`。
- `plugins-catalog.json` 和 `plugins-catalog.json.p7s`。

本地导入时同样必须保留相邻 `.p7s` 文件；先导入目录，再选择与该条目大小/哈希一致的包。更改任何已签 JSON 后都必须重新签名；更新目录有效期只需重新生成并签名目录，包内容保持不变。发布和证书运营尚需由正式发布环境完成，本实现不代表远端资产已经上线。
