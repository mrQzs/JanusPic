# Privacy Policy

**Effective Date:** December 31, 2026  
**Project:** JanusPic (`https://januspic.com` · `https://github.com/mrQzs/JanusPic`)

JanusPic is an open-source, local-first desktop image viewer, screenshot studio, and image workbench. **We do not collect, store, sell, or transmit your personal data, images, screenshots, clipboard contents, or usage telemetry.**

## 1. Desktop Application Privacy (100% Local Processing)

This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

- **Zero Telemetry & Zero Analytics:** JanusPic contains no analytics SDKs, no crash-upload cloud beacons, no advertising identifiers, and no user behavior tracking. Crash dumps (when generated locally) remain strictly on your local disk unless you manually attach them to a bug report.
- **100% Offline Image, Screenshot, OCR & AI Processing:**
  - Opening, viewing, editing, and converting images occur entirely in local memory and on your local GPU/CPU.
  - Screen capture, lossless JPEG XL (`.jxl`) screenshot archiving, vector annotations, and full-text OCR / QR indexing (`Windows.Media.Ocr` on Windows, `Apple Vision` on macOS) run 100% offline on your device using local SQLite FTS5 storage.
  - Local AI tools (background matting, super-resolution, inpainting) execute strictly offline inside an isolated local worker process (`JanusAiWorker`) on your CPU/NPU. Your images never leave your computer.
- **Explicit, User-Controllable Network Requests:** JanusPic initiates outbound HTTPS connections **only** in the following transparent scenarios:
  1. **Update Checks (User-Togglable):** When *"Check for updates on launch"* (`update/checkOnLaunch`) or silent update staging (`update/silentAutoStage`) is enabled in **Settings → About / Updates**, JanusPic fetches the static `latest.json` manifest (and, if an update is available, the cryptographically verified release archive) over HTTPS from `https://github.com/mrQzs/JanusPic/releases/`. You can disable automatic update checks at any time in Settings.
  2. **On-Demand Open AI Model Download:** AI neural network weights (such as MODNet, BiRefNet Lite, Real-ESRGAN, and LaMa) are not bundled in the installer to keep downloads compact. Only when you explicitly click **Download** on an AI model in the AI Models dialog does JanusPic download the model weights over HTTPS and verify their pinned SHA-256 digest.
  3. **Opening Remote Image URLs:** Only when you explicitly paste or pass an `https://` image URL to open.

## 2. Website Privacy (`https://januspic.com`)

- **No Cookies or Third-Party Trackers:** `januspic.com` is a static website served with strict Content-Security-Policy (`default-src 'self'`). It uses zero tracking cookies, zero third-party analytics scripts, and zero external font/CDN trackers. Theme and language preferences (`januspic_theme`, `januspic_lang`) are stored solely in your browser's local `localStorage`.
- **Standard Web Server Logs:** Like any standard HTTP server, Nginx temporarily processes standard request metadata (IP address, request path, user-agent, timestamp) solely for security, TLS delivery, and abuse prevention, without profiling individual visitors.

## 3. Contact

For privacy or security questions, please open an issue on [`https://github.com/mrQzs/JanusPic/issues`](https://github.com/mrQzs/JanusPic/issues).

---

## 隐私政策（中文版）

JanusPic（双映）是一款本地优先的纯开源桌面看图、截屏与图像处理软件。**我们不收集、不存储、不上传您的任何图片、截图、剪贴板内容、OCR 识别文本或使用行为遥测数据。**

1. **桌面客户端 100% 本地离线处理**：所有图片解码、16-bit 调色、屏幕截图、JXL 截屏仓库、离线 OCR 全文检索（SQLite FTS5）以及本地 AI 推理（抠图、超分、智能消除）均完全在您的本机硬件与隔离沙箱子进程内完成，无任何后台静默数据上报。
2. **仅有的透明可控联网行为**：
   - **版本更新检查（可随时关闭）**：仅从官方开源仓库 `https://github.com/mrQzs/JanusPic/releases/` 通过 HTTPS 拉取静态 `latest.json` 及经 SHA-256 / 数字签名校验的更新包；您可在「设置」中随时一键关闭启动检查与无感自动更新。
   - **按需下载本地 AI 模型**：仅当您在 AI 模型管理器中主动点击下载对应模型时，按内置固定的 SHA-256 摘要拉取模型权重文件至本地。
   - **主动打开网络图片链接**：仅当您手动输入外部图片 URL 时按需请求该图片。
3. **官方网站零追踪**：`januspic.com` 不使用任何第三方统计脚本、广告 Cookie 或跨站追踪器，仅在浏览器本地 `localStorage` 记住您切换的明暗主题与中英文偏好。
