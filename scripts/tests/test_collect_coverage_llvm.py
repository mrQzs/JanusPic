"""Unit tests for scripts/collect-coverage-llvm.py."""

import contextlib
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import xml.etree.ElementTree as ET


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
SCRIPT_PATH = REPOSITORY_ROOT / "scripts" / "collect-coverage-llvm.py"
SPEC = importlib.util.spec_from_file_location("collect_coverage_llvm", SCRIPT_PATH)
COVERAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(COVERAGE)


def make_export_payload(file_entries):
    return {
        "data": [
            {
                "files": [
                    {
                        "filename": filename,
                        "summary": {
                            "lines": {"count": lv, "covered": lc},
                            "branches": {"count": bv, "covered": bc},
                        },
                    }
                    for filename, lc, lv, bc, bv in file_entries
                ]
            }
        ],
        "type": "llvm.coverage.json.export",
        "version": "2.0.1",
    }


class CollectCoverageLlvmTests(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory(prefix="janus-llvm-cov-")
        self.addCleanup(self.temp_dir.cleanup)
        self.root = Path(self.temp_dir.name)
        self.repo = self.root / "repo"
        self.repo.mkdir()
        self.build_dir = self.repo / "build" / "linux-x64-debug"
        self.bin_dir = self.build_dir / "bin"
        self.bin_dir.mkdir(parents=True)

    def test_help_flag_exits_zero(self):
        result = subprocess.run(
            [sys.executable, "-B", str(SCRIPT_PATH), "--help"],
            cwd=REPOSITORY_ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
            check=False,
        )
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        self.assertIn("--llvm-cov", result.stdout)
        self.assertIn("--minimum-percent", result.stdout)

    def test_explicit_missing_tool_fails_closed(self):
        missing_cov = str(self.root / "nonexistent" / "llvm-cov")
        missing_prof = str(self.root / "nonexistent" / "llvm-profdata")

        with mock.patch.object(COVERAGE.shutil, "which", return_value=None):
            with self.assertRaises(FileNotFoundError):
                COVERAGE.find_llvm_tools(explicit_cov=missing_cov)
            with self.assertRaises(FileNotFoundError):
                COVERAGE.find_llvm_tools(explicit_profdata=missing_prof)

        code = COVERAGE.main(
            [
                "--root", str(self.repo),
                "--build-dir", str(self.build_dir),
                "--llvm-cov", missing_cov,
            ]
        )
        self.assertEqual(1, code)

    def test_missing_tools_skips_without_fabricating_output(self):
        out_dir = self.root / "cov-out"
        stdout_buf = io.StringIO()
        with mock.patch.object(COVERAGE.shutil, "which", return_value=None), \
                mock.patch.object(COVERAGE.sys, "platform", "linux"), \
                contextlib.redirect_stdout(stdout_buf):
            code = COVERAGE.collect_coverage(
                repo_root=self.repo,
                build_dir=self.build_dir,
                output_dir=out_dir,
            )
        self.assertEqual(0, code)
        self.assertIn("SKIP: llvm-profdata/llvm-cov is not installed", stdout_buf.getvalue())
        self.assertFalse((out_dir / "cobertura.xml").exists())
        self.assertFalse((out_dir / "coverage-summary.json").exists())

    def test_darwin_xcrun_fallback_discovers_tools(self):
        fake_bin = self.root / "xcode-bin"
        fake_bin.mkdir()
        prof_path = fake_bin / "llvm-profdata"
        cov_path = fake_bin / "llvm-cov"
        prof_path.write_text("stub", encoding="utf-8")
        cov_path.write_text("stub", encoding="utf-8")

        def fake_run(cmd, **_kwargs):
            tool = cmd[-1]
            if cmd[:2] == ["xcrun", "--find"] and tool in ("llvm-profdata", "llvm-cov"):
                return subprocess.CompletedProcess(cmd, 0, stdout=str(fake_bin / tool) + "\n", stderr="")
            return subprocess.CompletedProcess(cmd, 1, stdout="", stderr="not found")

        with mock.patch.object(COVERAGE.shutil, "which", return_value=None), \
                mock.patch.object(COVERAGE.sys, "platform", "darwin"), \
                mock.patch.object(COVERAGE.subprocess, "run", side_effect=fake_run):
            tools = COVERAGE.find_llvm_tools()

        self.assertTrue(tools["found"])
        self.assertEqual(str(prof_path.resolve()), tools["llvm_profdata"])
        self.assertEqual(str(cov_path.resolve()), tools["llvm_cov"])

    def test_aggregate_filters_non_production_and_groups_nine_modules(self):
        payload = make_export_payload([
            (str(self.repo / "base" / "src" / "Log.cpp"), 10, 20, 2, 4),
            (str(self.repo / "plugin-sdk" / "include" / "IPlugin.h"), 5, 10, 1, 2),
            (str(self.repo / "core" / "src" / "Doc.cpp"), 30, 40, 6, 8),
            (str(self.repo / "libs" / "imgkernel" / "src" / "Resample.cpp"), 15, 20, 3, 4),
            (str(self.repo / "libs" / "ai" / "src" / "Worker.cpp"), 12, 20, 1, 2),
            (str(self.repo / "ui-kit" / "src" / "Tokens.cpp"), 8, 10, 2, 4),
            (str(self.repo / "ui" / "src" / "Canvas.cpp"), 20, 40, 4, 8),
            (str(self.repo / "app" / "src" / "main.cpp"), 10, 20, 2, 4),
            (str(self.repo / "plugins" / "geometry" / "src" / "Geom.cpp"), 10, 20, 3, 4),
            # Must be excluded:
            (str(self.repo / "tests" / "CoreTest.cpp"), 100, 100, 20, 20),
            (str(self.repo / "build" / "moc_Canvas.cpp"), 50, 50, 0, 0),
            ("/usr/include/c++/13/vector", 90, 100, 10, 10),
        ])

        summary = COVERAGE.aggregate_llvm_export(payload, self.repo)
        self.assertEqual(120, summary["lines_covered"])
        self.assertEqual(200, summary["lines_valid"])
        self.assertEqual(60.0, summary["line_percent"])
        self.assertEqual(24, summary["branches_covered"])
        self.assertEqual(40, summary["branches_valid"])
        self.assertEqual(60.0, summary["branch_percent"])
        self.assertEqual(
            [
                "base", "plugin-sdk", "core", "libs/imgkernel",
                "libs/ai", "ui-kit", "ui", "app", "plugins",
            ],
            [m["name"] for m in summary["modules"]],
        )

        xml_path = self.root / "out" / "cobertura.xml"
        json_path = self.root / "out" / "coverage-summary.json"
        COVERAGE.write_cobertura_xml(summary, xml_path, self.repo)
        COVERAGE.write_summary_json(summary, json_path, 50.0)

        tree = ET.parse(xml_path)
        cov_el = tree.getroot()
        self.assertEqual("coverage", cov_el.tag)
        self.assertEqual("120", cov_el.attrib["lines-covered"])
        self.assertEqual("200", cov_el.attrib["lines-valid"])
        pkg_names = [pkg.attrib["name"] for pkg in cov_el.findall("./packages/package")]
        self.assertEqual(9, len(pkg_names))

        json_data = json.loads(json_path.read_text(encoding="utf-8"))
        self.assertEqual("llvm-cov", json_data["tool"])
        self.assertEqual(60.0, json_data["line_percent"])

    def test_unrounded_threshold_boundary(self):
        near_miss = {"lines_covered": 49999, "lines_valid": 100000}
        with self.assertRaisesRegex(RuntimeError, "below minimum threshold"):
            COVERAGE.assert_coverage_threshold(near_miss, 50.0)

        exact_pass = {"lines_covered": 50000, "lines_valid": 100000}
        COVERAGE.assert_coverage_threshold(exact_pass, 50.0)

    def test_rejects_zero_valid_lines_and_negative_covered_lines(self):
        empty_payload = make_export_payload([
            (str(self.repo / "tests" / "OnlyTests.cpp"), 10, 10, 0, 0),
        ])
        with self.assertRaisesRegex(ValueError, "zero valid lines"):
            COVERAGE.aggregate_llvm_export(empty_payload, self.repo)

        negative_payload = make_export_payload([
            (str(self.repo / "core" / "src" / "Bad.cpp"), -1, 10, 0, 0),
        ])
        with self.assertRaisesRegex(ValueError, "negative lines-covered"):
            COVERAGE.aggregate_llvm_export(negative_payload, self.repo)

    def test_stale_outputs_removed_before_ctest(self):
        fake_tools = self.root / "tools"
        fake_tools.mkdir()
        prof_tool = fake_tools / "llvm-profdata"
        cov_tool = fake_tools / "llvm-cov"
        prof_tool.write_text("stub", encoding="utf-8")
        cov_tool.write_text("stub", encoding="utf-8")

        out_dir = self.root / "stale-out"
        out_dir.mkdir()
        stale_xml = out_dir / "cobertura.xml"
        stale_json = out_dir / "coverage-summary.json"
        stale_profdata = out_dir / "merged.profdata"
        stale_xml.write_text("<coverage/>", encoding="utf-8")
        stale_json.write_text("{}", encoding="utf-8")
        stale_profdata.write_text("old", encoding="utf-8")

        def fail_ctest(cmd, **_kwargs):
            # Verify stale artifacts were already purged before running ctest.
            self.assertFalse(stale_xml.exists())
            self.assertFalse(stale_json.exists())
            self.assertFalse(stale_profdata.exists())
            return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

        with mock.patch.object(COVERAGE.subprocess, "run", side_effect=fail_ctest):
            with self.assertRaisesRegex(RuntimeError, "No .profraw files generated"):
                COVERAGE.collect_coverage(
                    repo_root=self.repo,
                    build_dir=self.build_dir,
                    output_dir=out_dir,
                    explicit_profdata=str(prof_tool),
                    explicit_cov=str(cov_tool),
                )
        self.assertFalse(stale_xml.exists())
        self.assertFalse(stale_json.exists())

    def test_end_to_end_mocked_run_filters_uninstrumented_objects(self):
        fake_tools = self.root / "tools"
        fake_tools.mkdir()
        prof_tool = fake_tools / "llvm-profdata"
        cov_tool = fake_tools / "llvm-cov"
        prof_tool.write_text("stub", encoding="utf-8")
        cov_tool.write_text("stub", encoding="utf-8")

        good_lib = self.bin_dir / "libjanus-core.so"
        uninstrumented_lib = self.bin_dir / "libcustom-helper.so"
        good_lib.write_text("elf", encoding="utf-8")
        uninstrumented_lib.write_text("elf", encoding="utf-8")

        out_dir = self.root / "e2e-out"
        payload = make_export_payload([
            (str(self.repo / "core" / "src" / "Core.cpp"), 8, 10, 2, 4),
        ])
        seen_cmds = []

        def fake_run(cmd, env=None, **_kwargs):
            seen_cmds.append((cmd, env))
            exe_name = Path(cmd[0]).name
            if exe_name == "ctest":
                self.assertEqual("offscreen", env.get("QT_QPA_PLATFORM"))
                self.assertEqual("1", env.get("QT_FORCE_STDERR_LOGGING"))
                self.assertIn("-L", cmd)
                self.assertIn("CoreEngine", cmd)
                self.assertIn("-E", cmd)
                prof_file = Path(env["LLVM_PROFILE_FILE"].replace("%p", "1").replace("%m", "2"))
                prof_file.parent.mkdir(parents=True, exist_ok=True)
                prof_file.write_text("raw", encoding="utf-8")
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")
            if exe_name == "llvm-profdata":
                out_idx = cmd.index("-o") + 1
                Path(cmd[out_idx]).write_text("merged", encoding="utf-8")
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")
            if exe_name == "llvm-cov":
                joined = " ".join(cmd)
                if "libcustom-helper.so" in joined:
                    return subprocess.CompletedProcess(
                        cmd, 1, stdout="", stderr="error: Failed to load coverage: No coverage data found"
                    )
                return subprocess.CompletedProcess(cmd, 0, stdout=json.dumps(payload), stderr="")
            raise AssertionError(f"Unexpected command: {cmd}")

        stdout_buf = io.StringIO()
        with mock.patch.object(COVERAGE.subprocess, "run", side_effect=fake_run), \
                contextlib.redirect_stdout(stdout_buf):
            code = COVERAGE.collect_coverage(
                repo_root=self.repo,
                build_dir=self.build_dir,
                output_dir=out_dir,
                minimum_percent=50.0,
                explicit_profdata=str(prof_tool),
                explicit_cov=str(cov_tool),
                test_label="CoreEngine",
                test_exclude_regex="^Win32Only$",
            )

        self.assertEqual(0, code)
        self.assertTrue((out_dir / "cobertura.xml").is_file())
        self.assertTrue((out_dir / "coverage-summary.json").is_file())
        self.assertIn("Coverage summary: 80.00% lines (8/10), 50.00% branches", stdout_buf.getvalue())
        self.assertIn("Module core: 80.00%", stdout_buf.getvalue())


if __name__ == "__main__":
    unittest.main()
