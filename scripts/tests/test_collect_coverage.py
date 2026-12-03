from pathlib import Path
import shutil
import subprocess
import unittest


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
POWERSHELL_TEST = REPOSITORY_ROOT / "scripts" / "tests" / "test-collect-coverage.ps1"


@unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 is unavailable on this runner")
class CollectCoverageScriptTests(unittest.TestCase):
    def test_collect_coverage_script_and_cobertura_parser(self):
        result = subprocess.run(
            [
                shutil.which("pwsh"),
                "-NoProfile",
                "-NonInteractive",
                "-ExecutionPolicy",
                "Bypass",
                "-File",
                str(POWERSHELL_TEST),
            ],
            cwd=REPOSITORY_ROOT,
            text=True,
            encoding="utf-8",
            errors="replace",
            capture_output=True,
            timeout=30,
            check=False,
        )
        output = (result.stdout or "") + (result.stderr or "")
        self.assertEqual(result.returncode, 0, output)
        self.assertIn("PowerShell coverage helper tests passed", output)


if __name__ == "__main__":
    unittest.main()
