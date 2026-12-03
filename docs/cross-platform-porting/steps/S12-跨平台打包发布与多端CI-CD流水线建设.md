# S12：跨平台打包发布与多端 CI/CD 流水线建设

## 元信息
- **步骤编号**：`S12`
- **所属里程碑**：`Milestone M5：打包发布、多端 CI/CD 与全量验收`
- **前置依赖**：`S03`、`S09`、`S10`、`S11`
- **后续依赖**：无（最终发布与全量验收节点）
- **预计影响范围**：
  - CI/CD 工作流：`.github/workflows/ci.yml`、`.github/workflows/nightly.yml`、`.github/workflows/release.yml`
  - 构建预设与脚本：`CMakePresets.json`、`scripts/ci-windows.ps1`（保持只读零退化）、新增 `scripts/ci-macos.sh` / `scripts/ci-linux.sh` / `scripts/ci-ohos.sh`、`scripts/make-release.ps1` & 新增 `scripts/make-release.py`、`scripts/verify-release.ps1` & 新增 `scripts/verify-release.py`、`scripts/verify-translations.ps1` & 跨平台校验、`scripts/collect-coverage.ps1` + Linux/macOS `llvm-cov`/`gcovr` 脚本
  - 各端打包清单与配置：`packaging/JanusPic.iss`、`packaging/JanusPic.Shell.iss`（Windows 保持不变）、新增 `packaging/macos/{dmg-config.json,build-dmg.sh}`、新增 `packaging/linux/{AppImageBuilder.yml,build-appimage.sh,deb/control,deb/postinst}`、新增 `packaging/harmony/build-hap.sh`、`licenses/multimedia/runtime-manifest.json`

---

## 1. 目标

1. **严守 Windows 既有构建、测试与打包流水线零退化**：确保现有 `scripts/ci-windows.ps1`、`packaging/JanusPic.iss`、`packaging/JanusPic.Shell.iss`、`scripts/test-installer-lifecycle.ps1`、`scripts/make-portable.ps1`、`scripts/sign-windows.ps1`、`WindowsExecutableResources` 与 `OpenCppCoverage` ≥ 50% 覆盖率门禁在所有重构后 100% 原样可用。
2. **建成四端自动化打包与签名分发体系**：实现 macOS（公证 `.dmg` + `.app.zip`）、Ubuntu Linux（自闭环 `.AppImage` + 原生 `.deb`）与鸿蒙桌面端（已签名 `.hap` / AppPack）的标准化构建、依赖闭环、代码签名与合规产物输出。
3. **升级统一多平台更新清单 (`latest.json`) 与全平台校验门禁**：向后兼容老版本 Windows 更新器的 `windows-x64-installer` / `windows-x64-portable` 字段，扩展 `darwin-arm64` / `darwin-x64` / `linux-x64` / `harmony-arm64` 产物元数据、统一 `SHA256SUMS.txt` 与 CMS `.p7s` / 平台签名校验。
4. **落地全端 CI/CD 矩阵、翻译同步门禁与跨端测试覆盖率聚合**：将 macOS、Ubuntu Linux、鸿蒙交叉编译与跨平台翻译/依赖检查纳入 GitHub Actions `ci.yml`、`nightly.yml` 与 `release.yml`。

---

## 2. 改动范围

