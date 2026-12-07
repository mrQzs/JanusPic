"""Unit and static validation tests for HarmonyOS packaging, CI scripts, runtime-manifest, and workflows."""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
BUILD_HAP_SCRIPT = REPO_ROOT / "packaging" / "harmony" / "build-hap.sh"
SIGNING_EXAMPLE = REPO_ROOT / "packaging" / "harmony" / "signing-config.example.json5"
CI_OHOS_SCRIPT = REPO_ROOT / "scripts" / "ci-ohos.sh"
GITIGNORE_PATH = REPO_ROOT / ".gitignore"
RUNTIME_MANIFEST = REPO_ROOT / "licenses" / "multimedia" / "runtime-manifest.json"
WORKFLOW_DIR = REPO_ROOT / ".github" / "workflows"


def _parse_workflow_yaml(text: str) -> tuple[bool, list[str], dict[str, object]]:
    errors: list[str] = []
    top_keys: dict[str, str] = {}
    jobs: dict[str, dict[str, object]] = {}
    in_jobs = False
    jobs_indent = -1
    current_job: str | None = None
    current_job_indent = -1

    for lineno, raw in enumerate(text.splitlines(), start=1):
        if "\t" in raw[: len(raw) - len(raw.lstrip("\t "))]:
            errors.append(f"Line {lineno}: tab indentation forbidden")
            continue
        stripped = raw.strip()
        if not stripped or stripped.startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip(" "))
        if stripped.startswith("- "):
            continue
        if ":" not in stripped:
            if indent == 0:
                errors.append(f"Line {lineno}: unexpected top-level line: {stripped}")
            continue
        key, val = (p.strip() for p in stripped.split(":", 1))
        key = key.strip("'\"")
        if indent == 0:
            in_jobs = key == "jobs"
            jobs_indent = 0 if in_jobs else -1
            current_job = None
            top_keys[key] = val
        elif in_jobs:
            if current_job is None or indent <= current_job_indent:
                if indent > jobs_indent:
                    current_job = key
                    current_job_indent = indent
                    jobs[current_job] = {}
            elif indent > current_job_indent and current_job is not None:
                if key in ("runs-on", "needs"):
                    jobs[current_job][key] = val

    if not top_keys or "jobs" not in top_keys or not jobs:
        errors.append("Missing top-level jobs mapping")
    return len(errors) == 0, errors, {"top": top_keys, "jobs": jobs}


