(function () {
  "use strict";

  var SHA256_FULL = "088bf66ef1243651858e87eed0a75b7d8101a28c41a4291496dc96ddaa47fd2d";
  var DL_PACKAGES = {
    "win-x64": {
      id: "win-x64",
      file: "JanusPic-1.1.0-portable-x64.zip",
      directHref: "/downloads/JanusPic-1.1.0-portable-x64.zip",
      ghHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.1.0/JanusPic-1.1.0-portable-x64.zip",
      sha: "088bf66ef1243651858e87eed0a75b7d8101a28c41a4291496dc96ddaa47fd2d",
      shaTwoLine: "088bf66ef1243651858e87eed0a75b7d\n8101a28c41a4291496dc96ddaa47fd2d",
      shaShort: "088bf66e…aa47fd2d",
      verifyCmd1: "Get-FileHash .\\JanusPic-1.1.0-portable-x64.zip -Algorithm SHA256",
      verifyCmd2: "certutil -hashfile JanusPic-1.1.0-portable-x64.zip SHA256",
      cliCmd: "JanusPic.exe [--tray-start] [-f|--fullscreen] [-s|--slideshow] [path...]",
      zh: {
        announce: "已切换至 Windows 10 / 11 (x64) v1.1.0 绿色便携版",
        chipOs: "Windows 10 / 11 (64-bit x64 · D3D11 RGBA16F + AVX2)",
        chipSize: "62.5 MB 压缩 / 114.5 MB 解压",
        c1Desc: "由 JanusPic.com 官方服务器直出 v1.1.0 原始绿色便携包——搭载 D3D11 RGBA16F + 33³ GPU 3D-LUT 120Hz 实时调色、L3 条带融合（省内存 384 MiB）、CBZ 12.6 ms 瞬开与 AVX2+FMA 矢量引擎。",
        c1T1: "JanusPic-1.1.0-portable-x64.zip（65,530,725 字节）",
        c1T2: "内置 D3D11 RGBA16F 3D-LUT 视口、AVX2+FMA 矢量核、全部 28 款插件、Qt 6.10 与 VC++ 运行库",
        c1T3: "原始发布包零二次重打包，字节级匹配 SHA-256 印鉴",
        c1Cta: "官网直连下载 Windows x64 (.zip · 62.5 MB)",
        c2Cta: "GitHub Release 下载 Windows x64 (.zip)",
        verifyLbl: "PowerShell / CMD 校验命令",
        q1T: "解压至任意目录",
        q1D: "将 ZIP 解压到任意无特权文件夹（如 D:\\Apps\\JanusPic），无需管理员安装，不写系统驱动与后台驻留服务。",
        q2T: "双击启动与硬件自检",
        q2D: "运行 JanusPic.exe 即自动探测 D3D11 UMA / 独显架构与 AVX2+FMA 指令集，开启 RGBA16F 高色深硬件视口；文件关联可在「设置」一键开启或撤销。",
        q3T: "60 秒热驻沙箱本地 AI",
        q3D: "抠图、超分与消除模型按需拉取并生成 .ort 图缓存；首次推理后守护进程热驻 60 秒实现二次零冷启，空闲自动净退（日常看图 +0 MiB）。"
      },
      en: {
        announce: "Selected Windows 10 / 11 (x64) v1.1.0 Portable ZIP",
        chipOs: "Windows 10 / 11 (64-bit x64 · D3D11 RGBA16F + AVX2)",
        chipSize: "62.5 MB ZIP / 114.5 MB Extracted",
        c1Desc: "Stream the untouched v1.1.0 portable ZIP directly from JanusPic.com—featuring D3D11 RGBA16F + 33³ GPU 3D-LUT 120Hz live grading, L3 strip fusion (-384 MiB RAM), 12.6 ms CBZ open, and AVX2+FMA.",
        c1T1: "JanusPic-1.1.0-portable-x64.zip (65,530,725 bytes)",
        c1T2: "D3D11 RGBA16F 3D-LUT viewport, AVX2+FMA engine, all 28 plugins, Qt 6.10 & VC++ runtime",
        c1T3: "Bit-for-bit identical to the cryptographic SHA-256 seal",
        c1Cta: "Direct Download Windows x64 (.zip · 62.5 MB)",
        c2Cta: "GitHub Release · Windows x64 (.zip)",
        verifyLbl: "PowerShell / CMD Verification",
        q1T: "Extract Anywhere",
        q1D: "Unzip into any user folder (e.g. D:\\Apps\\JanusPic). No installer elevation, kernel drivers, or background indexing services.",
        q2T: "Auto-Detected D3D11 RGBA16F & AVX2",
        q2D: "Launch JanusPic.exe immediately—D3D11 UMA/VRAM and CPUID+XGETBV automatically activate RGBA16F 3D-LUT rendering and AVX2+FMA.",
        q3T: "60s Warm Sandboxed Local AI",
        q3D: "AI models download on first use with .ort graph caching; JanusAiWorker stays warm for 60s for instant repeat strokes, then exits cleanly (+0 MiB idle RAM)."
      }
    },
    "mac-arm64": {
      id: "mac-arm64",
      file: "JanusPic-1.1.0-darwin-arm64.dmg",
      directHref: "/downloads/JanusPic-1.1.0-darwin-arm64.dmg",
      ghHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.1.0/JanusPic-1.1.0-darwin-arm64.dmg",
      sha: "3b032ee748dcbac828b9ec8348ece105f442163f497b0d913eb62c5e0decbe1c",
      shaTwoLine: "3b032ee748dcbac828b9ec8348ece105\nf442163f497b0d913eb62c5e0decbe1c",
      shaShort: "3b032ee7…0decbe1c",
      verifyCmd1: "shasum -a 256 JanusPic-1.1.0-darwin-arm64.dmg",
      verifyCmd2: "codesign --verify --deep --strict -vv /Applications/JanusPic.app",
      cliCmd: "/Applications/JanusPic.app/Contents/MacOS/JanusPic [-f|--fullscreen] [-s|--slideshow] [path...]",
      zh: {
        announce: "已切换至 macOS Apple Silicon (arm64) v1.1.0 签名 DMG",
        chipOs: "macOS 15.0+ (Apple Silicon · Metal RGBA16F UMA + NEON + ANE)",
        chipSize: "63.8 MB DMG · Developer ID 已签名",
        c1Desc: "由 JanusPic.com 官方服务器直出 Apple Silicon v1.1.0 旗舰版——打通 Metal RGBA16F 零拷贝 33³ 3D-LUT 120Hz 调色（烘焙仅 0.50 ms）、300 页 CBZ 4.90 ms 瞬开（83.7×）、L3 条带融合与 60s 热驻 CoreML ANE 守护。",
        c1T1: "JanusPic-1.1.0-darwin-arm64.dmg（66,894,506 字节）",
        c1T2: "Metal RGBA16F UMA 零拷贝 3D-LUT + 4.90 ms CBZ 瞬开 + CoreML ANE 热驻守护",
        c1T3: "Apple Developer ID Application (BD39TQXG8W) 证书与强化运行时签名",
        c1Cta: "官网直连下载 macOS Apple Silicon (.dmg · 63.8 MB)",
        c2Cta: "GitHub Release 下载 Apple Silicon (.dmg)",
        verifyLbl: "macOS 终端校验与签名核验",
        q1T: "挂载 DMG 并拖入应用程序",
        q1D: "双击打开 .dmg 映像，将 JanusPic.app 拖入 /Applications（应用程序）目录；即刻激活 Metal RGBA16F UMA 零拷贝显存视口。",
        q2T: "Developer ID 签名与首次打开",
        q2D: "已采用 Developer ID Application (Team BD39TQXG8W) 签名；若首次启动提示未公证拦截，在访达按住 Control 点击应用选「打开」即可。",
        q3T: "CoreML ANE + 60 秒热驻守护",
        q3D: "本地 AI 自动生成 .mlmodelc 与 .ort 双重缓存，推理后热驻 60 秒调度 Apple Neural Engine + GPU 秒级连续响应，闲置自动退出。"
      },
      en: {
        announce: "Selected macOS Apple Silicon (arm64) v1.1.0 Signed DMG",
        chipOs: "macOS 15.0+ (Apple Silicon · Metal RGBA16F UMA + NEON + ANE)",
        chipSize: "63.8 MB DMG · Developer ID Signed",
        c1Desc: "Stream the flagship Apple Silicon v1.1.0 DMG—unlocking Metal RGBA16F UMA zero-copy 33³ 3D-LUT 120Hz live grading (0.50 ms bake), 4.90 ms 300-page CBZ instant open (83.7×), L3 strip fusion, and 60s warm CoreML ANE.",
        c1T1: "JanusPic-1.1.0-darwin-arm64.dmg (66,894,506 bytes)",
        c1T2: "Metal RGBA16F UMA Zero-Copy 3D-LUT + 4.90 ms CBZ Open + Warm CoreML ANE + 28 plugins",
        c1T3: "Signed with Apple Developer ID Application (BD39TQXG8W) & Hardened Runtime",
        c1Cta: "Direct Download macOS Apple Silicon (.dmg · 63.8 MB)",
        c2Cta: "GitHub Release · Apple Silicon (.dmg)",
        verifyLbl: "macOS Terminal & Signature Verification",
        q1T: "Mount DMG & Drag to Applications",
        q1D: "Open the .dmg image and drag JanusPic.app into /Applications to activate Metal RGBA16F UMA zero-copy GPU residency.",
        q2T: "Developer ID Signed First Launch",
        q2D: "Signed with Developer ID Application (BD39TQXG8W); if Gatekeeper prompts on first run, Control-click JanusPic.app in Finder and choose Open.",
        q3T: "60s Warm CoreML ANE Daemon",
        q3D: "Local AI caches .mlmodelc and .ort graphs on first use and stays warm for 60s across Apple Neural Engine + GPU, auto-exiting to +0 MiB idle RAM."
      }
    },
    "mac-x64": {
      id: "mac-x64",
      file: "JanusPic-1.1.0-darwin-x64.dmg",
      directHref: "/downloads/JanusPic-1.1.0-darwin-x64.dmg",
      ghHref: "https://github.com/mrQzs/JanusPic/releases/download/v1.1.0/JanusPic-1.1.0-darwin-x64.dmg",
      sha: "4b4341bb7d49468efee68c7b9302623bc209e6257a5655199aa14c74a0c85eb9",
      shaTwoLine: "4b4341bb7d49468efee68c7b9302623b\nc209e6257a5655199aa14c74a0c85eb9",
      shaShort: "4b4341bb…a0c85eb9",
      verifyCmd1: "shasum -a 256 JanusPic-1.1.0-darwin-x64.dmg",
      verifyCmd2: "codesign --verify --deep --strict -vv /Applications/JanusPic.app",
      cliCmd: "/Applications/JanusPic.app/Contents/MacOS/JanusPic [-f|--fullscreen] [-s|--slideshow] [path...]",
      zh: {
        announce: "已切换至 macOS Intel (x86_64) v1.1.0 签名 DMG",
        chipOs: "macOS 14.0+ (Intel x86_64 · Metal RGBA16F + AVX2)",
        chipSize: "61.1 MB DMG · Developer ID 已签名",
        c1Desc: "由 JanusPic.com 官方服务器直出 Intel x86_64 v1.1.0 原生 DMG——全面升级 Metal RGBA16F 33³ 3D-LUT 120Hz 实时调色、300 页 CBZ 13.8 ms 瞬开（64.4×）、L3 条带融合与 AVX2+FMA 算子池。",
        c1T1: "JanusPic-1.1.0-darwin-x64.dmg（64,070,905 字节）",
        c1T2: "内置 Metal RGBA16F 3D-LUT、AVX2+FMA 矢量核、EOCD 极速归档引擎与 28 款插件",
        c1T3: "Apple Developer ID Application (BD39TQXG8W) 证书与强化运行时签名",
        c1Cta: "官网直连下载 macOS Intel (.dmg · 61.1 MB)",
        c2Cta: "GitHub Release 下载 macOS Intel (.dmg)",
        verifyLbl: "macOS 终端校验与签名核验",
        q1T: "挂载 DMG 并拖入应用程序",
        q1D: "双击打开 .dmg 映像，将 JanusPic.app 拖入 /Applications（应用程序）目录；卸载时移至废纸篓即净退无痕。",
        q2T: "Developer ID 签名与首次打开",
        q2D: "已采用 Developer ID Application (Team BD39TQXG8W) 签名；若首次启动提示未公证拦截，在访达按住 Control 点击应用选「打开」即可。",
        q3T: "60 秒热驻沙箱本地 AI",
        q3D: "本地 AI 模型按固定 SHA-256 清单按需拉取并缓存 .ort 图优化构件，JanusAiWorker 推理后热驻 60 秒加速连续修图，闲置自动释放。"
      },
      en: {
        announce: "Selected macOS Intel (x86_64) v1.1.0 Signed DMG",
        chipOs: "macOS 14.0+ (Intel x86_64 · Metal RGBA16F + AVX2)",
        chipSize: "61.1 MB DMG · Developer ID Signed",
        c1Desc: "Stream the native Intel x86_64 v1.1.0 DMG—upgraded with Metal RGBA16F 33³ 3D-LUT 120Hz live grading, 13.8 ms 300-page CBZ open (64.4×), L3 strip fusion, and AVX2+FMA vector kernels.",
        c1T1: "JanusPic-1.1.0-darwin-x64.dmg (64,070,905 bytes)",
        c1T2: "Metal RGBA16F 3D-LUT, AVX2+FMA engine, EOCD instant archive reader & all 28 plugins",
        c1T3: "Signed with Apple Developer ID Application (BD39TQXG8W) & Hardened Runtime",
        c1Cta: "Direct Download macOS Intel (.dmg · 61.1 MB)",
        c2Cta: "GitHub Release · macOS Intel (.dmg)",
        verifyLbl: "macOS Terminal & Signature Verification",
        q1T: "Mount DMG & Drag to Applications",
        q1D: "Open the .dmg image and drag JanusPic.app into /Applications; move it to Trash anytime to uninstall cleanly.",
        q2T: "Developer ID Signed First Launch",
        q2D: "Signed with Developer ID Application (BD39TQXG8W); if Gatekeeper prompts on first run, Control-click JanusPic.app in Finder and choose Open.",
        q3T: "60s Warm Sandboxed Local AI",
        q3D: "AI models download on first use with pinned SHA-256 and .ort graph caching; JanusAiWorker stays warm for 60s and auto-exits when idle."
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
        zh: "全局热键区域截图、序号/箭头/高亮标注、隐私马赛克、二维码与离线 OCR 一键直达。",
        en: "Global-hotkey capture, callout annotations, privacy mosaic, QR code tools, and offline Windows OCR."
      },
      tools: {
        zh: ["截图 ▾", "粘贴", "标注", "马赛克", "提取文字", "输出 ▾"],
        en: ["Capture ▾", "Paste", "Annotate", "Mosaic", "Extract Text", "Export ▾"]
      },
      keys: ["Ctrl+Shift+S", "Ctrl+Alt+O", "Ctrl+C"],
      hud: {
        res: "2560 × 1440 · 3.7 MP",
        clr: "RGBA32 · 8-bit sRGB · Clipboard",
        hit: "OCR Engine Ready"
      },
      status: {
        zh: "Spec_Table_v3.png  ·  2560 × 1440  ·  RGBA32  ·  离线 OCR 就绪  ·  100%",
        en: "Spec_Table_v3.png  ·  2560 × 1440  ·  RGBA32  ·  Offline OCR Ready  ·  100%"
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
      doc_title: "JanusPic｜双映 — 一体两面的桌面图像软件 (v1.1.0 全栈系统架构跃迁版)",
      doc_title_dl: "下载中心 — JanusPic｜双映 v1.1.0",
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
      header_dl: "下载 v1.1.0",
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
      wing_right_title: "炽焰洪炉 · 架构跃迁",
      wing_right_desc: "33³ GPU 3D-LUT · L3 融合省 384 MiB · 60s 热驻 AI",
      wing_chip_plugins: "120Hz 3D-LUT",
      wing_chip_lazy: "-384 MiB L3",
      wing_chip_ai: "60s Warm AI",
      gold_tagline: "一 眸 双 映",
      hero_rel_badge: "NEW · v1.1.0",
      hero_rel_text: "全栈系统架构跃迁：QRhi RGBA16F + 33³ GPU 3D-LUT 120Hz 实时调色 · L3 条带融合直降 384 MiB 内存 · 300 页 CBZ 4.9 ms 瞬开 (83.7×) · 60s 热驻沙箱 AI",
      hero_slogan: "予凝望之眼一面澄镜，予创造之手一座熔炉。",
      hero_lead: "一体两面的桌面图像器物——在静默处以 RGBA16F 零拷贝显存极速观照毫厘光影，于方寸间以 L3 融合管线与满血硅片矢量调度二十八宿创作工坊。",
      hero_cta_main: "下载 v1.1.0（Win / macOS）",
      hero_cta_gh: "GitHub Release 下载",
      hero_cta_cl: "v1.1.0 更新纪要",
      hero_cta_sub: "校验摘要 SHA-256",
      hero_sys: "Windows 10/11 x64 · macOS Apple Silicon & Intel · QRhi RGBA16F 120Hz / AVX2 / NEON / Metal UMA",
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
      si_v110_kicker: "NEW IN v1.1.0 · FIVE-PILLAR SYSTEM ARCHITECTURE OVERDRIVE",
      si_v110_title: "v1.1.0 全栈系统架构五大突破",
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
      si_cta_cl: "查阅 v1.1.0 完整三端实测基准与更新纪要 →",
      si_cta_dl: "立即下载 v1.1.0 架构跃迁版",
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
      p_screenshot: "全局热键截图",
      ps_screenshot: "双屏冻结遮罩截图",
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
      dl_h2: "归藏与信约：请取 JanusPic 1.1.0",
      dl_p: "自带 Qt 6.10 运行时、QRhi RGBA16F 120Hz 硬件视口、L3 条带融合管线、EOCD 极速书册引擎与跨架构 SIMD / Metal UMA 内核，解压即用，静水无痕。",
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
      dl_specs: "Windows 10/11 (x64) 绿色版 · macOS Apple Silicon (arm64) & Intel (x64) 签名版 · v1.1.0 全栈系统架构跃迁",
      dl_quick_win: "Windows x64 (.zip · 62.5 MB)",
      dl_quick_mac_arm: "macOS Apple Silicon (.dmg · 63.8 MB)",
      dl_quick_mac_x64: "macOS Intel (.dmg · 61.1 MB)",
      epilogue_cta_sha: "核验 SHA-256 清单",
      oss_repo_link: "GitHub 开源仓库",
      oss_src_link: "v1.1.0 对应完整源码",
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
      dlp_kicker: "RELEASE v1.1.0 · 官方发行中心",
      dlp_title: "获取 JanusPic｜双映 v1.1.0",
      dlp_lead: "全栈系统架构跃迁版正式发布——搭载 QRhi RGBA16F + 33³ GPU 3D-LUT 120Hz 实时调色、24 行 L3 条带融合（省内存 384 MiB）、EOCD 4.9 ms 极速书册直读与 60 秒热驻沙箱 AI，同步提供 Windows x64 免安装版与 macOS 双架构签名 DMG。",
      dlp_tabs_aria: "选择操作系统与芯片架构",
      dlp_tab_win: "Windows 10 / 11",
      dlp_tab_mac_arm: "macOS Apple Silicon",
      dlp_tab_mac_x64: "macOS Intel",
      dlp_chip_ver: "v1.1.0 正式版 · Architecture Overdrive",
      dlp_chip_os: "Windows 10 / 11 (64-bit x64 · D3D11 RGBA16F + AVX2)",
      dlp_chip_size: "62.5 MB 压缩 / 114.5 MB 解压",
      dlp_chip_lic: "GPL-3.0-or-later / Apache-2.0",
      dlp_c1_code: "CHANNEL 01 · 官网主源",
      dlp_c1_badge: "HTTP/2 直连 · 免登录",
      dlp_c1_title: "官网高速直连（推荐）",
      dlp_c1_desc: "由 JanusPic.com 官方服务器直出 v1.1.0 原始绿色便携包——搭载 D3D11 RGBA16F + 33³ GPU 3D-LUT 120Hz 实时调色、L3 条带融合（省内存 384 MiB）、CBZ 12.6 ms 瞬开与 AVX2+FMA 矢量引擎。",
      dlp_c1_t1: "JanusPic-1.1.0-portable-x64.zip（65,530,725 字节）",
      dlp_c1_t2: "内置 D3D11 RGBA16F 3D-LUT 视口、AVX2+FMA 矢量核、全部 28 款插件、Qt 6.10 与 VC++ 运行库",
      dlp_c1_t3: "原始发布包零二次重打包，字节级匹配 SHA-256 印鉴",
      dlp_c1_cta: "官网直连下载 Windows x64 (.zip · 62.5 MB)",
      dlp_c1_sub: "查看官网 SHA256SUMS.txt 校验文件 →",
      dlp_c2_code: "CHANNEL 02 · GITHUB 开源源",
      dlp_c2_badge: "全球 CDN · 公开溯源",
      dlp_c2_title: "GitHub Release 下载",
      dlp_c2_desc: "托管于 GitHub 官方开源仓库 Releases，提供完全一致的发行包、校验清单、内置更新 latest.json 及 v1.1.0 完整对应源码。",
      dlp_c2_t1: "GitHub Objects 全球边缘 CDN 分发",
      dlp_c2_t2: "公开展示 GitHub 官方计算的 sha256 资产摘要",
      dlp_c2_t3: "同页附带 v1.1.0 标签完整源码树与许可声明",
      dlp_c2_cta: "GitHub Release 下载 Windows x64 (.zip)",
      dlp_c2_sub: "前往 GitHub v1.1.0 Release 详情页 →",
      dlp_s2_kicker: "校验与启程 · VERIFY & LAUNCH",
      dlp_s2_title: "密码学印鉴与三步免安装指南",
      dlp_v_title: "SHA-256 密码学完整印鉴",
      dlp_v_desc: "官网直连与 GitHub Release 双渠道分发同一份二进制包，下载后可在终端核对以下 64 位十六进制摘要：",
      dlp_v_ps_lbl: "PowerShell / CMD 校验命令",
      dlp_q_title: "三步即刻启程",
      dlp_q1_t: "解压至任意目录",
      dlp_q1_d: "将 ZIP 解压到任意无特权文件夹（如 D:\\Apps\\JanusPic），无需管理员安装，不写系统驱动与后台驻留服务。",
      dlp_q2_t: "双击启动与硬件自检",
      dlp_q2_d: "运行 JanusPic.exe 即自动探测 CPU 指令集并激活 AVX2+FMA 或 SSE4.2 最高矢量档位；文件关联可在「设置」一键开启或随时撤销。",
      dlp_q3_t: "本地 AI 模型按需拉取",
      dlp_q3_d: "抠图、超分与消除模型默认不随主包捆绑膨胀体积；首次点击对应 AI 工具时按固定 SHA-256 清单下载，离线运行于 Job 沙箱子进程。",
      dlp_s3_kicker: "平台与规格 · PLATFORMS & SPECS",
      dlp_s3_title: "多平台构建矩阵与系统环境",
      dlp_p1_name: "Windows 10 / 11 (x64)",
      dlp_p1_badge: "v1.1.0 已发布",
      dlp_p1_desc: "完整支持 D3D11 RGBA16F + 33³ GPU 3D-LUT 120Hz 实时调色、D3D11 核显 UMA 探测、L3 条带融合（省内存 384 MiB）、EOCD 12.6 ms 极速 CBZ 与 60s 热驻 Job 沙箱 AI。",
      dlp_p1_link: "下载 Windows x64 (.zip · 62.5 MB)",
      dlp_p1_meta: "Win10 1809+ / Win11 x64 · 常规看图 ~85 MiB RAM（空闲增量 +0.0 MiB）",
      dlp_p2_name: "macOS (arm64 / Intel)",
      dlp_p2_badge: "v1.1.0 已发布",
      dlp_p2_desc: "Apple Silicon 独占 Metal RGBA16F UMA 零拷贝 33³ 3D-LUT（0.50 ms 烘焙）、4.90 ms 300 页 CBZ 瞬开（83.7×）与 60s 热驻 CoreML ANE；Intel Mac 同步享有 64.4× CBZ 与 Metal 120Hz 调色。",
      dlp_p2_link_arm: "Apple Silicon (.dmg · 63.8 MB)",
      dlp_p2_link_x64: "Intel x64 (.dmg · 61.1 MB)",
      dlp_p2_meta: "Apple Silicon (macOS 15.0+) & Intel x64 (macOS 14.0+) · Developer ID 已签名",
      dlp_p3_name: "Linux (X11 / Wayland)",
      dlp_p3_badge: "源码可构建",
      dlp_p3_desc: "完整共享 QRhi RGBA16F 3D-LUT 着色器、ParallelStrips L3 条带融合引擎、EOCD 归档直读与 AVX2 / ARM64 NEON 算子层，AppImage / .deb 打包管线同步开源。",
      dlp_p3_link: "查看 GitHub 源码与构建脚本 →",
      dlp_p3_meta: "x86_64 & aarch64 · Qt 6.10 + CMake 3.28+ · 见 scripts/ci-linux.sh",
      dlp_lic_note: "开源合规承诺：本发行包与 GitHub v1.1.0 标签源码（634c20b）严格一一对应。",
      clp_kicker: "RELEASE CHRONICLE · 版本演进编年史",
      clp_title: "JanusPic｜双映 更新纪要",
      clp_lead: "每一版皆有真机实测数据、Git 标签与 SHA-256 密码学印鉴可考——记录从一体两面微内核初啼、跨架构硅基觉醒，到全栈系统架构跃迁的每一次蜕变。",
      clp_jump_110: "v1.1.0 · 全栈系统架构跃迁 (最新)",
      clp_jump_101: "v1.0.1 · 硅基算力觉醒",
      clp_jump_100: "v1.0.0 · 破晓正式首发",
      clp_jump_gh: "GitHub Releases 溯源 ↗",
      cl_110_badge: "LATEST STABLE · 最新正式版",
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
      cl_110_assets_title: "v1.1.0 官方签名发行包与 SHA-256 印鉴",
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
      doc_title: "JanusPic — Two-Faced Desktop Image Viewer & Studio (v1.1.0 Architecture Overdrive)",
      doc_title_dl: "Download Center — JanusPic v1.1.0",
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
      header_dl: "Get v1.1.0",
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
      wing_right_title: "Living Forge · Arch Overdrive",
      wing_right_desc: "33³ GPU 3D-LUT · -384 MiB L3 Fusion · 60s Warm AI",
      wing_chip_plugins: "120Hz 3D-LUT",
      wing_chip_lazy: "-384 MiB L3",
      wing_chip_ai: "60s Warm AI",
      gold_tagline: "ONE VISION · TWO FACES",
      hero_rel_badge: "NEW · v1.1.0",
      hero_rel_text: "Architecture Overdrive: QRhi RGBA16F + 33³ GPU 3D-LUT 120Hz Live Grading · L3 Strip Fusion (-384 MiB RAM) · 4.9 ms 300-Page CBZ Open (83.7×) · 60s Warm AI",
      hero_slogan: "A serene glass for eyes that contemplate; a precision forge for hands that shape.",
      hero_lead: "One dual-souled desktop instrument—engineered for RGBA16F zero-copy viewing clarity and L3-fused silicon-native modular craft.",
      hero_cta_main: "Download v1.1.0 (Win / macOS)",
      hero_cta_gh: "GitHub Release",
      hero_cta_cl: "v1.1.0 Changelog",
      hero_cta_sub: "SHA256SUMS.txt",
      hero_sys: "Windows 10/11 x64 · macOS Apple Silicon & Intel · QRhi RGBA16F 120Hz / AVX2 / NEON / Metal UMA",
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
      si_v110_kicker: "NEW IN v1.1.0 · FIVE-PILLAR SYSTEM ARCHITECTURE OVERDRIVE",
      si_v110_title: "Five Full-Stack System Architecture Breakthroughs in v1.1.0",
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
      si_cta_cl: "Read Full 3-Machine Benchmark Report & v1.1.0 Changelog →",
      si_cta_dl: "Download v1.1.0 Architecture Overdrive",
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
      p_screenshot: "Global Screenshot",
      ps_screenshot: "Dual-Monitor Freeze Mask",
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
      dl_h2: "Covenant & Release: Acquire JanusPic 1.1.0",
      dl_p: "Self-contained with Qt 6.10 runtime, QRhi RGBA16F 120Hz viewport, L3 strip fusion pipeline, EOCD instant archive engine, and cross-ISA SIMD / Metal UMA kernels. Extract and run.",
      cov1_tag: "ZERO SILENT NETWORK",
      cov1_t: "Zero Silent Network",
      cov1_d: "Viewing, editing, and local AI run fully offline; network calls occur only when you fetch models or check updates.",
      cov2_tag: "ZERO DRIVE INDEXING",
      cov2_t: "Zero Drive Indexing",
      cov2_d: "Opens only the file you pick and scans only the active folder; no background indexer or hidden media database.",
      cov3_tag: "ZERO KERNEL BLOAT",
      cov3_t: "Zero Kernel Bloat",
      cov3_d: "Self-contained archive with Qt 6.10 & pro codecs; warm AI daemon auto-exits after 60s idle, and deleting the folder removes all.",
      altar_title: "Acquire JanusPic 1.1.0",
      dl_specs: "Windows 10/11 (x64) Portable · macOS Apple Silicon (arm64) & Intel (x64) Signed DMGs · v1.1.0 Architecture Overdrive",
      dl_quick_win: "Windows x64 (.zip · 62.5 MB)",
      dl_quick_mac_arm: "macOS Apple Silicon (.dmg · 63.8 MB)",
      dl_quick_mac_x64: "macOS Intel (.dmg · 61.1 MB)",
      epilogue_cta_sha: "Verify SHA256SUMS.txt",
      oss_repo_link: "GitHub Repository",
      oss_src_link: "v1.1.0 Corresponding Source",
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
      dlp_kicker: "RELEASE v1.1.0 · OFFICIAL DOWNLOAD CENTER",
      dlp_title: "Download JanusPic v1.1.0",
      dlp_lead: "Full-stack system architecture release—featuring QRhi RGBA16F + 33³ GPU 3D-LUT 120Hz live grading, 24-row L3 strip fusion (-384 MiB RAM), 4.9 ms EOCD CBZ instant open, and 60s warm sandboxed AI across Windows 10/11 (x64) and signed dual-arch macOS DMGs.",
      dlp_tabs_aria: "Select operating system and CPU architecture",
      dlp_tab_win: "Windows 10 / 11",
      dlp_tab_mac_arm: "macOS Apple Silicon",
      dlp_tab_mac_x64: "macOS Intel",
      dlp_chip_ver: "v1.1.0 Stable · Architecture Overdrive",
      dlp_chip_os: "Windows 10 / 11 (64-bit x64 · D3D11 RGBA16F + AVX2)",
      dlp_chip_size: "62.5 MB ZIP / 114.5 MB Extracted",
      dlp_chip_lic: "GPL-3.0-or-later / Apache-2.0",
      dlp_c1_code: "CHANNEL 01 · PRIMARY ORIGIN",
      dlp_c1_badge: "Direct HTTP/2 · No Sign-In",
      dlp_c1_title: "Official Direct Download (Recommended)",
      dlp_c1_desc: "Stream the untouched v1.1.0 portable ZIP directly from JanusPic.com—featuring D3D11 RGBA16F + 33³ GPU 3D-LUT 120Hz live grading, L3 strip fusion (-384 MiB RAM), 12.6 ms CBZ open, and AVX2+FMA.",
      dlp_c1_t1: "JanusPic-1.1.0-portable-x64.zip (65,530,725 bytes)",
      dlp_c1_t2: "D3D11 RGBA16F 3D-LUT viewport, AVX2+FMA engine, all 28 plugins, Qt 6.10 & VC++ runtime",
      dlp_c1_t3: "Bit-for-bit identical to the cryptographic SHA-256 seal",
      dlp_c1_cta: "Direct Download Windows x64 (.zip · 62.5 MB)",
      dlp_c1_sub: "Inspect official SHA256SUMS.txt →",
      dlp_c2_code: "CHANNEL 02 · GITHUB OPEN-SOURCE",
      dlp_c2_badge: "Global CDN · Verifiable Source",
      dlp_c2_title: "GitHub Release Mirror",
      dlp_c2_desc: "Hosted on the public GitHub repository Releases—offering the exact same release packages, checksum manifest, latest.json feed, and v1.1.0 corresponding source.",
      dlp_c2_t1: "Distributed via GitHub Objects global edge CDN",
      dlp_c2_t2: "Displays GitHub-computed sha256 asset digest publicly",
      dlp_c2_t3: "Includes v1.1.0 source tag & GPL-3.0 / Apache-2.0 notices",
      dlp_c2_cta: "GitHub Release · Windows x64 (.zip)",
      dlp_c2_sub: "Open GitHub v1.1.0 Release Page →",
      dlp_s2_kicker: "VERIFY & LAUNCH",
      dlp_s2_title: "Cryptographic Seal & Three-Step Portable Setup",
      dlp_v_title: "SHA-256 Cryptographic Digest",
      dlp_v_desc: "Both Official Direct and GitHub Release serve the exact same binary archive. Verify the 64-character hex digest locally:",
      dlp_v_ps_lbl: "PowerShell / CMD Verification",
      dlp_q_title: "Three Steps to Launch",
      dlp_q1_t: "Extract Anywhere",
      dlp_q1_d: "Unzip into any user folder (e.g. D:\\Apps\\JanusPic). No installer elevation, kernel drivers, or background indexing services.",
      dlp_q2_t: "Auto-Detected AVX2 / SSE4.2",
      dlp_q2_d: "Launch JanusPic.exe immediately—CPUID+XGETBV automatically dispatches AVX2+FMA or SSE4.2 kernels with zero configuration.",
      dlp_q3_t: "On-Demand Sandboxed Local AI",
      dlp_q3_d: "AI Matting, Upscale, and Inpaint models stay out of the base archive and download on first use with pinned SHA-256 verification.",
      dlp_s3_kicker: "PLATFORMS & SPECIFICATIONS",
      dlp_s3_title: "Multi-Platform Build Matrix & System Specs",
      dlp_p1_name: "Windows 10 / 11 (x64)",
      dlp_p1_badge: "v1.1.0 Available",
      dlp_p1_desc: "Full D3D11 RGBA16F + 33³ GPU 3D-LUT 120Hz live grading, D3D11 iGPU UMA detection, L3 strip fusion (-384 MiB RAM), 12.6 ms EOCD CBZ, and 60s warm Job-isolated AI.",
      dlp_p1_link: "Download Windows x64 (.zip · 62.5 MB)",
      dlp_p1_meta: "Win10 1809+ / Win11 x64 · ~85 MiB viewing RAM (+0.0 MiB idle delta)",
      dlp_p2_name: "macOS (arm64 / Intel)",
      dlp_p2_badge: "v1.1.0 Available",
      dlp_p2_desc: "Apple Silicon exclusive Metal RGBA16F UMA zero-copy 33³ 3D-LUT (0.50 ms bake), 4.90 ms 300-page CBZ open (83.7×) & 60s warm CoreML ANE; Intel Mac gains 64.4× CBZ & Metal 120Hz grading.",
      dlp_p2_link_arm: "Apple Silicon (.dmg · 63.8 MB)",
      dlp_p2_link_x64: "Intel x64 (.dmg · 61.1 MB)",
      dlp_p2_meta: "Apple Silicon (macOS 15.0+) & Intel x64 (macOS 14.0+) · Developer ID Signed",
      dlp_p3_name: "Linux (X11 / Wayland)",
      dlp_p3_badge: "Source Ready",
      dlp_p3_desc: "Shares QRhi RGBA16F 3D-LUT shaders, ParallelStrips L3 fusion, EOCD archive reader, and AVX2 / ARM64 NEON kernels alongside X11 / Wayland packaging.",
      dlp_p3_link: "View Source & Build Scripts →",
      dlp_p3_meta: "x86_64 & aarch64 · Qt 6.10 + CMake 3.28+ · See scripts/ci-linux.sh",
      dlp_lic_note: "Open-Source Compliance: Binary release corresponds 1:1 to GitHub tag v1.1.0 (634c20b).",
      clp_kicker: "RELEASE CHRONICLE · VERSION HISTORY",
      clp_title: "JanusPic Release Changelog",
      clp_lead: "Every milestone backed by real-hardware benchmarks, Git tags, and SHA-256 cryptographic seals—chronicling JanusPic from its dual-souled genesis and silicon awakening to full-stack architectural overdrive.",
      clp_jump_110: "v1.1.0 · Architecture Overdrive (Latest)",
      clp_jump_101: "v1.0.1 · Silicon Overdrive",
      clp_jump_100: "v1.0.0 · Genesis Release",
      clp_jump_gh: "GitHub Releases ↗",
      cl_110_badge: "LATEST STABLE",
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
      cl_110_assets_title: "v1.1.0 Signed Release Packages & SHA-256 Seals",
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
    dom.dlGhCta = document.getElementById("dlGhCta");
    dom.dlGhCtaLabel = document.getElementById("dlGhCtaLabel");
    dom.dlShaFileLabel = document.getElementById("dlShaFileLabel");
    dom.dlShaDigest = document.getElementById("dlShaDigest");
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
    if (dom.dlGhCta) dom.dlGhCta.setAttribute("href", pkg.ghHref);
    if (dom.dlGhCtaLabel) dom.dlGhCtaLabel.textContent = loc.c2Cta;
    if (dom.dlShaFileLabel) dom.dlShaFileLabel.textContent = pkg.file + " · SHA-256";
    if (dom.dlShaDigest) dom.dlShaDigest.textContent = pkg.shaTwoLine;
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