| 模块 / 文件路径 | 关键符号 / 目标 | 改造类型 | 说明 |
|---|---|---|---|
| `.github/workflows/ci.yml` | `dependency-boundaries`、`windows`、新增 `macos`、`linux`、`harmonyos` | 扩展 | 保留既有 `dependency-boundaries` 与 `windows` job；新增三端构建、翻译门禁与 `ctest` 自动化矩阵 |
| `.github/workflows/nightly.yml` | `preflight`、`windows-full-thirdparty`、新增 `macos-nightly` / `linux-nightly` | 扩展 | 全量开启 `JANUS_ENABLE_THIRDPARTY=ON` 与 ORT 测试夹具；采集 Linux/macOS `llvm-cov`/`gcovr` 覆盖率并守卫 ≥ 50% 门禁 |
| `.github/workflows/release.yml` | `windows-release`、新增 `macos-release`、`linux-release`、`harmony-release`、`publish-release` | 重构 / 扩展 | Tag `vX.Y.Z` 触发四端并行签名构建，最后汇总生成全平台 `latest.json` 与 `SHA256SUMS.txt` 发布至 GitHub Release |
| `CMakePresets.json` | 4 个 Windows 预设 + 新增跨平台预设 | 扩展 | 保留 `ci-vs-x64`、`vs-x64`、`ninja-x64-debug`、`ninja-x64-release` 不变，新增 `macos-arm64-*`、`linux-x64-*`、`ohos-arm64-release` |
| `packaging/macos/*`（新增） | `build-dmg.sh`、`macdeployqt`、`codesign`、`notarytool` | 新增 | 组装 `JanusPic.app`、打包 `libonnxruntime.dylib`、Hardened Runtime 签名、Apple 公证装订与 `.dmg` 制作 |
| `packaging/linux/*`（新增） | `build-appimage.sh`、`build-deb.sh`、`control`、`postinst` | 新增 | 制作内置 Qt 6.10+ 与 3rdparty `.so` 的 AppImage，及符合 Debian Policy 的 `.deb` 包（含 `.desktop` 与 MIME 注册钩子） |
| `packaging/harmony/*`（新增） | `build-hap.sh`、`hvigorw`、`hap-sign-tool` | 新增 | 拷贝交叉编译 `.so` 至 `harmony/entry/libs/arm64-v8a/`，构建并签名 `.hap` |
| `scripts/make-release.py` & `scripts/verify-release.py` | `latest.json` 生成、跨平台验签 | 新增 / 配合 | 负责多平台合并清单、OpenSSL CMS `.p7s` 签名生成与全产物完整性/大小上限/签名校验；同步兼容 Windows `make-release.ps1` |
| `scripts/verify-translations.ps1` & `scripts/ci-*.sh` | `pwsh` 跨平台翻译门禁 | 复核 / 新增 | 在 Linux/macOS CI 中使用 `pwsh ./scripts/verify-translations.ps1` 校验 `januspic_en_US.ts`，确保四端零新增未译中文 |
| `licenses/multimedia/runtime-manifest.json` & `LICENSING.md` | 运行时第三方清单与 GPLv3 随包源码机制 | 扩展 | 补充 macOS/Linux FFmpeg 及核心编解码动态库哈希清单；发版附带对应版本源码归档链接满足 GPL-3.0-or-later 义务 |

---

## 3. 实施细节

### 3.1 Windows 零退化基线守护

在任何 CI 与发版改造中，Windows 既有链路作为生产黄金基线**保持完全独立且无破坏**：
- 保留 `.github/workflows/ci.yml` 中的 `windows` job（`windows-2022`、`ci-vs-x64`、`QT_QPA_PLATFORM=offscreen`、`QT_QPA_FONTDIR=$WINDIR\Fonts`、`test-installer-lifecycle.ps1`）。
- 保留 `.github/workflows/release.yml` 中的 `windows-release`（`[self-hosted, Windows, X64, januspic-release]`、`JANUS_3RDPARTY_DIR`、`signtool.exe` Authenticode、`JanusPic.iss` / `JanusPic.Shell.iss`）。
- 保留 `scripts/collect-coverage.ps1` 对 `OpenCppCoverage.exe` ≥ 50.0% 行覆盖率门禁与 `WindowsExecutableResources` 测试项。

### 3.2 各目标平台打包、依赖闭环与签名流水线

