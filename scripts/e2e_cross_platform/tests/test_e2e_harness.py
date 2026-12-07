"""Rigorous unit and integration self-tests for scripts/e2e_cross_platform."""

from __future__ import annotations

from collections import Counter
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[3]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from scripts.e2e_cross_platform import checks_runtime, checks_static, fixtures, remote_ssh, run_e2e
from scripts.e2e_cross_platform.models import CaseResult, RunContext, TestStatus, VALID_FEATURES
from scripts.e2e_cross_platform.registry import build_registry


class RegistryInvariantTests(unittest.TestCase):
    def test_174_case_count_and_tier_feature_distribution(self) -> None:
        cases = build_registry()
        self.assertEqual(174, len(cases))

        ids = [c.case_id for c in cases]
        self.assertEqual(len(ids), len(set(ids)), "Duplicate case_ids detected")

        by_tier = Counter(c.tier for c in cases)
        self.assertEqual(75, by_tier[1])
        self.assertEqual(75, by_tier[2])
        self.assertEqual(16, by_tier[3])
        self.assertEqual(8, by_tier[4])

        for tier in (1, 2):
            feat_counts = Counter(c.feature_id for c in cases if c.tier == tier)
            for feat in VALID_FEATURES:
                self.assertEqual(5, feat_counts[feat], f"Tier {tier} {feat} count != 5")

        for c in cases:
            self.assertIn(c.feature_id, VALID_FEATURES)
            self.assertTrue(c.env_scopes)
            self.assertTrue(callable(c.check_fn))

    def test_screenshot_capture_cases_do_not_overmatch_screenshot_plugin(self) -> None:
        import re

        specs = {c.case_id: c for c in build_registry()}
        for cid in ("T2-F12-02", "T2-F13-02"):
            captured_calls: list = []

            def _fake_ctest(ctx, spec, regex=None, label=None, extra_env=None, timeout_sec=180):
                captured_calls.append((regex, extra_env))
                return CaseResult(
                    case_id=spec.case_id,
                    tier=spec.tier,
                    feature_id=spec.feature_id,
                    title=spec.title,
                    env_scope=ctx.target_env,
                    channel=spec.channel,
                    status=TestStatus.PASS,
                    message="ok",
                )

            with mock.patch.object(checks_runtime, "run_ctest_case", side_effect=_fake_ctest):
                ctx = RunContext(REPO_ROOT, None, "linux", "linux", True, REPO_ROOT)
                specs[cid].check_fn(ctx, specs[cid])

            self.assertEqual(1, len(captured_calls))
            regex, extra_env = captured_calls[0]
            self.assertIsNotNone(regex)
            self.assertIsNotNone(re.search(regex, "ScreenshotCapture"))
            self.assertIsNone(re.search(regex, "ScreenshotPlugin"))
            if cid == "T2-F12-02":
                self.assertEqual({"JANUS_TEST_SCREEN_CAPTURE_DENIED": "1"}, extra_env)

    def test_tier3_ctest_regexes_match_intended_targets_and_do_not_overmatch(self) -> None:
        import re

        specs = {c.case_id: c for c in build_registry()}
        expectations = {
            "T3-08": (
                "windows",
                ("MainWindowUrlOpen", "MainWindowEditorSession", "CoreFacade", "EditorSession"),
                ("MainWindowSession", "MainWindowDailyMode", "MainWindowFileOps", "MainWindowFontScale", "MainWindowDailyEditChain", "MainWindowChrome"),
            ),
            "T3-10": (
                "windows",
                ("CoreFacade", "EditorSession", "MainWindowEditorSession", "GeometryEngine", "GeometryPluginUi", "ColorAdjustEngine", "ColorAdjustPluginUi", "ColorAdjustDialog"),
                ("WindowGeometryPolicy", "MainWindowSession", "CropRotateModel"),
            ),
            "T3-11": (
                "windows",
                ("PerfTrace", "WorkerStartupProbe", "AiWorker", "AiWorkerClient", "AiPerfImageIo", "AiInpaintSessionProfile", "AiUpscalePostprocess"),
                ("AiModelsDialog", "PerfProcessSampler", "MainWindowSession"),
            ),
            "T3-13": (
                "macos-arm64",
                ("RhiResidencyWidget", "MainWindowRhiCanvas", "MainWindowChrome", "MacPlatformSpi"),
                ("MainWindowSession", "MainWindowDailyMode", "MainWindowFileOps", "MainWindowFontScale", "MainWindowDailyEditChain", "MainWindowUrlOpen", "LinuxPlatformSpi"),
            ),
            "T3-14": (
                "linux",
                ("RhiResidencyWidget", "MainWindowRhiCanvas", "MainWindowChrome", "LinuxPlatformSpi", "LinuxPlatformSpiFileReveal"),
                ("MainWindowSession", "MainWindowDailyMode", "MainWindowFileOps", "MainWindowFontScale", "MainWindowDailyEditChain", "MainWindowUrlOpen", "MacPlatformSpi"),
            ),
        }

        for cid, (env_name, must_match, must_not_match) in expectations.items():
            with self.subTest(case_id=cid):
                captured_calls: list = []

                def _fake_ctest(ctx, spec, regex=None, label=None, extra_env=None, timeout_sec=180):
                    captured_calls.append(regex)
                    return CaseResult(
                        case_id=spec.case_id,
                        tier=spec.tier,
                        feature_id=spec.feature_id,
                        title=spec.title,
                        env_scope=ctx.target_env,
                        channel=spec.channel,
                        status=TestStatus.PASS,
                        message="ok",
                    )

                with mock.patch.object(checks_runtime, "run_ctest_case", side_effect=_fake_ctest):
                    ctx = RunContext(REPO_ROOT, None, env_name, env_name, True, REPO_ROOT)
                    specs[cid].check_fn(ctx, specs[cid])

                self.assertEqual(1, len(captured_calls))
                regex = captured_calls[0]
                self.assertIsNotNone(regex)
                for name in must_match:
                    self.assertIsNotNone(re.search(regex, name), f"{cid} regex {regex!r} missed {name}")
                for name in must_not_match:
                    self.assertIsNone(re.search(regex, name), f"{cid} regex {regex!r} over-matched {name}")


