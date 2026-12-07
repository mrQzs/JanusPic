"""Declarative 174-case opaque-box test catalog (Tier 1: 75, Tier 2: 75, Tier 3: 16, Tier 4: 8)."""

from __future__ import annotations

from typing import Callable, Dict, List, Optional, Tuple

from . import checks_runtime, checks_static
from .models import CaseResult, RunContext, TestCaseSpec


def _ctest(
    regex: Optional[str] = None,
    label: Optional[str] = None,
    extra_env: Optional[Dict[str, str]] = None,
) -> Callable[[RunContext, TestCaseSpec], CaseResult]:
    def _runner(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
        return checks_runtime.run_ctest_case(ctx, spec, regex=regex, label=label, extra_env=extra_env)

    return _runner


def _cmake_neg(
    extra_args: Tuple[str, ...],
    expect_success: bool = False,
    expected_err_substr: str = "",
) -> Callable[[RunContext, TestCaseSpec], CaseResult]:
    def _runner(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
        return checks_runtime.check_t2_cmake_negative_configure(
            ctx, spec, extra_args=extra_args, expect_success=expect_success, expected_err_substr=expected_err_substr
        )

    return _runner


def _rel_neg(*mutations: Dict[str, object]) -> Callable[[RunContext, TestCaseSpec], CaseResult]:
    def _runner(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
        return checks_runtime.check_t2_release_negative(ctx, spec, mutations)

    return _runner


def _compose(*steps: Tuple[str, Callable[[RunContext, TestCaseSpec], CaseResult]]) -> Callable[[RunContext, TestCaseSpec], CaseResult]:
    def _runner(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
        return checks_runtime.compose_checks(ctx, spec, steps)

    return _runner


ALL_OS: Tuple[str, ...] = ("windows", "linux", "macos-x64", "macos-arm64")
POSIX_OS: Tuple[str, ...] = ("linux", "macos-x64", "macos-arm64")
MACOS_OS: Tuple[str, ...] = ("macos-x64", "macos-arm64")


def build_registry() -> List[TestCaseSpec]:
    """Return the complete 174-case opaque-box test registry."""
    cases: List[TestCaseSpec] = []

    def add(
        case_id: str,
        tier: int,
        feature_id: str,
        title: str,
        env_scopes: Tuple[str, ...],
        channel: str,
        description: str,
        expected_oracle: str,
        check_fn: Callable[[RunContext, TestCaseSpec], CaseResult],
    ) -> None:
        cases.append(
            TestCaseSpec(
                case_id=case_id,
                tier=tier,
                feature_id=feature_id,
                title=title,
                env_scopes=env_scopes,
                channel=channel,
                description=description,
                expected_oracle=expected_oracle,
                check_fn=check_fn,
            )
        )

    # =========================================================================
    # TIER 1 — Core Positive / Happy-Path Functional Tests (75 Cases)
    # =========================================================================

    # F01: Cross-Platform CMake & Presets
    add("T1-F01-01", 1, "F01", "CMakePresets cross-platform preservation", ("repo-static",), "static-scan",
        "Verify CMakePresets.json v6 preserves 4 Windows presets and adds conditioned POSIX/OHOS presets",
        "Valid JSON v6 with all 10 presets and OS conditions", checks_static.check_f01_presets)
    add("T1-F01-02", 1, "F01", "CMake baseline visibility and RPATH toggles", ("repo-static",), "static-scan",
        "Verify root CMakeLists.txt & JanusHelpers.cmake configure hidden visibility, Qt toggles, and RPATH",
        "Defines JANUS_REQUIRE_EXACT_QT_PATCH, JANUS_ENABLE_QRHI_WIDGET, $ORIGIN/@loader_path", checks_static.check_f01_cmake_baseline)
    add("T1-F01-03", 1, "F01", "WIC and Win32 header gating", ("repo-static",), "static-scan",
        "Verify WIC/windowscodecs/ole32 and <windows.h> are gated to WIN32",
        "Zero unguarded Win32 headers/libs in core and worker", checks_static.check_f01_wic_win32_gating)
    add("T1-F01-04", 1, "F01", "Built JanusPic CLI smoke", ALL_OS, "cli",
        "Verify built JanusPic binary runs --help/--version (exit 0) and rejects conflicting flags (exit 2)",
        "Exit 0 on --help/--version, exit 2 on conflicting options", checks_runtime.check_f01_build_and_cli_smoke)
    add("T1-F01-05", 1, "F01", "ELF/Mach-O RPATH hygiene", POSIX_OS, "artifact-inspect",
        "Inspect JanusPic binary with readelf -d (Linux) or otool -L/-l (macOS)",
        "$ORIGIN or @loader_path/@executable_path present; zero host-path leaks", checks_runtime.check_f01_rpath_inspection)

    # F02: Multi-Mode Third-Party Router
    add("T1-F02-01", 1, "F02", "JanusThirdParty multi-mode router", ("repo-static",), "static-scan",
        "Verify JanusThirdParty*.cmake defines LOCAL_WIN32/SYSTEM_OR_VCPKG/OHOS_PREBUILT and vcpkg.json",
        "All 3 modes and split platform files present", checks_static.check_f02_thirdparty_router)
    add("T1-F02-02", 1, "F02", "Baseline cmake -P clears thirdparty flags", ("repo-static",), "cli",
        "Run cmake -P with JANUS_ENABLE_THIRDPARTY=OFF and missing JANUS_3RDPARTY_DIR",
        "Exit 0; all 9 JANUS_HAS_* flags forced FALSE", checks_runtime.check_f02_cmake_baseline_profile)
    add("T1-F02-03", 1, "F02", "DLL copy, Breakpad WIN32 guard & manifest", ("repo-static",), "static-scan",
        "Verify runtime DLL copies & Breakpad are WIN32-only and runtime-manifest.json is multi-platform",
        "All checks pass cleanly", checks_static.check_f02_dll_breakpad_manifest)
    add("T1-F02-04", 1, "F02", "Third-party codec flags enabled in build", ALL_OS, "cli",
        "Verify configured build cache enables TIFF, LIBRAW, LIBHEIF, LIBJXL, LIBARCHIVE, LIBEXIF, ZLIB",
        "All 7 codec flags ON; Breakpad OFF on POSIX", checks_runtime.check_f02_thirdparty_flags_in_build)
    add("T1-F02-05", 1, "F02", "Third-party codec & archive CTest suite", ALL_OS, "ctest",
        "Run Tiff/Raw/Heif/Jxl/Archive/Exif/Svg CTests",
        "Exit 0 across matching codec tests", _ctest(regex="^(Tiff|RawImageSource|HeifImageSource|JxlImageSource|Archive|Exif|SvgImageSource)"))

    # F03: Cross-Platform ArchiveExtractor & jpegtran
    add("T1-F03-01", 1, "F03", "ArchiveExtractor POSIX & GB18030 path", ("repo-static",), "static-scan",
        "Verify ArchiveExtractor.cpp uses archive_read_open_filename + QFile::encodeName + GB18030",
        "No unguarded wide open; GB18030 decoder present", checks_static.check_f03_archive_extractor)
    add("T1-F03-02", 1, "F03", "Geometry plugin jpegtran/turbojpeg portability", ("repo-static",), "static-scan",
        "Verify GeometryPlugin.cpp avoids hardcoded jpegtran.exe and supports cross-platform transform",
        "Cross-platform lookup or turbojpeg tjTransform present", checks_static.check_f03_geometry_jpegtran)
    add("T1-F03-03", 1, "F03", "CP936 Chinese ZIP extraction under LC_ALL=C", ALL_OS, "ctest",
        "Generate CP936 ZIP fixture and run Archive CTests with LC_ALL=C",
        "Exit 0; Chinese filenames extracted without mojibake", checks_runtime.check_f03_cp936_archive_ctest)
    add("T1-F03-04", 1, "F03", "UTF-8 multi-byte path codec CTests", ALL_OS, "ctest",
        "Run TIFF/RAW/EXR image source CTests",
        "Exit 0; UTF-8 multi-byte paths decode accurately", _ctest(regex="^(Tiff|RawImageSource|Exr)"))
    add("T1-F03-05", 1, "F03", "Geometry lossless JPEG transform CTests", ALL_OS, "ctest",
        "Run tGeometryPluginTests lossless rotation suite",
        "Exit 0; lossless rotation succeeds on all OSes", _ctest(regex="Geometry"))

    # F04: Test Suite & Script Decoupling
    add("T1-F04-01", 1, "F04", "tests/CMakeLists.txt decoupling & labels", ("repo-static",), "static-scan",
        "Verify tUiKitSuite split, WIN32 WIC gating, labels, and janus_configure_test_env",
        "All S03 markers present in tests/CMakeLists.txt", checks_static.check_f04_tests_decoupling)
    add("T1-F04-02", 1, "F04", "Dependency boundaries & scripts/tests gate", ("repo-static",), "cli",
        "Run check-dependencies.py and scripts/tests unit tests",
        "Exit 0 with 0 boundary exceptions", checks_runtime.check_f04_repo_unit_gates)
    add("T1-F04-03", 1, "F04", "Translation catalog & CJK QStringLiteral gate", ("repo-static",), "cli",
        "Run translation validation across januspic_en_US.ts and C++ sources",
        "Exit 0; >=1000 en_US messages, zero CJK QStringLiteral", checks_runtime.check_f04_translations_cli)
    add("T1-F04-04", 1, "F04", "Headless CoreEngine CTest execution", ALL_OS, "ctest",
        "Run ctest -L CoreEngine under offscreen QPA",
        "Exit 0; core/base/SDK engine suites pass headless", _ctest(label="CoreEngine"))
    add("T1-F04-05", 1, "F04", "tUiKitSuite theme token CTest preservation", ALL_OS, "ctest",
        "Run ThemeTokens, ThemeStyleSheet, OklchColor CTests",
        "Exit 0; preserved CTest names pass", _ctest(regex="^(ThemeTokens|ThemeStyleSheet|OklchColor)$"))

    # F05: base/ & core/ Platform SPI Extraction
    add("T1-F05-01", 1, "F05", "Pure C++20/POD SPI header verification", ("repo-static",), "static-scan",
        "Verify base/include/janus/spi/{SpiTypes,CorePlatformSpi,InfraPlatformSpi}.h have 0 Qt/OS headers",
        "Zero Qt and OS headers in SPI directory", checks_static.check_f05_spi_purity)
    add("T1-F05-02", 1, "F05", "base/ & core/ strict portability scan", ("repo-static",), "static-scan",
        "Scan base/ & core/ public headers and non-platform sources for Win32/Breakpad leaks",
        "0 hits outside platform/", checks_static.check_f05_portability_base_core)
    add("T1-F05-03", 1, "F05", "FutureResult public Qt6 API compliance", ("repo-static",), "static-scan",
        "Verify FutureResult.h uses public Qt6 QFuture/QFutureInterfaceBase API and avoids QtPrivate/private headers",
        "Uses public Qt6 QFuture/QFutureInterfaceBase API; zero private Qt headers/APIs", checks_static.check_f05_future_result)
    add("T1-F05-04", 1, "F05", "tBaseSuite platform SPI CTests", ALL_OS, "ctest",
        "Run AutostartManager, GlobalHotkeyManager, CrashHandler, PerfTrace tests",
        "Exit 0 across host OS", _ctest(regex="^(Autostart|GlobalHotkey|CrashHandler|PerfTrace)"))
    add("T1-F05-05", 1, "F05", "tCoreSuite thumbnail & registry CTests", ALL_OS, "ctest",
        "Run SystemThumbnailer, VideoThumbnailer, ImageSourceRegistry tests",
        "Exit 0 across host OS", _ctest(regex="^(SystemThumbnailer|VideoThumbnailer|ImageSource)"))

    # F06: Runtime PathSemantics & POSIX base Infra
    add("T1-F06-01", 1, "F06", "PathSemantics & core path-folding cleanup", ("repo-static",), "static-scan",
        "Verify PathSemantics.h exists and core/src path modules avoid hardcoded CaseInsensitive/Q_OS_WIN",
        "0 hardcoded Win32 path-folding hits", checks_static.check_f06_path_semantics)
    add("T1-F06-02", 1, "F06", "POSIX PerfProcessSampler & XDG_RUNTIME_DIR", ("repo-static",), "static-scan",
        "Verify Linux /proc, macOS proc_pidinfo, and XDG_RUNTIME_DIR IPC paths",
        "All POSIX base backend files and symbols present", checks_static.check_f06_posix_base_infra)
    add("T1-F06-03", 1, "F06", "PathSemantics OS case-policy CTests", ALL_OS, "ctest",
        "Run PathSemantics / DirectoryNavigator / RecentFiles tests",
        "Exit 0; Win insensitive, Linux sensitive, macOS pathconf-aware", _ctest(regex="^(PathSemantics|DirectoryNavigator|RecentFiles)"))
    add("T1-F06-04", 1, "F06", "PerfProcessSampler real RSS sampling", ALL_OS, "ctest",
        "Run PerfTrace / PerfProcessSampler tests",
        "Exit 0; returns non-zero real process memory", _ctest(regex="^(PerfTrace|PerfProcessSampler)"))
    add("T1-F06-05", 1, "F06", "Linux XDG_RUNTIME_DIR SingleInstanceGuard", ("linux",), "ctest",
        "Run SingleInstanceGuard test with temp 0700 XDG_RUNTIME_DIR",
        "Exit 0; socket & lock reside under $XDG_RUNTIME_DIR/JanusPic/", checks_runtime.check_f06_linux_xdg_runtime_ctest)

    # F07: DisplayColor QScreen Removal & 8 UI Shell SPIs
    add("T1-F07-01", 1, "F07", "core/ QScreen removal & DisplayScreenDescriptor", ("repo-static",), "static-scan",
        "Verify 0 QScreen/QGuiApplication/QWindowsScreen hits in core/ and DisplayScreenDescriptor present",
        "0 QScreen hits in core/", checks_static.check_f07_core_qscreen_removal)
    add("T1-F07-02", 1, "F07", "UiShellPlatformSpi & ui/ non-platform cleanup", ("repo-static",), "static-scan",
        "Verify UiShellPlatformSpi.h defines 8+ SPIs and ui/ui-kit non-platform sources have 0 Win32 shell APIs",
        "All SPIs present and 0 dwmapi/winrt/shlobj hits", checks_static.check_f07_ui_shell_spis)
    add("T1-F07-03", 1, "F07", "app/src/main.cpp platform bootstrap & QFileOpenEvent", ("repo-static",), "static-scan",
        "Verify AppPlatformBootstrap, QFileOpenEvent, and PlatformPaths::pluginSearchDirectories in main.cpp",
        "All bootstrap hooks present without Win32 GDI ifdefs", checks_static.check_f07_app_bootstrap)
    add("T1-F07-04", 1, "F07", "UI controllers, dialogs & MainWindow offscreen CTests", ALL_OS, "ctest",
        "Run MainWindow / UiControllers / UiDialogs suites under offscreen QPA",
        "Exit 0", _ctest(regex="^(MainWindow|FileBrowser|Ui)"))
    add("T1-F07-05", 1, "F07", "Windows shell & launcher regression suite", ("windows",), "ctest",
        "Run FileAssociation, WallpaperSetter, ScreenshotCapture, tAppLauncherE2E",
        "Exit 0 with zero behavioral regression", _ctest(regex="^(FileAssociation|Wallpaper|Screenshot|AppLauncher)"))

    # F08: CoreFacade & IEditOperationBase
    add("T1-F08-01", 1, "F08", "Pure C++20 CoreFacade.h header check", ("repo-static",), "static-scan",
        "Verify CoreFacade.h contains 0 Qt types and declares ITileSurfaceProvider & DocumentStateSnapshot",
        "Zero Qt headers/types in CoreFacade.h", checks_static.check_f08_core_facade)
    add("T1-F08-02", 1, "F08", "IEditOperationBase zero QWidget & 7 schema controls", ("repo-static",), "static-scan",
        "Verify IEditOperationBase.h avoids QWidget and schema defines all 7 control types",
        "Zero QWidget; all 7 schema controls present", checks_static.check_f08_edit_operation_base)
    add("T1-F08-03", 1, "F08", "Pure state model boundary isolation", ("repo-static",), "static-scan",
        "Verify dependency boundaries pass across pure state models",
        "0 boundary violations", checks_static.check_f08_pure_state_models)
    add("T1-F08-04", 1, "F08", "CoreFacade & EditorSession round-trip CTests", ALL_OS, "ctest",
        "Run CoreFacade / EditorSession / TrayLifecycleCoordinator tests",
        "Exit 0; open/edit/undo/redo pass", _ctest(regex="^(CoreFacade|EditorSession|TrayLifecycle)"))
    add("T1-F08-05", 1, "F08", "Plugin parameter schema JSON round-trip CTests", ALL_OS, "ctest",
        "Run plugin parameter schema & SDK tests",
        "Exit 0", _ctest(regex="(ParamSchema|PluginSdk|EditOperation)"))

    # F09: Unified RHI Pipeline & 4-OS Color Management
    add("T1-F09-01", 1, "F09", "Multi-target shaders & std140 UBO static check", ("repo-static",), "static-scan",
        "Verify qt_add_shaders targets GLSL/HLSL/MSL/SPIRV, std140 UBO, and clean ui/include",
        "All shader targets & std140 verified", checks_static.check_f09_shaders_and_rhi_cmakelists)
    add("T1-F09-02", 1, "F09", "4-OS DisplayColor backends & GpuProbe static check", ("repo-static",), "static-scan",
        "Verify 4-OS DisplayColor files, GpuProbe llvmpipe/lavapipe/swiftshader filter, and RGBA8888",
        "All 4 backends and software-Vulkan filters present", checks_static.check_f09_color_backends_and_gpu_probe)
    add("T1-F09-03", 1, "F09", "RHI residency & ImageView CTests", ALL_OS, "ctest",
        "Run RhiResidency & ImageView suites",
        "Exit 0; 64 MiB limit, 258x258 cache, readback RGBA pass", _ctest(regex="^(RhiResidency|MainWindowRhi|ImageView)"))
    add("T1-F09-04", 1, "F09", "DisplayColor COW zero-copy CTest", ALL_OS, "ctest",
        "Run DisplayColor COW zero-copy test on untagged 8-bit sRGB image",
        "Exit 0; constBits() preserved without COW detach", _ctest(regex="DisplayColor"))
    add("T1-F09-05", 1, "F09", "EXR / HDR tone-mapping deterministic CTest", ALL_OS, "ctest",
        "Run Exr/HDR tone-mapping tests",
        "Exit 0; deterministic SDR output >= 45 dB PSNR", _ctest(regex="^(Exr|Hdr|ToneMap|DisplayColor)"))

    # F10: Cross-Platform JanusAiWorker & Multi-EP
    add("T1-F10-01", 1, "F10", "model-assets.json schema v2 multi-platform validation", ("repo-static",), "static-scan",
        "Verify model-assets.json has schemaVersion==2 and all 6 platform triplets",
        "Valid schema v2 covering win/darwin/linux/harmony", checks_static.check_f10_model_assets_v2)
    add("T1-F10-02", 1, "F10", "AI worker/client Win32 decoupling scan", ("repo-static",), "static-scan",
        "Verify libs/ai/src free of unguarded CreateDXGIFactory1/CreateJobObjectW/windows.h & honors JANUS_AI_WORKER_PATH",
        "Zero unguarded Win32 leaks", checks_static.check_f10_worker_portability)
    add("T1-F10-03", 1, "F10", "Tiny ONNX fixture byte-for-byte check", ("repo-static",), "cli",
        "Run python -B scripts/generate-ai-test-fixtures.py --check",
        "Exit 0; all 5 fixtures verified", checks_runtime.check_f10_ai_fixtures_cli)
    add("T1-F10-04", 1, "F10", "AI worker & multi-EP CTest suite", ALL_OS, "ctest",
        "Run tAiSuite CTests",
        "Exit 0; handshake, CPU inference & ai.job.* counters pass", _ctest(regex="^Ai|^tAi|Matting|Upscale|Inpaint"))
    add("T1-F10-05", 1, "F10", "JanusAiWorker live GO\\n & clean exit probe", ALL_OS, "process-probe",
        "Spawn JanusAiWorker with GO\\n and valid request JSON",
        "Valid protocol-1 JSON line and clean exit", checks_runtime.probe_ai_worker_normal)

    # F11: Plugin SDK, .jplug CMS Signing, OCR & Geometry
    add("T1-F11-01", 1, "F11", "Plugin SDK .dylib suffix & CMS market static check", ("repo-static",), "static-scan",
        "Verify APPLE .dylib suffix, CMS_verify, JANUS_HOST_PLATFORM, make-plugin-market.py, GPL/HEADLESS options",
        "All S08 static invariants present", checks_static.check_f11_plugin_sdk_market_static)
    add("T1-F11-02", 1, "F11", "Cross-platform OCR plugin static check", ("repo-static",), "static-scan",
        "Verify plugins/ocr/CMakeLists.txt removed unconditional WIN32 return and guards windowsapp",
        "Cross-platform OCR build enabled", checks_static.check_f11_ocr_cross_platform_static)
    add("T1-F11-03", 1, "F11", "Plugin SDK & fixture loading CTests", ALL_OS, "ctest",
        "Run PluginManager & MarketSignature CTests",
        "Exit 0; 12 fixture plugins load via janus-plugin-2.3 ABI", _ctest(regex="(PluginManager|MarketSignature|PluginSdk)"))
    add("T1-F11-04", 1, "F11", "Signed .jplug & catalog OpenSSL CMS verification", ALL_OS, "cli",
        "Generate signed .jplug + plugins-catalog.json and verify with OpenSSL CMS",
        "CMS verification, CN, and CodeSigning EKU pass", checks_runtime.check_f11_market_signing_positive)
    add("T1-F11-05", 1, "F11", "Cross-platform OCR & Geometry plugin CTests", ALL_OS, "ctest",
        "Run OCR and Geometry plugin CTests",
        "Exit 0", _ctest(regex="(Ocr|Geometry)"))

    # F12: macOS Cocoa UI Shell
    add("T1-F12-01", 1, "F12", "macOS Info.plist.in, entitlements & .icns check", ("repo-static",), "static-scan",
        "Validate XML plists, 15+ image UTIs, usage descriptions, and icns magic",
        "Valid XML plists and icns header", checks_static.check_f12_macos_resources)
    add("T1-F12-02", 1, "F12", "macOS Cocoa platform backend files check", ("repo-static",), "static-scan",
        "Verify MacWindowChrome.mm and 6 macOS platform implementation files exist",
        "All 7 macOS backend files present", checks_static.check_f12_macos_platform_sources)
    add("T1-F12-03", 1, "F12", "JanusPic.app bundle layout, codesign & otool check", MACOS_OS, "artifact-inspect",
        "Inspect JanusPic.app structure, codesign --verify --deep --strict, and otool -L",
        "Valid .app bundle, signature, and relocatable RPATH", checks_runtime.check_f12_macos_app_bundle)
    add("T1-F12-04", 1, "F12", "macOS Cocoa & ColorSync CTests", MACOS_OS, "ctest",
        "Run macOS Cocoa/offscreen platform CTests",
        "Exit 0", _ctest(regex="(FileOpen|Hotkey|Autostart|Thumbnail|DisplayColor|Mac)"))
    add("T1-F12-05", 1, "F12", "macOS JanusPic.app launch smoke", MACOS_OS, "process-probe",
        "Launch JanusPic.app binary under offscreen QPA",
        "Exit 0 without dyld or missing-symbol abort", checks_runtime.probe_gui_launch_smoke)

    # F13: Ubuntu Linux X11/Wayland UI Shell
    add("T1-F13-01", 1, "F13", "Linux .desktop.in & januspic-mime.xml validation", ("repo-static",), "static-scan",
        "Verify FreeDesktop .desktop entry with jxl/avif/heic/exr MIME types and valid mime XML",
        "Valid .desktop and <mime-info> XML", checks_static.check_f13_linux_desktop_mime)
    add("T1-F13-02", 1, "F13", "Linux X11/Wayland platform backend files check", ("repo-static",), "static-scan",
        "Verify all 9 Linux platform backend implementation files exist",
        "All 9 Linux backend files present", checks_static.check_f13_linux_platform_sources)
    add("T1-F13-03", 1, "F13", "Linux Autostart/FileAssociation/SingleInstance CTests", ("linux",), "ctest",
        "Run Linux offscreen platform CTests",
        "Exit 0", _ctest(regex="(Autostart|FileAssociation|FileReveal|SingleInstance)"))
    add("T1-F13-04", 1, "F13", "Linux GUI offscreen/WSLg launch smoke", ("linux",), "process-probe",
        "Launch JanusPic binary under offscreen/WSLg environment",
        "Exit 0 cleanly without crash", checks_runtime.probe_gui_launch_smoke)
    add("T1-F13-05", 1, "F13", "Linux QRHI_WIDGET=OFF Qt6.4 fallback configure", ("linux",), "cli",
        "Configure repo with -DJANUS_ENABLE_QRHI_WIDGET=OFF",
        "Configure exits 0 without GuiPrivate requirement", _cmake_neg(("-DJANUS_ENABLE_QRHI_WIDGET=OFF",), expect_success=True))

    # F14: HarmonyOS Desktop ArkUI Shell & N-API (Static-only!)
    add("T1-F14-01", 1, "F14", "OHOS CMake toolchain & headless core flags", ("harmony-static",), "static-scan",
        "Verify cmake/toolchains/ohos.cmake and JANUS_HEADLESS_CORE_ONLY / JANUS_PLUGINS_HEADLESS",
        "OHOS target triple and headless flags present (static-only)", checks_static.check_f14_ohos_toolchain_headless)
    add("T1-F14-02", 1, "F14", "HarmonyOS Stage JSON5 manifests & skills", ("harmony-static",), "static-scan",
        "Parse app.json5, module.json5, oh-package.json5 and check abilities/15+ viewData URIs",
        "Valid JSON5 with all abilities & viewData skills", checks_static.check_f14_harmony_json5)
    add("T1-F14-03", 1, "F14", "HarmonyOS N-API C++ bridge & OH_NativeWindow scan", ("harmony-static",), "static-scan",
        "Verify libjanus_napi sources, threadsafe callbacks, HiLog, and 0 QtWidgets/X11/Wayland",
        "All N-API modules present; 0 forbidden libs", checks_static.check_f14_harmony_napi_cpp)
    add("T1-F14-04", 1, "F14", "HarmonyOS ArkTS Stage pages & PluginParamSheet", ("harmony-static",), "static-scan",
        "Verify all 5 ArkTS pages, PluginParamSheet.ets, <XComponent>, and accessibilityText",
        "All ArkTS pages & accessibility attributes present", checks_static.check_f14_harmony_arkts_ui)
    add("T1-F14-05", 1, "F14", "HarmonyOS theme-tokens.json vs ThemeTokens.cpp sync", ("harmony-static",), "static-scan",
        "Cross-check light/dark token hex values against ui-kit/src/ThemeTokens.cpp",
        "Exact hex match; harmony_device_verified=false", checks_static.check_f14_theme_tokens_sync)

    # F15: Multi-Platform Packaging, Release & CI/CD
    add("T1-F15-01", 1, "F15", "CI/Nightly/Release workflows & runtime-manifest YAML", ("repo-static",), "static-scan",
        "Validate .github/workflows/{ci,nightly,release}.yml and runtime-manifest.json",
        "Valid YAML jobs & matrix across 4 platforms", checks_static.check_f15_ci_workflows_and_manifest)
    add("T1-F15-02", 1, "F15", "Cross-platform packaging & CI shell scripts", ("repo-static",), "static-scan",
        "Verify 7 packaging/CI shell scripts exist, have shebangs, and pass bash -n on POSIX",
        "All 7 shell scripts syntactically valid", checks_static.check_f15_packaging_shell_scripts)
    add("T1-F15-03", 1, "F15", "Multi-platform release bundle verification (positive)", ALL_OS, "cli",
        "Generate synthetic 8-artifact release bundle and verify latest.json, SHA256SUMS, and .p7s",
        "Exit 0; all 8 artifact kinds & CMS signatures valid", checks_runtime.check_f15_release_bundle_positive)
    add("T1-F15-04", 1, "F15", "macOS .dmg packaging & hdiutil verify", MACOS_OS, "artifact-inspect",
        "Run packaging/macos/build-dmg.sh and verify .dmg via hdiutil verify",
        "Valid .dmg image produced and verified", checks_runtime.check_f15_macos_dmg_packaging)
    add("T1-F15-05", 1, "F15", "Linux .deb packaging & dpkg-deb inspection", ("linux",), "artifact-inspect",
        "Run packaging/linux/build-deb.sh and inspect with dpkg-deb -I/-c",
        "Valid .deb containing /usr/bin/januspic & .desktop", checks_runtime.check_f15_linux_deb_packaging)

    # =========================================================================
    # TIER 2 — Negative, Boundary Value & Error-Path Tests (75 Cases)
    # =========================================================================

    # F01 Negative / BVA
    add("T2-F01-01", 2, "F01", "Reject CMakePresets regression (missing preset/condition)", ("repo-static",), "static-scan",
        "Mutate synthetic CMakePresets.json removing ci-vs-x64 and condition guard",
        "Static validator explicitly fails", checks_static.check_t2_presets_regression)
    add("T2-F01-02", 2, "F01", "Reject nonexistent JANUS_QT_ROOT on configure", POSIX_OS, "cli",
        "Configure with -DJANUS_QT_ROOT=/nonexistent/qt",
        "CMake exits non-zero", _cmake_neg(("-DJANUS_QT_ROOT=/nonexistent/qt",), expect_success=False))
    add("T2-F01-03", 2, "F01", "Allow configure with JANUS_ENABLE_QRHI_WIDGET=OFF", POSIX_OS, "cli",
        "Configure with -DJANUS_ENABLE_QRHI_WIDGET=OFF",
        "Configure succeeds cleanly without GuiPrivate", _cmake_neg(("-DJANUS_ENABLE_QRHI_WIDGET=OFF",), expect_success=True))
    add("T2-F01-04", 2, "F01", "Reject mismatched Qt patch when EXACT_QT_PATCH=ON", POSIX_OS, "cli",
        "Configure with -DJANUS_REQUIRE_EXACT_QT_PATCH=ON against mismatched Qt path",
        "CMake exits non-zero rejecting patch mismatch", _cmake_neg(("-DJANUS_REQUIRE_EXACT_QT_PATCH=ON", "-DJANUS_QT_ROOT=/nonexistent/qt-6.4.2"), expect_success=False))
    add("T2-F01-05", 2, "F01", "Reject unguarded windowscodecs/C:/Qt in CMake", ("repo-static",), "static-scan",
        "Mutate synthetic CMakeLists with unguarded windowscodecs",
        "Static validator rejects unguarded Win32 linkage", checks_static.check_t2_unguarded_win32_cmake)

    # F02 Negative / BVA
    add("T2-F02-01", 2, "F02", "Reject THIRDPARTY=OFF + REQUIRE_ARCHIVE=ON", ("repo-static",), "cli",
        "Run cmake -P with JANUS_ENABLE_THIRDPARTY=OFF and JANUS_REQUIRE_ARCHIVE=ON",
        "Non-zero exit citing 'JANUS_REQUIRE_ARCHIVE needs'", checks_runtime.check_t2_cmake_required_archive_fails)
    add("T2-F02-02", 2, "F02", "Reject invalid third-party dir/mode when REQUIRE_ARCHIVE=ON", ALL_OS, "cli",
        "Windows: -DJANUS_3RDPARTY_DIR=/nonexistent; POSIX: -DJANUS_THIRDPARTY_MODE=INVALID_MODE with REQUIRE_ARCHIVE=ON",
        "CMake exits non-zero cleanly", checks_runtime.check_t2_thirdparty_negative_configure)
    add("T2-F02-03", 2, "F02", "Reject legacy 3rdparty/opencv or Tesseract leak", ("repo-static",), "static-scan",
        "Mutate synthetic JanusThirdParty.cmake with Tesseract / 3rdparty/opencv",
        "Static validator flags legacy dependency leak", checks_static.check_t2_legacy_3rdparty_leak)
    add("T2-F02-04", 2, "F02", "Reject unguarded runtime DLL POST_BUILD copy", ("repo-static",), "static-scan",
        "Mutate synthetic core/CMakeLists.txt copying JANUS_TIFF_RUNTIME_DLLS without WIN32",
        "Static validator rejects unguarded DLL copy", checks_static.check_t2_unguarded_dll_copy)
    add("T2-F02-05", 2, "F02", "Reject truncated/corrupt codec inputs safely", ALL_OS, "ctest",
        "Run ImageSource negative/error-handling CTests",
        "Exit 0; invalid files return null cleanly without crash", _ctest(regex="^(Tiff|RawImageSource|HeifImageSource|JxlImageSource|ImageSource)"))

    # F03 Negative / BVA
    add("T2-F03-01", 2, "F03", "Reject corrupt/truncated ZIP in ArchiveExtractor", ALL_OS, "ctest",
        "Run ArchiveExtractor corrupt-archive CTests",
        "Exit 0; returns error cleanly without crash", _ctest(regex="^Archive"))
    add("T2-F03-02", 2, "F03", "Reject zip-slip ../../ path traversal entry", ALL_OS, "ctest",
        "Run ArchiveExtractor zip-slip traversal tests",
        "Exit 0; traversal entries rejected/sanitized", _ctest(regex="^Archive"))
    add("T2-F03-03", 2, "F03", "Handle invalid non-UTF8/non-GB18030 filename bytes", ALL_OS, "ctest",
        "Run ArchiveExtractor invalid-encoding tests",
        "Exit 0; deterministic fallback without crash", _ctest(regex="^Archive"))
    add("T2-F03-04", 2, "F03", "Reject unguarded archive_read_open_filename_w", ("repo-static",), "static-scan",
        "Mutate synthetic ArchiveExtractor.cpp removing _WIN32 guard around wide open",
        "Static validator flags unguarded wide-path call", checks_static.check_t2_archive_wide_path_unguarded)
    add("T2-F03-05", 2, "F03", "Geometry graceful failure on corrupt/non-JPEG", ALL_OS, "ctest",
        "Run Geometry plugin negative/corrupt input tests",
        "Exit 0; graceful error without .exe crash", _ctest(regex="Geometry"))

    # F04 Negative / BVA
    add("T2-F04-01", 2, "F04", "BoundaryChecker rejects forbidden base->ui include", ("repo-static",), "cli",
        "Inject base -> ui #include into synthetic repo and run BoundaryChecker",
        "Rejects citing 'forbidden include'", checks_static.check_t2_boundary_forbidden_include)
    add("T2-F04-02", 2, "F04", "BoundaryChecker rejects Qt include in shell/", ("repo-static",), "cli",
        "Inject #include <QImage> into shell/ in synthetic repo",
        "Rejects citing 'Shell must not include Qt'", checks_static.check_t2_boundary_shell_qt)
    add("T2-F04-03", 2, "F04", "Translation validator rejects CJK QStringLiteral", ("repo-static",), "cli",
        "Inject QStringLiteral(\"你好未翻译\") in synthetic C++ file",
        "Rejects citing 'untranslated CJK QStringLiteral'", checks_static.check_t2_translation_cjk_qstringliteral)
    add("T2-F04-04", 2, "F04", "Translation validator rejects CJK/mismatch in .ts", ("repo-static",), "cli",
        "Inject Chinese text into English translation in synthetic .ts",
        "Rejects citing 'Chinese text remains'", checks_static.check_t2_translation_ts_cjk_mismatch)
    add("T2-F04-05", 2, "F04", "Zero Category III ODR dual-link targets in tests/", ("repo-static",), "static-scan",
        "Scan tests/CMakeLists.txt for targets both linking janus-core and direct-compiling core/src/*.cpp",
        "0 unguarded Category III ODR conflicts", checks_static.check_t2_odr_hybrid_targets)

    # F05 Negative / BVA
    add("T2-F05-01", 2, "F05", "Reject non-platform Q_OS_WIN while ignoring comments", ("repo-static",), "static-scan",
        "Verify comment-only CleanComments.cpp passes and Bad.cpp #ifdef Q_OS_WIN fails",
        "Comment does not false-positive; real #ifdef fails", checks_static.check_t2_non_platform_win32_rejected)
    add("T2-F05-02", 2, "F05", "Reject Qt/OS header leak in SPI header", ("repo-static",), "static-scan",
        "Inject #include <QString> into synthetic CorePlatformSpi.h",
        "SPI purity validator fails citing Qt header", checks_static.check_t2_spi_qt_leak_rejected)
    add("T2-F05-03", 2, "F05", "POSIX GlobalHotkey/SystemThumbnailer invalid path", POSIX_OS, "ctest",
        "Run GlobalHotkey & SystemThumbnailer negative CTests",
        "Exit 0; returns false / empty QImage cleanly", _ctest(regex="^(GlobalHotkey|SystemThumbnailer)"))
    add("T2-F05-04", 2, "F05", "AutostartManager stale-foreign entry cleanup", ALL_OS, "ctest",
        "Run AutostartManager stale entry tests",
        "Exit 0; StaleOrForeign -> Absent cleanly", _ctest(regex="^Autostart"))
    add("T2-F05-05", 2, "F05", "VideoThumbnailer 0-byte corrupt mp4 rejection", ALL_OS, "ctest",
        "Run VideoThumbnailer negative tests",
        "Exit 0; records failure without hang", _ctest(regex="^VideoThumbnailer"))

    # F06 Negative / BVA
    add("T2-F06-01", 2, "F06", "PathSemantics on nonexistent deep path", ALL_OS, "ctest",
        "Run PathSemantics nonexistent-path fallback tests",
        "Exit 0; safe OS default fallback", _ctest(regex="^PathSemantics"))
    add("T2-F06-02", 2, "F06", "Linux case-sensitive foo.png vs Foo.png separation", ("linux",), "ctest",
        "Run DirectoryNavigator / EditRecord case-sensitivity tests",
        "Exit 0; distinct entries preserved", _ctest(regex="^(DirectoryNavigator|EditRecord|PathSemantics)"))
    add("T2-F06-03", 2, "F06", "Windows case-insensitive PathSemantics::samePath", ("windows",), "ctest",
        "Run PathSemantics Windows equivalence tests",
        "Exit 0; samePath returns true", _ctest(regex="^PathSemantics"))
    add("T2-F06-04", 2, "F06", "Linux SingleInstanceGuard unset XDG_RUNTIME_DIR", ("linux",), "ctest",
        "Run SingleInstanceGuard without XDG_RUNTIME_DIR",
        "Exit 0; falls back gracefully without crash", _ctest(regex="^SingleInstanceGuard", extra_env={"XDG_RUNTIME_DIR": ""}))
    add("T2-F06-05", 2, "F06", "POSIX TempSessionCleanup on 0444 read-only file", POSIX_OS, "ctest",
        "Run TempSessionCleanup / PathSemantics read-only cleanup tests",
        "Exit 0; clears read-only artifacts cleanly", _ctest(regex="(TempSession|PathSemantics)"))

    # F07 Negative / BVA
    add("T2-F07-01", 2, "F07", "Reject QScreen leak in core/include/DisplayColor.h", ("repo-static",), "static-scan",
        "Inject class QScreen; into synthetic DisplayColor.h",
        "Static validator fails citing QScreen exposure", checks_static.check_t2_qscreen_leak_rejected)
    add("T2-F07-02", 2, "F07", "Reject DwmExtendFrameIntoClientArea in ui/src/", ("repo-static",), "static-scan",
        "Inject DwmExtendFrameIntoClientArea into synthetic ui/src/MainWindow.cpp",
        "Static validator fails citing Win32 API leak", checks_static.check_t2_dwmapi_in_ui_rejected)
    add("T2-F07-03", 2, "F07", "POSIX unsupported ShellCapabilities graceful false", POSIX_OS, "ctest",
        "Run Wallpaper/Share/ShellCapabilities negative tests",
        "Exit 0; unsupported methods return false without crash", _ctest(regex="(Wallpaper|Share|ShellCapabilities)"))
    add("T2-F07-04", 2, "F07", "DisplayColor empty DisplayScreenDescriptor fallback", ALL_OS, "ctest",
        "Run DisplayColor empty descriptor fallback CTests",
        "Exit 0; safely falls back to sRGB", _ctest(regex="DisplayColor"))
    add("T2-F07-05", 2, "F07", "Malformed/empty QFileOpenEvent ignored safely", ALL_OS, "ctest",
        "Run MainWindowUrlOpen / AppLauncher empty open-event tests",
        "Exit 0; no crash or blank tab", _ctest(regex="^(MainWindowUrlOpen|AppLauncher)"))

    # F08 Negative / BVA
    add("T2-F08-01", 2, "F08", "Reject Qt type leak in CoreFacade.h", ("repo-static",), "static-scan",
        "Inject #include <QString> into synthetic CoreFacade.h",
        "Static validator fails citing Qt leak", checks_static.check_t2_core_facade_qt_leak)
    add("T2-F08-02", 2, "F08", "Reject QWidget leak in IEditOperationBase.h", ("repo-static",), "static-scan",
        "Inject QWidget* into synthetic IEditOperationBase.h",
        "Static validator fails citing QWidget leak", checks_static.check_t2_iedit_qwidget_leak)
    add("T2-F08-03", 2, "F08", "CoreFacade stale expectedRevision rejected", ALL_OS, "ctest",
        "Run CoreFacade / EditorSession revision mismatch CTests",
        "Exit 0; stale revision returns false without mutating state", _ctest(regex="^(CoreFacade|EditorSession)"))
    add("T2-F08-04", 2, "F08", "CoreFacade unknown toolId / malformed params rejected", ALL_OS, "ctest",
        "Run CoreFacade / EditorSession invalid param CTests",
        "Exit 0; cleanly rejected", _ctest(regex="^(CoreFacade|EditorSession)"))
    add("T2-F08-05", 2, "F08", "CoreFacade OOB tile request returns empty buffer", ALL_OS, "ctest",
        "Run CoreFacade / PyramidRenderer boundary CTests",
        "Exit 0; no out-of-bounds access", _ctest(regex="^(CoreFacade|Pyramid|Tile)"))

    # F09 Negative / BVA
    add("T2-F09-01", 2, "F09", "GpuProbe software renderer rejection (llvmpipe/SwiftShader)", ALL_OS, "ctest",
        "Run GpuProbe software-renderer detection CTests",
        "Exit 0; software renderers identified & rejected by default", _ctest(regex="GpuProbe"))
    add("T2-F09-02", 2, "F09", "RHI fallback to CPU canvas & >64 MiB boundary", ALL_OS, "ctest",
        "Run RhiResidencyWidget/MainWindowRhiCanvas boundary/fallback tests with JANUS_RHI_BACKEND=software",
        "Exit 0; clean CPU fallback", _ctest(regex="^(RhiResidencyWidget|MainWindowRhiCanvas)$", extra_env={"JANUS_RHI_BACKEND": "software"}))
    add("T2-F09-03", 2, "F09", "DisplayColor corrupt/CMYK/>16MiB ICC rejection", ALL_OS, "ctest",
        "Run DisplayColor corrupt ICC CTests",
        "Exit 0; falls back to sRGB cleanly", _ctest(regex="DisplayColor"))
    add("T2-F09-04", 2, "F09", "RhiResidencyWidget destroy while readback pending", ALL_OS, "ctest",
        "Run RhiResidency lifecycle / DeferredReadbackCleanup CTests",
        "Exit 0; zero use-after-free", _ctest(regex="^(RhiResidency|MainWindowRhi)"))
    add("T2-F09-05", 2, "F09", "Shader std140 UBO alignment & std430 rejection", ("repo-static",), "static-scan",
        "Verify synthetic std430 rejected and real residency.{vert,frag} conform to std140",
        "std430 rejected; repo shaders use std140", checks_static.check_t2_shader_ubo_alignment)

    # F10 Negative / BVA
    add("T2-F10-01", 2, "F10", "JanusAiWorker rejects missing/bad GO\\n stdin gate", ALL_OS, "process-probe",
        "Spawn JanusAiWorker without GO\\n and assert handshake_failed exit 1",
        "Non-zero exit with handshake_failed", checks_runtime.probe_ai_worker_no_go_gate)
    add("T2-F10-02", 2, "F10", "JanusAiWorker orphan self-terminates <500ms on parent kill", ALL_OS, "process-probe",
        "Kill parent process abruptly and poll worker PID termination <500ms",
        "Orphan worker exits within 500 ms", checks_runtime.probe_ai_worker_orphan_kill)
    add("T2-F10-03", 2, "F10", "AI worker invalid GPU EP falls back to CPU", ALL_OS, "ctest",
        "Run AI worker GPU->CPU fallback CTests",
        "Exit 0; retries on CPU and succeeds", _ctest(regex="^Ai|^tAi|Worker"))
    add("T2-F10-04", 2, "F10", "ModelStore corrupt ONNX SHA-256 rejection", ALL_OS, "ctest",
        "Run ModelStore hash mismatch CTests",
        "Exit 0; rejected before ORT session creation", _ctest(regex="^(Ai|ModelStore)"))
    add("T2-F10-05", 2, "F10", "Reject malformed/v1-only model-assets.json", ("repo-static",), "static-scan",
        "Verify model-assets.json validator rejects v1 schema and missing darwin-arm64 triplet",
        "Both negative mutations rejected", checks_static.check_t2_model_assets_negative)

    # F11 Negative / BVA
    add("T2-F11-01", 2, "F11", "Reject 1-byte tampered .jplug CMS signature", ALL_OS, "cli",
        "Tamper 1 byte in signed .jplug and verify against .p7s",
        "CMS verification fails explicitly", checks_runtime.check_t2_jplug_tamper_rejected)
    add("T2-F11-02", 2, "F11", "Reject expired cert & missing CodeSigning EKU .jplug", ALL_OS, "cli",
        "Verify .jplug signed by expired cert and cert lacking 1.3.6.1.5.5.7.3.3 EKU",
        "Both rejected explicitly", checks_runtime.check_t2_jplug_bad_cert_rejected)
    add("T2-F11-03", 2, "F11", "Reject .jplug symlink escape, >128 files, >220 path, >32MiB", ALL_OS, "cli",
        "Feed 4 boundary-violating .jplug fixtures to validator",
        "All 4 rejected before extraction", checks_runtime.check_t2_jplug_limits_rejected)
    add("T2-F11-04", 2, "F11", "PluginManager rejects wrong ABI or wrong platform plugin", ALL_OS, "ctest",
        "Run PluginManager ABI/platform rejection CTests",
        "Exit 0; incompatible plugins rejected cleanly", _ctest(regex="(PluginManager|PluginSdk)"))
    add("T2-F11-05", 2, "F11", "JANUS_ENABLE_GPL_PLUGINS=OFF excludes GPL plugins", ("repo-static",), "cli",
        "Verify plugins/CMakeLists.txt gates keybindings and resize under JANUS_ENABLE_GPL_PLUGINS",
        "GPL plugins gated cleanly", checks_runtime.check_t2_gpl_disable_gate)

    # F12 Negative / BVA
    add("T2-F12-01", 2, "F12", "Reject malformed Info.plist.in missing CFBundleDocumentTypes", ("repo-static",), "static-scan",
        "Validate synthetic broken Info.plist.in",
        "Static validator fails citing missing CFBundleDocumentTypes", checks_static.check_t2_bad_plist_rejected)
    add("T2-F12-02", 2, "F12", "ScreenshotCapture_mac denied permission handling", MACOS_OS, "ctest",
        "Run macOS ScreenshotCapture permission-denied CTest",
        "Exit 0; returns permission-denied cleanly",
        _ctest(regex="^ScreenshotCapture$", extra_env={"JANUS_TEST_SCREEN_CAPTURE_DENIED": "1"}))
    add("T2-F12-03", 2, "F12", "GlobalHotkey_mac conflict & Autostart_mac stale plist", MACOS_OS, "ctest",
        "Run macOS hotkey & autostart negative CTests",
        "Exit 0", _ctest(regex="^(GlobalHotkey|Autostart)"))
    add("T2-F12-04", 2, "F12", "WallpaperSetter_mac unsupported lockscreen & bad path", MACOS_OS, "ctest",
        "Run macOS WallpaperSetter negative CTests",
        "Exit 0; supportsLockScreen()==false", _ctest(regex="Wallpaper"))
    add("T2-F12-05", 2, "F12", "macOS otool -L non-relocatable path leak gate", MACOS_OS, "artifact-inspect",
        "Verify otool -L leak detector and built Mach-O binary hygiene",
        "Zero /opt/homebrew/ or /Users/ paths", checks_runtime.check_t2_otool_leak_oracle)

    # F13 Negative / BVA
    add("T2-F13-01", 2, "F13", "Reject broken Linux .desktop.in / invalid MIME XML", ("repo-static",), "static-scan",
        "Validate synthetic malformed .desktop.in and januspic-mime.xml",
        "Static validator fails", checks_static.check_t2_bad_desktop_xml_rejected)
    add("T2-F13-02", 2, "F13", "Linux portal Screenshot missing/cancelled DBus handling", ("linux",), "ctest",
        "Run Linux ScreenshotCapture negative CTest",
        "Exit 0; returns error without hang", _ctest(regex="^ScreenshotCapture$"))
    add("T2-F13-03", 2, "F13", "Linux TrayLifecycle no-ghost exit when tray unavailable", ("linux",), "ctest",
        "Run TrayLifecycle unavailable-tray CTest",
        "Exit 0; effectiveResidencyCapable()==false", _ctest(regex="TrayLifecycle"))
    add("T2-F13-04", 2, "F13", "Linux Wayland GlobalHotkey returns false without portal", ("linux",), "ctest",
        "Run GlobalHotkey_linux Wayland negative CTest",
        "Exit 0; never fakes success", _ctest(regex="GlobalHotkey"))
    add("T2-F13-05", 2, "F13", "Linux Video/SystemThumbnailer corrupt video cleanup", ("linux",), "ctest",
        "Run Linux VideoThumbnailer & SystemThumbnailer negative CTests",
        "Exit 0; returns empty thumbnail with no temp leaks", _ctest(regex="^(VideoThumbnailer|SystemThumbnailer)"))

    # F14 Negative / BVA (HarmonyOS Static-Only)
    add("T2-F14-01", 2, "F14", "Reject broken JSON5 in harmony module.json5", ("harmony-static",), "static-scan",
        "Validate synthetic broken module.json5",
        "JSON5 parser rejects syntax/missing skill", checks_static.check_t2_bad_harmony_json5)
    add("T2-F14-02", 2, "F14", "Reject QtWidgets/X11/Wayland/dlopen in harmony/", ("harmony-static",), "static-scan",
        "Verify synthetic Qt leak rejected and real harmony/ has 0 forbidden libs",
        "0 hits in harmony/; synthetic leak rejected", checks_static.check_t2_harmony_qt_x11_scan)
    add("T2-F14-03", 2, "F14", "Verify HarmonyOS N-API renderer & AI CPU fallbacks", ("harmony-static",), "static-scan",
        "Verify NapiCanvasRenderer & NapiAiBridge include CPU fallback paths",
        "CPU fallback paths present (static-only)", checks_static.check_t2_harmony_cpu_fallback_scan)
    add("T2-F14-04", 2, "F14", "Verify ArkTS accessibilityText & zero QWidget leaks", ("harmony-static",), "static-scan",
        "Verify synthetic missing accessibilityText rejected and real ArkTS passes",
        "Missing accessibilityText rejected", checks_static.check_t2_harmony_a11y_schema_scan)
    add("T2-F14-05", 2, "F14", "Detect HarmonyOS theme-tokens.json vs C++ mismatch", ("harmony-static",), "static-scan",
        "Verify synthetic mismatched light Stage hex fails against ThemeTokens.cpp",
        "Mismatch detected explicitly", checks_static.check_t2_harmony_theme_mismatch)

    # F15 Negative / BVA
    add("T2-F15-01", 2, "F15", "Reject release bundle with tampered artifact SHA-256", ALL_OS, "cli",
        "Verify release bundle generated with corrupt_sha=True fails",
        "Verifier fails citing digest/size mismatch", _rel_neg({"corrupt_sha": True}))
    add("T2-F15-02", 2, "F15", "Reject release bundle missing artifact or >512 MiB", ALL_OS, "cli",
        "Verify release bundles with missing_artifact=True and bad_size=True fail",
        "Verifier fails citing Missing artifact / Invalid artifact size", _rel_neg({"missing_artifact": True}, {"bad_size": True}))
    add("T2-F15-03", 2, "F15", "Reject release bundle with corrupt .p7s or schema=99", ALL_OS, "cli",
        "Verify release bundles with corrupt_sig=True and bad_schema=True fail",
        "Verifier fails citing CMS signature / Unsupported manifest schema", _rel_neg({"corrupt_sig": True}, {"bad_schema": True}))
    add("T2-F15-04", 2, "F15", "Reject release bundle with bad URL or invalid publishedAt", ALL_OS, "cli",
        "Verify release bundles with bad_url=True and bad_published_at=True fail",
        "Verifier fails citing Unexpected artifact URL / Invalid publishedAt", _rel_neg({"bad_url": True}, {"bad_published_at": True}))
    add("T2-F15-05", 2, "F15", "Reject CI workflow missing dependency-boundaries job", ("repo-static",), "static-scan",
        "Validate synthetic .github/workflows/ci.yml missing dependency-boundaries",
        "Workflow validator fails", checks_static.check_t2_bad_ci_yml_rejected)

    # =========================================================================
    # TIER 3 — Cross-Feature Pairwise Interaction Tests (16 Cases)
    # =========================================================================

    add("T3-01", 3, "F01", "F01 x F02: Baseline vs ThirdParty presets & flags", ALL_OS, "cli",
        "Verify baseline OFF clears all JANUS_HAS_* and built target enables 7 codec flags",
        "Both baseline and enabled profiles verified",
        _compose(("baseline-profile", checks_runtime.check_f02_cmake_baseline_profile), ("thirdparty-build", checks_runtime.check_f02_thirdparty_flags_in_build)))
    add("T3-02", 3, "F01", "F01 x F04: CMake boundaries & offscreen CTest env", ALL_OS, "cli",
        "Verify dependency boundary gate + CoreEngine offscreen CTest env injection",
        "0 violations and headless CoreEngine passes",
        _compose(("repo-gates", checks_runtime.check_f04_repo_unit_gates), ("core-engine", _ctest(label="CoreEngine"))))
    add("T3-03", 3, "F02", "F02 x F03: CP936 archive extraction -> codec decode", ALL_OS, "ctest",
        "Extract CP936 Chinese ZIP under LC_ALL=C and run Archive + TIFF/HEIF decode tests",
        "Exit 0", _compose(("cp936-archive", checks_runtime.check_f03_cp936_archive_ctest), ("codec-decode", _ctest(regex="^(Tiff|HeifImageSource)"))))
    add("T3-04", 3, "F03", "F03 x F06: Case-sensitive ext4 archive & PathSemantics", ("linux",), "ctest",
        "Run Archive + DirectoryNavigator + PathSemantics CTests on Linux",
        "Exit 0; foo.png & Foo.png remain distinct", _ctest(regex="^(Archive|DirectoryNavigator|PathSemantics)"))
    add("T3-05", 3, "F04", "F04 x F05: BoundaryChecker + SPI purity + portability scan", ("repo-static",), "cli",
        "Run repo unit gates, SPI purity check, and base/core portability scan together",
        "0 exceptions, 0 SPI Qt/OS leaks, 0 Win32 leaks",
        _compose(("repo-gates", checks_runtime.check_f04_repo_unit_gates), ("spi-purity", checks_static.check_f05_spi_purity), ("portability", checks_static.check_f05_portability_base_core)))
    add("T3-06", 3, "F05", "F05 x F06: AutostartManager + PathSemantics equivalence", POSIX_OS, "ctest",
        "Run AutostartManager and PathSemantics CTests",
        "Exit 0", _ctest(regex="^(Autostart|PathSemantics)"))
    add("T3-07", 3, "F05", "F05 x F07: DisplayScreenDescriptor -> DisplayColor SPI", ALL_OS, "ctest",
        "Verify QScreen removal statically and run DisplayColor CTests",
        "0 QScreen in core/; DisplayColor CTests pass",
        _compose(("no-qscreen", checks_static.check_f07_core_qscreen_removal), ("display-color", _ctest(regex="DisplayColor"))))
    add("T3-08", 3, "F07", "F07 x F08: QFileOpenEvent / MainWindow -> CoreFacade", ALL_OS, "ctest",
        "Run MainWindowUrlOpen/MainWindowEditorSession & CoreFacade/EditorSession CTests",
        "Exit 0", _ctest(regex="^(MainWindowUrlOpen|MainWindowEditorSession|CoreFacade|EditorSession)$"))
    add("T3-09", 3, "F07", "F07 x F09: DisplayScreenBridge -> DisplayColor + RHI", ALL_OS, "ctest",
        "Run DisplayColor + RhiResidency CTests",
        "Exit 0; COW zero-copy & RGBA8888 intact", _ctest(regex="^(DisplayColor|RhiResidency|MainWindowRhi)"))
    add("T3-10", 3, "F08", "F08 x F11: CoreFacade + IEditOperationBase schema edit", ALL_OS, "ctest",
        "Run CoreFacade & Geometry/ColorAdjust plugin CTests",
        "Exit 0; schema edit & undo round-trip pass", _ctest(regex="^(CoreFacade|EditorSession|MainWindowEditorSession|GeometryEngine|GeometryPluginUi|ColorAdjustEngine|ColorAdjustPluginUi|ColorAdjustDialog)$"))
    add("T3-11", 3, "F05", "F05 x F10: IProcessPerfSampler + JanusAiWorker counters", ALL_OS, "ctest",
        "Run PerfTrace, WorkerStartupProbe & AI worker CTests",
        "Exit 0; ai.job.* memory & I/O counters recorded", _ctest(regex="^(PerfTrace|WorkerStartupProbe|AiWorker|AiWorkerClient|AiPerfImageIo|AiInpaintSessionProfile|AiUpscalePostprocess)$"))
    add("T3-12", 3, "F10", "F10 x F11: JanusAiWorker + cross-platform OCR plugin", ALL_OS, "ctest",
        "Run AI & OCR plugin CTests",
        "Exit 0; OCR returns expected text via JanusAiWorker", _ctest(regex="^(Ocr|TableOcr|AiWorker|AiWorkerClient|AiModelStore)"))
    add("T3-13", 3, "F09", "F09 x F12: RhiResidency Metal + MacWindowChrome", MACOS_OS, "ctest",
        "Run RHI & macOS window chrome/SPI CTests",
        "Exit 0", _ctest(regex="^(RhiResidencyWidget|MainWindowRhiCanvas|MainWindowChrome|MacPlatformSpi)$"))
    add("T3-14", 3, "F09", "F09 x F13: RhiResidency Vulkan/GL/Null + Linux shell", ("linux",), "ctest",
        "Run RHI & Linux window chrome/SPI CTests under Linux offscreen/WSLg",
        "Exit 0", _ctest(regex="^(RhiResidencyWidget|MainWindowRhiCanvas|MainWindowChrome|LinuxPlatformSpi|LinuxPlatformSpiFileReveal)$"))
    add("T3-15", 3, "F08", "F08 x F14: CoreFacade/IEditOperationBase <-> HarmonyOS N-API", ("harmony-static",), "static-scan",
        "Cross-check CoreFacade.h & IEditOperationBase.h against NapiCoreHost/NapiPluginBridge/PluginParamSheet.ets",
        "Schema controls and N-API includes align (static-only)", checks_static.check_t3_facade_harmony_napi_contract)
    add("T3-16", 3, "F11", "F11 x F15: Shared CMS .p7s trust chain for market & release", ALL_OS, "cli",
        "Verify .jplug market catalog and multi-platform release bundle with CodeSigning CMS",
        "Both market & release verify cleanly",
        _compose(("market-cms", checks_runtime.check_f11_market_signing_positive), ("release-cms", checks_runtime.check_f15_release_bundle_positive)))

    # =========================================================================
    # TIER 4 — Real-World End-to-End Application Scenarios (8 Cases)
    # =========================================================================

    add("T4-01", 4, "F01", "Scenario 1: Clean Cross-Platform Build, RPATH & Zero-Regression Gate", ALL_OS, "cli",
        "Run dependency/translation/unit gates, CLI smoke, RPATH hygiene (POSIX), and CoreEngine CTests",
        "All build, gate, RPATH, and CoreEngine assertions pass",
        lambda ctx, spec: checks_runtime.compose_checks(
            ctx,
            spec,
            [
                ("repo-gates", checks_runtime.check_f04_repo_unit_gates),
                ("translations", checks_runtime.check_f04_translations_cli),
                ("cli-smoke", checks_runtime.check_f01_build_and_cli_smoke),
            ]
            + (
                [("rpath", checks_runtime.check_f01_rpath_inspection)]
                if ctx.host_env != "windows"
                else []
            )
            + [
                ("core-engine", _ctest(label="CoreEngine")),
            ],
        ))
    add("T4-02", 4, "F03", "Scenario 2: Multi-Locale Archive & Lossless Codec Pipeline", ALL_OS, "ctest",
        "Verify CP936 ZIP extraction under LC_ALL=C, UTF-8 image decoding, and Geometry lossless transform",
        "Archive extraction, decoding, and lossless rotation pass",
        _compose(
            ("archive-static", checks_static.check_f03_archive_extractor),
            ("cp936-archive", checks_runtime.check_f03_cp936_archive_ctest),
            ("codec-tests", _ctest(regex="^(Tiff|RawImageSource|HeifImageSource|JxlImageSource|Exif)")),
            ("geometry-tests", _ctest(regex="Geometry")),
        ))
    add("T4-03", 4, "F05", "Scenario 3: Pure Core Portability & Headless Facade Lifecycle", ("repo-static",) + ALL_OS, "ctest",
        "Verify 0 Win32/QScreen/QWidget leaks across base/core/SPI/CoreFacade and run core/base CTests",
        "Zero portability leaks; core/base/facade CTests pass",
        lambda ctx, spec: checks_runtime.compose_checks(
            ctx,
            spec,
            [
                ("spi-purity", checks_static.check_f05_spi_purity),
                ("portability", checks_static.check_f05_portability_base_core),
                ("no-qscreen", checks_static.check_f07_core_qscreen_removal),
                ("core-facade", checks_static.check_f08_core_facade),
            ]
            + (
                []
                if ctx.target_env in ("repo-static", "harmony-static")
                else [("base-core-ctest", _ctest(regex="^(Autostart|PathSemantics|DisplayColor|CoreFacade|EditorSession)"))]
            ),
        ))
    add("T4-04", 4, "F09", "Scenario 4: GPU RHI Residency, ICC Color Management & Zero-Copy COW", ALL_OS, "ctest",
        "Verify 4-OS color backends/shaders and run RHI, ImageView, and DisplayColor CTests",
        "RHI residency, COW zero-copy, and HDR tone-mapping pass",
        _compose(
            ("shader-static", checks_static.check_f09_shaders_and_rhi_cmakelists),
            ("color-static", checks_static.check_f09_color_backends_and_gpu_probe),
            ("rhi-color-ctest", _ctest(regex="^(RhiResidency|MainWindowRhi|ImageView|DisplayColor)")),
        ))
    add("T4-05", 4, "F10", "Scenario 5: AI Worker Lifecycle, Multi-EP Fallback & Orphan Cleanup", ALL_OS, "process-probe",
        "Verify model-assets v2, tiny ONNX fixtures, no-GO gate, normal GO\\n run, <500ms orphan exit, and AI CTests",
        "Full worker lifecycle & orphan kill SLA pass",
        _compose(
            ("model-assets-v2", checks_static.check_f10_model_assets_v2),
            ("ai-fixtures", checks_runtime.check_f10_ai_fixtures_cli),
            ("worker-nogo", checks_runtime.probe_ai_worker_no_go_gate),
            ("worker-normal", checks_runtime.probe_ai_worker_normal),
            ("worker-orphan", checks_runtime.probe_ai_worker_orphan_kill),
            ("ai-ctest", _ctest(regex="^Ai|^tAi|Matting|Upscale|Inpaint")),
        ))
    add("T4-06", 4, "F11", "Scenario 6: Plugin Marketplace CMS Signing, Tamper Rejection & OCR/Geometry", ALL_OS, "cli",
        "Verify positive signed .jplug + catalog, reject tamper/expired/no-EKU/limits, and run OCR/Geometry CTests",
        "Positive signing & all 4 negative tamper rejections pass + OCR/Geometry CTests pass",
        _compose(
            ("market-pos", checks_runtime.check_f11_market_signing_positive),
            ("market-tamper", checks_runtime.check_t2_jplug_tamper_rejected),
            ("market-cert", checks_runtime.check_t2_jplug_bad_cert_rejected),
            ("market-limits", checks_runtime.check_t2_jplug_limits_rejected),
            ("ocr-geom-ctest", _ctest(regex="(Ocr|Geometry)")),
        ))
    add("T4-07", 4, "F12", "Scenario 7: Desktop Shell & Native Packaging Lifecycle (macOS & Linux)", POSIX_OS, "artifact-inspect",
        "Run macOS (.app/.dmg/otool/codesign/Cocoa CTests) or Linux (.desktop/deb/smoke/Linux CTests) end-to-end",
        "Desktop shell & native package artifacts verified",
        lambda ctx, spec: (
            checks_runtime.compose_checks(ctx, spec, [
                ("macos-resources", checks_static.check_f12_macos_resources),
                ("macos-app", checks_runtime.check_f12_macos_app_bundle),
                ("macos-dmg", checks_runtime.check_f15_macos_dmg_packaging),
                ("macos-smoke", checks_runtime.probe_gui_launch_smoke),
            ])
            if ctx.host_env.startswith("macos")
            else checks_runtime.compose_checks(ctx, spec, [
                ("linux-desktop", checks_static.check_f13_linux_desktop_mime),
                ("linux-deb", checks_runtime.check_f15_linux_deb_packaging),
                ("linux-smoke", checks_runtime.probe_gui_launch_smoke),
            ])
        ))
    add("T4-08", 4, "F15", "Scenario 8: HarmonyOS Static Delivery & Multi-Platform Release/CI Closed-Loop", ("repo-static", "harmony-static") + ALL_OS, "cli",
        "Validate HarmonyOS Stage/N-API/JSON5/ThemeTokens, CI YAML workflows, and positive+negative release bundles",
        "HarmonyOS static & release/CI closed-loop pass with harmony_device_verified=false",
        _compose(
            ("ohos-toolchain", checks_static.check_f14_ohos_toolchain_headless),
            ("harmony-json5", checks_static.check_f14_harmony_json5),
            ("harmony-napi", checks_static.check_f14_harmony_napi_cpp),
            ("harmony-arkts", checks_static.check_f14_harmony_arkts_ui),
            ("harmony-theme", checks_static.check_f14_theme_tokens_sync),
            ("ci-workflows", checks_static.check_f15_ci_workflows_and_manifest),
            ("release-pos", checks_runtime.check_f15_release_bundle_positive),
            ("release-neg", _rel_neg({"corrupt_sha": True})),
        ))

    return cases