1. **macOS 打包与公证流程 (`packaging/macos/build-dmg.sh`)**：
   - **依赖闭环**：编译输出 `JanusPic.app` 后，执行 `macdeployqt JanusPic.app -no-strip` 自动拷贝 `Qt6*.framework` 与 Qt 插件（`platforms/libqcocoa.dylib`、`imageformats`、`multimedia`、`sqldrivers`、`tls`）；随后将 `JanusAiWorker` 置于 `Contents/Helpers/JanusAiWorker`，将 `libonnxruntime.dylib` 与第三方动态库（`libtiff`, `libraw`, `libheif`, `libjxl`, `libarchive`, `libexif`）拷贝至 `Contents/Frameworks/`，将 28 个插件 `.dylib` 及 `plugin.json` 置入 `Contents/PlugIns/plugins/<id>/`。
   - **RPATH 清洗**：使用脚本遍历全部 Mach-O 二进制，验证 `otool -L` 不包含 `/opt/homebrew/`、`/usr/local/` 或构建机绝对路径，全部以 `install_name_tool` 修正为 `@rpath/...` / `@loader_path/../Frameworks/...`。
   - **分层签名与公证**：
     1. 由内向外签名所有 `.dylib`、Qt Frameworks、`Contents/Helpers/JanusAiWorker`（携带对应 entitlements），再对 `JanusPic.app` 主体签名（`codesign --force --options runtime --timestamp --entitlements entitlements.plist --sign "$APPLE_DEVELOPER_ID_APP"`）。
     2. 打包为 `JanusPic-<ver>-darwin-<arch>.dmg`（含 Applications 快捷方式符号链接）与自更新用 `JanusPic-<ver>-darwin-<arch>.app.zip`。
     3. 对 `.dmg` 执行 `codesign` 后调用 `xcrun notarytool submit --wait` 提交 Apple 公证并执行 `xcrun stapler staple`，最终生成 `.p7s` CMS 分离签名供自更新校验。

2. **Ubuntu Linux 打包流程 (`packaging/linux/build-appimage.sh` & `build-deb.sh`)**：
   - **AppImage（通用发行版免安装包）**：
     - 组织标准 `AppDir`（`usr/bin/JanusPic`、`usr/bin/JanusAiWorker`、`usr/lib/*.so`、`usr/bin/plugins/<id>/<shortid>.so`、`usr/share/applications/com.janus.JanusPic.desktop`、`usr/share/mime/packages/januspic-mime.xml`、`usr/share/icons/hicolor/...`）。
     - 使用 `linuxdeploy` + `linuxdeploy-plugin-qt`（注入 Qt 6.10.1 全部运行时、FFmpeg 运行库与非系统 3rdparty `.so`），产出 `JanusPic-<ver>-linux-x86_64.AppImage`（附带 `.zsync` 增量更新索引与 CMS `.p7s` / GPG 签名）。
   - **`.deb`（Ubuntu 24.04 原生包）**：
     - 构建安装目录遵循 FHS：主程序与 Worker 安装于 `/usr/lib/januspic/`（符号链接 `/usr/bin/januspic`），共享库与插件安装于 `/usr/lib/januspic/plugins/`，桌面与 MIME 元数据安装于 `/usr/share/applications/` 与 `/usr/share/mime/packages/`。
     - `DEBIAN/postinst` 脚本执行 `update-desktop-database`、`update-mime-database /usr/share/mime` 与 `gtk-update-icon-cache`；`DEBIAN/control` 精确声明最低运行时依赖或按系统 Qt 6.4 无 RHI 基线构建，通过 `lintian` 基础检查与干净 Ubuntu 容器安装/卸载生命周期测试。

3. **鸿蒙桌面端打包流程 (`packaging/harmony/build-hap.sh`)**：
   - 依据 `S11` 配置先运行 OHOS CMake 交叉编译产出 `libjanus_napi.so`、`libjanus-core.so`、`libjanus-base.so`、`libjanus-plugin-sdk.so`、`libjanus-ai.so`、28 个纯算法插件 `.so` 及预构建 `libonnxruntime.so`，统一 strip 调试符号（另行归档 `debug-symbols` 供崩溃符号化）后复制至 `harmony/entry/libs/arm64-v8a/`。
   - 拷贝 `theme-tokens.json`、`januspic_en_US.qm` 与插件 `plugin.json` 清单至 `harmony/entry/src/main/resources/rawfile/`。
   - 调用 `hvigorw assembleHap --mode module -p product=default -p buildMode=release --no-daemon` 生成未签名 HAP，再使用 `hap-sign-tool.jar`（注入 Secrets 中的发布 `.p12`、`Release.p7b` Profile 与 `.cer` 证书）输出最终已签名 `JanusPic-<ver>-harmony-arm64.hap`。

### 3.3 多平台更新清单 (`latest.json`) 与校验门禁

