(function () {
  "use strict";

  var SHA256_FULL = "821ceaee1057385d17a272b27bbbf49b54bed2e2a64647aad106831f7042148d";
  var DL_PACKAGES = {
    "win-x64": {
      id: "win-x64",
      file: "JanusPic-1.2.1-windows-x64-setup.exe",
      directHref: "/downloads/JanusPic-1.2.1-windows-x64-setup.exe",
      ghHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-windows-x64-setup.exe",
      sha: "821ceaee1057385d17a272b27bbbf49b54bed2e2a64647aad106831f7042148d",
      shaTwoLine: "821ceaee1057385d17a272b27bbbf49b\n54bed2e2a64647aad106831f7042148d",
      shaShort: "821ceaee…7042148d",
      altFile: "JanusPic-1.2.1-portable-x64.zip",
      altDirectHref: "/downloads/JanusPic-1.2.1-portable-x64.zip",
      altGhHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-portable-x64.zip",
      altShaTwoLine: "cce05c25ec64b7c4d90e7eff31b7dfca\nde6ce9cbd66e85b8359781f3331ab08b",
      verifyCmd1: "Get-FileHash .\\JanusPic-1.2.1-windows-x64-setup.exe -Algorithm SHA256",
      verifyCmd2: "Get-FileHash .\\JanusPic-1.2.1-portable-x64.zip -Algorithm SHA256",
      cliCmd: "JanusPic.exe [--tray-start] [-f|--fullscreen] [-s|--slideshow] [path...]",
      zh: {
        announce: "已切换至 Windows 10 / 11 (x64) v1.2.1 安装包与绿色便携包",
        chipOs: "Windows 10 / 11 (64-bit x64 · 无框 WGC + 托盘常驻瞬截 + D3D11 RGBA16F)",
        chipSize: "安装包 51.9 MB (.exe) · 绿色包 63.9 MB (.zip)",
        c1Desc: "由 JanusPic.com 官方服务器直出 v1.2.1 Windows 安装包（免 UAC 管理员提权，支持开机托盘静默自启、格式关联与资源管理器右键）与绿色便携包——默认关窗退居托盘秒级截屏，彻底根除 Win11 WGC 黄色录屏边框。",
        c1T1: "安装包 JanusPic-1.2.1-windows-x64-setup.exe（54,453,436 字节）· 绿色包 JanusPic-1.2.1-portable-x64.zip（66,977,893 字节）",
        c1T2: "默认托盘零帧缓存常驻瞬截、Win11 WGC 无黄框捕获、JXL 截屏仓库、SIMD 长截图、离线 OCR 全文索引与后台无感升级",
        c1T3: "原始发布包零二次重打包，字节级匹配 SHA-256 印鉴",
        c1Cta: "官网直连下载 Windows 安装版 (.exe · 51.9 MB)",
        c1AltCta: "官网直连下载 Windows 绿色便携版 (.zip · 63.9 MB)",
        c2Cta: "GitHub Release 下载 Windows 安装版 (.exe)",
        c2AltCta: "GitHub Release 下载 Windows 绿色版 (.zip)",
        verifyLbl: "PowerShell 校验命令（安装包 / 绿色包）",
        q1T: "安装版开机常驻或绿色版解压即用",
        q1D: "安装版免 UAC 写入用户目录，支持开机静默驻留托盘随时按热键截屏；绿色版解压即用，点击 × 默认退居托盘零内存待命。",
        q2T: "类 Chrome 后台无感静默升级",
        q2D: "安装版与绿色版均默认开启后台静默预下载与 SHA-256 校验，退出软件时自动完成事务热替换并完整保留 data/ 与自启偏好。",
        q3T: "无框瞬截、置顶贴图与 60 秒热驻 AI",
        q3D: "支持无黄框区域/窗口合一截屏、跨驻留置顶贴图、SIMD 长截图与 FTS5 离线全文秒搜；AI 沙箱热驻 60 秒闲置净退。"
      },
      en: {
        announce: "Selected Windows 10 / 11 (x64) v1.2.1 Installer EXE & Portable ZIP",
        chipOs: "Windows 10 / 11 (64-bit x64 · Borderless WGC + Tray Residency + D3D11 RGBA16F)",
        chipSize: "51.9 MB Installer (.exe) · 63.9 MB Portable (.zip)",
        c1Desc: "Stream both the v1.2.1 per-user Windows Installer (.exe, zero UAC elevation, optional tray autostart & Explorer integration) and Portable Archive (.zip)—with default close-to-tray instant capture and zero Win11 WGC yellow border.",
        c1T1: "JanusPic-1.2.1-windows-x64-setup.exe (54,453,436 B) · JanusPic-1.2.1-portable-x64.zip (66,977,893 B)",
        c1T2: "Zero-cache tray residency, borderless WGC capture, JXL Screenshot Suite, SIMD scroll capture, offline FTS5 OCR & silent OTA",
        c1T3: "Bit-for-bit identical to the cryptographic SHA-256 seals",
        c1Cta: "Direct Download Windows Installer (.exe · 51.9 MB)",
        c1AltCta: "Direct Download Windows Portable (.zip · 63.9 MB)",
        c2Cta: "GitHub Release · Windows Installer (.exe)",
        c2AltCta: "GitHub Release · Windows Portable (.zip)",
        verifyLbl: "PowerShell SHA-256 Verification (Installer & Portable)",
        q1T: "Per-User Tray Autostart or Portable ZIP",
        q1D: "Run setup.exe with zero UAC prompt for optional boot tray residency, or unzip portable-x64.zip anywhere—closing minimizes to tray by default.",
        q2T: "Chrome-Style Seamless Auto-Update",
        q2D: "Both installer and portable builds stage and verify updates silently in the background and swap atomically on exit while preserving data/ settings.",
        q3T: "Borderless Capture, Persistent Pins & Local AI",
        q3D: "Includes borderless region/window capture, tray-persistent PinWindows, SIMD scroll stitching, and offline FTS5 OCR search."
      }
    },
    "mac-arm64": {
      id: "mac-arm64",
      file: "JanusPic-1.2.1-darwin-arm64.dmg",
      directHref: "/downloads/JanusPic-1.2.1-darwin-arm64.dmg",
      ghHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-darwin-arm64.dmg",
      sha: "c2566507b90512363c28fd0cdc0dae4d6031b22f7fc95d2876334ff34c002228",
      shaTwoLine: "c2566507b90512363c28fd0cdc0dae4d\n6031b22f7fc95d2876334ff34c002228",
      shaShort: "c2566507…4c002228",
      altFile: "JanusPic-1.2.1-darwin-arm64.app.zip",
      altDirectHref: "/downloads/JanusPic-1.2.1-darwin-arm64.app.zip",
      altGhHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-darwin-arm64.app.zip",
      altShaTwoLine: "3a68cdabe91661a97dcede089bef6277\nf2fee4ebd0b263e294cbe5b3c86fcbc1",
      verifyCmd1: "shasum -a 256 JanusPic-1.2.1-darwin-arm64.dmg JanusPic-1.2.1-darwin-arm64.app.zip",
      verifyCmd2: "codesign --verify --deep --strict -vv /Applications/JanusPic.app",
      cliCmd: "/Applications/JanusPic.app/Contents/MacOS/JanusPic [--tray-start] [-f|--fullscreen] [-s|--slideshow] [path...]",
      zh: {
        announce: "已切换至 macOS Apple Silicon (arm64) v1.2.1 签名 DMG 与免装 .app.zip",
        chipOs: "macOS 13.0+ (Apple Silicon · SCK 16-bit + 菜单栏常驻瞬截 + Metal RGBA16F UMA)",
        chipSize: "DMG 55.6 MB · 便携/无感升级包 54.0 MB (.app.zip)",
        c1Desc: "由 JanusPic.com 官方服务器直出 Apple Silicon v1.2.1 旗舰版——默认关窗驻留顶部菜单栏随时响应全局截屏、置顶贴图跨驻留存活，搭载 ScreenCaptureKit 16-bit 截屏、NEON 长截图、Apple Vision 离线 OCR 与退出原子热升级。",
        c1T1: "DMG 映像 JanusPic-1.2.1-darwin-arm64.dmg（58,330,973 字节）· 应用包 JanusPic-1.2.1-darwin-arm64.app.zip（56,674,038 字节）",
        c1T2: "菜单栏零缓存常驻 + SCK 16-bit 智能截屏 + Apple Vision FTS5 全文秒搜 + Metal RGBA16F UMA 3D-LUT + 退出原子无感升级",
        c1T3: "Apple Developer ID Application (BD39TQXG8W) 证书、Apple 时间戳与强化运行时签名",
        c1Cta: "官网直连下载 Apple Silicon 安装映像 (.dmg · 55.6 MB)",
        c1AltCta: "官网直连下载 Apple Silicon 免装应用包 (.app.zip · 54.0 MB)",
        c2Cta: "GitHub Release 下载 Apple Silicon (.dmg)",
        c2AltCta: "GitHub Release 下载 Apple Silicon (.app.zip)",
        verifyLbl: "macOS 终端校验与 Developer ID 签名核验",
        q1T: "挂载 DMG 拖入应用或解压 .app.zip",
        q1D: "双击打开 .dmg 将 JanusPic.app 拖入 /Applications（或解压 .app.zip），点击关闭默认退居菜单栏 Accessory 常驻模式。",
        q2T: "类 Sparkle 签名强校验无感静默升级",
        q2D: "后台自动拉取签名 .app.zip，经 SecStaticCodeCheckValidity 严格校验 Developer ID (Team BD39TQXG8W) 嵌套签名后，在应用退出瞬间同卷原子热替换。",
        q3T: "Apple Vision 离线 OCR + CoreML ANE",
        q3D: "截屏仓库自动懒加载 Apple Vision 提取跨接缝中英文建立 FTS5 全文索引；本地 AI 热驻 60 秒调度 16 核 ANE + GPU 极速响应。"
      },
      en: {
        announce: "Selected macOS Apple Silicon (arm64) v1.2.1 Signed DMG & .app.zip",
        chipOs: "macOS 13.0+ (Apple Silicon · SCK 16-bit + Menu Bar Residency + Metal RGBA16F UMA)",
        chipSize: "55.6 MB DMG · 54.0 MB Signed Bundle (.app.zip)",
        c1Desc: "Stream the flagship Apple Silicon v1.2.1 builds—featuring default menu-bar residency for instant global screenshots, persistent PinWindows, ScreenCaptureKit 16-bit capture, NEON scroll stitching, Apple Vision FTS5 OCR, and Developer ID verified seamless auto-updates.",
        c1T1: "JanusPic-1.2.1-darwin-arm64.dmg (58,330,973 B) · JanusPic-1.2.1-darwin-arm64.app.zip (56,674,038 B)",
        c1T2: "Menu-bar zero-cache residency + SCK 16-bit Smart Capture + Apple Vision FTS5 OCR + Metal RGBA16F UMA + Atomic OTA",
        c1T3: "Signed with Apple Developer ID Application (BD39TQXG8W), Apple Timestamp & Hardened Runtime",
        c1Cta: "Direct Download Apple Silicon Disk Image (.dmg · 55.6 MB)",
        c1AltCta: "Direct Download Apple Silicon App Bundle (.app.zip · 54.0 MB)",
        c2Cta: "GitHub Release · Apple Silicon (.dmg)",
        c2AltCta: "GitHub Release · Apple Silicon (.app.zip)",
        verifyLbl: "macOS Terminal & Developer ID Signature Verification",
        q1T: "Mount DMG or Unpack .app.zip",
        q1D: "Drag JanusPic.app from the .dmg into /Applications (or extract .app.zip); closing hides into the macOS menu bar by default.",
        q2T: "Sparkle-Style Verified Seamless Auto-Update",
        q2D: "Stages signed .app.zip updates in background, verifies nested Developer ID (Team BD39TQXG8W) via SecStaticCodeCheckValidity, and swaps atomically on quit.",
        q3T: "Apple Vision FTS5 OCR & Warm CoreML ANE",
        q3D: "Screenshot Library lazily indexes text via Apple Vision into SQLite FTS5; local AI caches .mlmodelc graphs across the 16-core ANE + GPU."
      }
    },
    "mac-x64": {
      id: "mac-x64",
      file: "JanusPic-1.2.1-darwin-x64.dmg",
      directHref: "/downloads/JanusPic-1.2.1-darwin-x64.dmg",
      ghHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-darwin-x64.dmg",
      sha: "36e4fc2be73cfc472dfd75793a2c852a2c9a40fe715c6871e90ca656d519ea23",
      shaTwoLine: "36e4fc2be73cfc472dfd75793a2c852a\n2c9a40fe715c6871e90ca656d519ea23",
      shaShort: "36e4fc2b…d519ea23",
      altFile: "JanusPic-1.2.1-darwin-x64.app.zip",
      altDirectHref: "/downloads/JanusPic-1.2.1-darwin-x64.app.zip",
      altGhHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.2.1/JanusPic-1.2.1-darwin-x64.app.zip",
      altShaTwoLine: "c2f5df7e9b4f310fa18686f68ca23a95\n0a0e24282a406d907beafff997fd6241",
      verifyCmd1: "shasum -a 256 JanusPic-1.2.1-darwin-x64.dmg JanusPic-1.2.1-darwin-x64.app.zip",
      verifyCmd2: "codesign --verify --deep --strict -vv /Applications/JanusPic.app",
      cliCmd: "/Applications/JanusPic.app/Contents/MacOS/JanusPic [--tray-start] [-f|--fullscreen] [-s|--slideshow] [path...]",
      zh: {
        announce: "已切换至 macOS Intel (x86_64) v1.2.1 签名 DMG 与免装 .app.zip",
        chipOs: "macOS 13.0+ (Intel x86_64 · SCK 16-bit + 菜单栏常驻瞬截 + Metal RGBA16F + AVX2)",
        chipSize: "DMG 55.8 MB · 便携/无感升级包 54.3 MB (.app.zip)",
        c1Desc: "由 JanusPic.com 官方服务器直出 Intel x86_64 v1.2.1 原生发行版——默认关窗驻留菜单栏随时响应全局快速截屏、置顶贴图跨驻留存活，全面搭载 JXL 截屏工坊、AVX2 滚动长截图、Apple Vision 全文检索与退出原子无感热升级。",
        c1T1: "DMG 映像 JanusPic-1.2.1-darwin-x64.dmg（58,473,714 字节）· 应用包 JanusPic-1.2.1-darwin-x64.app.zip（56,979,250 字节）",
        c1T2: "菜单栏零缓存常驻、M1–M3 JXL 截屏工坊、AVX2+FMA 滚动长截图、Apple Vision 全文检索与退出原子无感升级",
        c1T3: "Apple Developer ID Application (BD39TQXG8W) 证书、Apple 时间戳与强化运行时签名",
        c1Cta: "官网直连下载 macOS Intel 安装映像 (.dmg · 55.8 MB)",
        c1AltCta: "官网直连下载 macOS Intel 免装应用包 (.app.zip · 54.3 MB)",
        c2Cta: "GitHub Release 下载 macOS Intel (.dmg)",
        c2AltCta: "GitHub Release 下载 macOS Intel (.app.zip)",
        verifyLbl: "macOS 终端校验与 Developer ID 签名核验",
        q1T: "挂载 DMG 拖入应用或解压 .app.zip",
        q1D: "双击打开 .dmg 映像将 JanusPic.app 拖入 /Applications（或解压 .app.zip）；关闭主窗默认退居顶部菜单栏待命，移至废纸篓即净退无痕。",
        q2T: "类 Sparkle 签名强校验无感静默升级",
        q2D: "后台自动拉取签名 .app.zip，经 SecStaticCodeCheckValidity 严格校验 Developer ID (Team BD39TQXG8W) 嵌套签名后，在退出瞬间同卷双 rename 原子替换。",
        q3T: "JXL 截屏仓库与 60 秒热驻沙箱 AI",
        q3D: "内置统一区域/窗口智能截屏、跨驻留置顶贴图、AVX2 滚动长截图与 Apple Vision 离线全文秒搜；本地 AI 热驻 60 秒闲置自动释放。"
      },
      en: {
        announce: "Selected macOS Intel (x86_64) v1.2.1 Signed DMG & .app.zip",
        chipOs: "macOS 13.0+ (Intel x86_64 · SCK 16-bit + Menu Bar Residency + Metal RGBA16F + AVX2)",
        chipSize: "55.8 MB DMG · 54.3 MB Signed Bundle (.app.zip)",
        c1Desc: "Stream the native Intel x86_64 v1.2.1 builds—featuring default menu-bar residency, persistent PinWindows, M1–M3 JXL Screenshot Suite, AVX2 scroll stitching, Apple Vision offline FTS5 OCR search, and verified seamless auto-updates.",
        c1T1: "JanusPic-1.2.1-darwin-x64.dmg (58,473,714 B) · JanusPic-1.2.1-darwin-x64.app.zip (56,979,250 B)",
        c1T2: "Menu-bar residency, M1–M3 JXL Screenshot Suite, AVX2+FMA scroll stitcher, Apple Vision FTS5 OCR & atomic updater",
        c1T3: "Signed with Apple Developer ID Application (BD39TQXG8W), Apple Timestamp & Hardened Runtime",
        c1Cta: "Direct Download macOS Intel Disk Image (.dmg · 55.8 MB)",
        c1AltCta: "Direct Download macOS Intel App Bundle (.app.zip · 54.3 MB)",
        c2Cta: "GitHub Release · macOS Intel (.dmg)",
        c2AltCta: "GitHub Release · macOS Intel (.app.zip)",
        verifyLbl: "macOS Terminal & Developer ID Signature Verification",
        q1T: "Mount DMG or Unpack .app.zip",
        q1D: "Open the .dmg image and drag JanusPic.app into /Applications (or extract .app.zip); closing minimizes to the menu bar by default.",
        q2T: "Sparkle-Style Verified Seamless Auto-Update",
        q2D: "Stages signed .app.zip updates silently, enforces Developer ID (Team BD39TQXG8W) nested signature validation, and replaces JanusPic.app atomically on exit.",
        q3T: "JXL Capture Vault & 60s Warm Sandboxed AI",
        q3D: "Includes unified region/window capture, persistent PinWindows, AVX2 scroll-stitching, and Apple Vision offline FTS5 search."
      }
    }
  };
  var SILICON_BENCHMARKS = {
    "win-x64": {
      chip: {
        zh: "实测平台：Windows 11 x64 · Core i7-12700K · D3D11 RGBA16F + AVX2+FMA",
        en: "Measured on: Windows 11 x64 · Core i7-12700K · D3D11 RGBA16F + AVX2+FMA"
      },
      announce: {
        zh: "已切换至 Windows x64 (Core i7-12700K · D3D11 + AVX2) v1.1.0 实测基准",
        en: "Switched to Windows x64 (Core i7-12700K · D3D11 + AVX2) v1.1.0 benchmarks"
      },
      rows: [
        { oldMs: "292.5 ms", newMs: "3.50 ms", mult: "83.6×", pct: "1.8%" },
        { oldMs: "6,902.6 ms", newMs: "90.0 ms", mult: "76.7×", pct: "2.4%" },
        { oldMs: "679.8 ms", newMs: "12.63 ms", mult: "53.8×", pct: "3.2%" },
        { oldMs: "861.9 ms", newMs: "42.88 ms", mult: "20.1×", pct: "5.7%" },
        { oldMs: "991.3 ms", newMs: "165.92 ms", mult: "6.0×", pct: "9.7%" }
      ]
    },
    "mac-arm64": {
      chip: {
        zh: "实测平台：macOS Apple Silicon · Apple M6 · Metal RGBA16F UMA + ARM64 NEON",
        en: "Measured on: macOS Apple Silicon · Apple M6 · Metal RGBA16F UMA + ARM64 NEON"
      },
      announce: {
        zh: "已切换至 macOS Apple Silicon (Apple M6 · Metal UMA + NEON) v1.1.0 实测基准",
        en: "Switched to macOS Apple Silicon (Apple M6 · Metal UMA + NEON) v1.1.0 benchmarks"
      },
      rows: [
        { oldMs: "91.4 ms", newMs: "0.50 ms", mult: "182.8×", pct: "8.4%" },
        { oldMs: "406.0 ms", newMs: "34.10 ms", mult: "11.9×", pct: "8.5%" },
        { oldMs: "410.1 ms", newMs: "4.90 ms", mult: "83.7×", pct: "13.7%" },
        { oldMs: "389.3 ms", newMs: "25.28 ms", mult: "15.4×", pct: "26.9%" },
        { oldMs: "268.4 ms", newMs: "64.56 ms", mult: "4.2×", pct: "35.7%" }
      ]
    },
    "mac-x64": {
      chip: {
        zh: "实测平台：macOS 15 Intel · Core i9-8950HK · Metal RGBA16F + 共享 AVX2+FMA",
        en: "Measured on: macOS 15 Intel · Core i9-8950HK · Metal RGBA16F + Shared AVX2+FMA"
      },
      announce: {
        zh: "已切换至 macOS Intel (Core i9-8950HK · Metal + AVX2) v1.1.0 实测基准",
        en: "Switched to macOS Intel (Core i9-8950HK · Metal + AVX2) v1.1.0 benchmarks"
      },
      rows: [
        { oldMs: "359.3 ms", newMs: "3.34 ms", mult: "107.6×", pct: "4.1%" },
        { oldMs: "2,570.8 ms", newMs: "99.28 ms", mult: "25.9×", pct: "6.0%" },
        { oldMs: "890.7 ms", newMs: "13.83 ms", mult: "64.4×", pct: "10.0%" },
        { oldMs: "1,049.2 ms", newMs: "63.59 ms", mult: "16.5×", pct: "19.7%" },
        { oldMs: "786.9 ms", newMs: "204.41 ms", mult: "3.8×", pct: "21.5%" }
      ]
    }
  };
  var CHAPTER_IDS = [
    "ch-prologue",
    "ch-anatomy",
    "ch-diptych",
    "ch-hexad",
    "ch-optics",
    "ch-silicon",
    "ch-constellation",
    "ch-epilogue"
  ];
  var NAV_CHAPTERS = {
    "ch-anatomy": true,
    "ch-diptych": true,
    "ch-hexad": true,
    "ch-optics": true,
    "ch-silicon": true
  };

  var MODES = [
    {
      id: "m1",
      kicker: { zh: "M1 · 默认模式", en: "M1 · Default Mode" },
      title: { zh: "日常看图", en: "Daily Viewing" },
      desc: {
        zh: "安静留白，双击秒开；后台邻帧预读与字节封顶缓存让连续翻页零停顿。",
        en: "Quiet, zero-clutter stage. Async neighbor prefetch and byte-capped LRU cache deliver instant page turns."
      },
      tools: {
        zh: ["打开", "浏览", "属性"],
        en: ["Open", "Browse", "Properties"]
      },
      keys: ["← / →", "Ctrl+0", "F11", "Ctrl+K"],
      hud: {
        res: "4096 × 2731 · 11.2 MP",
        clr: "RGBA64 · 16-bit sRGB · Display ICC",
        hit: "FrameCache 0.025 ms"
      },
      status: {
        zh: "Snow_Peak_Dawn_16bit.tif  ·  4096 × 2731  ·  16-bit sRGB  ·  3 / 128  ·  100%",
        en: "Snow_Peak_Dawn_16bit.tif  ·  4096 × 2731  ·  16-bit sRGB  ·  3 / 128  ·  100%"
      }
    },
    {
      id: "m2",
      kicker: { zh: "M2 · 即拍即发", en: "M2 · Capture & Share" },
      title: { zh: "截图与办公", en: "Capture & Office" },
      desc: {
        zh: "区域/窗口智能合一捕获、SIMD 滚动长截图、11 工具矢量无损二次编辑、PinWindow 置顶贴图与 JXL 截屏仓库离线 OCR 全文秒搜。",
        en: "Unified region/window smart capture, SIMD scroll-stitching, 11-tool re-editable vectors, PinWindow floaters, and JXL vault with offline FTS5 OCR search."
      },
      tools: {
        zh: ["截图", "滚动长截", "截屏仓库", "矢量标注", "置顶贴图", "提取文字"],
        en: ["Capture", "Scroll Stitch", "Shot Vault", "Annotate", "Pin Float", "Extract Text"]
      },
      keys: ["Ctrl+Shift+S", "Ctrl+Alt+O", "Enter / 双击"],
      hud: {
        res: "2560 × 1440 · 3.7 MP",
        clr: "JXL Archive · Re-Editable Vectors",
        hit: "WGC / SCK + FTS5 OCR"
      },
      status: {
        zh: "shot_20261231_002.jxl  ·  2560 × 1440  ·  可二次编辑矢量图层  ·  FTS5 离线全文已索引  ·  100%",
        en: "shot_20261231_002.jxl  ·  2560 × 1440  ·  Re-Editable Vector Layer  ·  Offline FTS5 Indexed  ·  100%"
      }
    },
    {
      id: "m3",
      kicker: { zh: "M3 · 摄影筛选", en: "M3 · Photo Culling" },
      title: { zh: "整理与选片", en: "Organize & Cull" },
      desc: {
        zh: "多图同步缩放平移对比、1–3 联排对比、P/X 采用与淘汰标记及相似重复照片清理。",
        en: "Synchronized multi-image pan/zoom comparison, 1–3 layouts, Pick/Reject flags (P/X), and duplicate cleanup."
      },
      tools: {
        zh: ["浏览", "对比选片", "收藏", "收藏夹", "评分"],
        en: ["Browse", "Compare", "Favorite", "Favorites", "Rate ★"]
      },
      keys: ["1 – 3", "P / X", "F", "F2"],
      hud: {
        res: "6000 × 4000 · 24.0 MP",
        clr: "CR3 Preview · ISO 100 · f/2.8",
        hit: "Compare Sync Active"
      },
      status: {
        zh: "RAW_8842.CR3  ·  6000 × 4000  ·  ISO 100 · f/2.8 · 同步对比  ·  100%",
        en: "RAW_8842.CR3  ·  6000 × 4000  ·  ISO 100 · f/2.8 · Sync Compare  ·  100%"
      }
    },
    {
      id: "m4",
      kicker: { zh: "M4 · 版本化工作台", en: "M4 · Versioned Studio" },
      title: { zh: "修图与创作", en: "Retouch & Create" },
      desc: {
        zh: "13 款编辑插件共用全局撤销链；本地 AI 抠图、Real-ESRGAN 超分与 LaMa 消除在隔离进程运行。",
        en: "13 edit plugins share one versioned Undo/Redo stack; local AI Matting, Upscale, and Inpaint run in Job-isolated workers."
      },
      tools: {
        zh: ["调色", "滤镜", "AI 修图 ▾", "前后对比", "撤销/重做", "安全另存"],
        en: ["Adjust", "Filters", "AI Retouch ▾", "Before/After", "Undo/Redo", "Safe Save"]
      },
      keys: ["Ctrl+Z / Y", "\\", "Ctrl+Alt+C", "Ctrl+S"],
      hud: {
        res: "4500 × 6000 · 27.0 MP",
        clr: "RGBA64 · 16-bit · Display ICC",
        hit: "EditorSession Rev #3"
      },
      status: {
        zh: "Portrait_16bit.tif  ·  4500 × 6000  ·  RGBA64 16-bit  ·  编辑修订 #3  ·  67%",
        en: "Portrait_16bit.tif  ·  4500 × 6000  ·  RGBA64 16-bit  ·  Edit Rev #3  ·  67%"
      }
    },
    {
      id: "m5",
      kicker: { zh: "M5 · 沉浸阅读", en: "M5 · Immersive Reading" },
      title: { zh: "漫画与长图", en: "Manga & Long Strip" },
      desc: {
        zh: "ZIP / CBZ / RAR / 7z 压缩包免解压直读，支持双页仿真拼接、右开左翻与超长条漫自适应宽度。",
        en: "Read ZIP / CBZ / RAR / 7z archives directly without manual extraction, with dual-page spread & RTL binding."
      },
      tools: {
        zh: ["打开书册", "双页阅读", "阅读方向", "封面单页", "页码"],
        en: ["Open Book", "Dual Page", "Direction", "Solo Cover", "Go to Page"]
      },
      keys: ["Space", "D", "C", "F11"],
      hud: {
        res: "3200 × 2260 · Dual Spread",
        clr: "RGBA32 · CBZ Archive Stream",
        hit: "RTL Binding · 42 / 196"
      },
      status: {
        zh: "海港灯塔_Vol04.cbz  ·  双页对开 (右→左)  ·  12–13 / 42 页  ·  适应",
        en: "Vol04.cbz :: 012-013.webp  ·  Dual Spread (RTL)  ·  12–13 / 42  ·  Fit"
      }
    },
    {
      id: "m6",
      kicker: { zh: "M6 · 流水线交付", en: "M6 · Batch Delivery" },
      title: { zh: "批量处理与输出", en: "Batch & Output" },
      desc: {
        zh: "批量缩放/水印/重命名、格式转换、网格拼图与多图合成 PDF，重负载任务内存受控保护。",
        en: "Batch resize/watermark/rename, format conversion, collage builder, and multi-page PDF export with memory guardrails."
      },
      tools: {
        zh: ["浏览", "批量处理", "格式转换", "添加水印", "图片转 PDF", "图片拼接"],
        en: ["Browse", "Batch", "Convert", "Watermark", "To PDF", "Collage"]
      },
      keys: ["Ctrl+Alt+T", "Ctrl+Alt+V", "Ctrl+Alt+D", "Ctrl+Alt+J"],
      hud: {
        res: "64 Files · Batch Queue",
        clr: "Output: WebP / AVIF / PDF",
        hit: "HeavyWorkLimit Guard"
      },
      status: {
        zh: "批处理队列  ·  36 / 36 完成  ·  HeavyWorkLimit 并发守卫  ·  100%",
        en: "Batch Queue  ·  36 / 36 Done  ·  HeavyWorkLimit Guard Active  ·  100%"
      }
    }
  ];

  var PYRAMID_READOUTS = {
    L2: {
      zh: "L2 Overview (1×1 · 1024px) · 96 MiB LRU 预算",
      en: "L2 Overview (1×1 · 1024px) · 96 MiB LRU Budget"
    },
    L1: {
      zh: "L1 Mid-Mip (2×2 · DPR 自适应) · 仅解码视口象限",
      en: "L1 Mid-Mip (2×2 · DPR Adaptive) · Viewport Quadrant Active"
    },
    L0: {
      zh: "L0 Exact (4×4 · 512×512px) · 仅 4 块视口瓦片解码，视口外零耗费",
      en: "L0 Exact (4×4 · 512×512px) · 4 Viewport Tiles Decoded, 0 RAM Outside"
    }
  };

  var I18N = {
    zh: {
      doc_title: "JanusPic｜双映 — 一体两面的桌面图像软件 (v1.2.1 全场景截屏工坊与无感升级版)",
      doc_title_dl: "下载中心 — JanusPic｜双映 v1.2.1",
      doc_title_cl: "更新纪要 — JanusPic｜双映 版本编年史",
      doc_title_404: "404 — JanusPic｜双映",
      skip_link: "跳至主要内容",
      brand_aria: "JanusPic 双映 首页",
      nav_aria: "主导航",
      vernier_aria: "章节游标导航",
      hero_wordmark_sub: "双映",
      nav_anatomy: "空间解构",
      nav_diptych: "澄镜洪炉",
      nav_hexad: "六境流转",
      nav_optics: "光学星图",
      nav_silicon: "硅基架构",
      nav_changelog: "更新纪要",
      gh_repo_aria: "GitHub 开源仓库 (在新标签页打开)",
      header_dl: "下载 v1.2.1",
      theme_light_pill: "绿白 · 明镜",
      theme_light_prefix: "CYAN // ",
      theme_light_name: "明镜",
      theme_dark_pill: "红黑 · 熔炉",
      theme_dark_prefix: "CRIMSON // ",
      theme_dark_name: "熔炉",
      theme_btn_suffix: "切换绿白与红黑品牌主题",
      lang_btn_text: "EN",
      lang_btn_aria: "EN — Switch language to English",
      vernier_0: "序 · 破晓",
      vernier_1: "壹 · 解构",
      vernier_2: "贰 · 对偶",
      vernier_3: "叁 · 六境",
      vernier_4: "肆 · 光学",
      vernier_5: "伍 · 硅基",
      vernier_6: "陆 · 星图",
      vernier_7: "柒 · 归藏",
      logo_alt: "JanusPic 金属双瓣徽标",
      wing_left_kicker: "A GLASS FOR EYES THAT LOOK",
      wing_left_title: "静水澄镜 · 映物无痕",
      wing_left_desc: "RGBA16F 120Hz 视口 · CBZ 4.9 ms 瞬开",
      wing_right_kicker: "A FORGE FOR HANDS THAT MAKE",
      wing_right_title: "炽焰洪炉 · 万象随心",
      wing_right_desc: "JXL 截屏工坊 · SIMD 长截图 · 120Hz 3D-LUT · 全端无感升级",
      wing_chip_plugins: "JXL 截屏工坊",
      wing_chip_lazy: "SIMD 长截图",
      wing_chip_ai: "全端无感升级",
      gold_tagline: "一 眸 双 映",
      hero_rel_badge: "NEW · v1.2.1",
      hero_rel_text: "次世代截屏工坊与全端无感升级：区域/窗口智能合一捕获 + JXL 截屏仓库 · 11 工具无损矢量二次编辑 + 置顶贴图 · SIMD 滚动长截图 + 离线 OCR 全文秒搜 · Win/macOS 后台无感热升级 · 曜石鎏金徽标与 29 工作台最大化",
      hero_slogan: "予凝望之眼一面澄镜，予创造之手一座熔炉。",
      hero_lead: "一体两面的桌面图像器物——在静默处以 RGBA16F 零拷贝显存极速观照毫厘光影，于方寸间以 JXL 智能截屏工坊、L3 融合管线与满血硅片矢量调度二十八宿创作洪炉。",
      hero_cta_main: "下载 v1.2.1（Win / macOS）",
      hero_cta_gh: "GitHub Release 下载",
      hero_cta_cl: "v1.2.1 更新纪要",
      hero_cta_sub: "校验摘要 SHA-256",
      hero_sys: "Windows 10/11 x64 · macOS Apple Silicon & Intel · JXL 截屏工坊 / RGBA16F 120Hz / 全端无感升级",
      v120_kicker: "NEW IN v1.2.1 · 旗舰能力巡礼",
      v120_h2: "一器纳万象：次世代 JXL 截屏工坊与全端无感进化",
      v120_p: "无需再为看图、截屏、长图拼接与贴图参考分别驻留多套后台软件。JanusPic v1.2.1 在 0.025 ms 极速看图内核之上，铸就 M1–M3 全链路智能截屏工坊与本地全文检索截屏仓库，并全面打通 Windows 与 macOS 双架构类 Chrome / Sparkle 后台无感静默热升级。",
      v120_arena_kicker: "FOUR FLAGSHIP PILLARS OF v1.2.1 · M1–M3 CAPTURE, SEAMLESS OTA & CRAFT",
      v120_arena_title: "v1.2.1 四大核心突破：从智能捕获归档到全平台无感热替换",
      v120_arena_chip: "Tag v1.2.1 · Win x64 双形态 + macOS 双架构 Developer ID 签名",
      v120_cta_dl: "立即下载 v1.2.1 全平台正式版",
      v120_cta_cl: "查阅 v1.2.1 完整更新纪要与 6 包 SHA-256 印鉴 →",
      copy_hint: "复制 SHA-256",
      copied_hint: "已复制 SHA-256",
      ch1_kicker: "第一章 · 空间解构",
      ch1_h2: "金属为骨，无彩为台，万象分层而治",
      ch1_p: "真正优秀的看图器，懂得在作品面前退隐。顶底两道阳极金属横梁收束全局秩序，中央画布恪守绝对中性的无彩灰阶，不向眼底投射一丝杂色；而放大镜、直方图与鸟瞰视口则如精密光学附件般悬浮于独立图层，呼之即来，挥之即隐。",
      perspective_assembled: "组装态 · 正视工作台",
      perspective_exploded: "分解态 · 四层三维解构",
      window_aria: "JanusPic 桌面窗口与四层光学架构交互预览",
      tabs_aria: "六种使用模式切换",
      menu_file: "文件",
      menu_edit: "编辑",
      menu_view: "视图",
      menu_plugins: "插件",
      menu_settings: "设置",
      menu_help: "帮助",
      qb_prev: "上一张",
      qb_next: "下一张",
      qb_fit: "适应",
      qb_full: "全屏",
      filmstrip_label: "缩略图栏 · 5 / 128",
      artwork_aria: "雪山破晓晨曦 16-bit 光学样张",
      loupe_aria: "8倍像素晶格放大镜",
      aerial_aria: "鸟瞰视口导航窗",
      callout_l0: "L0 · 512² 瓦片金字塔基底 (-54px)",
      callout_l1: "L1 · 16-bit 无彩中性画布 (+2px)",
      callout_l2: "L2 · 金属外壳与恒定工具梁 (+46px)",
      callout_l3: "L3 · 悬浮光学仪器浮层 (+96px)",
      ch2_kicker: "第二章 · 左右对偶",
      ch2_h2: "内守极简之镜，外拓无穷之炉",
      ch2_p: "软件如器，重则迟滞，轻则寡用。JanusPic 以一道严苛的 ABI 双重门禁剖开两界：内核一侧寸铁不赘，唯求毫秒级响应与色彩本真；插件一侧百工俱备，按需唤醒、隔离运行，纵有千钧算力亦不侵扰看图半分清宁。",
      monument_aria: "澄镜微内核与洪炉插件三维等轴测耦合架构碑",
      monument_badge: "三维等轴测 · 耦合架构碑",
      monument_left_title: "输入流与按需装入",
      monument_left_handoff: "单次打开句柄移交",
      monument_left_handoff_sub: "Magic Header → IImageSource 零重复 I/O",
      monument_left_delay: "/DELAYLOAD 按需装入通道",
      monument_left_delay_sub: "HEIC / JXL / RAW 编解码 DLL 延迟装载",
      monument_core_title: "澄镜中枢晶核 · 七域微内核",
      monument_k1_sub: "图像源注册表",
      monument_k2_sub: "文档异步会话",
      monument_k3_sub: "96 MiB 瓦片缓存",
      monument_k4_sub: "目录巡航导航",
      monument_k5_sub: "RGBA64 / ICC",
      monument_k6_sub: "转储 + 重载限流",
      monument_k7_sub: "UI 基座与双品牌主题",
      monument_right_title: "双门禁与隔离沙箱",
      monument_right_abi: "janus-plugin-2.3 双重门禁",
      monument_right_abi_sub: "manifest.abi + janus_plugin_abi() 校验 28 插件",
      monument_job_title: "Windows Job 物理隔离围栏",
      monument_job_sub: "命名管道 IPC · 内存封顶 · 关闭即净退",
      monument_zero_bloat: "宿主进程零推理库污染",
      d_l1_t: "代际异步与邻帧预读",
      d_l1_k: "澄镜内核 · 01",
      d_l1_d: "每一次翻页皆持独立代际令牌，过期解码瞬时取消；字节封顶的 LRU 帧缓存配以墓碑防误伤机制，令连续翻阅如翻动宣纸般顺滑无阻。",
      d_l1_m: "FrameCache 0.025 ms 零拷贝命中",
      d_r1_t: "静态占位与十二宿懒加载",
      d_r1_k: "洪炉插件 · 01",
      d_r1_d: "28 款内置插件中，12 款低频命令插件仅由清单先行注册菜单与快捷键占位；未曾点击之时，DLL 零驻留、启动零损耗。",
      d_r1_m: "16 常驻协同 · 12 按需唤醒",
      d_l2_t: "九十六兆瓦片金字塔",
      d_l2_k: "澄镜内核 · 02",
      d_l2_d: "巨幅分块 TIFF 走原生区域直读，超大图构建内存金字塔；仅按当前视口与屏幕倍率（DPR）调度 512×512 瓦片，百兆大图亦不惊扰内存波澜。",
      d_l2_m: "96 MiB 瓦片缓存 · 首帧 P50 56.7 ms",
      d_r2_t: "版本化会话与全局撤销栈",
      d_r2_k: "洪炉插件 · 02",
      d_r2_d: "裁剪、调色、滤镜、标注、马赛克等全部编辑插件统一经 EditorSession 版本化提交，过期异步结果自动拒止，共享同一条无损撤销时间线。",
      d_r2_m: "EditorSession 单栈无损撤销",
      d_l3_t: "十六位深与单遍色彩归真",
      d_l3_k: "澄镜内核 · 03",
      d_l3_d: "完整保留 RGBA64 与 Grayscale16 六万五千级灰阶精度；内嵌 ICC 与显示器色彩配置在显示端单遍映射，绝不触碰与污染原始像素。",
      d_l3_m: "65,536 级精度 · 原图零污染",
      d_r3_t: "零 OpenCV 自研轻量算子库",
      d_r3_k: "洪炉插件 · 03",
      d_r3_d: "彻底剥离臃肿外部视觉库；Lanczos 重采样、CLAHE 局部对比度、Retinex 暗部增强、K-Means 聚色与 lensfun 镜头畸变校正悉数凝练于自研 imgkernel。",
      d_r3_m: "imgkernel + lensfun 零臃肿依赖",
      d_l4_t: "压缩书册直读与万图巡航",
      d_l4_k: "澄镜内核 · 04",
      d_l4_d: "ZIP / RAR / 7z / CBZ 漫画归档免解压即开即翻，路径安全隔离；一万张照片同处一夹，浏览窗滚动每步耗时仅 4.2 ms，峰值内存稳守 220 MiB。",
      d_l4_m: "万图滚动 4.2 ms · 峰值 220 MiB",
      d_r4_t: "Job 内核沙箱与纯本地 AI",
      d_r4_k: "洪炉插件 · 04",
      d_r4_d: "BiRefNet / MODNet 抠图、Real-ESRGAN 超分与 LaMa 消除皆于 Windows Job 限额子进程本地运行，取消即净退，寸图不离本机。",
      d_r4_m: "JanusAiWorker.exe 寸图不离本机",
      ch3_kicker: "第三章 · 六境流转",
      ch3_h2: "一器六形，随事而迁，纲维恒定",
      ch3_p: "自双击瞬览、截图标注，至摄影选片、精修造物、书册展卷与百图批转——六境分立左右，各举其要。然翻页、缩放、适应与全屏之枢机岿然不动，肌肉记忆无需重修，Ctrl+K 一键统摄万象。",
      hexad_aria: "六境模式环抱选择器",
      hexad_triad_left: "观物三境",
      hexad_triad_right: "造物三境",
      m_tab_0: "日常看图",
      m_tab_1: "截图与办公",
      m_tab_2: "整理与选片",
      m_tab_3: "修图与创作",
      m_tab_4: "漫画与长图",
      m_tab_5: "批量处理与输出",
      m1_aerial_lbl: "AERIAL · 100%",
      m1_film_lbl: "缩略图胶片轨 · 3 / 128",
      m2_ocr_badge: "离线 OCR 提取完成 · 数据未离开本机",
      m2_ocr_sample: "2026 Q4 评审 · 六境模式 · ABI 2.3",
      m3_badge_best: "★ 最佳",
      m3_badge_pick: "采用",
      m3_badge_reject: "淘汰",
      m3_badge_pending: "待定",
      m3_rating_lbl: "4 / 4 同步对焦 · P 采用 / X 淘汰",
      m4_before_lbl: "A · 原片 RAW",
      m4_after_lbl: "B · Retinex",
      m4_curve_title: "RGB 曲线 · 14 项微调",
      m5_capsule: "12–13 / 共 42 页 · CBZ 直读",
      m5_rtl_lbl: "右开左翻 · 书脊折痕",
      m6_in_lbl: "36 张待处理",
      m6_step_1: "缩放 2048px",
      m6_step_2: "水印",
      m6_step_3: "WebP",
      m6_out_done: "36 / 36 完成",
      m6_out_guard: "HeavyWorkLimit 并发守卫",
      ch4_kicker: "第四章 · 精密光学",
      ch4_h2: "驭亿万像素若举轻羽，辨六万色阶不失毫芒",
      ch4_p: "面对数万像素的巨幅分块航拍与十六位专业底片，蛮力全量解码只会令内存枯竭。JanusPic 以四叉树金字塔按视口精准切块，以归一化浮点管线呵护每一级微弱影调，让庞然巨物亦能指哪打哪、瞬息澄明。",
      opt_l_t: "三维等轴四叉树金字塔",
      opt_l_k: "SQUARE · PYRAMID",
      pyramid_aria: "金字塔层级切换",
      pyramid_l2_lbl: "L2 · 1×1 概览 (+56px)",
      pyramid_l1_lbl: "L1 · 2×2 中层 (+28px)",
      pyramid_l0_lbl: "L0 · 4×4 512² (0px)",
      pyramid_undecoded: "虚线瓦片：未解码 · 零内存耗费 · 96 MiB LRU",
      opt_l_d: "L2 概览（1×1）、L1 中层（2×2）至 L0 原始像素（4×4 · 512×512）按视口投射锥与屏幕 DPR 实时调度，96 MiB LRU 缓存封顶，视口外瓦片零解码零耗费。",
      opt_r_t: "十六位色深与单遍色彩归真光路",
      opt_r_k: "CIRCLE · 16-BIT ICC",
      opt_ramp_aria: "8-bit 与 16-bit 色阶断层对比仪",
      opt_ramp_8: "8-bit · 256 级阶梯断层",
      opt_ramp_16: "RGBA64 · 65,536 级连续光谱",
      opt_path_aria: "m_source 单遍色彩分流光路图",
      opt_msource_lbl: "m_source 原始解码缓冲",
      opt_msource_sub: "永不改写 · 16-bit 源像素",
      opt_branch_disp: "显示支路 · 单遍 HDR / ICC",
      opt_branch_disp_sub: "→ m_displayBase 上屏",
      opt_branch_edit: "编辑与保存支路",
      opt_branch_edit_sub: "拾色器 · EditorSession · SafeSaver",
      opt_r_d: "完整保留 RGBA64 / Grayscale16 六万五千级灰阶精度；显示端单遍完成 HDR 与显示器 ICC 映射至 m_displayBase，而拾色器、编辑会话与安全保存直取纯净 m_source，绝不互相污染。",
      metrics_aria: "实测性能指标",
      m1_val: "0.025 ms",
      m1_lbl: "帧缓存零拷贝命中",
      m1_note: "cache/open-hit-png16-noise P50（25 μs 隐式共享直出）",
      m2_val: "56.7 ms",
      m2_lbl: "连续翻页首帧上屏",
      m2_note: "tGuiPerfBenchmark:navigation P50（DPR=2 原生窗口）",
      m3_val: "4.2 ms",
      m3_lbl: "万图目录丝滑巡航",
      m3_note: "browse-10000 滚动步进 P50（峰值内存 220.2 MiB）",
      m4_val: "85.4 MiB",
      m4_lbl: "常规看图私有内存",
      m4_note: "28 插件全就绪打开 JPG（12 宿懒加载 + /DELAYLOAD）",
      si_kicker: "第五章 · 硅基算力与全栈系统架构",
      si_h2: "从微架构指令集到 GPU 16-Bit 管线，五维全栈架构跃迁",
      si_p: "不止于单算子矢量化。JanusPic v1.1.0 在跨系统 256-bit AVX2+FMA / ARMv8 NEON 与 Apple Silicon UMA 底座之上，彻底重构显示光路、内存调度、归档流式 I/O 与沙箱 AI 生命周期——将 16-bit 源纹理与 33³ 3D-LUT 直接推入 120Hz GPU 着色器，以 24 行 L3 Halo 条带融合砍掉 384 MiB 中间帧内存，让 300 页 CBZ 漫画在 4.90 ms 内破壳而出。",
      si_k1_tag: "CBZ EOCD INSTANT OPEN",
      si_k1_val: "83.7×",
      si_k1_lbl: "300 页漫画尾目录秒开",
      si_k1_sub: "410.1 ms → 4.90 ms (M6) · Win 12.63 ms (53.8×)",
      si_k2_tag: "QRHI RGBA16F 3D-LUT",
      si_k2_val: "< 0.5 ms",
      si_k2_lbl: "120Hz 硬件实时调色视口",
      si_k2_sub: "33³ 浮点 LUT 烘焙仅 0.50 ms · 消灭 8-bit 截断",
      si_k3_tag: "L3 HALO STRIP FUSION",
      si_k3_val: "-384 MiB",
      si_k3_lbl: "16-Bit 全链路冲印省内存",
      si_k3_sub: "24 行 L3 驻留融合 (6.0×) · CLAHE 再省 302 MiB",
      si_k4_tag: "PEAK VECTOR & PARITY",
      si_k4_val: "76.7×",
      si_k4_lbl: "跨指令集矢量狂飙零误差",
      si_k4_sub: "AVX2 / SSE4.2 / NEON 严格 memcmp == 0 · +0 MiB 空闲",
      si_arena_kicker: "EMPIRICAL ARCHITECTURE TELEMETRY · v1.0.0 → v1.1.0 三端真机实测",
      si_arena_title: "三台物理真机 · 五大核心架构与重负载管线实测擂台",
      si_tabs_aria: "选择真机基准测试平台",
      si_tab_win: "Windows x64 · i7-12700K",
      si_tab_arm: "Apple Silicon · Apple M6",
      si_tab_macx64: "macOS Intel · i9-8950HK",
      si_b1_name: "33³ RGBA16F GPU 3D-LUT 烘焙上屏 (120Hz 实时调色)",
      si_b2_name: "清晰度无除法高斯卷积 (AVX2+FMA / ARM64 NEON)",
      si_b3_name: "300 页 .cbz 漫画 EOCD 尾目录瞬开首帧",
      si_b4_name: "12MP CLAHE 局部对比度 L3 流式插值 (-302 MiB 内存)",
      si_b5_name: "12.6MP 16-bit 全链路冲印 24 行 Halo 融合 (-384 MiB)",
      si_bar_base: "v1.0.0 基线",
      si_bar_simd: "v1.1.0 架构",
      si_inv_left: "生产开销红线：日常看图空闲内存增量 +0.0 MiB · v1.1.0 便携包体积仅 +72.2 KiB",
      si_inv_right: "三端质量门禁：1,016 / 1,016 CTest 100% 通过 · 跨芯片 memcmp == 0",
      si_v110_kicker: "ARCHITECTURE FOUNDATION · FIVE-PILLAR DATAFLOW OVERDRIVE",
      si_v110_title: "全栈系统架构五大底座（GPU 3D-LUT · L3 融合 · EOCD 归档 · 热驻 AI）",
      si_v110_chip: "Commit 634c20b · Win D3D11 + macOS Metal 双端实测闭环",
      si_l_t: "正交指令集架构：一套算子统治三大系统",
      si_l_k: "X86_64 & ARM64 · ORTHOGONAL SIMD",
      si_l_p1_t: "CPUID + XGETBV 运行时无损分派",
      si_l_p1_b: "Zero SIGILL",
      si_l_p1_d: "按独立编译单元隔离 SSE4.2、AVX2+FMA+F16C 与 ARMv8 NEON 目标码；启动瞬间探测 OSXSAVE 与 YMM 寄存器态，老机器稳健降级，新芯片满血狂飙。",
      si_l_p2_t: "x86_64 三系统共享（Win + Linux + Intel Mac）",
      si_l_p2_b: "256-bit AVX2",
      si_l_p2_d: "无需编写一行 macOS Intel 专属算子，Intel MacBook 直接共享 Windows / Linux 的 AVX2+FMA 宽矢量引擎，实测免费斩获最高 24.7× 性能暴涨。",
      si_l_p3_t: "ARM64 跨生态同源（Apple Silicon + ARM Linux）",
      si_l_p3_b: "128-bit NEON",
      si_l_p3_d: "Precision 16-bit 归一化、ImagePyramid 瓦片金字塔、Lanczos4 重采样与 14 滑杆调色全线原生 NEON 矢量化，6MP 图像 Lanczos4 缩放仅需 3.55 ms。",
      si_r_t: "Apple Silicon 三位一体：直抵 M 系芯片硅片腹地",
      si_r_k: "M1–M6 EXCLUSIVE · UMA + ANE + MEDIA",
      si_r_p1_t: "UMA 统一内存 ↔ Metal 零拷贝纹理桥",
      si_r_p1_b: "MTLBuffer NoCopy",
      si_r_p1_d: "以 16 KiB 页对齐分配解码缓冲，借 newBufferWithBytesNoCopy 直接映射为 QRhi::Metal 硬件纹理，彻底消灭 uploadTexture 显存搬运；CPU 改写时自动触发 Qt COW 无撕裂隔离。",
      si_r_p2_t: "CoreML 16 核神经引擎（ANE）持久化推理",
      si_r_p2_b: "ANE + GPU",
      si_r_p2_d: "JanusAiWorker 在 Apple Silicon 上自动启用 MLProgram 与持久化 .mlmodelc 编译缓存，跨进程秒级复用 ANE + GPU 算力，遇到异常缓存具备三级自愈回退。",
      si_r_p3_t: "ImageIO 硬件媒体引擎 + Accelerate vImage",
      si_r_p3_b: "vImage SIMD",
      si_r_p3_d: "绕过 QuickLook 跨进程 XPC 往返，进程内直调 CGImageSource 硬件解码子采样（禁全局缓存防膨胀）与 vImageUnpremultiplyData_RGBA8888 矢量反预乘。",
      si_cta_cl: "查阅 v1.2.1 / v1.1.0 完整三端实测基准与更新纪要 →",
      si_cta_dl: "立即下载 v1.2.1 正式版",
      ch5_kicker: "第六章 · 二十八宿",
      ch5_h2: "二十八宿各司其职，十二潜星按需而醒",
      ch5_p: "自无损几何、镜头光学、十六位调色，至离线识字、书册切分与沙箱 AI——二十八枚插件如星宿列阵，各守严格权限边界；其中十二枚低频重器于未用时隐匿无形，不耗一毫启动光阴。",
      filter_aria: "插件星图加载态筛选",
      flt_all: "二十八宿全览 (28)",
      flt_res: "常驻协同宿 (16)",
      flt_lazy: "按需唤醒宿 · 零启动驻留 (12)",
      flt_announce_all: "已显示全部 28 款内置插件",
      flt_announce_res: "已高亮 16 款常驻协同插件",
      flt_announce_lazy: "已高亮 12 款按需懒加载插件",
      pg1_t: "图像编辑",
      pg2_t: "本地 AI",
      pg3_t: "办公与工具",
      pg4_t: "浏览与体验",
      plugin_lazy_badge: "懒加载 · Lazy",
      p_geometry: "几何变换",
      ps_geometry: "JPEG 无损旋转",
      p_resize: "调整尺寸",
      ps_resize: "Lanczos 重采样",
      p_color: "精密调色",
      ps_color: "14 滑杆 / 曲线 / HSL",
      p_enhance: "自动增强",
      ps_enhance: "CLAHE / Retinex",
      p_filters: "滤镜工坊",
      ps_filters: "28 款 + .cube LUT",
      p_redeye: "红眼消除",
      ps_redeye: "人像红眼修复",
      p_lens: "镜头校正",
      ps_lens: "lensfun 光学库",
      p_watermark: "添加水印",
      ps_watermark: "文字 / 图像水印",
      p_frame: "艺术边框",
      ps_frame: "EXIF 铭牌边框",
      p_mosaic: "隐私马赛克",
      ps_mosaic: "像素 / 模糊 / 黑块",
      p_annotation: "矢量标注",
      ps_annotation: "11 工具非破坏图层",
      p_palette: "调色板色卡",
      ps_palette: "K-Means 主色提取",
      p_convert: "格式转换",
      ps_convert: "格式转换与 RAW 冲洗",
      p_matting: "智能抠图",
      ps_matting: "纯色 / BiRefNet / MODNet",
      p_upscale: "AI 超分辨率",
      ps_upscale: "Real-ESRGAN 2× / 4×",
      p_inpaint: "AI 智能消除",
      ps_inpaint: "LaMa 选区修复",
      p_models: "AI 模型管理",
      ps_models: "SHA-256 校验与空间治理",
      p_batch: "批量处理",
      ps_batch: "多步流水线批处理",
      p_screenshot: "全能截屏工坊",
      ps_screenshot: "合一捕获 / 长截图 / JXL 仓库",
      p_collage: "网格与长卷拼图",
      ps_collage: "网格 / 长卷拼接",
      p_split: "长图智能分割",
      ps_split: "智能切分长图",
      p_pdf: "多图合成 PDF",
      ps_pdf: "多页 PDF 导出",
      p_qrcode: "二维码识别与生成",
      ps_qrcode: "quirc + 生成器",
      p_ocr: "离线 OCR",
      ps_ocr: "Windows.Media.Ocr + 表格识别",
      p_sorting: "排序与实时筛选",
      ps_sorting: "目录排序与筛选",
      p_favorites: "多集收藏夹",
      ps_favorites: "M3U / JSON 导出",
      p_keybindings: "快捷键管理器",
      ps_keybindings: "内联按键录制",
      p_magnifier: "画中画放大镜",
      ps_magnifier: "按住左键 / M 开关",
      formats_aria: "支持格式列表",
      fmt_g1: "日常与动图",
      fmt_g2: "次世代高压缩",
      fmt_g3: "专业摄影与印前",
      fmt_g4: "免解压书册与媒资",
      fmt_p_jpeg: "JPEG (无损旋转)",
      fmt_p_webp: "WebP (静/动图)",
      fmt_p_avif: "AVIF (dav1d 高位深)",
      fmt_p_svg: "SVG / SVGZ (安全沙箱光栅化)",
      fmt_p_video: "MP4 / MOV / MKV / AVI / WebM (资源管理器代表帧)",
      ch6_kicker: "终章 · 归藏与信约",
      dl_h2: "归藏与信约：请取 JanusPic 1.2.1",
      dl_p: "自带 Qt 6.10 运行时、M1–M3 次世代 JXL 截屏工坊、QRhi RGBA16F 120Hz 硬件视口、L3 条带融合管线、EOCD 极速书册引擎与全平台后台无感静默升级，即开即用，静水无痕。",
      cov1_tag: "离线信约 · 01",
      cov1_t: "绝不静默联网",
      cov1_d: "日常看图、修图与本地 AI 推理全程断网可跑；仅主动下载模型或检查更新时建立校验连接。",
      cov2_tag: "离线信约 · 02",
      cov2_t: "绝不整盘扫库",
      cov2_d: "双击何图便开何图，打开何夹方扫何夹；不建臃肿全局媒体库，不抢后台磁盘寻道。",
      cov3_tag: "离线信约 · 03",
      cov3_t: "绝不越界驻留",
      cov3_d: "绿色便携包自带 Qt 6.10、专业编解码与运行时；AI 守护闲置 60 秒自动净退，删去目录即如未至。",
      altar_title: "执此双映 · 静观万象",
      dl_specs: "Windows 10/11 (x64) 安装版 & 绿色版 · macOS Apple Silicon (arm64) & Intel (x64) Developer ID 签名版 · v1.2.1 全端无感升级",
      dl_quick_win_exe: "Windows 安装版 (.exe · 51.9 MB)",
      dl_quick_win: "Windows 绿色版 (.zip · 63.9 MB)",
      dl_quick_mac_arm: "macOS Apple Silicon (.dmg · 55.6 MB)",
      dl_quick_mac_x64: "macOS Intel (.dmg · 55.8 MB)",
      epilogue_cta_sha: "核验 SHA-256 清单",
      oss_repo_link: "GitHub 开源仓库",
      oss_src_link: "v1.2.1 对应完整源码",
      oss_lic_link: "GPL-3.0 / Apache-2.0 许可声明",
      dl_verify_lbl: "密码学完整印鉴 · SHA-256",
      sha_aria: "SHA-256 完整校验摘要",
      dl_cli_lbl: "CLI 命令行启动碑刻",
      dl_cli_note: "默认单实例复用；支持托盘静默启动、全屏直览与幻灯片放映。",
      footer_license: "组合发行版遵循 GPL-3.0-or-later 许可分发（原微内核与插件代码保留 Apache-2.0 许可，完整声明与第三方许可随附于包内 LICENSING.md 及 licenses/ 目录）。",
      nf_nav_badge: "HTTP 404 · 子午空境",
      nf_home_short: "返回首页",
      nf_stage_aria: "HTTP 404 未竟之境黄金星盘舞台",
      nf_kicker: "HTTP 404 · COORDINATE VOID",
      nf_coord: "MERIDIAN 0° · NO FRAME FOUND",
      nf_title: "未竟之境",
      nf_sub: "此境未辟，光影归零 · No frame resides at these coordinates.",
      nf_cta_home: "归返双映首页",
      footer_dl_nav: "下载中心",
      footer_cl_nav: "更新纪要",
      footer_priv_nav: "隐私与签名策略",
      oss_csp_link: "代码签名策略",
      dlp_kicker: "RELEASE v1.2.1 · 官方发行中心",
      dlp_title: "获取 JanusPic｜双映 v1.2.1",
      dlp_lead: "次世代截屏工坊与全平台无感升级版正式发布——全新集成区域/窗口智能合一捕获、JXL 截屏仓库、11 工具无损二次编辑矢量层、PinWindow 置顶贴图、SIMD 滚动长截图与离线 OCR / 二维码全文秒搜；同步提供 Windows x64 安装包（.exe）/ 绿色便携包（.zip）与 macOS 双架构 Developer ID 签名 DMG / .app.zip，全端内置后台无感静默热升级。",
      dlp_tabs_aria: "选择操作系统与芯片架构",
      dlp_tab_win: "Windows 10 / 11",
      dlp_tab_mac_arm: "macOS Apple Silicon",
      dlp_tab_mac_x64: "macOS Intel",
      dlp_chip_ver: "v1.2.1 正式版 · Capture Studio & Seamless OTA",
      dlp_chip_os: "Windows 10 / 11 (64-bit x64 · WGC + D3D11 RGBA16F + AVX2)",
      dlp_chip_size: "安装包 51.9 MB (.exe) · 绿色包 63.9 MB (.zip)",
      dlp_chip_lic: "GPL-3.0-or-later / Apache-2.0",
      dlp_c1_code: "CHANNEL 01 · 官网主源",
      dlp_c1_badge: "HTTP/2 直连 · 免登录",
      dlp_c1_title: "官网高速直连（推荐）",
      dlp_c1_desc: "由 JanusPic.com 官方服务器直出 v1.2.1 Windows 安装包（免 UAC 管理员提权，一键关联格式与资源管理器右键）与绿色便携包——完整搭载 M1–M3 JXL 截屏工坊与类 Chrome 后台无感静默升级。",
      dlp_c1_t1: "安装包 JanusPic-1.2.1-windows-x64-setup.exe（54,453,436 字节）· 绿色包 JanusPic-1.2.1-portable-x64.zip（66,977,893 字节）",
      dlp_c1_t2: "内置 M1–M3 JXL 截屏工坊、SIMD 长截图、离线 OCR 全文索引、D3D11 RGBA16F 3D-LUT 与后台无感升级引擎",
      dlp_c1_t3: "原始发布包零二次重打包，字节级匹配 SHA-256 印鉴",
      dlp_c1_cta: "官网直连下载 Windows 安装版 (.exe · 51.9 MB)",
      dlp_c1_cta_alt: "官网直连下载 Windows 绿色便携版 (.zip · 63.9 MB)",
      dlp_c1_sub: "查看官网 SHA256SUMS.txt 校验文件 →",
      dlp_c2_code: "CHANNEL 02 · GITHUB 开源源",
      dlp_c2_badge: "全球 CDN · 公开溯源",
      dlp_c2_title: "GitHub Release 下载",
      dlp_c2_desc: "托管于 GitHub 官方开源仓库 Releases，同步分发一致的 Windows 安装包/绿色包、macOS 双架构 Developer ID 签名 DMG / .app.zip、无感升级清单 latest.json 及 v1.2.1 完整源码。",
      dlp_c2_t1: "GitHub Objects 全球边缘 CDN 分发",
      dlp_c2_t2: "公开展示 GitHub 官方计算的 sha256 资产摘要",
      dlp_c2_t3: "同页附带 v1.2.1 标签完整源码树与许可声明",
      dlp_c2_cta: "GitHub Release 下载 Windows 安装版 (.exe)",
      dlp_c2_cta_alt: "GitHub Release 下载 Windows 绿色版 (.zip)",
      dlp_c2_sub: "前往 GitHub v1.2.1 Release 详情页 →",
      dlp_s2_kicker: "校验与启程 · VERIFY & LAUNCH",
      dlp_s2_title: "密码学印鉴与三步免安装指南",
      dlp_v_title: "SHA-256 密码学完整印鉴",
      dlp_v_desc: "官网直连与 GitHub Release 双渠道分发同一份二进制包，下载后可在终端核对以下 64 位十六进制摘要：",
      dlp_v_ps_lbl: "PowerShell / CMD 校验命令",
      dlp_q_title: "三步即刻启程",
      dlp_q1_t: "安装版向导或绿色版解压即用",
      dlp_q1_d: "安装版免 UAC 写入用户目录并自动关联格式；绿色版解压至任意无特权文件夹（如 D:\\Apps\\JanusPic）即刻运行，不写内核驱动。",
      dlp_q2_t: "后台无感静默自动升级",
      dlp_q2_d: "Win 双形态与 macOS 签名应用均支持后台预下载与签名/SHA-256 核验，关闭软件时原子热替换，零弹窗打扰。",
      dlp_q3_t: "JXL 截屏仓库与按需沙箱 AI",
      dlp_q3_d: "内置区域/窗口合一截图、SIMD 长截图与离线 FTS5 全文秒搜；AI 模型首次点击按 SHA-256 清单拉取，离线运行于隔离沙箱。",
      dlp_s3_kicker: "平台与规格 · PLATFORMS & SPECS",
      dlp_s3_title: "多平台构建矩阵与系统环境",
      dlp_p1_name: "Windows 10 / 11 (x64)",
      dlp_p1_badge: "v1.2.1 已发布",
      dlp_p1_desc: "完整搭载 WGC + UIA/MSAA 异步防卡死智能截屏、JXL 截屏仓库、AVX2 滚动长截图、Windows Media OCR + FTS5 全文秒搜、D3D11 RGBA16F 120Hz 调色与安装版/绿色版双形态后台无感升级。",
      dlp_p1_link_exe: "Windows 安装版 (.exe · 51.9 MB)",
      dlp_p1_link: "Windows 绿色版 (.zip · 63.9 MB)",
      dlp_p1_meta: "Win10 1809+ / Win11 x64 · 安装版/绿色版双形态 · 后台无感自动升级",
      dlp_p2_name: "macOS (arm64 / Intel)",
      dlp_p2_badge: "v1.2.1 已发布",
      dlp_p2_desc: "搭载 ScreenCaptureKit 16-bit 无损截屏、Apple Vision 离线 OCR 全文索引、NEON / AVX2 滚动长截图、Metal RGBA16F 120Hz 调色，以及 Developer ID 签名校验与退出原子热替换无感升级。",
      dlp_p2_link_arm: "Apple Silicon (.dmg · 55.6 MB)",
      dlp_p2_link_x64: "Intel x64 (.dmg · 55.8 MB)",
      dlp_p2_meta: "Apple Silicon (macOS 13.0+) & Intel x64 (macOS 13.0+) · Developer ID 签名 + 无感升级",
      dlp_p3_name: "Linux (X11 / Wayland)",
      dlp_p3_badge: "源码可构建",
      dlp_p3_desc: "完整共享 JXL 截屏仓库、非破坏矢量标注、SIMD 滚动长截图算子、QRhi RGBA16F 3D-LUT 着色器、ParallelStrips L3 条带融合与 EOCD 归档直读，AppImage / .deb 打包管线同步开源。",
      dlp_p3_link: "查看 GitHub 源码与构建脚本 →",
      dlp_p3_meta: "x86_64 & aarch64 · Qt 6.10 + CMake 3.28+ · 见 scripts/ci-linux.sh",
      dlp_lic_note: "开源合规承诺：本发行包与 GitHub v1.2.1 标签源码严格一一对应。",
      clp_kicker: "RELEASE CHRONICLE · 版本演进编年史",
      clp_title: "JanusPic｜双映 更新纪要",
      clp_lead: "每一版皆有真机实测数据、Git 标签与 SHA-256 密码学印鉴可考——记录从一体两面微内核初啼、跨架构硅基觉醒、全栈系统架构跃迁，到次世代 JXL 截屏工坊与全端无感升级的每一次蜕变。",
      clp_jump_121: "v1.2.1 · 常驻瞬截与零黄框 (最新)",
      clp_jump_120: "v1.2.0 · 截屏工坊与无感升级",
      clp_jump_110: "v1.1.0 · 全栈系统架构跃迁",
      clp_jump_101: "v1.0.1 · 硅基算力觉醒",
      clp_jump_100: "v1.0.0 · 破晓正式首发",
      clp_jump_gh: "GitHub Releases 溯源 ↗",
      cl_121_badge: "LATEST STABLE · 最新正式版",
      cl_121_date: "2026-12-31 · Tag v1.2.1 · Win x64 + macOS Dual-Arch Signed",
      cl_121_h2: "静默常驻 · 瞬截无框：托盘默认零帧缓存待命、置顶贴图跨驻留存活与 Windows 11 WGC 零黄框捕获根治",
      cl_121_lead: "围绕高频日常截图替代 Snipaste / PixPin 的真实桌面工作流，v1.2.1 完成两大核心体验闭环：一是默认启用「关闭主窗口退居系统托盘」（自动释放看图帧缓存至 0 MiB，保持托盘常驻图标与自定义全局截图热键如 F3 / Ctrl+Shift+S 随时秒级响应，桌面置顶贴图 PinWindow 跨驻留完整保留，并在 Windows 安装向导提供开机托盘静默自启选项）；二是从系统底层四层根治 Windows 11 非打包桌面程序调用 Windows.Graphics.Capture 时的屏幕四周黄色录屏边框及 Qt::CoarseTimer 早触发会话残留问题，做到截屏全过程与完成后零黄框、零句柄驻留。",
      cl_121_k1_lbl: "关窗默认退居托盘待命",
      cl_121_k1_sub: "帧缓存预算自动归零 · 全局热键秒级瞬截",
      cl_121_k2_lbl: "Win11 WGC 零黄框捕获",
      cl_121_k2_sub: "Borderless 能力预授权 · 抓屏即刻关会话",
      cl_121_k3_lbl: "置顶贴图跨驻留存活",
      cl_121_k3_sub: "关主窗不杀贴图 · 唤醒看图状态自同步",
      cl_121_k4_lbl: "三端真机签名精简包",
      cl_121_k4_sub: "macOS 包体精简 ~21% · minos 13.0 全兼容",
      cl_121_b1_code: "TRAY & HOTKEY · ALWAYS-READY CAPTURE",
      cl_121_b1_title: "关窗默认最小化至托盘、置顶贴图存活与开机静默自启",
      cl_121_b1_l1: "首次启动或未手动改过配置时默认开启「关闭窗口时最小化到托盘」：点击右上角 × 自动隐藏看图主窗并清空帧缓存预算，保留托盘图标与 F3 / Ctrl+Shift+S 等自定义全局截图快捷键随时响应（设置页仍可随时一键切换）。",
      cl_121_b1_l2: "修复桌面置顶贴图（PinWindow 及其内联矢量工具栏、穿透解锁胶囊）在主窗退居托盘时被一并关闭的问题；同时在 MainWindow::showEvent 兜底同步后台截图「在看图器中打开」直调唤醒时的驻留位，确保再次点击 × 正常收回托盘。",
      cl_121_b1_l3: "Windows 安装向导新增默认勾选的「开机自动在系统托盘静默启动」（--tray-start，与设置页自启开关双向同步；后台无感静默升级自动跳过不覆盖用户偏好，卸载自动净清）。",
      cl_121_b2_code: "WGC & DWM · ZERO YELLOW BORDER ENGINE",
      cl_121_b2_title: "四层根治 Windows 11 WGC 黄色录屏边框与 CoarseTimer 会话残留",
      cl_121_b2_l1: "非打包 Win32 进程在受控 MTA 线程单次预请求 GraphicsCaptureAccessKind::Borderless 能力并回读校验 !IsBorderRequired()，解决 Windows 11 下 IsBorderRequired(false) 抛 E_ACCESSDENIED 导致 DWM 强制点亮屏幕黄框的问题。",
      cl_121_b2_l2: "重构抓屏会话生命周期：在 grabDesktop() 冻结拷贝完桌面像素瞬间（选区遮罩弹出前）以及完成、Esc 取消、异常退出和滚动长截图收尾时立即调用 releaseCaptureSession() 关闭 GraphicsCaptureSession，仅保留轻量 ID3D11Device 热缓存。",
      cl_121_b2_l3: "修复 Win32ScreenCaptureBackend 15 秒空闲回收定时器因 Qt::CoarseTimer ±5% 早触发（~14.5s）未重排剩余时间而永久泄漏 WGC 会话的缺陷，全面切换为 Qt::PreciseTimer + 剩余差值重排闭环。",
      cl_121_assets_title: "v1.2.1 官方全平台发行包（6 项）与 SHA-256 印鉴",
      cl_120_badge: "CAPTURE STUDIO MILESTONE · 截屏工坊里程碑",
      cl_120_date: "2026-12-31 · Tag v1.2.0 · Win x64 + macOS Dual-Arch Signed",
      cl_120_h2: "一器纳万象：M1–M3 次世代 JXL 截屏工坊、SIMD 滚动长截图、离线 OCR 全文秒搜与 Win / macOS 全平台无感静默升级",
      cl_120_lead: "在 v1.1.0 全栈 GPU / SIMD 架构底座之上，v1.2.0 正式交付完整 M1–M3 次世代截屏工坊与全端后台无感升级体系：将「区域框选」与「智能窗口 / UI 元素悬停自动吸附」融合为单一零心智负担截图入口，根除多屏异构 DPI 偏移与 Windows DWM ~200 ms 隐藏过渡白色残影；内置基于 libjxl + SQLite WAL 的「截屏仓库」、11 款非破坏可二次编辑矢量工具、PinWindow 独立置顶贴图、AVX2 / NEON 条带相位滚动长截图拼接以及离线 OCR / 二维码 FTS5 全文秒搜；同时打通 Windows 安装包/绿色包与 macOS 双架构 Developer ID 签名包（.app.zip）的退出时后台原子热升级，并将红黑主题品牌徽标重塑为「曜石鎏金星盘」，开放全部 29 个编辑与工具工作台自由最大化。",
      cl_120_k1_lbl: "区域与窗口智能合一捕获",
      cl_120_k1_sub: "多屏异构 DPI 冻结 · 异步防卡死 · 零 DWM 残影",
      cl_120_k2_lbl: "JXL 截屏仓库与全文秒搜",
      cl_120_k2_sub: "libjxl 高密归档 · 离线 OCR/二维码 + SQLite FTS5",
      cl_120_k3_lbl: "滚动长截图与无损二次编辑",
      cl_120_k3_sub: "条带相位拼接 · 11 工具矢量层 + 置顶贴图",
      cl_120_k4_lbl: "Win + macOS 全端无感升级",
      cl_120_k4_sub: "Developer ID 签名强校验 · 29 工作台最大化",
      cl_120_b1_code: "M1 · UNIFIED CAPTURE & JXL LIBRARY",
      cl_120_b1_title: "区域/窗口智能合一截图、多屏零残影遮罩与 JXL 截屏仓库",
      cl_120_b1_l1: "终结「区域/窗口」割裂入口：鼠标悬停自动经异步超时守护线程（UIA / MSAA 防挂死 < 100 ms）高亮子控件与窗口边界，左键按下拖拽无缝转为自由微调框选。",
      cl_120_b1_l2: "底层接入 Windows Graphics Capture 与 macOS ScreenCaptureKit 16-bit 无损反预乘管线，精准对齐多显示器混合缩放比（DPR）；隐藏宿主前强制关闭 DWM 过渡动画并 DwmFlush，彻底根除主窗白色残影。",
      cl_120_b1_l3: "新增基于 libjxl + SQLite WAL 的本地「截屏仓库」（体积较 PNG 节省约 60%），主工具栏增设一键直达按钮，设置页支持全局截图热键内联录制与空间/天数自动治理。",
      cl_120_b2_code: "M2 · RE-EDITABLE VECTORS & PINWINDOW",
      cl_120_b2_title: "11 工具非破坏矢量二次编辑、置顶贴图与零弹窗直达看图",
      cl_120_b2_l1: "截图遮罩内联 11 款共享矢量标注工具（箭头、序号气泡、矩形/椭圆、荧光笔、文字、隐私马赛克/高斯模糊等），经 WorkbenchHandoff 持久化矢量 JSON 图层，随时从截屏仓库重开皆可无损移动或改字。",
      cl_120_b2_l2: "新增独立置顶贴图 PinWindow：支持多张参考图悬浮桌面最前、滚轮平滑缩放、透明度微调、阴影边框与一键复制/另存。",
      cl_120_b2_l3: "重构「在看图器中打开」交互流：告别主窗与独立弹窗重复展示同一张图的反人类割裂，截图直接无缝载入主窗口画布并继承完整可编辑矢量栈；Enter 或双击选区即刻复制入剪贴板。",
      cl_120_b3_code: "M3 · SIMD SCROLL STITCH & OFFLINE FTS5",
      cl_120_b3_title: "SIMD 滚动长截图拼接与离线 OCR / 二维码全文检索索引",
      cl_120_b3_l1: "自研 ScrollStitchMatcher 跨架构 SIMD 滚动长截图引擎（AVX2 / SSE4.2 / ARM64 NEON 逐档位校验），自动剥离网页/IDE 固定顶底悬浮栏，通过条带相位特征匹配实现零重影长卷拼接。",
      cl_120_b3_l2: "后台按需懒加载离线 OCR（Windows.Media.Ocr 与 macOS Apple Vision 跨接缝重叠防漏行识别）及 quirc 二维码解码，日常不截屏零内存驻留，全程纯本地零数据外传。",
      cl_120_b3_l3: "构建 SQLite FTS5 + CJK 跨字段分词全文检索引擎：在截屏仓库输入图内任意中英文词组、报错码、二维码链接或来源应用名，千张历史截屏毫秒级精准命定位，并预留云同步扩展 SPI。",
      cl_120_b4_code: "OTA & UI · SEAMLESS UPDATE & OBSIDIAN GOLD",
      cl_120_b4_title: "Win / macOS 全端后台无感升级、曜石鎏金徽标与 29 工作台最大化",
      cl_120_b4_l1: "全平台无感静默升级闭环：Windows 同时提供免 UAC 安装版（setup.exe /VERYSILENT 后台静默覆盖）与绿色便携版（Zip-Slip 防护 + 事务回滚热替换，完整保留 data/ 用户配置）。",
      cl_120_b4_l2: "macOS 双架构（arm64 / x64 .app.zip）接入类 Sparkle 后台升级：经 /usr/bin/ditto 保真还原 Framework 软链、沙箱软链越界审计、SecStaticCodeCheckValidity 嵌套代码签名与官方 TeamIdentifier (BD39TQXG8W) 强校验，退出瞬间同卷双 rename 原子替换 JanusPic.app。",
      cl_120_b4_l3: "红黑主题全端徽标焕新为「曜石鎏金星盘」（斜向香槟鎏金立体金属圈 + 曜石径向底盘与偶像素光学对齐），并为全部 29 个编辑与工具工作台弹窗开放最大化按钮与高分屏自适应缩放预览。",
      cl_120_assets_title: "v1.2.0 官方全平台发行包（6 项）与 SHA-256 印鉴",
      cl_110_badge: "ARCHITECTURE MILESTONE · 系统架构里程碑",
      cl_110_date: "2026-12-29 · Tag v1.1.0 · Commit 634c20b",
      cl_110_h2: "全栈系统架构跃迁：QRhi RGBA16F 120Hz 硬件 3D-LUT、L3 条带融合管线、EOCD 瞬开归档与 60s 热驻沙箱 AI",
      cl_110_lead: "从「单算子 SIMD 加速」升维至「全栈数据流架构重构」：将 16-bit 源纹理与 33³ 浮点 3D-LUT 直接送入 D3D11 / Metal 片元着色器实现 <0.5 ms 120Hz 实时调色预览；以预热固定线程池与 24 行 L3 驻留 Halo 条带融合砍掉 16-bit 全链路冲印 384 MiB 峰值内存；借 EOCD <1 ms 尾目录解析让 300 页 CBZ 漫画在 4.90 ms 内瞬开首帧（提速 83.7×）；并引入 60 秒热驻沙箱 AI 守护与 .ort 图缓存——三台真机 1,016 项自动化测试 100% 通过，日常看图空闲内存增量严格保持 +0.0 MiB。",
      cl_110_k1_lbl: "300 页 CBZ 尾目录瞬开首帧",
      cl_110_k2_lbl: "120Hz RGBA16F 硬件 3D-LUT",
      cl_110_k3_lbl: "16-Bit 冲印 L3 融合省内存",
      cl_110_k4_lbl: "三台真机 CTest 全绿门禁",
      cl_110_k4_sub: "+0.0 MiB 空闲内存 · 体积仅 +72.2 KiB",
      cl_110_b1_code: "BATCH 01 · QRHI RGBA16F & 120HZ 3D-LUT",
      cl_110_b1_title: "GPU 高位深源纹理直通与 33³ 硬件 3D-LUT 实时调色",
      cl_110_b1_l1: "RhiResidencyWidget 原生上传 RGBA64 -> QRhiTexture::RGBA16F 半浮点源纹理（Apple Silicon 走 16 KiB 页对齐 MTLBuffer NoCopy 零拷贝），终结 CPU m_displayBase 8-bit 截断。",
      cl_110_b1_l2: "片元着色器内置三线性 33³ RGBA16F 3D-LUT 采样器（烘焙仅 0.50 ms M6 / 3.50 ms Win），单遍融合显示器 ICC、HDR PQ/HLG 色调映射与 14 滑杆调色预览。",
      cl_110_b1_l3: "新增 IGpuGradingPreviewService 宿主服务：拖动调色滑杆直刷 1.06 MiB 3D-LUT 纹理，视口帧耗时 < 0.5 ms（120Hz 满帧，较 CPU 重算提速 165×–280×），关闭或取消即时回退。",
      cl_110_b2_code: "BATCH 02 · PARALLELSTRIPS & L3 HALO FUSION",
      cl_110_b2_title: "预热原生线程池与 24 行 L3 驻留 Halo 条带融合引擎",
      cl_110_b2_l1: "构建零自旋预热固定原生线程池 janus::base::parallelForStrips，按物理大核与 ≥ 256 KiB 工作量门限自适应分派，彻底根除 QThreadPool 跨大小核抖动与析构竞态。",
      cl_110_b2_l2: "重构 ConvertEngine::developFull 16-bit 全链路冲印：将 6 次整图 DRAM 往返折叠为 24 行 L3 缓存驻留重叠 Halo 条带单遍流水，峰值内存直降 384 MiB，较 v1.0.0 提速 6.0×。",
      cl_110_b2_l3: "消除只读原图冗余 COW 触发，Windows i7-12700K 12.6 MP 16-bit 冲印推进至 165.92 ms，Apple M6 仅需 64.56 ms。",
      cl_110_b3_code: "BATCH 03 · EOCD <1MS CBZ & PROGRESSIVE I/O",
      cl_110_b3_title: "EOCD 极速漫画书册直读与 RAW / HEIC / JXL 渐进式快解",
      cl_110_b3_l1: "自研 ZipCentralDirectory 逆向扫描 ZIP/ZIP64 EOCD 尾目录（< 1 ms 建表 + 路径穿越/符号链接/解压炸弹三重防护），300 页 CBZ 首帧内存直出仅 4.90 ms (M6, 83.7×) / 12.63 ms (Win, 53.8×)。",
      cl_110_b3_l2: "后台多核独立打开文件描述符按 localHeaderOffset 并行解压直接落盘（零 .part + rename 元数据锁争用），300 页完整物化仅 17.77 ms (M6, 23.1×)。",
      cl_110_b3_l3: "打通 RawImageSource (LibRaw half_size 4× 拜耳快解)、HeifImageSource (硬件内嵌缩略项) 与 JxlImageSource 渐进式 readFrameScaled 视口首帧秒出，后台无闪烁补齐 1:1 全尺寸。",
      cl_110_b4_code: "BATCH 04 · 60S WARM AI DAEMON & WIN UMA",
      cl_110_b4_title: "60 秒热驻沙箱 AI 守护、.ort 图缓存与 Windows D3D11 UMA 探测",
      cl_110_b4_l1: "JanusAiWorker 新增 --daemon 长驻协议（LRU=1 单模型槽位）：首次 AI 抠图/超分/消除后热驻 60 秒实现二次交互零冷启，闲置 60 秒或主窗关闭即净退（日常看图 +0.0 MiB）。",
      cl_110_b4_l2: "全平台启用 ONNX Runtime ORT_ENABLE_ALL 持久化 .ort 图优化缓存（绑定模型 SHA-256 + ORT 版本，损坏缓存自动降级自愈），Windows Job / RLIMIT_AS 内存围栏与硬杀语义 100% 保持。",
      cl_110_b4_l3: "新增 Windows ID3D11Device3::CheckFeatureSupport(D3D11_FEATURE_ARCHITECTURE_INFO) 原生探测，在 Intel / AMD 核显机器精准识别硬件 UMA 架构并同步跳过冗余缓存。",
      cl_110_b5_code: "BATCH 05 · CLAHE / RETINEX / HDR SIMD SWEEP",
      cl_110_b5_title: "CLAHE 省内存 302 MiB、Retinex SSR 与 HDR 色调映射全链路矢量化",
      cl_110_b5_l1: "重构 Clahe.cpp：废除 3 张全图 W×H double Lab 缓冲（12MP 单次省下 302 MiB 峰值内存），改用小网格浮点统计 + AVX2 / SSE4.2 / NEON 流式双线性插值回写，提速 20.1× (Win 42.88 ms / M6 25.28 ms)。",
      cl_110_b5_l2: "重构 Retinex.cpp 与 DisplayColor.cpp：对数域 SSR 盒式高斯模糊全面接入 ParallelStrips + SIMD（省内存 144 MiB，M6 提速 7.9× 至 35.27 ms），CPU 兜底 HDR PQ/HLG 色调映射与软打样全线多核条带化。",
      cl_110_tbl_caption: "v1.1.0 三台物理真机系统架构基准实测中位数 (Release · P50 耗时与内存收益)",
      cl_110_assets_title: "v1.1.0 历史发行包与 SHA-256 印鉴",
      cl_101_badge: "SILICON MILESTONE · 硅基加速里程碑",
      cl_101_date: "2026-12-29 · Tag v1.0.1 · Commit 25b7614",
      cl_101_h2: "硅基算力觉醒：跨系统 OS × ISA 正交 SIMD 矩阵与 Apple Silicon 三位一体专属硬件直通",
      cl_101_k2_lbl: "Intel Mac 零专属算子共享提速",
      cl_101_k4_sub: "+0 MiB 空闲内存 · < +90 KiB 体积增量",
      cl_101_lead: "打破操作系统与芯片架构的藩篱：以一套正交编译单元隔离的 AVX2+FMA / SSE4.2 与 ARMv8 NEON 矢量算子池同时赋能 Windows、macOS 与 Linux，并在 Apple Silicon 上深入芯片统一内存（UMA）、16 核神经网络引擎（ANE）与 ImageIO 硬件媒体硅片——三台真机 19 项基准实测最高飙升 76.7 倍，空闲内存增量 +0 MiB，跨芯片逐位零误差（memcmp == 0）。",
      cl_101_b1_code: "BATCH 01 · ISA DISPATCH & CORE",
      cl_101_b1_title: "运行时微架构分派底座与微内核矢量化",
      cl_101_b1_l1: "新增 SimdDispatch (CPUID + OSXSAVE/XGETBV + ARMv8 NEON) 与 CMake 多编译单元指令集物理隔离，老旧 CPU 零非法指令风险。",
      cl_101_b1_l2: "矢量化 Precision 16-bit ↔ float 归一化、RGBA64 通道变换及 ImagePyramid 四叉树金字塔构建（浮点区域下采样提速 9.8×）。",
      cl_101_b1_l3: "支持 JANUS_FORCE_SIMD_ISA 向下钳制覆写，单机即可完成多档位逐像素回归验证。",
      cl_101_b2_code: "BATCH 02 · IMGKERNEL VECTOR ENGINE",
      cl_101_b2_title: "自研算子库 imgkernel 重采样与几何加速",
      cl_101_b2_l1: "8-bit 与 16-bit 可分离 Lanczos4 / Mitchell 水平与垂直卷积全面 AVX2+FMA 与 NEON 化，6MP 图像单核提速 10.3×，M6 多核仅需 3.55 ms。",
      cl_101_b2_l2: "任意角度旋转与仿射几何重映射（Warp）矢量化加速达 8.1×，彻底消除 MSVC CRT lround / fmod 标量瓶颈。",
      cl_101_b2_l3: "全目标统一施加 -ffp-contract=off 与 /fp:precise，确保 Scalar / SSE4.2 / AVX2 / NEON 跨档位输出严格 memcmp == 0。",
      cl_101_b3_code: "BATCH 03 · 16-BIT COLOR & 3D LUT",
      cl_101_b3_title: "精密调色、无除法清晰度卷积与 .cube 3D LUT",
      cl_101_b3_l1: "ColorAdjust 清晰度无除法盒式近似高斯卷积在 Windows x64 上从 6,902.6 ms 骤降至 90.0 ms（76.7×），Intel Mac 免费提速 24.7×，Apple M6 提速 11.9×（34.0 ms）。",
      cl_101_b3_l2: "17³ .cube 3D LUT 三线性插值提速 32.6×（Win x64）、10.0×（Intel Mac）与 7.3×（Apple M6 12.7 ms）。",
      cl_101_b3_l3: "14 滑杆全管线曲线 + 8 色相最坏分支 HSL 与 ConvertEngine 16-bit RAW 冲印全链路 SIMD 化（16.0×–17.6× 提速）。",
      cl_101_b4_code: "BATCH 04 · APPLE SILICON EXCLUSIVE",
      cl_101_b4_title: "Apple Silicon (M1–M6) 三大硅片级专属硬件直通",
      cl_101_b4_l1: "UMA 统一内存 ↔ QRhi::Metal 零拷贝纹理桥：16 KiB 页对齐分配 + MTLBuffer NoCopy 直接驻留 GPU，跳过 uploadTexture 拷贝，并具备 Qt COW 并发写入无撕裂保护。",
      cl_101_b4_l2: "CoreML EP（16 核 ANE + Apple GPU）持久化编译缓存：自动落盘复用 .mlmodelc 预编译构件，具备只读/损坏缓存三级自愈回退。",
      cl_101_b4_l3: "ImageIO + Accelerate/vImage 进程内缩略图：直调 CGImageSource 硬件解码与 vImage SIMD 反预乘，省去 QuickLook XPC 跨进程开销。",
      cl_tbl_caption: "三台实机代表算子 A/B 实测中位数对比 (Release · P50 耗时)",
      cl_tbl_col_op: "基准测试场景",
      cl_tbl_col_win: "Win x64 (i7-12700K)",
      cl_tbl_col_macx: "Mac Intel (i9-8950HK)",
      cl_tbl_col_m6: "Mac Apple M6 (arm64)",
      cl_101_assets_title: "v1.0.1 官方签名发行包与 SHA-256 印鉴",
      cl_100_badge: "GENESIS MILESTONE · 首发里程碑",
      cl_100_date: "2026-12-28 · Tag v1.0.0",
      cl_100_h2: "破晓初啼：一体两面七域微内核、二十八宿插件矩阵与三端正式首发",
      cl_100_lead: "JanusPic｜双映首个正式版里程碑：确立「内守极简澄镜，外拓二十八宿洪炉」的双面架构，实现 0.025 ms 帧缓存直达、96 MiB 四叉树瓦片金字塔、16-bit RGBA64 单遍色彩管理、进程隔离本地 AI，并同步推出 Windows x64 绿色便携版与 macOS 双架构 Developer ID 签名 DMG。",
      cl_100_b1_code: "PILLAR 01 · MIRROR MICRO-KERNEL",
      cl_100_b1_title: "七域极速看图微内核与十六位色彩光路",
      cl_100_b1_l1: "代际令牌异步解码 + 邻帧预读 + 墓碑防误伤 LRU 缓存（命中延迟 0.025 ms，万图目录滚动每步 4.2 ms）。",
      cl_100_b1_l2: "96 MiB 封顶四叉树瓦片金字塔与分块 TIFF 原生区域直读；完整保留 RGBA64 / Grayscale16 精度与单遍显示器 ICC 映射。",
      cl_100_b1_l3: "原生支持 JPEG / PNG / WebP / APNG / HEIC / AVIF / JXL / RAW / OpenEXR / PSD 及 ZIP / RAR / 7z / CBZ 免解压漫画书册直读。",
      cl_100_b2_code: "PILLAR 02 · 28-PLUGIN FORGE & SANDBOX AI",
      cl_100_b2_title: "二十八宿按需插件工坊与双架构签名发行",
      cl_100_b2_l1: "janus-plugin-2.3 双重 ABI 门禁统摄 28 款内置插件（16 常驻协同 + 12 静态清单懒加载，启动零驻留损耗），共享 EditorSession 全局无损撤销栈。",
      cl_100_b2_l2: "独立沙箱进程 JanusAiWorker 承载纯离线 BiRefNet / MODNet 抠图、Real-ESRGAN 超分与 LaMa 智能消除，寸图不离本机。",
      cl_100_b2_l3: "完成 Windows 10/11 x64 绿色版与 macOS (Apple Silicon arm64 & Intel x64) Developer ID Application 签名发行。",
      cl_100_assets_title: "v1.0.0 历史归档包与 SHA-256 印鉴"
    },
    en: {
      doc_title: "JanusPic — Two-Faced Desktop Image Viewer & Studio (v1.2.1 Capture Studio & Seamless OTA)",
      doc_title_dl: "Download Center — JanusPic v1.2.1",
      doc_title_cl: "Changelog — JanusPic Release Chronicle",
      doc_title_404: "404 — JanusPic",
      skip_link: "Skip to main content",
      brand_aria: "JanusPic Home",
      nav_aria: "Main navigation",
      vernier_aria: "Chapter vernier navigation",
      hero_wordmark_sub: "",
      nav_anatomy: "3D Space",
      nav_diptych: "Duality",
      nav_hexad: "Six Modes",
      nav_optics: "Optics",
      nav_silicon: "Arch & Silicon",
      nav_changelog: "Changelog",
      gh_repo_aria: "GitHub Open-Source Repository (opens in new tab)",
      header_dl: "Get v1.2.1",
      theme_light_pill: "Cyan · Mirror",
      theme_light_prefix: "CYAN // ",
      theme_light_name: "MIRROR",
      theme_dark_pill: "Crimson · Forge",
      theme_dark_prefix: "CRIMSON // ",
      theme_dark_name: "FORGE",
      theme_btn_suffix: "Switch brand theme",
      lang_btn_text: "中文",
      lang_btn_aria: "中文 — 切换界面语言为简体中文",
      vernier_0: "00 · Dawn",
      vernier_1: "01 · Space",
      vernier_2: "02 · Duality",
      vernier_3: "03 · Hexad",
      vernier_4: "04 · Optics",
      vernier_5: "05 · Silicon",
      vernier_6: "06 · Stars",
      vernier_7: "07 · Seal",
      logo_alt: "JanusPic brushed metallic dual-petal emblem",
      wing_left_kicker: "A GLASS FOR EYES THAT LOOK",
      wing_left_title: "Still Mirror · True to Every Hue",
      wing_left_desc: "RGBA16F 120Hz Stage · 4.9 ms CBZ Open",
      wing_right_kicker: "A FORGE FOR HANDS THAT MAKE",
      wing_right_title: "Living Forge · Capture & Craft",
      wing_right_desc: "JXL Capture Vault · SIMD Scroll Stitch · 120Hz 3D-LUT · Seamless OTA",
      wing_chip_plugins: "JXL Capture",
      wing_chip_lazy: "SIMD Stitch",
      wing_chip_ai: "Seamless OTA",
      gold_tagline: "ONE VISION · TWO FACES",
      hero_rel_badge: "NEW · v1.2.1",
      hero_rel_text: "Next-Gen Capture Studio & Seamless OTA: Unified Region/Window Capture + JXL Library · 11 Re-Editable Vector Tools + PinWindow · SIMD Scroll Stitch + Offline FTS5 OCR · Win/macOS Silent Auto-Update · Obsidian-Gold Emblem & 29 Maximizable Dialogs",
      hero_slogan: "A serene glass for eyes that contemplate; a precision forge for hands that shape.",
      hero_lead: "One dual-souled desktop instrument—engineered for RGBA16F zero-copy viewing clarity, smart JXL screen capture, and L3-fused silicon-native modular craft.",
      hero_cta_main: "Download v1.2.1 (Win / macOS)",
      hero_cta_gh: "GitHub Release",
      hero_cta_cl: "v1.2.1 Changelog",
      hero_cta_sub: "SHA256SUMS.txt",
      hero_sys: "Windows 10/11 x64 · macOS Apple Silicon & Intel · JXL Capture Studio / RGBA16F 120Hz / Seamless OTA",
      v120_kicker: "NEW IN v1.2.1 · FLAGSHIP CAPABILITIES",
      v120_h2: "All-in-One Mastery: Next-Gen JXL Capture Studio & Cross-Platform Seamless OTA",
      v120_p: "No more juggling separate background apps for image viewing, screen capture, scroll stitching, and floating references. Built atop our 0.025 ms viewing micro-kernel, JanusPic v1.2.1 delivers the complete M1–M3 Screenshot Studio with offline full-text JXL indexing plus Chrome/Sparkle-style silent auto-updates across Windows and dual-arch macOS.",
      v120_arena_kicker: "FOUR FLAGSHIP PILLARS OF v1.2.1 · M1–M3 CAPTURE, SEAMLESS OTA & CRAFT",
      v120_arena_title: "Four Core Breakthroughs in v1.2.1: From Smart JXL Capture to Atomic Auto-Updates",
      v120_arena_chip: "Tag v1.2.1 · Win x64 Dual Editions + macOS Dual-Arch Developer ID Signed",
      v120_cta_dl: "Download v1.2.1 Official Release",
      v120_cta_cl: "Read Full v1.2.1 Changelog & 6-Package SHA-256 Seals →",
      copy_hint: "Copy SHA-256",
      copied_hint: "SHA-256 Copied",
      ch1_kicker: "CHAPTER I · SPATIAL ANATOMY",
      ch1_h2: "Anodized Frame. Achromatic Stage. Stratified Precision.",
      ch1_p: "A great viewer knows how to step back before the artwork. Twin anodized metal bars anchor the window's geometry while the central stage remains strictly achromatic—never tinting your perception—as loupe, histogram, and aerial navigator float cleanly on independent optical planes.",
      perspective_assembled: "Assembled Workspace",
      perspective_exploded: "3D Exploded Strata",
      window_aria: "Interactive preview of the JanusPic desktop window and four optical strata",
      tabs_aria: "Switch between six usage modes",
      menu_file: "File",
      menu_edit: "Edit",
      menu_view: "View",
      menu_plugins: "Plugins",
      menu_settings: "Settings",
      menu_help: "Help",
      qb_prev: "Prev",
      qb_next: "Next",
      qb_fit: "Fit",
      qb_full: "Fullscreen",
      filmstrip_label: "Filmstrip · 5 / 128",
      artwork_aria: "Snow Peak at Dawn 16-bit optical sample",
      loupe_aria: "8x pixel lattice loupe",
      aerial_aria: "Aerial viewport navigator",
      callout_l0: "L0 · Quadtree Tiles (-54px)",
      callout_l1: "L1 · Achromatic Canvas (+2px)",
      callout_l2: "L2 · Metallic Chrome (+46px)",
      callout_l3: "L3 · Optical HUDs (+96px)",
      ch2_kicker: "CHAPTER II · ARCHITECTURAL DUALITY",
      ch2_h2: "Minimalist Kernel Within. Boundless Forge Without.",
      ch2_p: "Great software resists bloat without sacrificing mastery. Across a strict dual-ABI boundary, JanusPic keeps its viewing kernel razor-lean for sub-millisecond responsiveness, while twenty-eight specialized plugins awaken only on demand—isolated, versioned, and incapable of disturbing the calm of viewing.",
      monument_aria: "3D isometric coupling monument between the Mirror micro-kernel and the Forge plugin architecture",
      monument_badge: "ISOMETRIC · COUPLING MONUMENT",
      monument_left_title: "Magic & Stream Dispatch",
      monument_left_handoff: "Single-Open Handle Handoff",
      monument_left_handoff_sub: "Magic Header → IImageSource",
      monument_left_delay: "On-Demand /DELAYLOAD",
      monument_left_delay_sub: "Codec & DLL Deferred Channel",
      monument_core_title: "Core Micro-Kernel Prism · 7 Pillars",
      monument_k1_sub: "ImageSourceRegistry",
      monument_k2_sub: "DocumentSession",
      monument_k3_sub: "96 MiB Tile Cache",
      monument_k4_sub: "DirectoryNavigator",
      monument_k5_sub: "RGBA64 / ICC",
      monument_k6_sub: "Breakpad + HeavyWorkLimit",
      monument_k7_sub: "UI Base & Dual Theme",
      monument_right_title: "Dual-ABI Gate & Job Sandbox",
      monument_right_abi: "janus-plugin-2.3 Dual-ABI Gate",
      monument_right_abi_sub: "manifest.abi + janus_plugin_abi() → 28 Plugins",
      monument_job_title: "Windows Job Physical Isolation",
      monument_job_sub: "Named Pipe IPC · Memory Cap · Kill-on-Close",
      monument_zero_bloat: "Zero Inference Bloat in Host",
      d_l1_t: "Generational Async & Neighbor Prefetch",
      d_l1_k: "KERNEL · 01",
      d_l1_d: "Each page turn issues a generation token to cancel stale decodes at once; a byte-capped LRU cache with tombstones keeps rapid flipping effortless.",
      d_l1_m: "FrameCache 0.025 ms Zero-Copy Hit",
      d_r1_t: "Static Stubs & Twelve Lazy Plugins",
      d_r1_k: "FORGE · 01",
      d_r1_d: "Of 28 built-in plugins, 12 low-frequency command plugins register menus and shortcuts from manifest stubs alone—zero DLL residency until clicked.",
      d_r1_m: "16 Resident · 12 On-Demand",
      d_l2_t: "96 MiB Quadtree Tile Pyramid",
      d_l2_k: "KERNEL · 02",
      d_l2_d: "Tiled TIFFs use native region reads while giant images build in-memory pyramids; only visible 512×512 tiles at display DPR are decoded.",
      d_l2_m: "96 MiB Tile Cache · 56.7 ms Paint P50",
      d_r2_t: "Versioned Session & Global Undo Stack",
      d_r2_k: "FORGE · 02",
      d_r2_d: "Crop, color, filters, annotation, and mosaic all commit through EditorSession; stale async outputs are rejected along one unified undo timeline.",
      d_r2_m: "EditorSession Unified Reversible Stack",
      d_l3_t: "16-Bit Depth & Single-Pass Color",
      d_l3_k: "KERNEL · 03",
      d_l3_d: "Preserves full RGBA64 and Grayscale16 precision; embedded ICC and monitor profiles map in one display pass without ever mutating source pixels.",
      d_l3_m: "65,536 Tonal Steps · Clean Source",
      d_r3_t: "Zero-OpenCV Custom Operator Core",
      d_r3_k: "FORGE · 03",
      d_r3_d: "Stripping bulky external vision libs, Lanczos resampling, CLAHE contrast, Retinex boost, K-Means palettes, and lensfun optics live inside lean imgkernel.",
      d_r3_m: "imgkernel + lensfun · Zero Bloat",
      d_l4_t: "Direct Archive Books & 10k Browsing",
      d_l4_k: "KERNEL · 04",
      d_l4_d: "Open ZIP, RAR, 7z, and CBZ manga directly without manual extraction; 10,000-photo folders scroll at 4.2 ms per step within a 220 MiB ceiling.",
      d_l4_m: "4.2 ms 10k Scroll · 220 MiB Peak",
      d_r4_t: "Windows Job Sandbox & Local AI",
      d_r4_k: "FORGE · 04",
      d_r4_d: "BiRefNet matting, Real-ESRGAN upscale, and LaMa inpaint run offline inside a Job-capped worker—killed cleanly on cancel, zero uploads.",
      d_r4_m: "JanusAiWorker.exe · Offline Only",
      ch3_kicker: "CHAPTER III · THE HEXAD OF MODES",
      ch3_h2: "Six Disciplines. One Unwavering Compass.",
      ch3_p: "From instant viewing and office capture to photo culling, 16-bit retouching, dual-page manga reading, and batch delivery—six task modes flank the central stage. Yet core navigation never shifts a pixel, preserving effortless muscle memory while Ctrl+K commands the entire arsenal.",
      hexad_aria: "Six usage mode symmetric selector",
      hexad_triad_left: "VIEWING TRIAD",
      hexad_triad_right: "CRAFTING TRIAD",
      m_tab_0: "Daily Viewing",
      m_tab_1: "Capture & Office",
      m_tab_2: "Organize & Cull",
      m_tab_3: "Retouch & Create",
      m_tab_4: "Manga & Long Strip",
      m_tab_5: "Batch & Output",
      m1_aerial_lbl: "AERIAL · 100%",
      m1_film_lbl: "Filmstrip Rail · 3 / 128",
      m2_ocr_badge: "Offline OCR Complete · Data Stays Local",
      m2_ocr_sample: "2026 Q4 Review · Hexad Modes · ABI 2.3",
      m3_badge_best: "★ Best",
      m3_badge_pick: "Pick",
      m3_badge_reject: "Reject",
      m3_badge_pending: "Pending",
      m3_rating_lbl: "4 / 4 Sync Focus · P Pick / X Reject",
      m4_before_lbl: "A · Raw",
      m4_after_lbl: "B · Retinex",
      m4_curve_title: "RGB Curve · 14 Sliders",
      m5_capsule: "12–13 / 42 · CBZ Direct",
      m5_rtl_lbl: "RTL Spread · Spine Crease",
      m6_in_lbl: "36 Queued",
      m6_step_1: "Resize 2048px",
      m6_step_2: "Watermark",
      m6_step_3: "WebP",
      m6_out_done: "36 / 36 Done",
      m6_out_guard: "HeavyWorkLimit Guard",
      ch4_kicker: "CHAPTER IV · PRECISION OPTICS",
      ch4_h2: "Gigapixels Light as Air. Sixty-Five Thousand Tones Intact.",
      ch4_p: "Brute-force decoding chokes on gigapixel scans and 16-bit negatives. JanusPic slices massive canvases through a viewport-driven quadtree pyramid while preserving 65,536 tonal steps per channel through a single-pass display ICC pipeline.",
      opt_l_t: "3D Quadtree Tile Pyramid",
      opt_l_k: "SQUARE · PYRAMID",
      pyramid_aria: "Pyramid tier selector",
      pyramid_l2_lbl: "L2 · 1×1 Overview (+56px)",
      pyramid_l1_lbl: "L1 · 2×2 Mid-Mip (+28px)",
      pyramid_l0_lbl: "L0 · 4×4 512² (0px)",
      pyramid_undecoded: "Dashed tiles: Undecoded · Zero RAM · 96 MiB LRU",
      opt_l_d: "L2 overview (1×1), L1 mid-mip (2×2), and L0 exact (4×4 · 512×512) tiles dispatch strictly inside the viewport frustum within a 96 MiB LRU budget—zero decoding outside view.",
      opt_r_t: "16-Bit RGBA64 & Single-Pass ICC",
      opt_r_k: "CIRCLE · 16-BIT ICC",
      opt_ramp_aria: "8-bit vs 16-bit tonal ramp comparator",
      opt_ramp_8: "8-bit · 256-Step Banding",
      opt_ramp_16: "RGBA64 · 65,536 Continuous Tones",
      opt_path_aria: "m_source single-pass color diversion path",
      opt_msource_lbl: "m_source Decode Buffer",
      opt_msource_sub: "Immutable · 16-bit Source",
      opt_branch_disp: "Display Branch · 1-Pass HDR/ICC",
      opt_branch_disp_sub: "→ m_displayBase Output",
      opt_branch_edit: "Edit & Save Branch",
      opt_branch_edit_sub: "Picker · EditorSession · SafeSaver",
      opt_r_d: "Normalized float math preserves 65,536 levels per channel in RGBA64 / Grayscale16. Display ICC maps in one pass to m_displayBase while color picker, EditorSession, and SafeSaver read pure m_source.",
      metrics_aria: "Measured performance benchmarks",
      m1_val: "0.025 ms",
      m1_lbl: "Zero-Copy FrameCache Hit",
      m1_note: "cache/open-hit-png16-noise P50 (25 μs implicit sharing)",
      m2_val: "56.7 ms",
      m2_lbl: "Sequential Page-Turn Paint",
      m2_note: "tGuiPerfBenchmark:navigation P50 (native DPR=2)",
      m3_val: "4.2 ms",
      m3_lbl: "10,000-Image Folder Scroll",
      m3_note: "browse-10000 scroll step P50 (220.2 MiB peak RAM)",
      m4_val: "85.4 MiB",
      m4_lbl: "Lean Private RAM Footprint",
      m4_note: "28 plugins ready on JPG (12 lazy + /DELAYLOAD)",
      si_kicker: "CHAPTER V · SILICON & SYSTEM ARCHITECTURE",
      si_h2: "From Microarchitectural SIMD to 120Hz RGBA16F GPU Pipelines.",
      si_p: "Beyond single-operator vectorization, JanusPic v1.1.0 re-architects the entire dataflow atop our cross-OS 256-bit AVX2+FMA / ARMv8 NEON & Metal UMA foundation: pushing 16-bit source textures and 33³ 3D-LUTs straight into 120Hz GPU shaders, slashing 384 MiB of peak RAM via 24-row L3 halo strip fusion, and opening 300-page CBZ archives in 4.90 ms.",
      si_k1_tag: "CBZ EOCD INSTANT OPEN",
      si_k1_val: "83.7×",
      si_k1_lbl: "300-Page CBZ First Frame",
      si_k1_sub: "410.1 ms → 4.90 ms (M6) · Win 12.63 ms (53.8×)",
      si_k2_tag: "QRHI RGBA16F 3D-LUT",
      si_k2_val: "< 0.5 ms",
      si_k2_lbl: "120Hz Live GPU Color Viewport",
      si_k2_sub: "0.50 ms 33³ float LUT bake · Zero 8-bit truncation",
      si_k3_tag: "L3 HALO STRIP FUSION",
      si_k3_val: "-384 MiB",
      si_k3_lbl: "16-Bit Develop Peak RAM Saved",
      si_k3_sub: "24-row L3 strip fusion (6.0×) · CLAHE saves 302 MiB",
      si_k4_tag: "PEAK VECTOR & PARITY",
      si_k4_val: "76.7×",
      si_k4_lbl: "Bit-Exact Cross-ISA Speedup",
      si_k4_sub: "AVX2 / SSE4.2 / NEON strict memcmp == 0 · +0 MiB idle",
      si_arena_kicker: "EMPIRICAL ARCHITECTURE TELEMETRY · v1.0.0 → v1.1.0 3-MACHINE BENCHMARKS",
      si_arena_title: "Three Real Machines · Five Core Architectural Pipelines Measured Live",
      si_tabs_aria: "Select hardware benchmark machine",
      si_tab_win: "Windows x64 · i7-12700K",
      si_tab_arm: "Apple Silicon · Apple M6",
      si_tab_macx64: "macOS Intel · i9-8950HK",
      si_b1_name: "33³ RGBA16F GPU 3D-LUT Bake & Live Stage (120Hz)",
      si_b2_name: "Division-Free Clarity Convolution (AVX2+FMA / NEON)",
      si_b3_name: "300-Page .cbz Comic EOCD Tail-Directory First Frame",
      si_b4_name: "12MP CLAHE Local Contrast L3 Streaming (-302 MiB RAM)",
      si_b5_name: "12.6MP 16-Bit Develop 24-Row Halo Fusion (-384 MiB RAM)",
      si_bar_base: "v1.0.0 Base",
      si_bar_simd: "v1.1.0 Arch",
      si_inv_left: "Production Budget: +0.0 MiB idle viewing RAM delta · +72.2 KiB total v1.1.0 ZIP delta",
      si_inv_right: "3-Machine Gate: 1,016 / 1,016 CTest 100% PASS · Cross-ISA memcmp == 0",
      si_v110_kicker: "ARCHITECTURE FOUNDATION · FIVE-PILLAR DATAFLOW OVERDRIVE",
      si_v110_title: "Five Full-Stack System Architecture Foundations (GPU 3D-LUT · L3 Fusion · EOCD · Warm AI)",
      si_v110_chip: "Commit 634c20b · Verified Across Win D3D11 & macOS Metal",
      si_l_t: "Orthogonal ISA Matrix: One Kernel Pool, Three Operating Systems",
      si_l_k: "X86_64 & ARM64 · ORTHOGONAL SIMD",
      si_l_p1_t: "Runtime CPUID + XGETBV Safe Dispatch",
      si_l_p1_b: "Zero SIGILL",
      si_l_p1_d: "Isolating SSE4.2, AVX2+FMA+F16C, and ARMv8 NEON into dedicated translation units prevents VEX leakage—older CPUs step down safely while modern chips run at full width.",
      si_l_p2_t: "Shared x86_64 Engine (Windows + Linux + Intel Mac)",
      si_l_p2_b: "256-bit AVX2",
      si_l_p2_d: "With zero macOS-Intel-specific operator code, Intel Macs directly inherit the shared AVX2+FMA vector pool—delivering up to a 24.7× measured speedup automatically.",
      si_l_p3_t: "Unified ARM64 NEON (Apple Silicon + ARM Linux)",
      si_l_p3_b: "128-bit NEON",
      si_l_p3_d: "16-bit Precision normalization, quadtree pyramid building, Lanczos4 resampling, and 14-slider grading run natively on ARMv8 NEON—resampling 6MP in 3.55 ms on M6.",
      si_r_t: "Apple Silicon Trinity: Direct Access to M-Series Custom Silicon",
      si_r_k: "M1–M6 EXCLUSIVE · UMA + ANE + MEDIA",
      si_r_p1_t: "Unified Memory (UMA) ↔ Metal Zero-Copy Bridge",
      si_r_p1_b: "MTLBuffer NoCopy",
      si_r_p1_d: "16 KiB page-aligned buffers wrap directly via newBufferWithBytesNoCopy into QRhi::Metal textures—eliminating uploadTexture copies with automatic Qt COW write-detach safety.",
      si_r_p2_t: "CoreML 16-Core ANE Persistent Model Cache",
      si_r_p2_b: "ANE + GPU",
      si_r_p2_d: "JanusAiWorker compiles ONNX models into persistent .mlmodelc caches (MLProgram + ALL compute units) for instant reuse across runs, backed by 3-tier self-healing fallback.",
      si_r_p3_t: "In-Process ImageIO Media Engine + Accelerate vImage",
      si_r_p3_b: "vImage SIMD",
      si_r_p3_d: "Bypasses QuickLook cross-process XPC via in-process CGImageSource hardware subsampling (global cache disabled) and vImageUnpremultiplyData_RGBA8888 SIMD unpremultiply.",
      si_cta_cl: "Read Full 3-Machine Benchmark Report & v1.2.1 / v1.1.0 Changelog →",
      si_cta_dl: "Download v1.2.1 Official Release",
      ch5_kicker: "CHAPTER VI · CONSTELLATION OF TWENTY-EIGHT",
      ch5_h2: "Twenty-Eight Built-In Instruments. Twelve Sleeping Until Summoned.",
      ch5_p: "From lossless JPEG geometry, lensfun optics, and 16-bit color grading to offline OCR, comic splitting, and sandboxed AI—twenty-eight plugins stand in formation behind strict permission gates, twelve remaining dormant at zero RAM cost until invoked.",
      filter_aria: "Plugin constellation residency filter",
      flt_all: "All 28 Instruments (28)",
      flt_res: "Resident (16)",
      flt_lazy: "On-Demand Lazy · Zero Startup RAM (12)",
      flt_announce_all: "Showing all 28 built-in plugins",
      flt_announce_res: "Highlighting 16 resident plugins",
      flt_announce_lazy: "Highlighting 12 on-demand lazy plugins",
      pg1_t: "Editing",
      pg2_t: "Local AI",
      pg3_t: "Tools & Office",
      pg4_t: "Experience",
      plugin_lazy_badge: "Lazy",
      p_geometry: "Geometry Transform",
      ps_geometry: "Lossless JPEG Rotate",
      p_resize: "Resize",
      ps_resize: "Lanczos Resampling",
      p_color: "Color Adjust",
      ps_color: "14 Sliders / Curves / HSL",
      p_enhance: "Auto Enhance",
      ps_enhance: "CLAHE / Retinex",
      p_filters: "Filters",
      ps_filters: "28 Presets + .cube LUT",
      p_redeye: "Red-Eye Removal",
      ps_redeye: "Portrait Red-Eye Fix",
      p_lens: "Lens Correction",
      ps_lens: "lensfun Optics",
      p_watermark: "Watermark",
      ps_watermark: "Text / Image Overlay",
      p_frame: "Art Frame",
      ps_frame: "EXIF Plate Border",
      p_mosaic: "Privacy Mosaic",
      ps_mosaic: "Pixel / Blur / Solid",
      p_annotation: "Vector Annotation",
      ps_annotation: "11 Non-Destructive Tools",
      p_palette: "Color Palette",
      ps_palette: "K-Means Extraction",
      p_convert: "Format & RAW Convert",
      ps_convert: "Batch Convert & RAW Dev",
      p_matting: "AI Matting",
      ps_matting: "Solid / BiRefNet / MODNet",
      p_upscale: "AI Super Resolution",
      ps_upscale: "Real-ESRGAN 2× / 4×",
      p_inpaint: "AI Object Removal",
      ps_inpaint: "LaMa Region Inpaint",
      p_models: "AI Model Hub",
      ps_models: "SHA-256 & Storage Control",
      p_batch: "Batch Pipeline",
      ps_batch: "Multi-Step Queue",
      p_screenshot: "Smart Screenshot Suite",
      ps_screenshot: "Unified / Scroll / JXL Vault",
      p_collage: "Collage Builder",
      ps_collage: "Grid & Long Strip Stitch",
      p_split: "Long Image Split",
      ps_split: "Smart Strip Slicer",
      p_pdf: "Image to PDF",
      ps_pdf: "Multi-Page PDF Export",
      p_qrcode: "QR Code Tool",
      ps_qrcode: "quirc + Generator",
      p_ocr: "Offline OCR",
      ps_ocr: "Windows.Media.Ocr + Tables",
      p_sorting: "Sort & Filter",
      ps_sorting: "Live Directory Filter",
      p_favorites: "Favorites",
      ps_favorites: "M3U / JSON Export",
      p_keybindings: "Keybindings",
      ps_keybindings: "Inline Key Recorder",
      p_magnifier: "Magnifier",
      ps_magnifier: "Hold Left / M Toggle",
      formats_aria: "Supported codec formats",
      fmt_g1: "Everyday & Motion",
      fmt_g2: "Next-Gen Codecs",
      fmt_g3: "Pro Camera & Studio",
      fmt_g4: "Direct Archives & Media",
      fmt_p_jpeg: "JPEG (Lossless Rotate)",
      fmt_p_webp: "WebP (Static / Animated)",
      fmt_p_avif: "AVIF (dav1d High-Bit)",
      fmt_p_svg: "SVG / SVGZ (Sandboxed Raster)",
      fmt_p_video: "MP4 / MOV / MKV / AVI / WebM (Explorer Thumbnails)",
      ch6_kicker: "EPILOGUE · COVENANT & RELEASE",
      dl_h2: "Covenant & Release: Acquire JanusPic 1.2.1",
      dl_p: "Self-contained with Qt 6.10 runtime, M1–M3 JXL Screenshot Studio, QRhi RGBA16F 120Hz viewport, L3 strip fusion pipeline, EOCD instant archive engine, and cross-platform silent auto-updates.",
      cov1_tag: "ZERO SILENT NETWORK",
      cov1_t: "Zero Silent Network",
      cov1_d: "Viewing, editing, and local AI run fully offline; network calls occur only when you fetch models or check updates.",
      cov2_tag: "ZERO DRIVE INDEXING",
      cov2_t: "Zero Drive Indexing",
      cov2_d: "Opens only the file you pick and scans only the active folder; no background indexer or hidden media database.",
      cov3_tag: "ZERO KERNEL BLOAT",
      cov3_t: "Zero Kernel Bloat",
      cov3_d: "Self-contained archive with Qt 6.10 & pro codecs; warm AI daemon auto-exits after 60s idle, and deleting the folder removes all.",
      altar_title: "Acquire JanusPic 1.2.1",
      dl_specs: "Windows 10/11 (x64) Installer & Portable · macOS Apple Silicon (arm64) & Intel (x64) Developer ID Signed · v1.2.1 Seamless Auto-Update",
      dl_quick_win_exe: "Windows Installer (.exe · 51.9 MB)",
      dl_quick_win: "Windows Portable (.zip · 63.9 MB)",
      dl_quick_mac_arm: "macOS Apple Silicon (.dmg · 55.6 MB)",
      dl_quick_mac_x64: "macOS Intel (.dmg · 55.8 MB)",
      epilogue_cta_sha: "Verify SHA256SUMS.txt",
      oss_repo_link: "GitHub Repository",
      oss_src_link: "v1.2.1 Corresponding Source",
      oss_lic_link: "GPL-3.0 / Apache-2.0 Licensing",
      dl_verify_lbl: "CRYPTOGRAPHIC SEAL · SHA-256",
      sha_aria: "Full SHA-256 verification digest",
      dl_cli_lbl: "CLI Invocation · Launch Flags",
      dl_cli_note: "Single-instance reuse by default; supports tray start, fullscreen, and slideshow.",
      footer_license: "Combined release distributed under GPL-3.0-or-later (original kernel & plugin code retains Apache-2.0; full notices & third-party licenses in bundled LICENSING.md and licenses/).",
      nf_nav_badge: "HTTP 404 · MERIDIAN NULL",
      nf_home_short: "Home",
      nf_stage_aria: "HTTP 404 golden ratio astrolabe stage",
      nf_kicker: "HTTP 404 · COORDINATE VOID",
      nf_coord: "MERIDIAN 0° · NO FRAME FOUND",
      nf_title: "Astray Beyond the Frame",
      nf_sub: "No frame resides at these coordinates. Return to the JanusPic home page.",
      nf_cta_home: "Return to JanusPic Home",
      footer_dl_nav: "Download",
      footer_cl_nav: "Changelog",
      footer_priv_nav: "Privacy & Signing",
      oss_csp_link: "Code Signing Policy",
      dlp_kicker: "RELEASE v1.2.1 · OFFICIAL DOWNLOAD CENTER",
      dlp_title: "Download JanusPic v1.2.1",
      dlp_lead: "Next-gen Capture Studio & Cross-Platform Seamless OTA release—integrating unified region/window smart capture, JXL Screenshot Library, 11-tool re-editable vector layers, PinWindow floaters, SIMD scroll stitching, and offline FTS5 OCR search across Windows 10/11 (x64) Installer/Portable and Developer ID signed dual-arch macOS DMG / .app.zip bundles.",
      dlp_tabs_aria: "Select operating system and CPU architecture",
      dlp_tab_win: "Windows 10 / 11",
      dlp_tab_mac_arm: "macOS Apple Silicon",
      dlp_tab_mac_x64: "macOS Intel",
      dlp_chip_ver: "v1.2.1 Stable · Capture Studio & Seamless OTA",
      dlp_chip_os: "Windows 10 / 11 (64-bit x64 · WGC + D3D11 RGBA16F + AVX2)",
      dlp_chip_size: "51.9 MB Installer (.exe) · 63.9 MB Portable (.zip)",
      dlp_chip_lic: "GPL-3.0-or-later / Apache-2.0",
      dlp_c1_code: "CHANNEL 01 · PRIMARY ORIGIN",
      dlp_c1_badge: "Direct HTTP/2 · No Sign-In",
      dlp_c1_title: "Official Direct Download (Recommended)",
      dlp_c1_desc: "Stream the official v1.2.1 Windows Installer (.exe, per-user zero-UAC) and Portable (.zip) directly from JanusPic.com—featuring the M1–M3 JXL Screenshot Suite and silent background auto-updates.",
      dlp_c1_t1: "JanusPic-1.2.1-windows-x64-setup.exe (54,453,436 B) · JanusPic-1.2.1-portable-x64.zip (66,977,893 B)",
      dlp_c1_t2: "M1–M3 JXL Screenshot Suite, SIMD scroll capture, offline OCR FTS5 search, D3D11 RGBA16F 3D-LUT & silent updater",
      dlp_c1_t3: "Bit-for-bit identical to the cryptographic SHA-256 seals",
      dlp_c1_cta: "Direct Download Windows Installer (.exe · 51.9 MB)",
      dlp_c1_cta_alt: "Direct Download Windows Portable (.zip · 63.9 MB)",
      dlp_c1_sub: "Inspect official SHA256SUMS.txt →",
      dlp_c2_code: "CHANNEL 02 · GITHUB OPEN-SOURCE",
      dlp_c2_badge: "Global CDN · Verifiable Source",
      dlp_c2_title: "GitHub Release Mirror",
      dlp_c2_desc: "Hosted on the public GitHub repository Releases—offering the exact same Windows Installer/Portable, Developer ID signed macOS DMG / .app.zip bundles, latest.json feed, and v1.2.1 source.",
      dlp_c2_t1: "Distributed via GitHub Objects global edge CDN",
      dlp_c2_t2: "Displays GitHub-computed sha256 asset digest publicly",
      dlp_c2_t3: "Includes v1.2.1 source tag & GPL-3.0 / Apache-2.0 notices",
      dlp_c2_cta: "GitHub Release · Windows Installer (.exe)",
      dlp_c2_cta_alt: "GitHub Release · Windows Portable (.zip)",
      dlp_c2_sub: "Open GitHub v1.2.1 Release Page →",
      dlp_s2_kicker: "VERIFY & LAUNCH",
      dlp_s2_title: "Cryptographic Seal & Three-Step Quick Start",
      dlp_v_title: "SHA-256 Cryptographic Digest",
      dlp_v_desc: "Both Official Direct and GitHub Release serve the exact same binary packages. Verify the 64-character hex digest locally:",
      dlp_v_ps_lbl: "PowerShell / CMD Verification",
      dlp_q_title: "Three Steps to Launch",
      dlp_q1_t: "Per-User Installer or Extract Anywhere",
      dlp_q1_d: "Run setup.exe without UAC elevation for file associations, or unzip portable-x64.zip into any folder with zero kernel drivers.",
      dlp_q2_t: "Zero-Popup Seamless Auto-Update",
      dlp_q2_d: "Windows and signed macOS builds pre-stage and verify updates in the background and swap atomically on exit with zero wizard interruptions.",
      dlp_q3_t: "JXL Capture Vault & On-Demand Local AI",
      dlp_q3_d: "Capture, scroll-stitch, and search text offline via FTS5 immediately; sandboxed AI models download on first use with SHA-256 verification.",
      dlp_s3_kicker: "PLATFORMS & SPECIFICATIONS",
      dlp_s3_title: "Multi-Platform Build Matrix & System Specs",
      dlp_p1_name: "Windows 10 / 11 (x64)",
      dlp_p1_badge: "v1.2.1 Available",
      dlp_p1_desc: "Full WGC + async UIA/MSAA hang-proof smart capture, JXL Screenshot Library, AVX2 scroll stitching, Windows Media OCR + FTS5 search, D3D11 RGBA16F 120Hz grading, and dual-edition silent auto-updates.",
      dlp_p1_link_exe: "Windows Installer (.exe · 51.9 MB)",
      dlp_p1_link: "Windows Portable (.zip · 63.9 MB)",
      dlp_p1_meta: "Win10 1809+ / Win11 x64 · Installer & Portable · Seamless Auto-Update",
      dlp_p2_name: "macOS (arm64 / Intel)",
      dlp_p2_badge: "v1.2.1 Available",
      dlp_p2_desc: "ScreenCaptureKit 16-bit lossless capture, Apple Vision offline FTS5 OCR index, NEON / AVX2 scroll stitching, Metal RGBA16F 120Hz grading, and Developer ID verified atomic exit auto-updates.",
      dlp_p2_link_arm: "Apple Silicon (.dmg · 55.6 MB)",
      dlp_p2_link_x64: "Intel x64 (.dmg · 55.8 MB)",
      dlp_p2_meta: "Apple Silicon (macOS 13.0+) & Intel x64 (macOS 13.0+) · Developer ID Signed + Seamless OTA",
      dlp_p3_name: "Linux (X11 / Wayland)",
      dlp_p3_badge: "Source Ready",
      dlp_p3_desc: "Shares the JXL Screenshot Library, non-destructive vector annotations, SIMD scroll stitcher, QRhi RGBA16F 3D-LUT shaders, ParallelStrips L3 fusion, and EOCD archive reader.",
      dlp_p3_link: "View Source & Build Scripts →",
      dlp_p3_meta: "x86_64 & aarch64 · Qt 6.10 + CMake 3.28+ · See scripts/ci-linux.sh",
      dlp_lic_note: "Open-Source Compliance: Binary release corresponds 1:1 to GitHub tag v1.2.1.",
      clp_kicker: "RELEASE CHRONICLE · VERSION HISTORY",
      clp_title: "JanusPic Release Changelog",
      clp_lead: "Every milestone backed by real-hardware benchmarks, Git tags, and SHA-256 cryptographic seals—chronicling JanusPic from its dual-souled genesis, silicon awakening, and architectural overdrive to the v1.2.1 JXL Capture Studio and cross-platform seamless OTA.",
      clp_jump_121: "v1.2.1 · Tray Residency & Borderless WGC (Latest)",
      clp_jump_120: "v1.2.0 · Capture Studio & Seamless OTA",
      clp_jump_110: "v1.1.0 · Architecture Overdrive",
      clp_jump_101: "v1.0.1 · Silicon Overdrive",
      clp_jump_100: "v1.0.0 · Genesis Release",
      clp_jump_gh: "GitHub Releases ↗",
      cl_121_badge: "LATEST STABLE",
      cl_121_date: "2026-12-31 · Tag v1.2.1 · Win x64 + macOS Dual-Arch Signed",
      cl_121_h2: "Always-Ready & Borderless: Default Zero-Cache Tray Residency, Persistent PinWindows & Win11 Borderless WGC Fix",
      cl_121_lead: "Tailored for high-frequency desktop screenshot workflows replacing Snipaste and PixPin, v1.2.1 closes two critical UX loops: first, enabling close-to-tray residency by default (releasing viewer frame caches to 0 MiB while keeping the system tray icon, custom global screenshot hotkeys such as F3 / Ctrl+Shift+S, and floating PinWindows alive, plus a silent tray-autostart option in the Windows installer); second, a 4-layer engine fix eliminating the Windows 11 DWM yellow screen-capture border on unpackaged Win32 executables and preventing Qt::CoarseTimer early-fire GraphicsCaptureSession leaks.",
      cl_121_k1_lbl: "Default Close-to-Tray Standby",
      cl_121_k1_sub: "0 MiB frame cache · Instant global hotkey capture",
      cl_121_k2_lbl: "Win11 Borderless WGC Capture",
      cl_121_k2_sub: "Borderless capability grant · Immediate session close",
      cl_121_k3_lbl: "Tray-Persistent PinWindows",
      cl_121_k3_sub: "Pins survive viewer close · Implicit wake sync",
      cl_121_k4_lbl: "Leaner 3-Host Signed Releases",
      cl_121_k4_sub: "macOS bundles ~21% leaner · macOS 13.0+ minos",
      cl_121_b1_code: "TRAY & HOTKEY · ALWAYS-READY CAPTURE",
      cl_121_b1_title: "Default Close-to-Tray Residency, PinWindow Survival & Silent Boot Autostart",
      cl_121_b1_l1: "Seeds 'Minimize to tray on close' ON by default when unset: clicking × hides the viewer and drops frame-cache budget to zero while keeping the tray icon and custom global screenshot hotkeys (e.g. F3 / Ctrl+Shift+S) ready instantaneously.",
      cl_121_b1_l2: "Floating always-on-top PinWindows and their companion annotation/unlock toolbars now survive entering tray residency; MainWindow::showEvent also synchronizes implicit wakeups from 'Open in Viewer' so subsequent × clicks cleanly return to the tray.",
      cl_121_b1_l3: "Added a default-checked 'Launch silently in system tray at Windows startup' (--tray-start) task to the interactive Windows installer—100% compatible with in-app Settings, skipped during silent OTA updates, and removed cleanly on uninstall.",
      cl_121_b2_code: "WGC & DWM · ZERO YELLOW BORDER ENGINE",
      cl_121_b2_title: "4-Layer Fix for Win11 WGC Yellow Recording Border & CoarseTimer Session Leaks",
      cl_121_b2_l1: "Requests GraphicsCaptureAccessKind::Borderless once on a bounded MTA thread before IsBorderRequired(false) and verifies !IsBorderRequired(), eliminating E_ACCESSDENIED fallbacks that caused Windows 11 DWM to draw a yellow monitor border.",
      cl_121_b2_l2: "Closes active GraphicsCaptureSession instances via releaseCaptureSession() immediately after grabDesktop() copies frozen display frames (before the selection overlay even appears) and across finish, Esc cancel, failure, and scroll-capture teardown—keeping only lightweight ID3D11Device warm.",
      cl_121_b2_l3: "Replaced the 15s Qt::CoarseTimer (±5% early-fire jitter at ~14.5s) in Win32ScreenCaptureBackend with Qt::PreciseTimer + remaining-time rescheduling so idle WGC/D3D11 resources never leak.",
      cl_121_assets_title: "v1.2.1 Official Release Packages (6 Artifacts) & SHA-256 Seals",
      cl_120_badge: "CAPTURE STUDIO MILESTONE",
      cl_120_date: "2026-12-31 · Tag v1.2.0 · Win x64 + macOS Dual-Arch Signed",
      cl_120_h2: "All-in-One Mastery: M1–M3 Next-Gen JXL Capture Studio, SIMD Scroll Stitching, Offline FTS5 OCR Search & Win / macOS Seamless Auto-Update",
      cl_120_lead: "Atop the v1.1.0 full-stack GPU & SIMD architecture, v1.2.0 delivers the complete M1–M3 Screenshot Studio and cross-platform silent auto-updates: merging region selection and smart window/UI-element hover snapping into one zero-friction capture entry while eliminating multi-monitor mixed-DPI drift and Windows DWM ~200 ms white fade ghosts; shipping a libjxl + SQLite WAL Screenshot Library, 11 non-destructive re-editable vector tools, always-on-top PinWindow floaters, AVX2 / NEON phase-matched scroll stitching, and offline OCR + QR SQLite FTS5 full-text search; completing exit-time atomic silent updates across Windows (.exe / .zip) and Developer ID signed macOS (.app.zip); redesigning the dark-theme emblem into the Obsidian Champagne-Gold Astrolabe; and unlocking maximization across all 29 workbench tool dialogs.",
      cl_120_k1_lbl: "Unified Region & Window Capture",
      cl_120_k1_sub: "Multi-DPI freeze · Async hang-guard · Zero DWM ghost",
      cl_120_k2_lbl: "JXL Library & FTS5 OCR Search",
      cl_120_k2_sub: "libjxl archive · Offline OCR/QR + SQLite FTS5",
      cl_120_k3_lbl: "SIMD Scroll & Re-Editable Vectors",
      cl_120_k3_sub: "Strip phase match · 11 vector tools + PinWindow",
      cl_120_k4_lbl: "Win + macOS Seamless Auto-Update",
      cl_120_k4_sub: "Developer ID verified · 29 maximizable dialogs",
      cl_120_b1_code: "M1 · UNIFIED CAPTURE & JXL LIBRARY",
      cl_120_b1_title: "Unified Region/Window Smart Capture, Ghost-Free Multi-DPI Mask & JXL Vault",
      cl_120_b1_l1: "Unified single capture entry: hovering auto-highlights child UI controls and windows via an async timeout-guarded worker (UIA / MSAA hang-capped < 100 ms), while dragging transitions seamlessly into freeform region selection.",
      cl_120_b1_l2: "Powered by Windows Graphics Capture and macOS ScreenCaptureKit 16-bit lossless unpremultiply across mixed-DPI multi-monitor setups; suppresses DWM transitions with DwmFlush before hiding host windows to eliminate white ghost artifacts.",
      cl_120_b1_l3: "Built-in libjxl + SQLite WAL Screenshot Library (~60% smaller than PNG) with a dedicated main-toolbar quick button, inline global-hotkey recorder in Settings, and automatic quota/retention governance.",
      cl_120_b2_code: "M2 · RE-EDITABLE VECTORS & PINWINDOW",
      cl_120_b2_title: "11 Non-Destructive Re-Editable Vector Tools, PinWindow & Zero-Popup Viewer Handoff",
      cl_120_b2_l1: "Inline 11-tool shared vector toolbar (arrow, numbered callout, shapes, highlighter, text, privacy mosaic/blur) persists JSON vector layers via WorkbenchHandoff so reopened library shots remain 100% re-editable.",
      cl_120_b2_l2: "Dedicated always-on-top PinWindow floating cards supporting multi-shot desktop references, smooth wheel zoom, opacity adjustment, drop-shadow frames, and instant copy/export.",
      cl_120_b2_l3: "Streamlined 'Open in Viewer' workflow: loads captures directly into the main viewer canvas with full editable vector history instead of spawning a redundant duplicate dialog; Enter or double-click copies instantly.",
      cl_120_b3_code: "M3 · SIMD SCROLL STITCH & OFFLINE FTS5",
      cl_120_b3_title: "SIMD Scroll-Stitch Long Capture & Offline OCR / QR Full-Text Search Index",
      cl_120_b3_l1: "Custom ScrollStitchMatcher cross-ISA SIMD engine (verified across AVX2, SSE4.2, and ARM64 NEON) strips sticky headers/footers and aligns scrolling web/code/chat captures via strip phase matching without ghost seams.",
      cl_120_b3_l2: "On-demand lazy background indexing via Windows.Media.Ocr and macOS Apple Vision (with seam-overlap recognition to prevent split-line misses) plus quirc QR decoding—zero idle RAM and 100% offline.",
      cl_120_b3_l3: "SQLite FTS5 + CJK cross-field full-text search locates any historical screenshot in milliseconds by in-image Chinese/English text, error codes, QR URLs, or source window title, backed by an extensible cloud-sync SPI.",
      cl_120_b4_code: "OTA & UI · SEAMLESS UPDATE & OBSIDIAN GOLD",
      cl_120_b4_title: "Win / macOS Silent Background Auto-Update, Obsidian-Gold Emblem & 29 Maximizable Dialogs",
      cl_120_b4_l1: "Cross-platform silent OTA: Windows ships both per-user setup.exe (/VERYSILENT background update) and portable .zip (Zip-Slip guarded transactional rollback swap preserving user data/).",
      cl_120_b4_l2: "macOS dual-arch (.app.zip) Sparkle-style silent OTA: extracts via /usr/bin/ditto preserving Framework symlinks, audits symlink boundaries, enforces nested Developer ID signature + TeamIdentifier (BD39TQXG8W) via SecStaticCodeCheckValidity, and performs an atomic same-volume dual-rename on app exit.",
      cl_120_b4_l3: "Redesigned the dark-theme emblem across all surfaces into the 'Obsidian Champagne-Gold Astrolabe' with even-pixel optical parity, and unlocked maximize buttons + DPR-adaptive previews across all 29 tool workbench dialogs.",
      cl_120_assets_title: "v1.2.0 Official Release Packages (6 Artifacts) & SHA-256 Seals",
      cl_110_badge: "ARCHITECTURE MILESTONE",
      cl_110_date: "2026-12-29 · Tag v1.1.0 · Commit 634c20b",
      cl_110_h2: "Architecture Overdrive: QRhi RGBA16F 120Hz 3D-LUT, L3 Halo Strip Fusion, EOCD Instant Archives & 60s Warm Sandboxed AI",
      cl_110_lead: "Evolving from per-kernel SIMD to full-stack dataflow architecture: streaming 16-bit source textures and 33³ float 3D-LUTs directly into D3D11 / Metal fragment shaders for <0.5 ms 120Hz live color grading; cutting 384 MiB of peak 16-bit develop RAM via pre-warmed native threads and 24-row L3 halo strip fusion; opening 300-page CBZ comics in 4.90 ms via <1 ms EOCD indexing (83.7× faster); and introducing a 60s warm AI sandbox daemon with .ort graph caching—1,016/1,016 CTest suites green across 3 machines with +0.0 MiB idle viewing RAM delta.",
      cl_110_k1_lbl: "300-Page CBZ First Frame",
      cl_110_k2_lbl: "120Hz RGBA16F Hardware 3D-LUT",
      cl_110_k3_lbl: "16-Bit Develop Peak RAM Saved",
      cl_110_k4_lbl: "3-Machine Full CTest Gate",
      cl_110_k4_sub: "+0.0 MiB Idle RAM · +72.2 KiB ZIP Delta",
      cl_110_b1_code: "BATCH 01 · QRHI RGBA16F & 120HZ 3D-LUT",
      cl_110_b1_title: "High-Bit-Depth GPU Source Residency & 33³ Hardware 3D-LUT Live Grading",
      cl_110_b1_l1: "RhiResidencyWidget uploads RGBA64 directly into QRhiTexture::RGBA16F half-float GPU textures (16 KiB page-aligned MTLBuffer NoCopy on Apple Silicon), eliminating 8-bit m_displayBase truncation.",
      cl_110_b1_l2: "Fragment shader evaluates trilinear 33³ RGBA16F 3D-LUTs (0.50 ms bake on M6 / 3.50 ms Win), fusing monitor ICC, HDR PQ/HLG tone mapping, and 14-slider color grading in one GPU pass.",
      cl_110_b1_l3: "New IGpuGradingPreviewService refreshes only the 1.06 MiB 3D-LUT texture on slider drag (< 0.5 ms/frame = 120Hz locked, 165×–280× faster than CPU re-evaluation) with instant cancel revert.",
      cl_110_b2_code: "BATCH 02 · PARALLELSTRIPS & L3 HALO FUSION",
      cl_110_b2_title: "Pre-Warmed Native Thread Pool & 24-Row L3 Halo Strip Fusion",
      cl_110_b2_l1: "Built zero-spin janus::base::parallelForStrips sized to physical P-cores with a ≥ 256 KiB work threshold, eliminating QThreadPool E-core jitter and teardown races.",
      cl_110_b2_l2: "Re-architected 16-bit ConvertEngine::developFull from 6 full-frame DRAM passes into single-pass 24-row L3-resident overlapping halo strips—slashing peak RAM by 384 MiB (6.0× faster vs v1.0.0).",
      cl_110_b2_l3: "Eliminated redundant read-only QImage COW detaches, driving 12.6 MP 16-bit development down to 165.92 ms on Windows i7-12700K and 64.56 ms on Apple M6.",
      cl_110_b3_code: "BATCH 03 · EOCD <1MS CBZ & PROGRESSIVE I/O",
      cl_110_b3_title: "EOCD Instant CBZ Reader & Progressive Scaled RAW / HEIC / JXL Decode",
      cl_110_b3_l1: "Custom ZipCentralDirectory parses ZIP/ZIP64 EOCD tail directories in < 1 ms (with zip-slip, symlink & zip-bomb guards), serving page 1 of a 300-page CBZ from RAM in 4.90 ms (M6, 83.7×) / 12.63 ms (Win, 53.8×).",
      cl_110_b3_l2: "Background worker pool extracts directly to final paths via independent file descriptors at localHeaderOffset (zero .part + rename contention), materializing 300 pages in 17.77 ms on M6 (23.1×).",
      cl_110_b3_l3: "Wired progressive readFrameScaled across RawImageSource (LibRaw half_size 4× Bayer fast decode), HeifImageSource (hardware thumbnail items), and JxlImageSource with flicker-free 1:1 refinement.",
      cl_110_b4_code: "BATCH 04 · 60S WARM AI DAEMON & WIN UMA",
      cl_110_b4_title: "60s Warm Sandboxed AI Daemon, .ort Graph Cache & Windows D3D11 UMA Probe",
      cl_110_b4_l1: "JanusAiWorker --daemon keeps a single LRU=1 model slot warm for 60s after inference for zero cold-start repeat strokes, auto-exiting cleanly to +0.0 MiB idle viewing RAM.",
      cl_110_b4_l2: "Enabled persistent ONNX Runtime ORT_ENABLE_ALL .ort optimized graph caches keyed by model SHA-256 + ORT version with self-healing fallback, preserving Windows Job / RLIMIT_AS sandboxing.",
      cl_110_b4_l3: "Added native Windows ID3D11Device3::CheckFeatureSupport(D3D11_FEATURE_ARCHITECTURE_INFO) UMA detection for Intel / AMD integrated GPUs.",
      cl_110_b5_code: "BATCH 05 · CLAHE / RETINEX / HDR SIMD SWEEP",
      cl_110_b5_title: "CLAHE (-302 MiB RAM, 20.1×), Retinex SSR & HDR Tone-Mapping Vector Sweep",
      cl_110_b5_l1: "Re-engineered Clahe.cpp to eliminate three W×H double full-frame Lab planes (-302 MiB peak RAM on 12MP), streaming AVX2 / SSE4.2 / NEON bilinear tile interpolation at 20.1× speedup (42.88 ms Win / 25.28 ms M6).",
      cl_110_b5_l2: "Vectorized Retinex.cpp log-domain SSR box-Gaussian passes (-144 MiB peak RAM, 7.9× faster on M6 at 35.27 ms) and striped CPU fallback HDR PQ/HLG tone-mapping & soft-proofing across ParallelStrips.",
      cl_110_tbl_caption: "v1.1.0 3-Machine Empirical System Architecture Benchmarks (Release · P50 Latency & RAM Savings)",
      cl_110_assets_title: "v1.1.0 Historical Release Packages & SHA-256 Seals",
      cl_101_badge: "SILICON MILESTONE",
      cl_101_date: "2026-12-29 · Tag v1.0.1 · Commit 25b7614",
      cl_101_h2: "Silicon Overdrive: Orthogonal OS × ISA Vector Matrix & Apple Silicon Trinity Hardware Direct",
      cl_101_k2_lbl: "Shared AVX2 Free Boost on Intel Mac",
      cl_101_k4_sub: "+0 MiB Idle RAM · < +90 KiB Binary Delta",
      cl_101_lead: "Breaking the barrier between operating systems and CPU microarchitectures: one orthogonal pool of per-TU isolated AVX2+FMA / SSE4.2 and ARMv8 NEON kernels accelerates Windows, macOS, and Linux alike—while Apple Silicon gains exclusive Unified Memory (UMA) zero-copy Metal textures, 16-core ANE CoreML persistent caching, and in-process ImageIO+vImage media pipelines. Verified up to 76.7× faster across 3 physical machines with +0 MiB idle RAM overhead and bit-exact memcmp == 0.",
      cl_101_b1_code: "BATCH 01 · ISA DISPATCH & CORE",
      cl_101_b1_title: "Runtime Microarchitecture Dispatch & Core Vectorization",
      cl_101_b1_l1: "Added SimdDispatch (CPUID + OSXSAVE/XGETBV + ARMv8 NEON) with per-TU CMake flag isolation so older CPUs never encounter illegal VEX instructions.",
      cl_101_b1_l2: "Vectorized Precision 16-bit ↔ float normalization, RGBA64 swizzles, and ImagePyramid quadtree downsampling (9.8× speedup on RGBA32F regions).",
      cl_101_b1_l3: "Added JANUS_FORCE_SIMD_ISA downward clamping for deterministic multi-tier regression verification on a single host.",
      cl_101_b2_code: "BATCH 02 · IMGKERNEL VECTOR ENGINE",
      cl_101_b2_title: "Separable Resampling & Geometric Warp Vectorization",
      cl_101_b2_l1: "Vectorized 8-bit and 16-bit separable Lanczos4 / Mitchell horizontal & vertical passes in AVX2+FMA and NEON (10.3× single-core speedup; 3.55 ms 6MP on Apple M6).",
      cl_101_b2_l2: "Accelerated arbitrary-angle rotation and affine warp up to 8.1× by eliminating scalar MSVC CRT lround / fmod bottlenecks.",
      cl_101_b2_l3: "Enforced target-wide -ffp-contract=off and /fp:precise across janus-imgkernel to guarantee strict memcmp == 0 across Scalar, SSE4.2, AVX2, and NEON.",
      cl_101_b3_code: "BATCH 03 · 16-BIT COLOR & 3D LUT",
      cl_101_b3_title: "Precision Grading, Clarity Convolution & .cube 3D LUT",
      cl_101_b3_l1: "Division-free box-approximated Gaussian Clarity dropped from 6,902.6 ms to 90.0 ms on Windows x64 (76.7×), 24.7× on Intel Mac, and 11.9× on Apple M6 (34.0 ms).",
      cl_101_b3_l2: "17³ .cube trilinear 3D LUT interpolation accelerated by 32.6× (Windows x64), 10.0× (Intel Mac), and 7.3× (Apple M6 at 12.7 ms).",
      cl_101_b3_l3: "Vectorized 14-slider tone curves, worst-case 8-band HSL grading, and 16-bit ConvertEngine RAW development (16.0×–17.6× faster).",
      cl_101_b4_code: "BATCH 04 · APPLE SILICON EXCLUSIVE",
      cl_101_b4_title: "Apple Silicon (M1–M6) Three-Pillar Hardware Direct",
      cl_101_b4_l1: "UMA ↔ QRhi::Metal Zero-Copy Texture Bridge: 16 KiB page-aligned buffers wrap via MTLBuffer NoCopy directly into Metal textures with Qt COW write-detach immunity.",
      cl_101_b4_l2: "CoreML EP (16-Core ANE + GPU) Persistent Cache: Compiles ONNX into reusable .mlmodelc bundles with 3-tier self-healing fallback on corrupted/read-only caches.",
      cl_101_b4_l3: "In-Process ImageIO + Accelerate/vImage Thumbnails: Direct CGImageSource subsampling + vImage SIMD unpremultiply eliminates QuickLook XPC round-trips.",
      cl_tbl_caption: "3-Machine Empirical Median Benchmarks (Release · P50 Latency)",
      cl_tbl_col_op: "Benchmark Workload",
      cl_tbl_col_win: "Win x64 (i7-12700K)",
      cl_tbl_col_macx: "Mac Intel (i9-8950HK)",
      cl_tbl_col_m6: "Mac Apple M6 (arm64)",
      cl_101_assets_title: "v1.0.1 Signed Release Packages & SHA-256 Seals",
      cl_100_badge: "GENESIS MILESTONE",
      cl_100_date: "2026-12-28 · Tag v1.0.0",
      cl_100_h2: "Genesis Release: Seven-Pillar Viewing Micro-Kernel, 28-Plugin Forge & Tri-Binary Launch",
      cl_100_lead: "The inaugural stable release of JanusPic—establishing the dual-souled architecture of a 0.025 ms viewing micro-kernel paired with 28 modular plugins, 96 MiB quadtree tile pyramid, 16-bit RGBA64 single-pass ICC color, process-isolated offline AI, and signed Windows x64 & dual-arch macOS releases.",
      cl_100_b1_code: "PILLAR 01 · MIRROR MICRO-KERNEL",
      cl_100_b1_title: "Seven-Domain Viewing Kernel & 16-Bit Color Path",
      cl_100_b1_l1: "Generational async decoding, neighbor prefetch, and tombstone-guarded LRU FrameCache (0.025 ms hit; 4.2 ms per scroll step on 10,000-image folders).",
      cl_100_b1_l2: "96 MiB quadtree tile pyramid & native tiled TIFF region reads; full RGBA64 / Grayscale16 precision with single-pass display ICC mapping.",
      cl_100_b1_l3: "Native decoding for JPEG, PNG, WebP, APNG, HEIC, AVIF, JXL, RAW, OpenEXR, PSD, plus extraction-free ZIP / RAR / 7z / CBZ comic archives.",
      cl_100_b2_code: "PILLAR 02 · 28-PLUGIN FORGE & SANDBOX AI",
      cl_100_b2_title: "28 Built-In Plugins & Signed Cross-Platform Packages",
      cl_100_b2_l1: "janus-plugin-2.3 dual-ABI gate governing 28 plugins (16 resident + 12 zero-startup-RAM lazy stubs) sharing one versioned EditorSession undo stack.",
      cl_100_b2_l2: "Process-isolated JanusAiWorker running offline BiRefNet / MODNet matting, Real-ESRGAN super-resolution, and LaMa inpainting locally.",
      cl_100_b2_l3: "Shipped Windows 10/11 x64 portable ZIP and Developer ID Application signed macOS DMGs for both Apple Silicon (arm64) and Intel (x86_64).",
      cl_100_assets_title: "v1.0.0 Historical Archive Packages & SHA-256 Seals"
    }
  };

  var docEl = document.documentElement;
  var lang = "zh";
  var activeMode = 0;
  var activeChapter = "ch-prologue";
  var activeTier = "L2";
  var activeFilter = "all";
  var activeDlPlatform = "win-x64";
  var activeSiMachine = "win-x64";
  var isExploded = false;

  var dom = {};

  function cacheDom() {
    dom.themeMeta = document.querySelector('meta[name="theme-color"]');
    dom.themeBtn = document.getElementById("themeToggle");
    dom.themePrefix = document.getElementById("themePrefix");
    dom.themeName = document.getElementById("themeName");
    dom.langBtn = document.getElementById("langToggle");
    dom.hdrSep = document.getElementById("hdrSep");
    dom.heroSep = document.getElementById("heroSep");
    dom.ftrSub = document.getElementById("ftrSub");
    dom.wordmarkSubs = document.querySelectorAll('[data-i18n="hero_wordmark_sub"]');
    dom.srAnnounce = document.getElementById("srAnnounce");

    dom.perspectiveToggle = document.getElementById("perspectiveToggle");
    dom.anatomyWindow = document.getElementById("anatomyWindowFrame");
    dom.modeTabs = document.querySelectorAll(".mode-tab");
    dom.hexadBtns = document.querySelectorAll(".hexad-mode-btn");
    dom.stagePanel = document.getElementById("modeStagePanel");
    dom.kickerEl = document.getElementById("stageModeKicker");
    dom.titleEl = document.getElementById("stageModeTitle");
    dom.descEl = document.getElementById("stageModeDesc");
    dom.statusEl = document.getElementById("winStatusText");
    dom.dynTools = document.getElementById("qbDynamicTools");
    dom.keyBox = document.getElementById("stageModeKeys");
    dom.hudRes = document.getElementById("hudRes");
    dom.hudClr = document.getElementById("hudClr");
    dom.hudHit = document.getElementById("hudHit");

    dom.hexadStagePanel = document.getElementById("hexadStagePanel");
    dom.hexadViewport = document.querySelector(".hexad-scene-viewport");
    dom.hexadKicker = document.getElementById("hexadModeKicker");
    dom.hexadTitle = document.getElementById("hexadModeTitle");
    dom.hexadDesc = document.getElementById("hexadModeDesc");
    dom.hexadTools = document.getElementById("hexadModeTools");
    dom.hexadKeys = document.getElementById("hexadModeKeys");
    dom.hexadStatus = document.getElementById("hexadStatusText");

    dom.vernierNodes = document.querySelectorAll(".vernier-node");
    dom.navTrack = document.getElementById("prismNavTrack");
    dom.navSlider = document.getElementById("prismSlider");
    dom.navLinks = document.querySelectorAll(".arch-nav-link");
    dom.pyramidStage = document.getElementById("pyramidStage");
    dom.pyramidStack = document.querySelector(".pyramid-iso-stack");
    dom.pyramidReadout = document.getElementById("pyramidTierReadout");
    dom.pyramidBtns = document.querySelectorAll(".optics-tier-controls [data-tier]");
    dom.filterBtns = document.querySelectorAll(".constellation-filter [data-filter]");
    dom.starItems = document.querySelectorAll(".plugin-star-item");
    dom.copyShaBtn = document.getElementById("copyShaBtn");
    dom.copyShaLbl = document.getElementById("copyShaLabel");
    dom.heroShaShort = document.getElementById("heroShaShort");
    dom.epilogueCopyShaBtn = document.getElementById("epilogueCopyShaBtn");
    dom.epilogueCopyShaLbl = document.getElementById("epilogueCopyShaLabel");
    dom.epilogueShaDigest = document.getElementById("epilogueShaDigest");
    dom.epilogueVerifyCmd = document.getElementById("epilogueVerifyCmd");
    dom.epilogueCliCode = document.getElementById("epilogueCliCode");

    dom.dlPlatTabs = document.querySelectorAll(".dl-plat-tab");
    dom.dlChannelsPanel = document.getElementById("dl-channels");
    dom.dlChipOs = document.getElementById("dlChipOs");
    dom.dlChipSize = document.getElementById("dlChipSize");
    dom.dlC1Desc = document.getElementById("dlC1Desc");
    dom.dlC1T1 = document.getElementById("dlC1T1");
    dom.dlC1T2 = document.getElementById("dlC1T2");
    dom.dlC1T3 = document.getElementById("dlC1T3");
    dom.dlDirectCta = document.getElementById("dlDirectCta");
    dom.dlDirectAltCta = document.getElementById("dlDirectAltCta");
    dom.dlGhCta = document.getElementById("dlGhCta");
    dom.dlGhCtaLabel = document.getElementById("dlGhCtaLabel");
    dom.dlGhAltCta = document.getElementById("dlGhAltCta");
    dom.dlGhAltCtaLabel = document.getElementById("dlGhAltCtaLabel");
    dom.dlShaFileLabel = document.getElementById("dlShaFileLabel");
    dom.dlShaDigest = document.getElementById("dlShaDigest");
    dom.dlShaAltBox = document.getElementById("dlShaAltBox");
    dom.dlShaAltFileLabel = document.getElementById("dlShaAltFileLabel");
    dom.dlShaAltDigest = document.getElementById("dlShaAltDigest");
    dom.dlVerifyCmdLabel = document.getElementById("dlVerifyCmdLabel");
    dom.dlVerifyCmd1 = document.getElementById("dlVerifyCmd1");
    dom.dlVerifyCmd2 = document.getElementById("dlVerifyCmd2");
    dom.dlStep1Title = document.getElementById("dlStep1Title");
    dom.dlStep1Desc = document.getElementById("dlStep1Desc");
    dom.dlStep2Title = document.getElementById("dlStep2Title");
    dom.dlStep2Desc = document.getElementById("dlStep2Desc");
    dom.dlStep3Title = document.getElementById("dlStep3Title");
    dom.dlStep3Desc = document.getElementById("dlStep3Desc");
    dom.dlCliCode = document.getElementById("dlCliCode");
    dom.siTabs = document.querySelectorAll(".silicon-mach-tab");
    dom.siArenaPanel = document.getElementById("siliconArenaPanel");
    dom.siChipMeta = document.getElementById("siliconChipMeta");
    dom.siRows = document.querySelectorAll(".silicon-bench-row");
    dom.i18nEls = null;
    dom.i18nAriaEls = null;
    dom.i18nAltEls = null;
  }

  function announce(text) {
    if (dom.srAnnounce) {
      dom.srAnnounce.textContent = text;
    }
  }

  function readSavedLang() {
    try {
      var saved = localStorage.getItem("januspic_lang");
      if (saved === "zh" || saved === "en") return saved;
    } catch (e) {}
    return "zh";
  }

  function syncThemeUI() {
    if (!dom.themeBtn) return;
    var isDark = docEl.getAttribute("data-theme") === "dark";
    var dict = I18N[lang];
    var full = isDark ? dict.theme_dark_pill : dict.theme_light_pill;
    var prefix = isDark ? dict.theme_dark_prefix : dict.theme_light_prefix;
    var name = isDark ? dict.theme_dark_name : dict.theme_light_name;

    if (dom.themePrefix && dom.themePrefix.textContent !== prefix) {
      dom.themePrefix.textContent = prefix;
    }
    if (dom.themeName && dom.themeName.textContent !== name) {
      dom.themeName.textContent = name;
    }
    dom.themeBtn.setAttribute("aria-pressed", isDark ? "true" : "false");
    dom.themeBtn.setAttribute("aria-label", full + " — " + dict.theme_btn_suffix);
  }

  function setTheme(theme, persist) {
    if (docEl.getAttribute("data-theme") !== theme) {
      docEl.setAttribute("data-theme", theme);
    }
    if (dom.themeMeta) {
      var color = theme === "dark" ? "#A90246" : "#19BEF3";
      if (dom.themeMeta.getAttribute("content") !== color) {
        dom.themeMeta.setAttribute("content", color);
      }
    }
    if (persist) {
      try {
        localStorage.setItem("januspic_theme", theme);
      } catch (e) {}
    }
    syncThemeUI();
  }

  function renderChipRow(container, labels, accentFirst) {
    if (!container) return;
    var frag = document.createDocumentFragment();
    for (var i = 0; i < labels.length; i++) {
      var span = document.createElement("span");
      span.className = accentFirst && i === 0 ? "qb-chip qb-accent" : "qb-chip";
      span.textContent = labels[i];
      frag.appendChild(span);
    }
    container.replaceChildren(frag);
  }

  function renderKeyTags(container, keys) {
    if (!container) return;
    var frag = document.createDocumentFragment();
    for (var i = 0; i < keys.length; i++) {
      var span = document.createElement("span");
      span.className = "well-3d kbd-tag";
      span.textContent = keys[i];
      frag.appendChild(span);
    }
    container.replaceChildren(frag);
  }

  function resolveModeStatus(m, targetLang) {
    var useLang = targetLang || lang;
    if (!m || !m.status) return "";
    return typeof m.status === "string"
      ? m.status
      : (m.status[useLang] || m.status.zh || m.status.en || "");
  }

  function syncHexadDetails(idx, skipKeys) {
    var m = MODES[idx];
    if (dom.hexadStagePanel) {
      dom.hexadStagePanel.setAttribute("data-active-mode", m.id);
      dom.hexadStagePanel.setAttribute("aria-labelledby", "hexad-tab-" + m.id);
    }
    if (dom.hexadKicker) dom.hexadKicker.textContent = m.kicker[lang];
    if (dom.hexadTitle) dom.hexadTitle.textContent = m.title[lang];
    if (dom.hexadDesc) dom.hexadDesc.textContent = m.desc[lang];
    if (dom.hexadStatus) dom.hexadStatus.textContent = resolveModeStatus(m, lang);
    renderChipRow(dom.hexadTools, m.tools[lang], true);
    if (!skipKeys) renderKeyTags(dom.hexadKeys, m.keys);
  }

  var hexadSwitchTimer = 0;
  var explodeTimer = 0;
  var tierTimer = 0;

  function setMode(idx, updateLabels, interactive) {
    if (!dom.modeTabs.length && !dom.hexadBtns.length && !dom.stagePanel && !dom.hexadStagePanel) {
      return;
    }
    if (idx < 0 || idx >= MODES.length) return;
    if (interactive && dom.hexadViewport) {
      if (hexadSwitchTimer) {
        window.clearTimeout(hexadSwitchTimer);
      }
      dom.hexadViewport.classList.add("is-switching");
      hexadSwitchTimer = window.setTimeout(function () {
        hexadSwitchTimer = 0;
        if (dom.hexadViewport) {
          dom.hexadViewport.classList.remove("is-switching");
        }
      }, 320);
    }
    var sameMode = activeMode === idx;
    activeMode = idx;
    var m = MODES[idx];

    for (var i = 0; i < dom.modeTabs.length; i++) {
      var tab = dom.modeTabs[i];
      var isSel = Number(tab.getAttribute("data-mode-idx")) === idx;
      tab.setAttribute("aria-selected", isSel ? "true" : "false");
      tab.setAttribute("tabindex", isSel ? "0" : "-1");
      if (updateLabels) {
        var title = MODES[Number(tab.getAttribute("data-mode-idx"))].title[lang];
        if (tab.textContent !== title) tab.textContent = title;
      }
    }

    for (var j = 0; j < dom.hexadBtns.length; j++) {
      var hBtn = dom.hexadBtns[j];
      var hSel = Number(hBtn.getAttribute("data-mode-idx")) === idx;
      hBtn.setAttribute("aria-selected", hSel ? "true" : "false");
      hBtn.setAttribute("tabindex", hSel ? "0" : "-1");
      hBtn.classList.toggle("is-active", hSel);
    }

    if (dom.stagePanel && dom.modeTabs[idx]) {
      dom.stagePanel.setAttribute("aria-labelledby", dom.modeTabs[idx].id);
    }
    if (dom.kickerEl) dom.kickerEl.textContent = m.kicker[lang];
    if (dom.titleEl) dom.titleEl.textContent = m.title[lang];
    if (dom.descEl) dom.descEl.textContent = m.desc[lang];
    if (dom.statusEl) dom.statusEl.textContent = resolveModeStatus(m, lang);
    if (dom.hudRes) dom.hudRes.textContent = m.hud.res;
    if (dom.hudClr) dom.hudClr.textContent = m.hud.clr;
    if (dom.hudHit) dom.hudHit.textContent = m.hud.hit;

    renderChipRow(dom.dynTools, m.tools[lang], true);
    var skipKeys = Boolean(updateLabels && sameMode);
    if (!skipKeys) renderKeyTags(dom.keyBox, m.keys);
    syncHexadDetails(idx, skipKeys);
  }

  function syncPerspectiveUI(shouldAnnounce) {
    if (!dom.perspectiveToggle || !dom.anatomyWindow) return;
    var dict = I18N[lang];
    dom.anatomyWindow.classList.toggle("is-exploded", isExploded);
    dom.perspectiveToggle.setAttribute("aria-pressed", isExploded ? "true" : "false");
    if (shouldAnnounce) {
      announce(isExploded ? dict.perspective_exploded : dict.perspective_assembled);
    }
  }

  function setPyramidTier(tier, shouldAnnounce) {
    if (!dom.pyramidStage && !dom.pyramidReadout && !dom.pyramidBtns.length) return;
    if (!PYRAMID_READOUTS[tier]) return;
    if (shouldAnnounce !== false && dom.pyramidStack) {
      if (tierTimer) {
        window.clearTimeout(tierTimer);
      }
      dom.pyramidStack.classList.add("is-tiering");
      tierTimer = window.setTimeout(function () {
        tierTimer = 0;
        if (dom.pyramidStack) {
          dom.pyramidStack.classList.remove("is-tiering");
        }
      }, 300);
    }
    activeTier = tier;
    if (dom.pyramidStage) {
      dom.pyramidStage.setAttribute("data-active-tier", tier);
    }
    for (var i = 0; i < dom.pyramidBtns.length; i++) {
      var btn = dom.pyramidBtns[i];
      btn.setAttribute("aria-pressed", btn.getAttribute("data-tier") === tier ? "true" : "false");
    }
    if (dom.pyramidReadout) {
      dom.pyramidReadout.textContent = PYRAMID_READOUTS[tier][lang];
    }
    if (shouldAnnounce !== false) {
      announce(PYRAMID_READOUTS[tier][lang]);
    }
  }

  function detectInitialDlPlatform() {
    var hashId = window.location.hash ? window.location.hash.slice(1) : "";
    if (Object.prototype.hasOwnProperty.call(DL_PACKAGES, hashId)) {
      return hashId;
    }
    try {
      var uaData = navigator.userAgentData;
      var plat = (uaData && uaData.platform) || navigator.platform || "";
      var ua = navigator.userAgent || "";
      if (/Mac/i.test(plat) || /Macintosh|Mac OS X/i.test(ua)) {
        return "mac-arm64";
      }
    } catch (e) {}
    return "win-x64";
  }

  function setDownloadPlatform(platId, shouldAnnounce) {
    if (!Object.prototype.hasOwnProperty.call(DL_PACKAGES, platId)) return;
    activeDlPlatform = platId;
    var pkg = DL_PACKAGES[platId];
    var loc = pkg[lang] || pkg.zh;
    SHA256_FULL = pkg.sha;
    clearCopyTimers(I18N[lang]);

    for (var i = 0; i < dom.dlPlatTabs.length; i++) {
      var tab = dom.dlPlatTabs[i];
      var isSel = tab.getAttribute("data-dl-plat") === platId;
      tab.setAttribute("aria-selected", isSel ? "true" : "false");
      tab.setAttribute("tabindex", isSel ? "0" : "-1");
      if (isSel && dom.dlChannelsPanel && tab.id) {
        dom.dlChannelsPanel.setAttribute("aria-labelledby", tab.id);
      }
    }

    if (dom.dlChipOs) dom.dlChipOs.textContent = loc.chipOs;
    if (dom.dlChipSize) dom.dlChipSize.textContent = loc.chipSize;
    if (dom.dlC1Desc) dom.dlC1Desc.textContent = loc.c1Desc;
    if (dom.dlC1T1) dom.dlC1T1.textContent = loc.c1T1;
    if (dom.dlC1T2) dom.dlC1T2.textContent = loc.c1T2;
    if (dom.dlC1T3) dom.dlC1T3.textContent = loc.c1T3;
    if (dom.dlDirectCta) {
      dom.dlDirectCta.setAttribute("href", pkg.directHref);
      dom.dlDirectCta.textContent = loc.c1Cta;
    }
    var hasAlt = Boolean(pkg.altDirectHref);
    if (dom.dlDirectAltCta) {
      dom.dlDirectAltCta.hidden = !hasAlt;
      if (hasAlt) {
        dom.dlDirectAltCta.setAttribute("href", pkg.altDirectHref);
        dom.dlDirectAltCta.textContent = loc.c1AltCta || "";
      }
    }
    if (dom.dlGhCta) dom.dlGhCta.setAttribute("href", pkg.ghHref);
    if (dom.dlGhCtaLabel) dom.dlGhCtaLabel.textContent = loc.c2Cta;
    if (dom.dlGhAltCta) {
      dom.dlGhAltCta.hidden = !hasAlt;
      if (hasAlt) dom.dlGhAltCta.setAttribute("href", pkg.altGhHref);
    }
    if (dom.dlGhAltCtaLabel && hasAlt) {
      dom.dlGhAltCtaLabel.textContent = loc.c2AltCta || "";
    }
    if (dom.dlShaFileLabel) dom.dlShaFileLabel.textContent = pkg.file + " · SHA-256";
    if (dom.dlShaDigest) dom.dlShaDigest.textContent = pkg.shaTwoLine;
    if (dom.dlShaAltBox) {
      dom.dlShaAltBox.hidden = !hasAlt;
      if (hasAlt) {
        if (dom.dlShaAltFileLabel) dom.dlShaAltFileLabel.textContent = pkg.altFile + " · SHA-256";
        if (dom.dlShaAltDigest) dom.dlShaAltDigest.textContent = pkg.altShaTwoLine;
      }
    }
    if (dom.dlVerifyCmdLabel) dom.dlVerifyCmdLabel.textContent = loc.verifyLbl;
    if (dom.dlVerifyCmd1) dom.dlVerifyCmd1.textContent = pkg.verifyCmd1;
    if (dom.dlVerifyCmd2) dom.dlVerifyCmd2.textContent = pkg.verifyCmd2;
    if (dom.dlStep1Title) dom.dlStep1Title.textContent = loc.q1T;
    if (dom.dlStep1Desc) dom.dlStep1Desc.textContent = loc.q1D;
    if (dom.dlStep2Title) dom.dlStep2Title.textContent = loc.q2T;
    if (dom.dlStep2Desc) dom.dlStep2Desc.textContent = loc.q2D;
    if (dom.dlStep3Title) dom.dlStep3Title.textContent = loc.q3T;
    if (dom.dlStep3Desc) dom.dlStep3Desc.textContent = loc.q3D;
    if (dom.dlCliCode) dom.dlCliCode.textContent = pkg.cliCmd;

    if (dom.heroShaShort) dom.heroShaShort.textContent = pkg.shaShort;
    if (dom.epilogueShaDigest) dom.epilogueShaDigest.textContent = pkg.shaTwoLine;
    if (dom.epilogueVerifyCmd) dom.epilogueVerifyCmd.textContent = pkg.verifyCmd1;
    if (dom.epilogueCliCode) dom.epilogueCliCode.textContent = pkg.cliCmd;

    if (shouldAnnounce) {
      announce(loc.announce);
    }
  }

  function setSiliconMachine(machId, shouldAnnounce) {
    if (!Object.prototype.hasOwnProperty.call(SILICON_BENCHMARKS, machId)) return;
    activeSiMachine = machId;
    var data = SILICON_BENCHMARKS[machId];
    if (!dom.siTabs || !dom.siTabs.length) return;

    for (var i = 0; i < dom.siTabs.length; i++) {
      var tab = dom.siTabs[i];
      var isSel = tab.getAttribute("data-si-mach") === machId;
      tab.setAttribute("aria-selected", isSel ? "true" : "false");
      tab.setAttribute("tabindex", isSel ? "0" : "-1");
      if (isSel && dom.siArenaPanel && tab.id) {
        dom.siArenaPanel.setAttribute("aria-labelledby", tab.id);
      }
    }

    if (dom.siArenaPanel) {
      dom.siArenaPanel.setAttribute("data-si-mach", machId);
    }

    if (dom.siChipMeta) {
      dom.siChipMeta.textContent = data.chip[lang] || data.chip.zh;
    }

    for (var r = 0; r < dom.siRows.length && r < data.rows.length; r++) {
      var rowEl = dom.siRows[r];
      var item = data.rows[r];
      var oldEl = rowEl.querySelector(".silicon-ms-old");
      var newEl = rowEl.querySelector(".silicon-ms-new");
      var multEl = rowEl.querySelector(".silicon-mult-pill");
      if (oldEl) oldEl.textContent = item.oldMs;
      if (newEl) newEl.textContent = item.newMs;
      if (multEl) multEl.textContent = item.mult;
    }

    if (shouldAnnounce) {
      announce(data.announce[lang] || data.announce.zh);
    }
  }

  function setConstellationFilter(filter, shouldAnnounce) {
    if (!dom.filterBtns.length && !dom.starItems.length) return;
    if (filter !== "all" && filter !== "resident" && filter !== "lazy") return;
    activeFilter = filter;
    for (var i = 0; i < dom.filterBtns.length; i++) {
      var btn = dom.filterBtns[i];
      btn.setAttribute("aria-pressed", btn.getAttribute("data-filter") === filter ? "true" : "false");
    }
    for (var j = 0; j < dom.starItems.length; j++) {
      var item = dom.starItems[j];
      var isLazy = item.getAttribute("data-lazy") === "true";
      var dimmed = (filter === "lazy" && !isLazy) || (filter === "resident" && isLazy);
      var highlighted = (filter === "lazy" && isLazy) || (filter === "resident" && !isLazy);
      item.classList.toggle("is-dimmed", dimmed);
      item.classList.toggle("is-highlighted", highlighted);
    }
    if (shouldAnnounce !== false) {
      var key = filter === "resident" ? "flt_announce_res" : "flt_announce_" + filter;
      if (I18N[lang][key]) announce(I18N[lang][key]);
    }
  }

  var heroCopyTimer = 0;
  var epilogueCopyTimer = 0;

  function clearCopyTimers(dict) {
    if (heroCopyTimer) {
      window.clearTimeout(heroCopyTimer);
      heroCopyTimer = 0;
    }
    if (epilogueCopyTimer) {
      window.clearTimeout(epilogueCopyTimer);
      epilogueCopyTimer = 0;
    }
    if (dict) {
      if (dom.copyShaLbl && dom.copyShaLbl.textContent !== dict.copy_hint) {
        dom.copyShaLbl.textContent = dict.copy_hint;
      }
      if (dom.epilogueCopyShaLbl && dom.epilogueCopyShaLbl.textContent !== dict.copy_hint) {
        dom.epilogueCopyShaLbl.textContent = dict.copy_hint;
      }
    }
  }

  function applyI18nBatch(els, dict) {
    for (var i = 0; i < els.length; i++) {
      var el = els[i];
      var key = el.getAttribute("data-i18n");
      if (Object.prototype.hasOwnProperty.call(dict, key)) {
        var val = dict[key];
        if (el.textContent !== val) el.textContent = val;
      }
    }
  }

  function applyI18nMeta(dict) {
    var ariaEls = dom.i18nAriaEls || (dom.i18nAriaEls = document.querySelectorAll("[data-i18n-aria]"));
    for (var j = 0; j < ariaEls.length; j++) {
      var aEl = ariaEls[j];
      var aKey = aEl.getAttribute("data-i18n-aria");
      if (Object.prototype.hasOwnProperty.call(dict, aKey)) {
        var aVal = dict[aKey];
        if (aEl.getAttribute("aria-label") !== aVal) aEl.setAttribute("aria-label", aVal);
      }
    }

    var altEls = dom.i18nAltEls || (dom.i18nAltEls = document.querySelectorAll("[data-i18n-alt]"));
    for (var k = 0; k < altEls.length; k++) {
      var altEl = altEls[k];
      var altKey = altEl.getAttribute("data-i18n-alt");
      if (Object.prototype.hasOwnProperty.call(dict, altKey)) {
        var altVal = dict[altKey];
        if (altEl.getAttribute("alt") !== altVal) altEl.setAttribute("alt", altVal);
      }
    }
  }

  function setLanguage(nextLang, persist) {
    var changed = nextLang !== lang;
    lang = nextLang;
    var htmlLang = nextLang === "zh" ? "zh-CN" : "en";
    var isEn = nextLang === "en";
    var is404 = docEl.getAttribute("data-page-404") === "true";
    var isDownload = docEl.getAttribute("data-page-download") === "true";
    var isChangelog = docEl.getAttribute("data-page-changelog") === "true";
    var dict = I18N[nextLang];
    var targetTitle = is404 && dict.doc_title_404
      ? dict.doc_title_404
      : (isDownload && dict.doc_title_dl
          ? dict.doc_title_dl
          : (isChangelog && dict.doc_title_cl ? dict.doc_title_cl : dict.doc_title));

    if (persist) {
      try {
        localStorage.setItem("januspic_lang", nextLang);
      } catch (e) {}
    }

    clearCopyTimers(dict);

    if (dom.hdrSep) dom.hdrSep.hidden = isEn;
    if (dom.heroSep) dom.heroSep.hidden = isEn;
    if (dom.ftrSub) dom.ftrSub.hidden = isEn;
    for (var s = 0; s < dom.wordmarkSubs.length; s++) {
      dom.wordmarkSubs[s].hidden = isEn;
    }

    applyI18nBatch(dom.i18nEls || (dom.i18nEls = document.querySelectorAll("[data-i18n]")), dict);
    applyI18nMeta(dict);

    if (dom.langBtn) {
      if (dom.langBtn.textContent !== dict.lang_btn_text) {
        dom.langBtn.textContent = dict.lang_btn_text;
      }
      dom.langBtn.setAttribute("aria-label", dict.lang_btn_aria);
    }

    if (document.title !== targetTitle) document.title = targetTitle;
    if (changed) announce("");

    syncThemeUI();
    setMode(activeMode, true);
    setPyramidTier(activeTier, false);
    setDownloadPlatform(activeDlPlatform, false);
    setSiliconMachine(activeSiMachine, false);

    if (docEl.getAttribute("lang") !== htmlLang) {
      docEl.setAttribute("lang", htmlLang);
    }

    window.requestAnimationFrame(function () {
      syncNavSlider(true);
    });
  }

  var hoveredNavLink = null;
  var navResizeRaf = 0;

  function syncNavSlider(immediate) {
    if (!dom.navTrack || !dom.navSlider || !dom.navLinks.length) return;

    var isDownloadPage = docEl.getAttribute("data-page-download") === "true";
    var isChangelogPage = docEl.getAttribute("data-page-changelog") === "true";
    var targetLink = hoveredNavLink;
    var standby = false;

    if (!targetLink && isDownloadPage) {
      dom.navSlider.classList.remove("is-ready");
      return;
    }

    if (!targetLink && isChangelogPage) {
      for (var cIdx = 0; cIdx < dom.navLinks.length; cIdx++) {
        if (dom.navLinks[cIdx].classList.contains("is-active")) {
          targetLink = dom.navLinks[cIdx];
          break;
        }
      }
    }

    if (!targetLink) {
      for (var i = 0; i < dom.navLinks.length; i++) {
        if (dom.navLinks[i].classList.contains("is-active")) {
          targetLink = dom.navLinks[i];
          break;
        }
      }
    }

    if (!targetLink) {
      if (activeChapter === "ch-constellation" || activeChapter === "ch-epilogue") {
        var lastAnchorLink = null;
        for (var aIdx = dom.navLinks.length - 1; aIdx >= 0; aIdx--) {
          var lHref = dom.navLinks[aIdx].getAttribute("href") || "";
          if (lHref.indexOf("#") !== -1) {
            lastAnchorLink = dom.navLinks[aIdx];
            break;
          }
        }
        targetLink = lastAnchorLink || dom.navLinks[dom.navLinks.length - 1];
        standby = true;
      } else {
        targetLink = dom.navLinks[0];
        standby = true;
      }
    }

    var w = targetLink.offsetWidth;
    if (!w) return;
    var x = targetLink.offsetLeft;
    if (dom.navTrack.scrollWidth > dom.navTrack.clientWidth + 2 && !hoveredNavLink) {
      dom.navTrack.scrollLeft = Math.max(0, Math.round(x - (dom.navTrack.clientWidth - w) / 2));
    }
    var snap = immediate || !dom.navSlider.classList.contains("is-ready");

    if (snap) {
      dom.navSlider.style.transition = "none";
    }
    dom.navSlider.style.width = w + "px";
    dom.navSlider.style.transform = "translate3d(" + x + "px, 0, 0)";
    dom.navSlider.classList.toggle("is-standby", standby);
    if (snap) {
      void dom.navSlider.offsetWidth;
      dom.navSlider.style.transition = "";
    }
    dom.navSlider.classList.add("is-ready");
  }

  function initNavReticle() {
    if (!dom.navTrack || !dom.navSlider || !dom.navLinks.length) return;

    for (var i = 0; i < dom.navLinks.length; i++) {
      (function (link) {
        link.addEventListener("mouseenter", function () {
          hoveredNavLink = link;
          syncNavSlider(false);
        });
        link.addEventListener("focus", function () {
          hoveredNavLink = link;
          syncNavSlider(false);
        });
      })(dom.navLinks[i]);
    }

    dom.navTrack.addEventListener("mouseleave", function () {
      hoveredNavLink = null;
      syncNavSlider(false);
    });

    dom.navTrack.addEventListener("focusout", function (ev) {
      if (!ev.relatedTarget || !dom.navTrack.contains(ev.relatedTarget)) {
        hoveredNavLink = null;
        syncNavSlider(false);
      }
    });

    window.addEventListener(
      "resize",
      function () {
        if (navResizeRaf) return;
        navResizeRaf = window.requestAnimationFrame(function () {
          navResizeRaf = 0;
          syncNavSlider(true);
        });
      },
      { passive: true }
    );

    syncNavSlider(true);
    if (document.fonts && document.fonts.ready) {
      document.fonts.ready.then(function () {
        syncNavSlider(true);
      });
    }
  }

  function setActiveChapter(chapterId) {
    if (!chapterId) return;
    activeChapter = chapterId;
    var targetHash = "#" + chapterId;

    for (var i = 0; i < dom.vernierNodes.length; i++) {
      var vNode = dom.vernierNodes[i];
      var vMatch = vNode.getAttribute("href") === targetHash;
      vNode.classList.toggle("is-active", vMatch);
      if (vMatch) {
        vNode.setAttribute("aria-current", "location");
      } else {
        vNode.removeAttribute("aria-current");
      }
    }

    var inTopNav = Boolean(NAV_CHAPTERS[chapterId]);
    for (var j = 0; j < dom.navLinks.length; j++) {
      var nLink = dom.navLinks[j];
      var nMatch = inTopNav && nLink.getAttribute("href") === targetHash;
      nLink.classList.toggle("is-active", nMatch);
      if (nMatch) {
        nLink.setAttribute("aria-current", "location");
      } else {
        nLink.removeAttribute("aria-current");
      }
    }

    syncNavSlider(false);
  }

  function initChapterObserver() {
    if (!dom.vernierNodes.length && !dom.navLinks.length) return;
    var visibleMap = {};
    var bottomLocked = false;

    function pickBestVisible() {
      for (var i = 0; i < CHAPTER_IDS.length; i++) {
        if (visibleMap[CHAPTER_IDS[i]]) return CHAPTER_IDS[i];
      }
      return null;
    }

    function syncFromHash() {
      var id = window.location.hash ? window.location.hash.slice(1) : "";
      if (CHAPTER_IDS.indexOf(id) !== -1) {
        setActiveChapter(id);
      }
    }

    for (var i = 0; i < dom.vernierNodes.length; i++) {
      dom.vernierNodes[i].addEventListener("click", function () {
        var href = this.getAttribute("href");
        if (href && href.charAt(0) === "#") setActiveChapter(href.slice(1));
      });
    }
    for (var j = 0; j < dom.navLinks.length; j++) {
      dom.navLinks[j].addEventListener("click", function () {
        var href = this.getAttribute("href");
        if (href && href.charAt(0) === "#") setActiveChapter(href.slice(1));
      });
    }
    window.addEventListener("hashchange", syncFromHash);

    if ("IntersectionObserver" in window) {
      var observer = new IntersectionObserver(
        function (entries) {
          for (var k = 0; k < entries.length; k++) {
            var entry = entries[k];
            visibleMap[entry.target.id] = entry.isIntersecting;
          }
          if (bottomLocked) return;
          var next = pickBestVisible();
          if (next && next !== activeChapter) {
            setActiveChapter(next);
          }
        },
        { rootMargin: "-35% 0px -55% 0px", threshold: 0 }
      );

      for (var c = 0; c < CHAPTER_IDS.length; c++) {
        var sec = document.getElementById(CHAPTER_IDS[c]);
        if (sec) observer.observe(sec);
      }
    }

    window.addEventListener(
      "scroll",
      function () {
        var atBottom =
          window.innerHeight + window.scrollY >= document.documentElement.scrollHeight - 4;
        if (atBottom) {
          bottomLocked = true;
          if (activeChapter !== "ch-epilogue") setActiveChapter("ch-epilogue");
          return;
        }
        if (bottomLocked) {
          bottomLocked = false;
          var best = pickBestVisible();
          if (best) {
            setActiveChapter(best);
          } else if (window.scrollY <= 8) {
            setActiveChapter("ch-prologue");
          }
        }
      },
      { passive: true }
    );

    syncFromHash();
  }

  function initStageParallax() {
    var stages = document.querySelectorAll(".stage-perspective");
    if (!stages.length) return;

    var reduceMotionMq = window.matchMedia
      ? window.matchMedia("(prefers-reduced-motion: reduce)")
      : null;

    var items = [];
    for (var i = 0; i < stages.length; i++) {
      var rig = stages[i].querySelector(".rig-3d");
      if (rig) {
        items.push({
          stage: stages[i],
          rig: rig,
          curX: 0,
          curY: 0,
          targetX: 0,
          targetY: 0,
          active: false
        });
      }
    }
    if (!items.length) return;

    var rafId = 0;
    var lastTime = 0;

    function clampTilt(val) {
      if (val > 3.5) return 3.5;
      if (val < -3.5) return -3.5;
      return val;
    }

    function resetAllTilts() {
      if (rafId) {
        window.cancelAnimationFrame(rafId);
        rafId = 0;
      }
      lastTime = 0;
      for (var k = 0; k < items.length; k++) {
        var it = items[k];
        it.curX = 0;
        it.curY = 0;
        it.targetX = 0;
        it.targetY = 0;
        it.active = false;
        it.stage.classList.remove("is-compositing");
        it.rig.style.setProperty("--tilt-x", "0deg");
        it.rig.style.setProperty("--tilt-y", "0deg");
      }
    }

    function tick(now) {
      rafId = 0;
      var dt = lastTime ? Math.min(0.05, Math.max(0.001, (now - lastTime) / 1000)) : 0.0167;
      lastTime = now;
      var alpha = 1 - Math.exp(-10 * dt);
      var anyActive = false;
      for (var k = 0; k < items.length; k++) {
        var it = items[k];
        if (!it.active) continue;

        it.curX += (it.targetX - it.curX) * alpha;
        it.curY += (it.targetY - it.curY) * alpha;

        if (Math.abs(it.targetX - it.curX) < 0.01 && Math.abs(it.targetY - it.curY) < 0.01) {
          it.curX = it.targetX;
          it.curY = it.targetY;
          it.active = false;
          it.stage.classList.remove("is-compositing");
        } else {
          anyActive = true;
        }

        it.rig.style.setProperty("--tilt-x", it.curX.toFixed(3) + "deg");
        it.rig.style.setProperty("--tilt-y", it.curY.toFixed(3) + "deg");
      }

      if (anyActive) {
        rafId = window.requestAnimationFrame(tick);
      } else {
        lastTime = 0;
      }
    }

    function scheduleTick() {
      if (!rafId) {
        rafId = window.requestAnimationFrame(tick);
      }
    }

    for (var j = 0; j < items.length; j++) {
      (function (item) {
        item.stage.addEventListener("pointerenter", function (ev) {
          if (reduceMotionMq && reduceMotionMq.matches) return;
          if (ev.pointerType === "touch") return;
          item.stage.classList.add("is-compositing");
        });

        item.stage.addEventListener("pointermove", function (ev) {
          if (reduceMotionMq && reduceMotionMq.matches) return;
          if (ev.pointerType === "touch") return;
          var rect = item.stage.getBoundingClientRect();
          if (!rect.width || !rect.height) return;
          var nx = (ev.clientX - rect.left) / rect.width - 0.5;
          var ny = (ev.clientY - rect.top) / rect.height - 0.5;
          item.targetY = clampTilt(nx * 7);
          item.targetX = clampTilt(-ny * 7);
          item.active = true;
          item.stage.classList.add("is-compositing");
          scheduleTick();
        });

        function release() {
          if (item.curX === 0 && item.curY === 0 && item.targetX === 0 && item.targetY === 0) {
            item.stage.classList.remove("is-compositing");
            return;
          }
          item.targetX = 0;
          item.targetY = 0;
          item.active = true;
          item.stage.classList.add("is-compositing");
          scheduleTick();
        }

        item.stage.addEventListener("pointerleave", release);
        item.stage.addEventListener("pointercancel", release);
      })(items[j]);
    }

    if (reduceMotionMq && reduceMotionMq.addEventListener) {
      reduceMotionMq.addEventListener("change", function (ev) {
        if (ev.matches) resetAllTilts();
      });
    }
  }

  function copyWithFallback(text, onDone) {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(onDone).catch(function () {
        legacyCopy(text, onDone);
      });
      return;
    }
    legacyCopy(text, onDone);
  }

  function legacyCopy(text, onDone) {
    var area = document.createElement("textarea");
    area.value = text;
    area.setAttribute("readonly", "");
    area.style.position = "fixed";
    area.style.left = "-9999px";
    document.body.appendChild(area);
    area.select();
    try {
      if (document.execCommand("copy")) onDone();
    } catch (e) {}
    document.body.removeChild(area);
  }

  function bindModeControls() {
    var colOrder = [0, 2, 4, 1, 3, 5];

    for (var i = 0; i < dom.modeTabs.length; i++) {
      (function (pos) {
        var tab = dom.modeTabs[pos];
        tab.addEventListener("click", function () {
          setMode(Number(tab.getAttribute("data-mode-idx")), false, true);
        });
        tab.addEventListener("keydown", function (ev) {
          var nextPos = pos;
          if (ev.key === "ArrowRight" || ev.key === "ArrowDown") {
            nextPos = (pos + 1) % dom.modeTabs.length;
          } else if (ev.key === "ArrowLeft" || ev.key === "ArrowUp") {
            nextPos = (pos - 1 + dom.modeTabs.length) % dom.modeTabs.length;
          } else if (ev.key === "Home") {
            nextPos = 0;
          } else if (ev.key === "End") {
            nextPos = dom.modeTabs.length - 1;
          } else {
            return;
          }
          ev.preventDefault();
          var targetTab = dom.modeTabs[nextPos];
          setMode(Number(targetTab.getAttribute("data-mode-idx")), false, true);
          targetTab.focus();
        });
      })(i);
    }

    for (var j = 0; j < dom.hexadBtns.length; j++) {
      (function (btn) {
        btn.addEventListener("click", function () {
          setMode(Number(btn.getAttribute("data-mode-idx")), false, true);
        });
        btn.addEventListener("keydown", function (ev) {
          var curIdx = Number(btn.getAttribute("data-mode-idx"));
          var nextIdx = curIdx;
          var colPos = colOrder.indexOf(curIdx);
          if (ev.key === "ArrowRight") {
            nextIdx = (curIdx + 1) % MODES.length;
          } else if (ev.key === "ArrowLeft") {
            nextIdx = (curIdx - 1 + MODES.length) % MODES.length;
          } else if (ev.key === "ArrowDown") {
            nextIdx = colOrder[(colPos + 1) % colOrder.length];
          } else if (ev.key === "ArrowUp") {
            nextIdx = colOrder[(colPos - 1 + colOrder.length) % colOrder.length];
          } else if (ev.key === "Home") {
            nextIdx = 0;
          } else if (ev.key === "End") {
            nextIdx = MODES.length - 1;
          } else {
            return;
          }
          ev.preventDefault();
          setMode(nextIdx, false, true);
          var target = document.querySelector('.hexad-mode-btn[data-mode-idx="' + nextIdx + '"]');
          if (target) target.focus();
        });
      })(dom.hexadBtns[j]);
    }
  }

  document.addEventListener("DOMContentLoaded", function () {
    cacheDom();

    if (docEl.getAttribute("data-theme") === "dark") {
      syncThemeUI();
    }

    var initialPlat = detectInitialDlPlatform();
    if (initialPlat !== "win-x64") {
      setDownloadPlatform(initialPlat, false);
      setSiliconMachine(initialPlat, false);
    }

    var initialLang = readSavedLang();
    if (initialLang === "en") {
      setLanguage("en", false);
    }
    docEl.removeAttribute("data-lang-pending");

    if (dom.themeBtn) {
      dom.themeBtn.addEventListener("click", function () {
        var next = docEl.getAttribute("data-theme") === "dark" ? "light" : "dark";
        setTheme(next, true);
      });
    }

    if (dom.langBtn) {
      dom.langBtn.addEventListener("click", function () {
        setLanguage(lang === "zh" ? "en" : "zh", true);
      });
    }

    function clearExploding() {
      if (explodeTimer) {
        window.clearTimeout(explodeTimer);
        explodeTimer = 0;
      }
      if (dom.anatomyWindow) {
        dom.anatomyWindow.classList.remove("is-exploding");
      }
    }

    if (dom.anatomyWindow) {
      dom.anatomyWindow.addEventListener("transitionend", function (ev) {
        if (ev.target === dom.anatomyWindow && ev.propertyName === "transform") {
          clearExploding();
        }
      });
    }

    if (dom.perspectiveToggle) {
      dom.perspectiveToggle.addEventListener("click", function () {
        if (explodeTimer) {
          window.clearTimeout(explodeTimer);
          explodeTimer = 0;
        }
        if (dom.anatomyWindow) {
          dom.anatomyWindow.classList.add("is-exploding");
          void dom.anatomyWindow.offsetWidth;
        }
        isExploded = !isExploded;
        syncPerspectiveUI(true);
        if (dom.anatomyWindow) {
          explodeTimer = window.setTimeout(clearExploding, 600);
        }
      });
    }

    function bindSegmentedGroup(buttons, onSelect, attrName) {
      for (var idx = 0; idx < buttons.length; idx++) {
        (function (pos) {
          var btn = buttons[pos];
          btn.addEventListener("click", function () {
            onSelect(btn.getAttribute(attrName), true);
          });
          btn.addEventListener("keydown", function (ev) {
            var nextPos = pos;
            if (ev.key === "ArrowRight") {
              nextPos = (pos + 1) % buttons.length;
            } else if (ev.key === "ArrowLeft") {
              nextPos = (pos - 1 + buttons.length) % buttons.length;
            } else if (ev.key === "Home") {
              nextPos = 0;
            } else if (ev.key === "End") {
              nextPos = buttons.length - 1;
            } else {
              return;
            }
            ev.preventDefault();
            var target = buttons[nextPos];
            onSelect(target.getAttribute(attrName), true);
            target.focus();
          });
        })(idx);
      }
    }

    if (dom.dlPlatTabs.length) {
      bindSegmentedGroup(dom.dlPlatTabs, setDownloadPlatform, "data-dl-plat");
      window.addEventListener("hashchange", function () {
        var h = window.location.hash ? window.location.hash.slice(1) : "";
        if (Object.prototype.hasOwnProperty.call(DL_PACKAGES, h) && h !== activeDlPlatform) {
          setDownloadPlatform(h, false);
        }
      });
    }

    window.setTimeout(function () {
      bindSegmentedGroup(dom.pyramidBtns, setPyramidTier, "data-tier");
      bindSegmentedGroup(dom.filterBtns, setConstellationFilter, "data-filter");
      if (dom.siTabs && dom.siTabs.length) {
        bindSegmentedGroup(dom.siTabs, setSiliconMachine, "data-si-mach");
      }
      bindModeControls();
      initChapterObserver();
      initNavReticle();
      initStageParallax();
    }, 0);

    function bindCopyButton(btn, lbl, getTimer, setTimer) {
      if (!btn || !lbl) return;
      btn.addEventListener("click", function () {
        copyWithFallback(SHA256_FULL, function () {
          var dict = I18N[lang];
          var prev = getTimer();
          if (prev) window.clearTimeout(prev);
          lbl.textContent = dict.copied_hint;
          announce(dict.copied_hint);
          setTimer(
            window.setTimeout(function () {
              setTimer(0);
              lbl.textContent = I18N[lang].copy_hint;
            }, 2200)
          );
        });
      });
    }

    bindCopyButton(
      dom.copyShaBtn,
      dom.copyShaLbl,
      function () { return heroCopyTimer; },
      function (id) { heroCopyTimer = id; }
    );
    bindCopyButton(
      dom.epilogueCopyShaBtn,
      dom.epilogueCopyShaLbl,
      function () { return epilogueCopyTimer; },
      function (id) { epilogueCopyTimer = id; }
    );
  });
})();
