"""Regression checks for AI ONNX test fixtures, ci-windows.ps1, and nightly CI."""

from pathlib import Path
import re
import shutil
import subprocess
import sys
import unittest


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
GENERATOR = REPOSITORY_ROOT / "scripts" / "generate-ai-test-fixtures.py"
FIXTURES_DIR = REPOSITORY_ROOT / "tests" / "fixtures" / "ai"
CI_SCRIPT = REPOSITORY_ROOT / "scripts" / "ci-windows.ps1"
NIGHTLY_WORKFLOW = REPOSITORY_ROOT / ".github" / "workflows" / "nightly.yml"


class AiFixturesTests(unittest.TestCase):
    def test_generator_check_mode_passes_and_fixtures_stay_tiny(self):
        result = subprocess.run(
            [sys.executable, "-B", str(GENERATOR), "--check"],
            cwd=REPOSITORY_ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        expected_files = [
            "tiny-modnet.onnx",
            "tiny-realesr-x4.onnx",
            "tiny-lama.onnx",
            "tiny-ocr-det.onnx",
            "tiny-ocr-rec.onnx",
        ]
        total = 0
        for name in expected_files:
            path = FIXTURES_DIR / name
            self.assertTrue(path.is_file(), f"Missing fixture: {path}")
            size = path.stat().st_size
            self.assertGreater(size, 0)
            self.assertLess(size, 1024, f"Fixture {name} exceeds 1 KB: {size}")
            total += size
        self.assertLess(total, 10 * 1024)


class NightlyWorkflowTests(unittest.TestCase):
    def test_nightly_workflow_structure_and_targets(self):
        self.assertTrue(NIGHTLY_WORKFLOW.is_file())
        content = NIGHTLY_WORKFLOW.read_text(encoding="utf-8")
        self.assertIn("schedule:", content)
        self.assertIn("workflow_dispatch:", content)
        self.assertIn("runs-on: [self-hosted, Windows, X64, januspic-release]", content)
        self.assertIn("preflight:", content)
        self.assertIn("windows-full-thirdparty:", content)
        self.assertIn("needs: preflight", content)
        self.assertIn("check-dependencies.py", content)
        self.assertIn("unittest discover -s scripts/tests", content)
        self.assertIn("-Preset vs-x64", content)
        self.assertIn("-RequireArchive", content)
        self.assertIn("-EnableJxlGate", content)
        self.assertIn("-RequireOrtFixtureTests", content)
        self.assertIn("-Configuration Release", content)
        self.assertIn("-Configuration Debug", content)
        self.assertIn("test-windows-executable-resources.ps1", content)
        self.assertIn("test-installer-lifecycle-helpers.ps1", content)
        self.assertIn("collect-coverage.ps1 -BuildDir build/vs-x64", content)
        self.assertIn("build/vs-x64/coverage/cobertura.xml", content)
        self.assertIn("build/vs-x64/build-*.log", content)
        self.assertIn("build/vs-x64/ctest-*.xml", content)
        self.assertIn("summarize-ci.ps1", content)
        self.assertNotIn("JANUS_ENABLE_THIRDPARTY=OFF", content)


class CiWindowsScriptTests(unittest.TestCase):
    def test_ci_windows_preserves_lf_and_ci_vs_x64_default(self):
        raw = CI_SCRIPT.read_bytes()
        self.assertEqual(raw.count(b"\r\n"), 0, "scripts/ci-windows.ps1 must stay LF")
        text = raw.decode("utf-8")
        self.assertRegex(
            text,
            r"\[ValidateSet\('ci-vs-x64',\s*'vs-x64'\)\]\[string\]\$Preset\s*=\s*'ci-vs-x64'",
        )
        for param in (
            "$ThirdPartyDir",
            "$RequireArchive",
            "$EnableJxlGate",
            "$RequireOrtFixtureTests",
        ):
            self.assertIn(param, text)
        self.assertIn('Join-Path $repositoryRoot "build/$Preset"', text)

    @unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 is unavailable on this runner")
    def test_ci_windows_parses_without_powershell_syntax_errors(self):
        ps_command = (
            "$tokens = $null; $errors = $null; "
            f"$ast = [System.Management.Automation.Language.Parser]::ParseFile('{CI_SCRIPT.as_posix()}', [ref]$tokens, [ref]$errors); "
            "if ($errors.Count -gt 0) { throw ($errors -join '; ') }; "
            "$defaults = @{}; "
            "foreach ($p in $ast.ParamBlock.Parameters) { "
            "  if ($p.DefaultValue) { $defaults[$p.Name.VariablePath.UserPath] = $p.DefaultValue.Extent.Text } "
            "}; "
            "if ($defaults['Preset'] -ne \"'ci-vs-x64'\") { throw ('Unexpected Preset default: ' + $defaults['Preset']) }"
        )
        result = subprocess.run(
            [shutil.which("pwsh"), "-NoProfile", "-NonInteractive", "-Command", ps_command],
            cwd=REPOSITORY_ROOT,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