升级 `latest.json` 生成逻辑，保持 `schema: 1` 老客户端向后兼容（仍保留 `windows-x64-installer`、`windows-x64-portable` 顶层 key 结构，或以 `schema: 2` 向下兼容字段格式发布）：
```json
{
  "schema": 1,
  "version": "2.1.0",
  "publishedAt": "2027-01-15T12:00:00Z",
  "releaseNotesUrl": "https://github.com/mrQzs/JanusPic/releases/tag/v2.1.0",
  "artifacts": {
    "windows-x64-installer": { "url": "...", "sha256": "...", "size": 0, "signature": "authenticode" },
    "windows-x64-portable":  { "url": "...", "sha256": "...", "size": 0, "signature": "cms-detached" },
    "darwin-arm64-dmg":      { "url": "...", "sha256": "...", "size": 0, "signature": "apple-notarized+cms-detached" },
    "darwin-arm64-zip":      { "url": "...", "sha256": "...", "size": 0, "signature": "apple-notarized+cms-detached" },
    "darwin-x64-dmg":        { "url": "...", "sha256": "...", "size": 0, "signature": "apple-notarized+cms-detached" },
    "linux-x64-appimage":    { "url": "...", "sha256": "...", "size": 0, "signature": "cms-detached" },
    "linux-x64-deb":         { "url": "...", "sha256": "...", "size": 0, "signature": "cms-detached" },
    "harmony-arm64-hap":     { "url": "...", "sha256": "...", "size": 0, "signature": "ohos-hap+cms-detached" }
  }
}
```
- **跨平台聚合验签 (`scripts/make-release.py` & `scripts/verify-release.py`)**：
  - 在 `release.yml` 的聚合阶段 `publish-release` 中下载四端各自构建并原生签名的安装包 artifact，统一计算 `SHA256SUMS.txt`、检查所有平台单包尺寸阈值（如 ≤ 512 MiB）、使用统一的 OpenSSL CMS 私钥为所有安装包、`latest.json` 及 `SHA256SUMS.txt` 生成 `.p7s` 分离签名（供 `UpdateInstaller` 跨平台复用与 `S08` 同源信任根校验），并通过 `verify-release.py` 强制全数校验通过后再创建 GitHub Release；同时随 Release 归档对应 tag 完整源代码包并更新 `licenses/multimedia/runtime-manifest.json` 覆盖全平台多媒体运行库，严格履行 `LICENSING.md` GPLv3 开源合规义务。

### 3.4 多平台 CI/CD 流水线矩阵 (`.github/workflows/`)

1. **`ci.yml`（每次 Push / PR 必跑门禁）**：
   - `dependency-boundaries` (`ubuntu-24.04`)：保留 `unittest` 与 `check-dependencies.py`，新增 `pwsh ./scripts/verify-translations.ps1`（利用 Ubuntu runner 预装的 PowerShell Core 直接复用权威翻译校验脚本，拦截任何遗漏译文或未翻译中文 `QStringLiteral`）。
   - `windows` (`windows-2022`)：完全保留既有流程与 `test-installer-lifecycle.ps1`。
   - `macos` (`macos-14` Apple Silicon)：通过 `jurplel/install-qt-action` 安装 Qt 6.10+ (`clang_64` + `qtimageformats qtmultimedia qtshadertools`)，配置 `macos-arm64-release`，编译全量目标，执行 `janus_update_translations` + `git diff --exit-code -- translations/januspic_en_US.ts`，运行 `ctest --output-on-failure`（`QT_QPA_PLATFORM=offscreen`）及 Cocoa/Metal 核心冒烟测试。
   - `linux` (`ubuntu-24.04`)：安装 Qt 6.10+ (`linux_gcc_64`) 与基础系统开发库（`libgl1-mesa-dev`, `libvulkan-dev`, `libcups2-dev`, `libdbus-1-dev`），配置 `linux-x64-release` 与无 RHI 降级基线检查，运行 `ctest`（`QT_QPA_PLATFORM=offscreen` + `xvfb-run` 烟测）。
   - `harmonyos` (`ubuntu-24.04` 容器镜像预置 OHOS SDK/NDK + 无头 QtCore/QtGui 缓存)：执行 `scripts/ci-ohos.sh` 交叉编译无头核心与 `libjanus_napi.so` + `hvigorw` 静态检查与未签名调试 `.hap` 构建，验证跨平台分支永不腐烂。

