from pathlib import Path
import os
import shutil
import subprocess
import unittest


REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
POWERSHELL_TEST = REPOSITORY_ROOT / "scripts" / "tests" / "test-installer-lifecycle-helpers.ps1"


@unittest.skipUnless(shutil.which("pwsh"), "PowerShell 7 is unavailable on this runner")
class InstallerLifecycleHelperTests(unittest.TestCase):
    def setUp(self):
        self.environment = os.environ.copy()
        self.environment.pop("GITHUB_ACTIONS", None)
        self.environment.pop("RUNNER_ENVIRONMENT", None)

    def test_installer_rejects_non_hosted_runner_before_mutation(self):
        guarded_run = subprocess.run(
            [
                shutil.which("pwsh"),
                "-NoProfile",
                "-NonInteractive",
                "-File",
                str(REPOSITORY_ROOT / "scripts" / "test-installer-lifecycle.ps1"),
                "-SourceDir",
                str(REPOSITORY_ROOT),
            ],
            cwd=REPOSITORY_ROOT,
            env=self.environment,
            text=True,
            encoding="utf-8",
            errors="replace",
            capture_output=True,
            timeout=30,
            check=False,
        )
        guarded_output = (guarded_run.stdout or "") + (guarded_run.stderr or "")
        self.assertNotEqual(guarded_run.returncode, 0, guarded_output)
        self.assertIn("GitHub-hosted disposable runner", guarded_output)

    @unittest.skipUnless(os.name == "nt", "Windows junction semantics require Windows")
    def test_powershell_ast_and_windows_disposable_paths(self):
        result = subprocess.run(
            [shutil.which("pwsh"), "-NoProfile", "-NonInteractive", "-File", str(POWERSHELL_TEST)],
            cwd=REPOSITORY_ROOT,
            env=self.environment,
            text=True,
            encoding="utf-8",
            errors="replace",
            capture_output=True,
            timeout=30,
            check=False,
        )
        self.assertEqual(result.returncode, 0, (result.stdout or "") + (result.stderr or ""))
        self.assertIn("PowerShell lifecycle helper tests passed", result.stdout)


if __name__ == "__main__":
    unittest.main()
