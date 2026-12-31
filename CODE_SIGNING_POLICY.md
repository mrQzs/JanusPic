# Code Signing Policy

Free code signing on Windows provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

## 1. Purpose & Status

JanusPic Windows release binaries and installers are signed using an Authenticode certificate issued by the **SignPath Foundation** so users can verify that every official download originates directly from the public open-source repository (`https://github.com/mrQzs/JanusPic`) without tampering.

*(Note: During initial onboarding before the first SignPath-signed tag is cut, historical Windows releases may carry unsigned or transitional artifacts; once active, Windows Explorer Digital Signatures displays **SignPath Foundation** as the verified signer.)*

## 2. Team Roles

- **Committers and Reviewers:** [`@mrQzs`](https://github.com/mrQzs) — Reviews and merges all source code changes and pull requests in `mrQzs/JanusPic`.
- **Approvers:** [`@mrQzs`](https://github.com/mrQzs) — Reviews build provenance and approves official release signing requests in SignPath.
- **Multi-Factor Authentication:** Two-Factor Authentication (2FA) is enforced on all GitHub and SignPath maintainer accounts.

## 3. Build Provenance & Scope

- **100% Open-Source Provenance:** All signed Windows artifacts (`JanusPic-<version>-windows-x64-setup.exe`, `JanusPic.exe`, `JanusAiWorker.exe`, `JanusPicThumbnailProvider.dll`, and built-in `janus-*.dll` / plugin `.dll` modules) are compiled strictly from tagged commits in [`mrQzs/JanusPic`](https://github.com/mrQzs/JanusPic) on GitHub-hosted `windows-latest` runners via GitHub Actions.
- **No Proprietary Code:** This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it (see [PRIVACY.md](PRIVACY.md)). All project source code is distributed under open-source licenses ([Apache-2.0](LICENSE) and [GPL-3.0-or-later](LICENSING.md) for the combined distribution).
- **Exclusions:** Locally compiled developer builds are never submitted for SignPath Foundation signing.

## 4. Verifying Downloads

1. **Authenticode Digital Signature (Windows):**
   ```powershell
   Get-AuthenticodeSignature .\JanusPic-*-windows-x64-setup.exe | Format-List Status, SignerCertificate
   ```
2. **SHA-256 Checksum:**
   Compare the output of `Get-FileHash .\JanusPic-* -Algorithm SHA256` against the `SHA256SUMS.txt` file published on [GitHub Releases](https://github.com/mrQzs/JanusPic/releases) and [https://januspic.com/download/](https://januspic.com/download/).

---

## 代码签名策略（中文摘要）

Windows 平台免费代码签名服务由 [SignPath.io](https://about.signpath.io/) 提供，数字证书由 [SignPath Foundation](https://signpath.org/) 颁发。

- **构建溯源**：所有经 SignPath Foundation 签名的 Windows 安装包与二进制模块均严格由 GitHub 官方托管 Runner（GitHub Actions）从公开仓库 [`mrQzs/JanusPic`](https://github.com/mrQzs/JanusPic) 的版本标签源码自动编译产出，绝不对本地私有编译产物签名。
- **角色权限**：代码提交审阅者（Committers/Reviewers）与发布签名审批者（Approvers）均为 [`@mrQzs`](https://github.com/mrQzs)，全账号强制启用双因素认证（2FA）。
- **开源与隐私承诺**：本软件全部源码遵循开源许可证（[Apache-2.0](LICENSE) 与组合发行版 [GPL-3.0-or-later](LICENSING.md)），未经用户或操作者明确许可绝不向外部网络传输任何个人图像或隐私数据（详见 [PRIVACY.md](PRIVACY.md)）。