class StaticValidatorMutationTests(unittest.TestCase):
    def _run_case(self, repo_root: Path, case_id: str, env: str = "repo-static") -> CaseResult:
        specs = {c.case_id: c for c in build_registry()}
        spec = specs[case_id]
        ctx = RunContext(
            repo_root=repo_root,
            build_dir=None,
            target_env=env,
            host_env=env,
            strict=True,
            temp_root=repo_root,
        )
        return spec.check_fn(ctx, spec)

    def test_positive_synthetic_repo_passes_all_static_and_harmony_checks(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-syn-ok-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            for env in ("repo-static", "harmony-static"):
                for tier in (1, 2, 3, 4):
                    with self.subTest(env=env, tier=tier):
                        rc, report = run_e2e.run_suite(
                            tiers=[tier],
                            target_env=env,
                            repo_root=root,
                            build_dir=None,
                            strict=True,
                            remote_repo_dir=None,
                            feature=None,
                            case_id=None,
                        )
                        self.assertEqual(0, rc, f"{env} tier {tier} failed: {report['gateErrors']} / {[c for c in report['cases'] if c['status'] == 'FAIL']}")
                        self.assertEqual(0, report["summary"]["fail"])
                        self.assertGreaterEqual(report["summary"]["executed"], 1)

    def test_mutated_defects_are_caught_and_comments_do_not_false_positive(self) -> None:
        mutations = [
            ("win32_in_base", "T1-F05-02", "repo-static", "Q_OS_WIN"),
            ("win32_in_core", "T1-F05-02", "repo-static", "Q_OS_WIN"),
            ("qscreen_in_core_hdr", "T1-F07-01", "repo-static", "QScreen"),
            ("dwmapi_in_ui", "T1-F07-02", "repo-static", "Win32"),
            ("spi_qt_leak", "T1-F05-01", "repo-static", "Qt header"),
            ("core_facade_qt_leak", "T1-F08-01", "repo-static", "QString"),
            ("iedit_qwidget_leak", "T1-F08-02", "repo-static", "QWidget"),
            ("model_assets_v1_only", "T1-F10-01", "repo-static", "schemaVersion"),
            ("model_assets_missing_triplet", "T1-F10-01", "repo-static", "darwin-arm64"),
            ("missing_preset", "T1-F01-01", "repo-static", "ci-vs-x64"),
            ("missing_preset_condition", "T1-F01-01", "repo-static", "condition"),
            ("unguarded_win32_cmake", "T1-F01-03", "repo-static", "windowscodecs"),
            ("legacy_3rdparty_cmake", "T1-F02-01", "repo-static", "legacy"),
            ("unguarded_dll_copy", "T1-F02-03", "repo-static", "Unguarded"),
            ("archive_wide_path_unguarded", "T1-F03-01", "repo-static", "_WIN32"),
            ("bad_plist", "T1-F12-01", "repo-static", "CFBundleDocumentTypes"),
            ("bad_desktop_xml", "T1-F13-01", "repo-static", "image/jxl"),
            ("bad_harmony_json5", "T1-F14-02", "harmony-static", "JSON5"),
            ("harmony_qt_leak", "T1-F14-03", "harmony-static", "Qt6::Widgets"),
            ("harmony_missing_a11y", "T1-F14-04", "harmony-static", "accessibilityText"),
            ("harmony_theme_mismatch", "T1-F14-05", "harmony-static", "Stage"),
            ("bad_ci_yml", "T1-F15-01", "repo-static", "dependency-boundaries"),
            ("bad_shader_ubo", "T1-F09-01", "repo-static", "std140"),
            ("cjk_in_en_ts", "T1-F04-03", "repo-static", "Chinese text remains"),
            ("cjk_qstring_literal", "T1-F04-03", "repo-static", "QStringLiteral"),
            ("qt_in_shell", "T1-F08-03", "repo-static", "Shell must not include Qt"),
            ("forbidden_base_ui_include", "T1-F08-03", "repo-static", "forbidden include"),
            ("private_header_in_base", "T1-F08-03", "repo-static", "private header"),
            ("unfixed_odr_tests", "T2-F04-05", "repo-static", "janus-core"),
        ]
        for variant, case_id, env, expected_substr in mutations:
            with self.subTest(variant=variant, case_id=case_id):
                with tempfile.TemporaryDirectory(prefix=f"janus-mut-{variant}-") as td:
                    root = fixtures.create_synthetic_repo(Path(td), variant=variant)
                    res = self._run_case(root, case_id, env=env)
                    self.assertEqual(TestStatus.FAIL, res.status, f"Mutation '{variant}' was NOT rejected by {case_id}")
                    self.assertIn(expected_substr.lower(), res.message.lower(), f"{variant}: unexpected msg {res.message!r}")
                    if variant in ("cjk_in_en_ts", "cjk_qstring_literal"):
                        self.assertNotIn("not well-formed", res.message.lower())

    def test_adversarial_static_scanner_edge_cases(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-adv-static-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")

            # 1. CMake NOT WIN32 / WIN32 OR UNIX / NOT WIN32 ... else()
            core_cm = root / "core" / "CMakeLists.txt"
            core_cm.write_text("if(NOT WIN32)\n  target_link_libraries(janus-core PRIVATE windowscodecs)\nendif()\n", encoding="utf-8")
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F01-03").status)

            core_cm.write_text("if(WIN32 OR UNIX)\n  target_link_libraries(janus-core PRIVATE windowscodecs)\nendif()\n", encoding="utf-8")
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F01-03").status)

            core_cm.write_text("if(NOT WIN32)\n  # posix\nelse()\n  target_link_libraries(janus-core PRIVATE windowscodecs)\nendif()\n", encoding="utf-8")
            self.assertEqual(TestStatus.PASS, self._run_case(root, "T1-F01-03").status)

            # 2. Multiline raw string R"raw(...)raw" must NOT trigger portability leak
            (root / "core" / "src" / "RawOk.cpp").write_text(
                'const char* s = R"raw(\n#ifdef Q_OS_WIN\n#include <windows.h>\n)raw";\n',
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.PASS, self._run_case(root, "T1-F05-02").status)
            self.assertEqual(TestStatus.PASS, self._run_case(root, "T1-F01-03").status)

            # 3. #elif defined(_WIN32) outside platform/ MUST be caught
            (root / "base" / "src" / "ElifWin.cpp").write_text(
                "#if defined(__APPLE__)\nint x = 1;\n#elif defined(_WIN32)\nint x = 2;\n#endif\n",
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F05-02").status)
            (root / "base" / "src" / "ElifWin.cpp").unlink()

            # 4. Unguarded code after closed #ifdef _WIN32 ... #endif MUST fail
            (root / "libs" / "ai" / "worker" / "MattingWorkerMain.cpp").write_text(
                "#ifdef _WIN32\nint ok = 1;\n#endif\n#include <windows.h>\n",
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F01-03").status)

            (root / "core" / "src" / "ArchiveExtractor.cpp").write_text(
                '#ifdef _WIN32\nint ok = 1;\n#endif\narchive_read_open_filename_w(a, p);\narchive_read_open_filename(a, encodeName, 0); // GB18030\n',
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F03-01").status)

            (root / "plugins" / "geometry" / "src" / "GeometryPlugin.cpp").write_text(
                '#ifdef _WIN32\nint ok = 1;\n#endif\nconst char* j = "jpegtran.exe";\nvoid tjTransform();\n',
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F03-02").status)

            # 5. Commented positive token must not satisfy positive check
            (root / "ui" / "src" / "RhiResidencyWidget.cpp").write_text("// RGBA8888\nvoid init() {}\n", encoding="utf-8")
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T1-F09-02").status)

            # 6. ODR check handles $<TARGET_OBJECTS:...>, secondary target_link_libraries, and ui/src
            tests_cm = root / "tests" / "CMakeLists.txt"
            tests_cm.write_text(
                "add_executable(tHybrid1 Main.cpp $<TARGET_OBJECTS:obj> ../core/src/Foo.cpp)\n"
                "target_link_libraries(tHybrid1 PRIVATE Qt6::Core)\n"
                "target_link_libraries(tHybrid1 PRIVATE janus::core)\n",
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T2-F04-05").status)

            tests_cm.write_text(
                "add_executable(tHybridUi Main.cpp ../ui/src/Bar.cpp)\n"
                "target_link_libraries(tHybridUi PRIVATE janus::ui)\n",
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T2-F04-05").status)

            # 7. JSON5 single-quoted strings with " and \' and non-dict root
            self.assertEqual({"key": 'hello "world"'}, checks_static.parse_json5("{ key: 'hello \"world\"' }"))
            self.assertEqual({"key": "it's ok"}, checks_static.parse_json5(r"{ key: 'it\'s ok' }"))
            (root / "harmony" / "entry" / "src" / "main" / "module.json5").write_text("[1, 2, 3]\n", encoding="utf-8")
            res_j5 = self._run_case(root, "T1-F14-02", env="harmony-static")
            self.assertEqual(TestStatus.FAIL, res_j5.status)
            self.assertIn("JSON5 object", res_j5.message)

            # 8. GPL disable gate rejects unguarded add_subdirectory(keybindings)
            (root / "plugins" / "CMakeLists.txt").write_text(
                'option(JANUS_ENABLE_GPL_PLUGINS "GPL" ON)\nadd_subdirectory(keybindings)\nadd_subdirectory(resize)\n',
                encoding="utf-8",
            )
            self.assertEqual(TestStatus.FAIL, self._run_case(root, "T2-F11-05").status)

            # 9. Multiline backslash-continued #if ... defined(_WIN32) MUST be caught with accurate line number
            ml_file = root / "base" / "src" / "MultilineIf.cpp"
            ml_file.write_text(
                "#if defined(__APPLE__) || \\\n    defined(_WIN32)\nint x = 1;\n#endif\n",
                encoding="utf-8",
            )
            res_ml = self._run_case(root, "T1-F05-02")
            self.assertEqual(TestStatus.FAIL, res_ml.status)
            self.assertIn("MultilineIf.cpp:1:", res_ml.message)

            ml_file.write_text(
                "#if defined(__APPLE__) || \\\n    defined(__linux__)\n#endif\n#include <windows.h>\n",
                encoding="utf-8",
            )
            res_ml_line = self._run_case(root, "T1-F05-02")
            self.assertEqual(TestStatus.FAIL, res_ml_line.status)
            self.assertIn("MultilineIf.cpp:4:", res_ml_line.message)
            ml_file.unlink()

            # 10. if(NOT WIN32) around windowsapp in plugins/ocr and breakpad in base/ MUST fail
            ocr_cm = root / "plugins" / "ocr" / "CMakeLists.txt"
            ocr_cm.write_text(
                "if(NOT WIN32)\n  target_link_libraries(ocr PRIVATE windowsapp)\nendif()\n",
                encoding="utf-8",
            )
            res_ocr = self._run_case(root, "T1-F11-02")
            self.assertEqual(TestStatus.FAIL, res_ocr.status)
            self.assertIn("windowsapp", res_ocr.message)

            base_cm = root / "base" / "CMakeLists.txt"
            base_cm.write_text(
                "if(NOT WIN32)\n  target_link_libraries(janus-base PRIVATE breakpad)\nendif()\n",
                encoding="utf-8",
            )
            res_brk = self._run_case(root, "T1-F02-03")
            self.assertEqual(TestStatus.FAIL, res_brk.status)
            self.assertIn("Breakpad", res_brk.message)

            # 11. Commented-out CoreFacade.h include in Harmony N-API bridge must be rejected by T3-15
            napi_host = root / "harmony" / "entry" / "src" / "main" / "cpp" / "NapiCoreHost.h"
            napi_host.write_text('// #include "janus/facade/CoreFacade.h"\n', encoding="utf-8")
            res_t3_15 = self._run_case(root, "T3-15", env="harmony-static")
            self.assertEqual(TestStatus.FAIL, res_t3_15.status)
            self.assertIn("CoreFacade.h", res_t3_15.message)

    def test_future_result_allows_public_qfutureinterfacebase_and_rejects_private_qt_apis(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-fr-test-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            fr_h = root / "base" / "include" / "janus" / "base" / "FutureResult.h"

            # 1. Public QFutureInterfaceBase::mutex() + resultStoreBase() (no takeResult literal, no QtPrivate::) MUST PASS
            fr_h.write_text(
                "#pragma once\n"
                "#include <QFuture>\n"
                "#include <QtCore/qfutureinterface.h>\n"
                "#include <QMutexLocker>\n"
                "template <typename T> void takeIt(QFuture<T>& f) {\n"
                "  QFutureInterfaceBase base = QFutureInterfaceBase::get(f);\n"
                "  QMutexLocker<QMutex> locker(&base.mutex());\n"
                "  auto& store = base.resultStoreBase();\n"
                "  auto pos = store.resultAt(0);\n"
                "  store.template clear<T>();\n"
                "}\n",
                encoding="utf-8",
            )
            res_qfi = self._run_case(root, "T1-F05-03")
            self.assertEqual(TestStatus.PASS, res_qfi.status, res_qfi.message)

            # 2. Comment mentioning QtPrivate::ResultIteratorBase / qfutureinterface_p.h must NOT false-positive
            fr_h.write_text(
                "#pragma once\n"
                "// Never use QtPrivate::ResultIteratorBase or <private/qfutureinterface_p.h>\n"
                "#include <QFuture>\n"
                "template <typename T> auto getRes(QFuture<T>& f) { f.onFailed([](){}); return f.takeResult(); }\n",
                encoding="utf-8",
            )
            res_cmt = self._run_case(root, "T1-F05-03")
            self.assertEqual(TestStatus.PASS, res_cmt.status, res_cmt.message)

            # 3. Genuine private Qt APIs MUST FAIL
            private_cases = [
                ("QtPrivate::", "#pragma once\n#include <QFuture>\nQtPrivate::ResultIteratorBase it;\ntemplate <typename T> auto g(QFuture<T>& f){return f.takeResult();}\n"),
                ("ResultIteratorBase", "#pragma once\n#include <QFuture>\nResultIteratorBase it;\ntemplate <typename T> auto g(QFuture<T>& f){return f.takeResult();}\n"),
                ("#include <private/...>", "#pragma once\n#include <QtCore/private/qfutureinterface_p.h>\ntemplate <typename T> auto g(QFuture<T>& f){return f.takeResult();}\n"),
                ("qfutureinterface_p.h", '#pragma once\n#include "qfutureinterface_p.h"\ntemplate <typename T> auto g(QFuture<T>& f){return f.takeResult();}\n'),
            ]
            for expected_sub, code in private_cases:
                with self.subTest(private_case=expected_sub):
                    fr_h.write_text(code, encoding="utf-8")
                    res_priv = self._run_case(root, "T1-F05-03")
                    self.assertEqual(TestStatus.FAIL, res_priv.status, f"{expected_sub} unexpectedly passed")
                    self.assertIn(expected_sub.lower(), res_priv.message.lower())

            # 4. Missing both takeResult/onFailed and QFutureInterfaceBase::mutex()/resultStoreBase() MUST FAIL
            fr_h.write_text("#pragma once\n#include <QFuture>\nvoid noop() {}\n", encoding="utf-8")
            res_empty = self._run_case(root, "T1-F05-03")
            self.assertEqual(TestStatus.FAIL, res_empty.status)

    def test_t3_facade_harmony_napi_contract_rejects_cmake_comment_and_cpp_string_literal(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-napi-inc-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            napi_dir = root / "harmony" / "entry" / "src" / "main" / "cpp"
            napi_host = napi_dir / "NapiCoreHost.h"
            napi_cmake = napi_dir / "CMakeLists.txt"

            # 1. CoreFacade.h only in a CMakeLists.txt comment (# CoreFacade.h) must be rejected
            napi_host.write_text("#pragma once\n", encoding="utf-8")
            napi_cmake.write_text(
                "add_library(janus_napi SHARED JanusNapiModule.cpp NapiCoreHost.cpp NapiCanvasRenderer.cpp NapiPluginBridge.cpp NapiAiBridge.cpp)\n"
                "# CoreFacade.h\n",
                encoding="utf-8",
            )
            res_cmake = self._run_case(root, "T3-15", env="harmony-static")
            self.assertEqual(TestStatus.FAIL, res_cmake.status)
            self.assertIn("CoreFacade.h", res_cmake.message)

            # 2. CoreFacade.h only in a C++ string literal ("CoreFacade.h") must be rejected
            napi_cmake.write_text(
                "add_library(janus_napi SHARED JanusNapiModule.cpp NapiCoreHost.cpp NapiCanvasRenderer.cpp NapiPluginBridge.cpp NapiAiBridge.cpp)\n",
                encoding="utf-8",
            )
            napi_host.write_text('#pragma once\ninline constexpr const char* kFacadeHint = "CoreFacade.h";\n', encoding="utf-8")
            res_str = self._run_case(root, "T3-15", env="harmony-static")
            self.assertEqual(TestStatus.FAIL, res_str.status)
            self.assertIn("CoreFacade.h", res_str.message)

            # 3. CoreFacade.h only inside a multi-line C++ raw string literal must be rejected
            napi_host.write_text(
                '#pragma once\nconst char* kRawInclude = R"(\n#include "janus/facade/CoreFacade.h"\n)";\n',
                encoding="utf-8",
            )
            res_raw = self._run_case(root, "T3-15", env="harmony-static")
            self.assertEqual(TestStatus.FAIL, res_raw.status)
            self.assertIn("CoreFacade.h", res_raw.message)


class FixtureAndCryptoTests(unittest.TestCase):
    def test_png_and_jpeg_generators(self) -> None:
        png = fixtures.create_png_bytes(12, 10, (10, 20, 30, 255))
        self.assertTrue(png.startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertIn(b"IHDR", png)
        self.assertIn(b"IEND", png)

        jpg = fixtures.create_minimal_jpeg_bytes(with_exif=True, with_icc=True, width=16, height=16)
        self.assertTrue(jpg.startswith(b"\xFF\xD8"))
        self.assertTrue(jpg.endswith(b"\xFF\xD9"))
        self.assertIn(b"Exif\x00\x00", jpg)
        self.assertIn(b"ICC_PROFILE", jpg)
        self.assertIn(b"\xFF\xC0", jpg)

        corrupt_jpg = fixtures.create_minimal_jpeg_bytes(corrupt=True)
        self.assertFalse(corrupt_jpg.endswith(b"\xFF\xD9"))

    def test_cp936_zip_bit11_cleared_and_gb18030_encoded(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-zip-") as td:
            zpath = Path(td) / "cp936.zip"
            fixtures.create_cp936_zip(zpath, {"测试目录/样例图.png": fixtures.create_png_bytes(4, 4)})
            entries = fixtures.inspect_zip_raw_entries(zpath)
            self.assertEqual(1, len(entries))
            flags, raw_name = entries[0]
            self.assertEqual(0, flags & 0x800, "UTF-8 flag bit 11 must be 0 for CP936 ZIP")
            with self.assertRaises(UnicodeDecodeError):
                raw_name.decode("utf-8", errors="strict")
            self.assertEqual("测试目录/样例图.png", raw_name.decode("gb18030"))

    def test_jplug_cms_positive_and_negative_rejections(self) -> None:
        ossl_path, _, is_ossl3 = fixtures.inspect_openssl_cli()
        if ossl_path is None or not is_ossl3:
            self.skipTest("OpenSSL >= 3.0 CLI not available on host")

        with tempfile.TemporaryDirectory(prefix="janus-jplug-test-") as td:
            base = Path(td)
            pos = fixtures.create_jplug_bundle(base / "pos", sign=True)
            ok, msg = checks_runtime.validate_jplug_bundle_tree(
                pos["jplug_path"], pos["jplug_p7s"], ca_cert_pem=pos["ca_cert_pem"]
            )
            self.assertTrue(ok, msg)

            for label, kw in (
                ("tamper", {"tamper_bytes": True}),
                ("expired", {"expired_cert": True}),
                ("no_eku", {"missing_eku": True}),
                ("symlink", {"symlink_escape": True}),
                ("too_many", {"file_count_override": 130}),
                ("long_path", {"long_path": True}),
                ("oversize", {"oversize": True}),
            ):
                with self.subTest(rejection=label):
                    neg = fixtures.create_jplug_bundle(base / label, sign=True, **kw)
                    ok_neg, _ = checks_runtime.validate_jplug_bundle_tree(
                        neg["jplug_path"], neg["jplug_p7s"], ca_cert_pem=neg["ca_cert_pem"]
                    )
                    self.assertFalse(ok_neg, f"Negative .jplug case '{label}' unexpectedly passed")

            # Adversarial signed mutations: sha256 mismatch, size lie, Windows drive path
            for adv_label, mutator in (
                ("bad_sha256", lambda o: o["files"][1].__setitem__("sha256", "0" * 64)),
                ("size_lie", lambda o: o["files"][1].__setitem__("size", 1)),
                ("drive_path", lambda o: o["files"][1].__setitem__("path", "C:evil.txt")),
            ):
                with self.subTest(adversarial_jplug=adv_label):
                    adv_dir = base / f"adv_{adv_label}"
                    adv_b = fixtures.create_jplug_bundle(adv_dir, sign=False)
                    jobj = json.loads(adv_b["jplug_path"].read_text(encoding="utf-8"))
                    mutator(jobj)
                    adv_b["jplug_path"].write_bytes(json.dumps(jobj, separators=(",", ":")).encode("utf-8"))
                    ca_d = adv_dir / "_certs"
                    cert_p, key_p, _ = fixtures.create_test_ca_and_signer(ca_d, publisher="JanusPic")
                    fixtures.sign_cms_detached(adv_b["jplug_path"], cert_p, key_p, adv_b["jplug_p7s"], ca_cert_pem=ca_d / "ca_cert.pem")
                    ok_adv, _ = checks_runtime.validate_jplug_bundle_tree(
                        adv_b["jplug_path"], adv_b["jplug_p7s"], ca_cert_pem=ca_d / "ca_cert.pem"
                    )
                    self.assertFalse(ok_adv, f"Adversarial .jplug '{adv_label}' unexpectedly passed")

            # Malformed signed JSON root/field types must return (False, msg) without raising TypeError/AttributeError
            for mal_label, payload_obj in (
                ("root_list", [1, 2, 3]),
                ("files_dict", {"schema": 1, "files": {"bad": 1}}),
                ("path_int", {"schema": 1, "files": [{"path": 123, "size": 0, "data": "", "sha256": ""}]}),
                ("size_bool", {"schema": 1, "files": [{"path": "a.txt", "size": True, "data": "YQ==", "sha256": "a" * 64}]}),
            ):
                with self.subTest(malformed_jplug=mal_label):
                    mal_dir = base / f"mal_{mal_label}"
                    mal_b = fixtures.create_jplug_bundle(mal_dir, sign=False)
                    mal_b["jplug_path"].write_bytes(json.dumps(payload_obj, separators=(",", ":")).encode("utf-8"))
                    ca_d = mal_dir / "_certs"
                    cert_p, key_p, _ = fixtures.create_test_ca_and_signer(ca_d, publisher="JanusPic")
                    fixtures.sign_cms_detached(mal_b["jplug_path"], cert_p, key_p, mal_b["jplug_p7s"], ca_cert_pem=ca_d / "ca_cert.pem")
                    ok_mal, msg_mal = checks_runtime.validate_jplug_bundle_tree(
                        mal_b["jplug_path"], mal_b["jplug_p7s"], ca_cert_pem=ca_d / "ca_cert.pem"
                    )
                    self.assertFalse(ok_mal, f"Malformed .jplug '{mal_label}' unexpectedly passed: {msg_mal}")

    def test_release_bundle_positive_and_negative_rejections(self) -> None:
        _, _, is_ossl3 = fixtures.inspect_openssl_cli()
        with tempfile.TemporaryDirectory(prefix="janus-rel-test-") as td:
            base = Path(td)
            r_ok = fixtures.create_release_bundle(base / "ok", version="2.1.0", sign=is_ossl3)
            ca = r_ok / "_certs" / "ca_cert.pem"
            ok, msg = checks_runtime.verify_release_bundle_tree(
                r_ok, "2.1.0", ca_cert_pem=ca if is_ossl3 else None, require_cms=is_ossl3
            )
            self.assertTrue(ok, msg)

            neg_cases = [
                ("corrupt_sha", {"corrupt_sha": True}),
                ("missing_artifact", {"missing_artifact": True}),
                ("bad_size", {"bad_size": True}),
                ("bad_schema", {"bad_schema": True}),
                ("bad_url", {"bad_url": True}),
                ("bad_published_at", {"bad_published_at": True}),
            ]
            if is_ossl3:
                neg_cases.append(("corrupt_sig", {"corrupt_sig": True}))

            for label, kw in neg_cases:
                with self.subTest(rejection=label):
                    r_neg = fixtures.create_release_bundle(base / label, version="2.1.0", sign=is_ossl3, **kw)
                    ca_neg = r_neg / "_certs" / "ca_cert.pem"
                    ok_neg, _ = checks_runtime.verify_release_bundle_tree(
                        r_neg, "2.1.0", ca_cert_pem=ca_neg if is_ossl3 else None, require_cms=is_ossl3
                    )
                    self.assertFalse(ok_neg, f"Negative release bundle '{label}' unexpectedly passed")

            # Partial platform bundle (1 of 8) must fail when require_all_platforms=True
            r_partial = fixtures.create_release_bundle(
                base / "partial", version="2.1.0", platforms=("windows-x64-installer",), sign=is_ossl3
            )
            ok_part, _ = checks_runtime.verify_release_bundle_tree(
                r_partial, "2.1.0", ca_cert_pem=(r_partial / "_certs" / "ca_cert.pem") if is_ossl3 else None, require_cms=is_ossl3
            )
            self.assertFalse(ok_part, "Partial 1-of-8 release bundle unexpectedly passed")

            # Duplicate filename in SHA256SUMS.txt must fail
            r_dup = fixtures.create_release_bundle(base / "dup_sums", version="2.1.0", sign=is_ossl3)
            sums_p = r_dup / "SHA256SUMS.txt"
            lines = sums_p.read_text(encoding="utf-8").splitlines()
            sums_p.write_text("\n".join([f"{'0'*64}  {lines[0].split('  ', 1)[1]}"] + lines) + "\n", encoding="utf-8")
            ok_dup, _ = checks_runtime.verify_release_bundle_tree(r_dup, "2.1.0", require_cms=False)
            self.assertFalse(ok_dup, "Duplicate SHA256SUMS entry unexpectedly passed")


class CliAndRemoteAdapterTests(unittest.TestCase):
    def test_cli_exit_codes_0_1_2_and_strict_missing_build_dir(self) -> None:
        runner = REPO_ROOT / "scripts" / "e2e_cross_platform" / "run_e2e.py"
        with tempfile.TemporaryDirectory(prefix="janus-cli-e2e-") as td:
            base = Path(td)
            valid_repo = fixtures.create_synthetic_repo(base / "valid_repo", variant="valid")
            mut_repo = fixtures.create_synthetic_repo(base / "mut_repo", variant="qscreen_in_core_hdr")
            rep_ok = base / "report_ok.json"

            # Exit 0 on valid synthetic repo (Tier 1 static-scan + Tier 2 static-scan)
            p0 = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(runner),
                    "--tier",
                    "1",
                    "--env",
                    "harmony-static",
                    "--repo-root",
                    str(valid_repo),
                    "--report-json",
                    str(rep_ok),
                ],
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(0, p0.returncode, p0.stdout + p0.stderr)
            report_data = json.loads(rep_ok.read_text(encoding="utf-8"))
            self.assertIs(False, report_data["harmony_device_verified"])
            self.assertIn("NOT verified", report_data["harmony_verification_caveat"])

            # Exit 1 on mutated repo
            p1 = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(runner),
                    "--tier",
                    "1",
                    "--env",
                    "repo-static",
                    "--repo-root",
                    str(mut_repo),
                    "--case-id",
                    "T1-F07-01",
                ],
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(1, p1.returncode, p1.stdout + p1.stderr)
            self.assertIn("T1-F07-01", p1.stdout)

            # Exit 1 when --strict + --env windows has missing --build-dir
            p_strict = subprocess.run(
                [
                    sys.executable,
                    "-B",
                    str(runner),
                    "--tier",
                    "1",
                    "--env",
                    "windows",
                    "--strict",
                    "--repo-root",
                    str(valid_repo),
                    "--build-dir",
                    str(base / "does_not_exist"),
                ],
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(1, p_strict.returncode, p_strict.stdout + p_strict.stderr)

            # Exit 2 on invalid CLI arguments
            for bad_args in (
                ["--tier", "99"],
                ["--env", "bogus"],
                ["--feature", "F99"],
                ["--repo-root", str(base / "missing_repo")],
            ):
                p2 = subprocess.run(
                    [sys.executable, "-B", str(runner), *bad_args],
                    capture_output=True,
                    text=True,
                    timeout=20,
                )
                self.assertEqual(2, p2.returncode, f"Expected exit 2 for {bad_args}, got {p2.returncode}")

    def test_remote_ssh_macos_path_and_repo_dir_injection(self) -> None:
        target_arm = remote_ssh.DEFAULT_REMOTE_TARGETS["macos-arm64"]
        cmd_arm = remote_ssh.build_remote_shell_command(
            target=target_arm,
            tiers="1,2",
            strict=True,
            remote_repo_dir="~/src/JanusPic",
        )
        self.assertIn("$HOME/homebrew/bin:$HOME/homebrew/opt/libarchive/bin:$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin", cmd_arm)
        self.assertIn('JANUS_QT_ROOT="$HOME/Qt/6.10.1/macos"', cmd_arm)
        self.assertIn('QT_ROOT_DIR="$HOME/Qt/6.10.1/macos"', cmd_arm)
        self.assertIn('OPENSSL_ROOT_DIR="$HOME/janus-deps"', cmd_arm)
        self.assertIn('cd "$HOME"/src/JanusPic', cmd_arm)
        self.assertIn("--strict", cmd_arm)

        target_x64 = remote_ssh.DEFAULT_REMOTE_TARGETS["macos-x64"]
        cmd_x64 = remote_ssh.build_remote_shell_command(target=target_x64, tiers="1", strict=False)
        self.assertIn("$HOME/janus-deps/bin:$HOME/.ashterm-tools/bin", cmd_x64)
        self.assertIn('QT_ROOT_DIR="$HOME/Qt/6.10.1/macos"', cmd_x64)
        self.assertIn('cd "$HOME"/Code/JanusPic', cmd_x64)

        target_wsl = remote_ssh.DEFAULT_REMOTE_TARGETS["linux"]
        cmd_wsl = remote_ssh.build_remote_shell_command(target=target_wsl, tiers="1", strict=False)
        self.assertIn("$HOME/.ashterm-tools/bin:$HOME/.local/bin", cmd_wsl)
        self.assertIn("/mnt/*", cmd_wsl)
        self.assertIn('JANUS_QT_ROOT="$HOME/Qt/6.10.1/gcc_64"', cmd_wsl)
        self.assertIn('QT_ROOT_DIR="$HOME/Qt/6.10.1/gcc_64"', cmd_wsl)
        self.assertIn('cd "$HOME"/Code/JanusPic', cmd_wsl)

    def test_thirdparty_negative_configure_dispatches_per_platform(self) -> None:
        specs = {c.case_id: c for c in build_registry()}
        spec = specs["T2-F02-02"]
        calls: list = []

        def _fake_neg(ctx, s, extra_args, expect_success=False, expected_err_substr=""):
            calls.append((ctx.host_env, extra_args, expect_success, expected_err_substr))
            return CaseResult(
                case_id=s.case_id,
                tier=s.tier,
                feature_id=s.feature_id,
                title=s.title,
                env_scope=ctx.target_env,
                channel=s.channel,
                status=TestStatus.PASS,
                message="ok",
                duration_ms=1.0,
            )

        with mock.patch.object(checks_runtime, "check_t2_cmake_negative_configure", side_effect=_fake_neg):
            checks_runtime.check_t2_thirdparty_negative_configure(
                RunContext(REPO_ROOT, None, "windows", "windows", True, REPO_ROOT), spec
            )
            checks_runtime.check_t2_thirdparty_negative_configure(
                RunContext(REPO_ROOT, None, "linux", "linux", True, REPO_ROOT), spec
            )
        self.assertEqual("windows", calls[0][0])
        self.assertIn("-DJANUS_3RDPARTY_DIR=/nonexistent", calls[0][1])
        self.assertEqual("linux", calls[1][0])
        self.assertIn("-DJANUS_THIRDPARTY_MODE=INVALID_MODE", calls[1][1])

    def test_linux_rpath_inspection_verifies_staged_deb_and_flags_staged_leak(self) -> None:
        specs = {c.case_id: c for c in build_registry()}
        spec = specs["T1-F01-05"]
        with tempfile.TemporaryDirectory(prefix="janus-rpath-unit-") as td:
            base = Path(td)
            root = fixtures.create_synthetic_repo(base / "repo", variant="valid")
            bdir = root / "build" / "linux-x64-release"
            (bdir / "bin").mkdir(parents=True, exist_ok=True)
            (bdir / "bin" / "JanusPic").write_bytes(b"\x7fELF")
            (root / "packaging" / "linux").mkdir(parents=True, exist_ok=True)
            (root / "packaging" / "linux" / "build-deb.sh").write_text("#!/usr/bin/env bash\n", encoding="utf-8")
            dist_dir = root / "dist"
            dist_dir.mkdir(parents=True, exist_ok=True)
            deb_file = dist_dir / "JanusPic-2.0.0-linux-amd64.deb"
            deb_file.write_bytes(b"deb")
            os.utime(deb_file, (os.stat(bdir / "bin" / "JanusPic").st_mtime + 10,) * 2)

            staged_readelf_out = " 0x000000000000001d (RUNPATH) Library runpath: [$ORIGIN]\n"

            def _fake_which(name: str):
                if name in ("readelf", "dpkg-deb"):
                    return f"/usr/bin/{name}"
                return None

            def _fake_run(cmd, **kwargs):
                if cmd[0].endswith("readelf"):
                    p = Path(cmd[2])
                    if "build" in p.parts:
                        return subprocess.CompletedProcess(
                            cmd, 0, stdout="Library runpath: [$ORIGIN:/home/dev/Qt/6.10.1/gcc_64/lib]\n", stderr=""
                        )
                    return subprocess.CompletedProcess(cmd, 0, stdout=staged_readelf_out, stderr="")
                if cmd[0].endswith("dpkg-deb") and cmd[1] == "-x":
                    ext = Path(cmd[3])
                    lib_dir = ext / "usr" / "lib" / "januspic"
                    lib_dir.mkdir(parents=True, exist_ok=True)
                    (lib_dir / "JanusPic").write_bytes(b"\x7fELF")
                    (lib_dir / "libjanus-core.so").write_bytes(b"\x7fELF")
                    return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")
                return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="unexpected")

            ctx = RunContext(root, bdir, "linux", "linux", True, root)
            with (
                mock.patch.object(checks_runtime.shutil, "which", side_effect=_fake_which),
                mock.patch.object(checks_runtime.subprocess, "run", side_effect=_fake_run),
            ):
                res_ok = checks_runtime.check_f01_rpath_inspection(ctx, spec)
                self.assertEqual(TestStatus.PASS, res_ok.status, res_ok.message)

                staged_readelf_out = "Library runpath: [$ORIGIN:/home/dev/Qt/6.10.1/gcc_64/lib]\n"
                res_bad = checks_runtime.check_f01_rpath_inspection(ctx, spec)
                self.assertEqual(TestStatus.FAIL, res_bad.status)
                self.assertIn("leaks host path", res_bad.message)

    def test_otool_leak_detector_skips_header_and_flags_real_leaks(self) -> None:
        clean_out = (
            "/Users/cbzw033/Code/JanusPic/build/macos-arm64-release/bin/JanusPic:\n"
            "\t@rpath/libjanus-ui.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
            "\t/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit (compatibility version 45.0.0, current version 2685.0.0)\n"
            "\t/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1356.0.0)\n"
        )
        self.assertEqual([], checks_runtime.find_otool_dependency_leaks(clean_out))

        fat_clean = (
            "/Users/dev/JanusPic (architecture x86_64):\n"
            "\t@rpath/libjanus-core.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
            "/Users/dev/JanusPic (architecture arm64):\n"
            "\t@rpath/libjanus-core.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
        )
        self.assertEqual([], checks_runtime.find_otool_dependency_leaks(fat_clean))

        leaking_out = (
            "/Users/dev/JanusPic:\n"
            "\t@rpath/libjanus-ui.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
            "\t/opt/homebrew/opt/libheif/lib/libheif.1.dylib (compatibility version 1.0.0, current version 1.21.0)\n"
            "\t/Users/dev/build/libjanus-core.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
        )
        leaks = checks_runtime.find_otool_dependency_leaks(leaking_out)
        self.assertEqual(2, len(leaks))
        self.assertIn("/opt/homebrew/", leaks[0])
        self.assertIn("/Users/dev/build/libjanus-core.dylib", leaks[1])

    def test_thirdparty_flags_in_build_reads_ninja_and_vcxproj_defines(self) -> None:
        specs = {c.case_id: c for c in build_registry()}
        spec = specs["T1-F02-04"]
        with tempfile.TemporaryDirectory(prefix="janus-tp-bdir-") as td:
            base = Path(td)
            root = fixtures.create_synthetic_repo(base / "repo", variant="valid")

            # 1. Ninja build tree (POSIX): JANUS_HAS_* in build.ninja, not in CMakeCache.txt
            bdir_ninja = base / "ninja-rel"
            bdir_ninja.mkdir(parents=True)
            (bdir_ninja / "CMakeCache.txt").write_text("JANUS_ENABLE_THIRDPARTY:BOOL=ON\n", encoding="utf-8")
            (bdir_ninja / "build.ninja").write_text(
                "build core/CMakeFiles/janus-core.dir/src/CoreContext.cpp.o: CXX_COMPILER__janus-core\n"
                "  DEFINES = -DJANUS_CORE_BUILD -DJANUS_HAS_TIFF=1 -DJANUS_HAS_LIBRAW=1 "
                "-DJANUS_HAS_LIBHEIF=1 -DJANUS_HAS_LIBJXL=1 -DJANUS_HAS_LIBARCHIVE=1 "
                "-DJANUS_HAS_LIBEXIF=1 -DJANUS_SVG_HAS_ZLIB=1\n"
                "build base/CMakeFiles/janus-base.dir/src/Logger.cpp.o: CXX_COMPILER__janus-base\n"
                "  DEFINES = -DJANUS_BASE_BUILD\n",
                encoding="utf-8",
            )
            ctx_ninja = RunContext(root, bdir_ninja, "linux", "linux", True, root)
            res_ok = checks_runtime.check_f02_thirdparty_flags_in_build(ctx_ninja, spec)
            self.assertEqual(TestStatus.PASS, res_ok.status, res_ok.message)

            # Missing LIBHEIF must still fail accurately
            (bdir_ninja / "build.ninja").write_text(
                "build core/CMakeFiles/janus-core.dir/src/CoreContext.cpp.o: CXX_COMPILER__janus-core\n"
                "  DEFINES = -DJANUS_CORE_BUILD -DJANUS_HAS_TIFF=1 -DJANUS_HAS_LIBRAW=1 "
                "-DJANUS_HAS_LIBJXL=1 -DJANUS_HAS_LIBARCHIVE=1 -DJANUS_HAS_LIBEXIF=1 -DJANUS_SVG_HAS_ZLIB=1\n",
                encoding="utf-8",
            )
            res_miss = checks_runtime.check_f02_thirdparty_flags_in_build(ctx_ninja, spec)
            self.assertEqual(TestStatus.FAIL, res_miss.status)
            self.assertIn("JANUS_HAS_LIBHEIF", res_miss.message)
            self.assertNotIn("JANUS_HAS_TIFF", res_miss.message)

            # Breakpad enabled in janus-base on POSIX must fail
            (bdir_ninja / "build.ninja").write_text(
                "build core/CMakeFiles/janus-core.dir/src/CoreContext.cpp.o: CXX_COMPILER__janus-core\n"
                "  DEFINES = -DJANUS_HAS_TIFF=1 -DJANUS_HAS_LIBRAW=1 -DJANUS_HAS_LIBHEIF=1 "
                "-DJANUS_HAS_LIBJXL=1 -DJANUS_HAS_LIBARCHIVE=1 -DJANUS_HAS_LIBEXIF=1 -DJANUS_SVG_HAS_ZLIB=1\n"
                "build base/CMakeFiles/janus-base.dir/src/CrashHandler.cpp.o: CXX_COMPILER__janus-base\n"
                "  DEFINES = -DJANUS_HAS_BREAKPAD=1\n",
                encoding="utf-8",
            )
            res_brk = checks_runtime.check_f02_thirdparty_flags_in_build(ctx_ninja, spec)
            self.assertEqual(TestStatus.FAIL, res_brk.status)
            self.assertIn("JANUS_HAS_BREAKPAD", res_brk.message)

            # 2. Visual Studio multi-config build tree (Windows)
            bdir_vs = base / "vs-rel"
            (bdir_vs / "core").mkdir(parents=True)
            (bdir_vs / "bin" / "Release").mkdir(parents=True)
            (bdir_vs / "CMakeCache.txt").write_text(
                "CMAKE_GENERATOR:STRING=Visual Studio 17 2022\nJANUS_ENABLE_THIRDPARTY:BOOL=ON\n",
                encoding="utf-8",
            )
            (bdir_vs / "core" / "janus-core.vcxproj").write_text(
                "<Project><ItemDefinitionGroup><ClCompile>"
                '<PreprocessorDefinitions>JANUS_SVG_HAS_ZLIB=1;JANUS_HAS_TIFF=1;JANUS_HAS_LIBRAW=1;'
                'JANUS_HAS_LIBHEIF=1;JANUS_HAS_LIBJXL=1;JANUS_HAS_LIBARCHIVE=1;JANUS_HAS_LIBEXIF=1;'
                'CMAKE_INTDIR="Release"</PreprocessorDefinitions>'
                "</ClCompile></ItemDefinitionGroup></Project>\n",
                encoding="utf-8",
            )
            ctx_vs = RunContext(root, bdir_vs, "windows", "windows", True, root)
            res_vs = checks_runtime.check_f02_thirdparty_flags_in_build(ctx_vs, spec)
            self.assertEqual(TestStatus.PASS, res_vs.status, res_vs.message)

    def test_cmake_negative_configure_propagates_qt_root_dir_when_unset(self) -> None:
        specs = {c.case_id: c for c in build_registry()}
        with tempfile.TemporaryDirectory(prefix="janus-qt-env-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            ctx = RunContext(root, None, "macos-arm64", "macos-arm64", True, root)
            seen_envs: list = []

            def _fake_run(cmd, **kwargs):
                seen_envs.append(dict(kwargs.get("env", {})))
                return subprocess.CompletedProcess(cmd, 0, stdout="ok", stderr="")

            with (
                mock.patch.object(checks_runtime, "find_cmake_bin", return_value="cmake"),
                mock.patch.dict(os.environ, {"JANUS_QT_ROOT": "/Users/dev/Qt/6.10.1/macos", "QT_ROOT_DIR": ""}, clear=False),
                mock.patch.object(checks_runtime.subprocess, "run", side_effect=_fake_run),
            ):
                os.environ.pop("QT_ROOT_DIR", None)
                res_ok = checks_runtime.check_t2_cmake_negative_configure(
                    ctx, specs["T2-F01-03"], ("-DJANUS_ENABLE_QRHI_WIDGET=OFF",), expect_success=True
                )
                self.assertEqual(TestStatus.PASS, res_ok.status, res_ok.message)
                self.assertEqual("/Users/dev/Qt/6.10.1/macos", seen_envs[-1].get("QT_ROOT_DIR"))

                # Explicit -DJANUS_QT_ROOT= must NOT force QT_ROOT_DIR override
                checks_runtime.check_t2_cmake_negative_configure(
                    ctx, specs["T2-F01-02"], ("-DJANUS_QT_ROOT=/nonexistent/qt",), expect_success=False
                )
                self.assertNotIn("QT_ROOT_DIR", seen_envs[-1])

    def test_orphan_kill_sla_rejects_slow_child_and_accepts_fast_child(self) -> None:
        env = os.environ.copy()
        # Slow child ignores stdin EOF and sleeps 800ms -> MUST fail 500ms SLA
        slow_cmd = [sys.executable, "-c", "import time; time.sleep(0.8)"]
        ok_slow, elapsed_slow, msg_slow = checks_runtime.measure_orphan_kill_sla(slow_cmd, env, sla_ms=500.0)
        self.assertFalse(ok_slow, f"Slow child unexpectedly passed SLA: {msg_slow}")
        self.assertGreaterEqual(elapsed_slow, 450.0)

        # Fast child exits immediately when parent's stdin pipe closes -> MUST pass <500ms SLA
        fast_cmd = [sys.executable, "-c", "import sys; sys.stdin.read()"]
        ok_fast, elapsed_fast, msg_fast = checks_runtime.measure_orphan_kill_sla(fast_cmd, env, sla_ms=500.0)
        self.assertTrue(ok_fast, f"Fast child failed SLA: {msg_fast}")
        self.assertLess(elapsed_fast, 500.0)

    def test_runtime_checks_fail_when_target_scripts_or_ort_missing(self) -> None:
        specs = {c.case_id: c for c in build_registry()}
        with tempfile.TemporaryDirectory(prefix="janus-no-scripts-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            (root / "scripts" / "verify-release.py").unlink()
            (root / "scripts" / "make-plugin-market.py").unlink()
            ctx = RunContext(root, None, "windows", "windows", True, root)
            r_rel = checks_runtime.check_f15_release_bundle_positive(ctx, specs["T1-F15-03"])
            self.assertEqual(TestStatus.FAIL, r_rel.status)
            self.assertIn("verify-release.py", r_rel.message)
            r_mkt = checks_runtime.check_f11_market_signing_positive(ctx, specs["T1-F11-04"])
            self.assertEqual(TestStatus.FAIL, r_mkt.status)
            self.assertIn("make-plugin-market.py", r_mkt.message)

        # probe_ai_worker_normal must FAIL (never pass on dummy bytes) when ORT is absent
        with tempfile.TemporaryDirectory(prefix="janus-no-ort-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            bdir = root / "build" / "ci-vs-x64" / "bin" / "Release"
            bdir.mkdir(parents=True, exist_ok=True)
            (bdir / "JanusAiWorker.exe").write_bytes(b"stub")
            ctx = RunContext(root, root / "build" / "ci-vs-x64", "windows", "windows", True, root)
            with mock.patch.dict(os.environ, {"JANUS_ORT_RUNTIME_PATH": "", "JANUS_AI_SMOKE_ASSETS": ""}, clear=False):
                r_ai = checks_runtime.probe_ai_worker_normal(ctx, specs["T1-F10-05"])
                self.assertEqual(TestStatus.FAIL, r_ai.status)
                self.assertIn("ONNX Runtime", r_ai.message)

    def test_remote_gate_errors_and_strict_per_tier_enforced_all_envs(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-rem-err-") as td:
            root = fixtures.create_synthetic_repo(Path(td), variant="valid")
            fake_rep = {
                "schema": 1,
                "env": "linux",
                "remote_returncode": 1,
                "gateErrors": ["--strict requires >=1 executed case in Tier 3"],
                "cases": [],
            }
            with mock.patch.object(run_e2e, "detect_host_env", return_value="windows"):
                with mock.patch.object(remote_ssh, "dispatch_remote_run", return_value=fake_rep):
                    rc, report = run_e2e.run_suite(
                        tiers=[1],
                        target_env="linux",
                        repo_root=root,
                        build_dir=None,
                        strict=True,
                        remote_repo_dir=None,
                        feature=None,
                        case_id=None,
                    )
                    self.assertEqual(1, rc)
                    self.assertTrue(any("Tier 3" in e for e in report["gateErrors"]))

    def test_remote_build_dir_raw_string_preserved_from_windows_host(self) -> None:
        with tempfile.TemporaryDirectory(prefix="janus-rem-bdir-") as td:
            base = Path(td)
            root = fixtures.create_synthetic_repo(base / "repo", variant="valid")
            captured_calls: list = []

            def _fake_dispatch(**kwargs):
                captured_calls.append(kwargs)
                return {
                    "schema": 1,
                    "env": kwargs["env_name"],
                    "remote_returncode": 0,
                    "gateErrors": [],
                    "cases": [
                        {
                            "case_id": "T1-F01-04",
                            "tier": 1,
                            "feature_id": "F01",
                            "title": "CLI smoke",
                            "env_scope": kwargs["env_name"],
                            "channel": "cli",
                            "status": "PASS",
                            "message": "ok",
                            "duration_ms": 1.0,
                            "details": {},
                        }
                    ],
                }

            with (
                mock.patch.object(run_e2e, "detect_host_env", return_value="windows"),
                mock.patch.object(remote_ssh, "dispatch_remote_run", side_effect=_fake_dispatch),
            ):
                rep_json = base / "remote_rep.json"
                posix_abs = "/Users/zhongshiqiu/Code/JanusPic/build/macos-x64-release"
                rc1 = run_e2e.main(
                    [
                        "--tier",
                        "1",
                        "--env",
                        "macos-x64",
                        "--repo-root",
                        str(root),
                        "--build-dir",
                        posix_abs,
                        "--case-id",
                        "T1-F01-04",
                        "--report-json",
                        str(rep_json),
                    ]
                )
                self.assertEqual(0, rc1)
                self.assertEqual(posix_abs, captured_calls[-1]["build_dir"])
                rep_data = json.loads(rep_json.read_text(encoding="utf-8"))
                self.assertEqual(posix_abs, rep_data["buildDir"])

                rel_bdir = "build/linux-x64-release"
                rc2 = run_e2e.main(
                    [
                        "--tier",
                        "1",
                        "--env",
                        "linux",
                        "--repo-root",
                        str(root),
                        "--build-dir",
                        rel_bdir,
                        "--case-id",
                        "T1-F01-04",
                    ]
                )
                self.assertEqual(0, rc2)
                self.assertEqual(rel_bdir, captured_calls[-1]["build_dir"])

                # In --env all, remote targets receive build_dir=None while local ctx resolves local build dir
                captured_calls.clear()
                local_bdir = base / "local_win_build"
                local_bdir.mkdir()
                rc3, rep_all = run_e2e.run_suite(
                    tiers=[1],
                    target_env="all",
                    repo_root=root,
                    build_dir=str(local_bdir),
                    strict=False,
                    remote_repo_dir=None,
                    feature=None,
                    case_id="T1-F01-01",
                )
                self.assertEqual(0, rc3)
                self.assertEqual(str(local_bdir.resolve()), rep_all["buildDir"])
                self.assertTrue(captured_calls)
                self.assertTrue(all(call["build_dir"] is None for call in captured_calls))

    def test_live_local_binaries_cli_and_ai_worker_gate_if_present(self) -> None:
        for bname in ("ci-vs-x64", "vs-x64"):
            bdir = REPO_ROOT / "build" / bname
            if not bdir.is_dir():
                continue
            ctx = RunContext(REPO_ROOT, bdir, "windows", "windows", False, REPO_ROOT)
            janus = checks_runtime.find_binary(ctx, "JanusPic")
            worker = checks_runtime.find_binary(ctx, "JanusAiWorker")
            if janus is not None:
                spec_cli = [c for c in build_registry() if c.case_id == "T1-F01-04"][0]
                res_cli = checks_runtime.check_f01_build_and_cli_smoke(ctx, spec_cli)
                self.assertEqual(TestStatus.PASS, res_cli.status, res_cli.message)
            if worker is not None:
                spec_w = [c for c in build_registry() if c.case_id == "T2-F10-01"][0]
                res_w = checks_runtime.probe_ai_worker_no_go_gate(ctx, spec_w)
                self.assertEqual(TestStatus.PASS, res_w.status, res_w.message)
            break

    def test_ca_cert_has_clock_skew_tolerance(self) -> None:
        openssl_bin = fixtures.find_openssl_cli()
        if openssl_bin is None:
            self.skipTest("OpenSSL CLI unavailable")
        with tempfile.TemporaryDirectory(prefix="janus-ca-skew-") as td:
            tdir = Path(td)
            cert, _, _ = fixtures.create_test_ca_and_signer(tdir)
            ca_cert = tdir / "ca_cert.pem"
            import time as _time
            past_ts = str(int(_time.time()) - 120)
            proc = subprocess.run(
                [str(openssl_bin), "verify", "-attime", past_ts, "-CAfile", str(ca_cert), str(cert)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                check=False,
                timeout=15,
            )
            self.assertEqual(0, proc.returncode, proc.stdout + proc.stderr)

    def test_registry_regex_scopes_t2_f07_05_and_t3_12(self) -> None:
        import re as _re

        specs = {c.case_id: c for c in build_registry()}
        cases = (
            (
                "T2-F07-05",
                "windows",
                ("MainWindowUrlOpen", "AppLauncherE2E"),
                ("MainWindowThumb", "MainWindowChrome", "MainWindowRhiCanvasD3D11"),
            ),
            (
                "T3-12",
                "windows",
                ("OcrEngine", "TableOcr", "AiWorker", "AiWorkerClient", "AiModelStore"),
                ("AiModelsDialog", "AiPerfImageIo", "AiInpaintSessionProfile", "AiUpscalePostprocess"),
            ),
        )
        for cid, env_name, must_match, must_not_match in cases:
            captured_calls: list = []

            def _fake_ctest(ctx, spec, regex=None, label=None, extra_env=None, timeout_sec=180):
                captured_calls.append(regex)
                return CaseResult(
                    case_id=spec.case_id,
                    tier=spec.tier,
                    feature_id=spec.feature_id,
                    title=spec.title,
                    env_scope=ctx.target_env,
                    channel=spec.channel,
                    status=TestStatus.PASS,
                    message="ok",
                )

            with mock.patch.object(checks_runtime, "run_ctest_case", side_effect=_fake_ctest):
                ctx = RunContext(REPO_ROOT, None, env_name, env_name, True, REPO_ROOT)
                specs[cid].check_fn(ctx, specs[cid])

            self.assertEqual(1, len(captured_calls), cid)
            regex = captured_calls[0]
            self.assertIsNotNone(regex, cid)
            pat = _re.compile(regex)
            for expected in must_match:
                self.assertIsNotNone(pat.search(expected), f"{cid}: {expected}")
            for excluded in must_not_match:
                self.assertIsNone(pat.search(excluded), f"{cid}: {excluded}")


if __name__ == "__main__":
    unittest.main()