class HarmonyPackagingAndCiTests(unittest.TestCase):
    def test_shell_scripts_lf_shebang_flags_and_posix_syntax(self):
        for script in (BUILD_HAP_SCRIPT, CI_OHOS_SCRIPT):
            self.assertTrue(script.is_file(), f"Missing {script}")
            raw = script.read_bytes()
            self.assertEqual(raw.count(b"\r\n"), 0, f"{script.name} must use LF line endings")
            text = raw.decode("utf-8")
            self.assertTrue(text.startswith("#!/usr/bin/env bash\n"), f"{script.name} missing bash shebang")
            self.assertIn("harmony_device_verified: false", text)
            if not sys.platform.startswith("win") and shutil.which("bash"):
                proc = subprocess.run(
                    ["bash", "-n", str(script)],
                    capture_output=True, text=True, check=False, timeout=15,
                )
                self.assertEqual(proc.returncode, 0, proc.stderr)
                help_proc = subprocess.run(
                    ["bash", str(script), "--help"],
                    capture_output=True, text=True, check=False, timeout=15,
                )
                self.assertEqual(help_proc.returncode, 0, help_proc.stderr)

        hap_txt = BUILD_HAP_SCRIPT.read_text(encoding="utf-8")
        for flag in (
            "--build-dir", "--output-dir", "--version", "--arch",
            "--build-mode", "--product", "--sign-p12", "--sign-profile",
            "--sign-cert", "--allow-unsigned", "--allow-missing-qm", "--dry-run",
            "hvigorw", "hap-sign-tool.jar",
        ):
            self.assertIn(flag, hap_txt)

        ci_txt = CI_OHOS_SCRIPT.read_text(encoding="utf-8")
        for flag in (
            "--configuration", "--preset", "--arch", "--stage",
            "--ohos-ndk", "--qt-root", "--thirdparty", "--output-dir",
            "--allow-unsigned", "--static-only", "--allow-missing-sdk", "--require-ndk",
            "export-harmony-theme-tokens.py --check",
            "harmony-static",
        ):
            self.assertIn(flag, ci_txt)

    def test_build_hap_dry_run_and_signing_template_and_gitignore(self):
        self.assertTrue(SIGNING_EXAMPLE.is_file())
        tmpl = SIGNING_EXAMPLE.read_text(encoding="utf-8")
        self.assertIn("signingConfigs", tmpl)
        self.assertIn("${OHOS_SIGN_P12}", tmpl)

        gi = GITIGNORE_PATH.read_text(encoding="utf-8")
        for entry in (
            "harmony/.hvigor/",
            "harmony/entry/libs/",
            "harmony/entry/src/main/resources/rawfile/*.qm",
            "harmony/entry/src/main/resources/rawfile/plugins/",
            "harmony/entry/src/main/resources/rawfile/licenses/",
        ):
            self.assertIn(entry, gi)

        if not sys.platform.startswith("win") and shutil.which("bash"):
            with tempfile.TemporaryDirectory(prefix="janus-hap-dry-") as td:
                proc = subprocess.run(
                    ["bash", str(BUILD_HAP_SCRIPT), "--dry-run", "--output-dir", td],
                    cwd=str(REPO_ROOT),
                    capture_output=True, text=True, check=False, timeout=30,
                )
                self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
                self.assertIn("harmony_device_verified: false", proc.stdout)

    def test_runtime_manifest_ohos_and_workflows_harmony_jobs(self):
        data = json.loads(RUNTIME_MANIFEST.read_text(encoding="utf-8"))
        self.assertEqual(len(data["files"]), 7)
        self.assertEqual(len(data["platforms"]["darwin"]["fileHashes"]), 8)

        ohos = data["platforms"]["ohos"]
        self.assertEqual(ohos["arch"], "arm64-v8a")
        self.assertEqual(ohos["status"], "static-config-only")
        self.assertIs(ohos["harmonyDeviceVerified"], False)
        self.assertEqual(ohos["backend"], "ohos-avplayer")
        self.assertEqual(ohos["files"], [])

        ci_txt = (WORKFLOW_DIR / "ci.yml").read_text(encoding="utf-8")
        release_txt = (WORKFLOW_DIR / "release.yml").read_text(encoding="utf-8")

        ok, errs, parsed = _parse_workflow_yaml(ci_txt)
        self.assertTrue(ok, f"ci.yml YAML errors: {errs}")
        for job in ("dependency-boundaries", "windows", "macos", "linux", "harmonyos"):
            self.assertIn(job, parsed["jobs"])

        ok, errs, parsed = _parse_workflow_yaml(release_txt)
        self.assertTrue(ok, f"release.yml YAML errors: {errs}")
        for job in ("windows-release", "macos-release", "linux-release", "harmony-release", "publish-release"):
            self.assertIn(job, parsed["jobs"])
        for toggle in ("enable_macos", "enable_linux", "enable_harmony"):
            self.assertIn(toggle, release_txt)
        self.assertIn("needs: [windows-release, macos-release, linux-release, harmony-release]", release_txt)

    def test_build_hap_ort_abi_scoping_and_cms_fail_closed(self):
        hap_txt = BUILD_HAP_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("onnxruntime-ohos-arm64*", hap_txt)
        self.assertIn("onnxruntime-harmony-arm64*", hap_txt)
        self.assertNotIn('"${JANUS_ORT_RUNTIME_PATH:-}" "${REPO_ROOT}/3rdparty/ai-assets"', hap_txt)
        self.assertIn("--cms-cert and --cms-key must be provided together", hap_txt)
        self.assertIn("--cms-ca-cert requires both --cms-cert and --cms-key", hap_txt)

        if not sys.platform.startswith("win") and shutil.which("bash"):
            env = {
                k: v for k, v in os.environ.items()
                if k not in ("JANUS_CMS_CERT", "JANUS_CMS_KEY", "JANUS_CMS_CA_CERT", "JANUS_RELEASE_CA_CERT")
            }
            with tempfile.TemporaryDirectory(prefix="janus-hap-cms-neg-") as td:
                tdir = Path(td)
                cert = tdir / "cert.pem"
                key = tdir / "key.pem"
                ca = tdir / "ca.pem"
                cert.write_text("dummy-cert\n", encoding="utf-8")
                key.write_text("dummy-key\n", encoding="utf-8")
                ca.write_text("dummy-ca\n", encoding="utf-8")
                missing = tdir / "does-not-exist.pem"

                for args in (
                    ["--dry-run", "--cms-cert", str(cert)],
                    ["--dry-run", "--cms-key", str(key)],
                    ["--dry-run", "--cms-ca-cert", str(ca)],
                    ["--dry-run", "--cms-cert", str(missing), "--cms-key", str(key)],
                    ["--dry-run", "--cms-cert", str(cert), "--cms-key", str(missing)],
                    ["--dry-run", "--cms-cert", str(cert), "--cms-key", str(key), "--cms-ca-cert", str(missing)],
                ):
                    proc = subprocess.run(
                        ["bash", str(BUILD_HAP_SCRIPT), *args],
                        cwd=str(REPO_ROOT),
                        env=env,
                        capture_output=True, text=True, check=False, timeout=15,
                    )
                    self.assertNotEqual(proc.returncode, 0, f"build-hap.sh unexpectedly exited 0 for {args}")


if __name__ == "__main__":
    unittest.main()