2. **`nightly.yml`（每日全量第三方库与覆盖率门禁）**：
   - `preflight` (`ubuntu-24.04`)：延续 tiny ONNX 夹具与脚本自检。
   - `windows-full-thirdparty`：保留 self-hosted Windows 全量第三方解码器测试与 `OpenCppCoverage` ≥ 50.0% 门禁。
   - 新增 `linux-full-thirdparty` & `macos-full-thirdparty`：启用 `JANUS_ENABLE_THIRDPARTY=ON`（链接全部 `libtiff`, `LibRaw`, `libheif`, `libjxl`, `libarchive`, `libexif`, `libjpeg-turbo`），运行全部格式套件、AI 夹具测试与 `llvm-cov`/`gcovr` 覆盖率采集，输出统一 `cobertura.xml` 并强制全端行覆盖率 ≥ 50.0%（核心层 `base`/`core`/`plugin-sdk` 目标 ≥ 60.0%）。

3. **`release.yml`（`v*.*.*` Tag 四端联合发版）**：
   - 保持“版本号与 Tag 精确匹配校验”前置门控；并行调度 `windows-release`、`macos-release`、`linux-release`、`harmony-release` 四个构建签名 job；全部通过后由 `publish-release` 汇合验证 `latest.json`、`SHA256SUMS.txt` 与全部签名文件并一次性原子发布 Release。

---

## 4. 验证方式

1. **端到端 CI 矩阵演练（Dry-Run & Pre-Release Tag）**：
   - 在分支提交后验证 `.github/workflows/ci.yml` 五大 job（`dependency-boundaries`、`windows`、`macos`、`linux`、`harmonyos`）全绿通过，无 `januspic_en_US.ts` 漂移。
   - 触发一次 `workflow_dispatch` 运行 `nightly.yml`，核对 Windows / Linux / macOS 三端全量第三方解码测试通过且 `cobertura.xml` 覆盖率均达标（≥ 50.0%）。
2. **四端安装包洁净环境安装与启动验收**：
   - **Windows**：`test-installer-lifecycle.ps1` 验证安装、关联、升级、卸载清理零退化。
   - **macOS**：在干净非开发机 macOS（arm64 & Intel）挂载 `.dmg` 拖入 `/Applications`，验证 Gatekeeper (`spctl -a -t exec -vv`) 放行、双击图像 `QFileOpenEvent` 打开、Metal 画布与插件加载正常。
   - **Ubuntu Linux**：在纯净 Ubuntu 24.04 Wayland 虚拟机上分别运行 `.AppImage` 与 `sudo apt install ./januspic_*.deb`，验证 MIME 图标关联、桌面启动、Vulkan/OpenGL 看图与卸载清理无残留。
   - **鸿蒙桌面端**：通过 `hdc install JanusPic-*-harmony-arm64.hap` 安装到测试机，验证系统桌面图标、文件关联唤起、`<XComponent>` 看图渲染与 28 个内置功能正常。
3. **`latest.json` 与自更新链路校验**：
   - 执行 `python -B scripts/verify-release.py --release-dir ./dist --expected-version <ver>`，确认全部 8 类产物 SHA-256、字节大小、CMS `.p7s` 签名与向后兼容字段校验全数通过。

---

## 5. 回滚方案

1. **分端独立发布与降级剔除**：
   - `release.yml` 各平台 job 相互解耦；若某一端（如鸿蒙签名证书过期或 macOS 公证服务临时中断）阻塞发版，可通过工作流输入参数开关（`enable_macos` / `enable_linux` / `enable_harmony`）临时降级发布已就绪平台，**绝不阻塞 Windows 生产发版**。
2. **`latest.json` 清单回滚**：
   - 若发版后发现某一平台包存在严重线上缺陷，可直接从 GitHub Release 下架该单端资产并重新签名发布仅移除该平台 key 的 `latest.json`，已部署客户端在校验失败或缺失当前平台 key 时安全保持当前版本不升级，不会跨平台误下载。
3. **CI 门禁灰度回退**：
   - 若新增的某个非 Windows CI job 因外部 Runner/SDK 镜像波动影响主干合并，可临时将其设为 `continue-on-error`（仅限临时排障窗口）或单独隔离到 `nightly.yml` 修复，Windows 既有 `ci-windows.ps1` 门禁始终保持强制阻断。
