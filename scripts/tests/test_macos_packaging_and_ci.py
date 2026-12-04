"""Unit and static validation tests for macOS packaging, CI scripts, runtime-manifest, and workflows."""

from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
BUNDLE_SCRIPT = REPO_ROOT / "scripts" / "bundle-macos-app.py"
BUILD_DMG_SCRIPT = REPO_ROOT / "packaging" / "macos" / "build-dmg.sh"
CI_MACOS_SCRIPT = REPO_ROOT / "scripts" / "ci-macos.sh"
RUNTIME_MANIFEST = REPO_ROOT / "licenses" / "multimedia" / "runtime-manifest.json"
CMAKE_ROOT = REPO_ROOT / "CMakeLists.txt"
WORKFLOW_DIR = REPO_ROOT / ".github" / "workflows"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(mod)
    return mod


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


class MacOsPackagingAndCiTests(unittest.TestCase):
    def test_shell_scripts_lf_shebang_and_bash_syntax(self):
        for script in (BUILD_DMG_SCRIPT, CI_MACOS_SCRIPT):
            self.assertTrue(script.is_file(), f"Missing {script}")
            raw = script.read_bytes()
            self.assertEqual(raw.count(b"\r\n"), 0, f"{script.name} must use LF line endings")
            text = raw.decode("utf-8")
            self.assertTrue(text.startswith("#!/usr/bin/env bash\n"), f"{script.name} missing bash shebang")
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

    def test_build_dmg_and_ci_macos_cli_flags_present(self):
        dmg_txt = BUILD_DMG_SCRIPT.read_text(encoding="utf-8")
        for flag in (
            "--build-dir", "--output-dir", "--version", "--arch",
            "--sign-identity", "--notarize-profile", "--notarize",
            "--entitlements", "--skip-zip", "--skip-jenkins", "--cms-cert", "--cms-key",
            "hdiutil verify", "create-dmg",
        ):
            self.assertIn(flag, dmg_txt)

        ci_txt = CI_MACOS_SCRIPT.read_text(encoding="utf-8")
        for token in (
            "Configure", "Build", "Test", "Package", "All",
            "check-dependencies.py --strict-core-portability",
            "janus_update_translations", "verify-translations.py",
            "JanusPicMacBundle", "collect-coverage-llvm.py", "build-dmg.sh",
        ):
            self.assertIn(token, ci_txt)

    def test_bundle_macos_app_licenses_and_onnxruntime_helpers(self):
        mod = _load_module("bundle_macos_app_mod", BUNDLE_SCRIPT)
        with tempfile.TemporaryDirectory(prefix="janus-mac-bundle-") as td:
            root = Path(td)
            resources = root / "JanusPic.app" / "Contents" / "Resources"
            frameworks = root / "JanusPic.app" / "Contents" / "Frameworks"
            runtime_dir = root / "runtime"
            resources.mkdir(parents=True)
            runtime_dir.mkdir(parents=True)

            mod.bundle_licenses(REPO_ROOT, resources)
            self.assertTrue((resources / "LICENSE").is_file())
            self.assertTrue((resources / "LICENSING.md").is_file())
            self.assertTrue((resources / "licenses" / "snow-apps" / "GPL-3.0-or-later.txt").is_file())
            self.assertTrue((resources / "licenses" / "multimedia" / "NOTICE.md").is_file())
            self.assertTrue((resources / "licenses" / "ai" / "NOTICE.md").is_file())

            fake_ort = runtime_dir / "libonnxruntime.1.31.0.dylib"
            fake_ort.write_bytes(b"ORT_DYLIB_PLACEHOLDER")
            mod.bundle_onnxruntime(runtime_dir, frameworks)
            self.assertTrue((frameworks / "libonnxruntime.1.31.0.dylib").is_file())

        help_proc = subprocess.run(
            [sys.executable, "-B", str(BUNDLE_SCRIPT), "--help"],
            capture_output=True, text=True, check=False, timeout=15,
        )
        self.assertEqual(help_proc.returncode, 0)
        for opt in ("--repo-root", "--sign-identity", "--hardened-runtime"):
            self.assertIn(opt, help_proc.stdout)

    def test_runtime_manifest_preserves_windows_top_level_and_has_darwin_hashes(self):
        data = json.loads(RUNTIME_MANIFEST.read_text(encoding="utf-8"))
        self.assertEqual(data["schema"], 1)
        self.assertEqual(data["qtVersion"], "6.10.1")
        self.assertEqual(data["ffmpegVersion"], "7.1.2")
        self.assertEqual(len(data["files"]), 7)
        expected_win = {
            "Qt6Multimedia.dll",
            "multimedia/ffmpegmediaplugin.dll",
            "avcodec-61.dll",
            "avformat-61.dll",
            "avutil-59.dll",
            "swresample-5.dll",
            "swscale-8.dll",
        }
        self.assertEqual({entry["path"] for entry in data["files"]}, expected_win)

        darwin = data["platforms"]["darwin"]
        self.assertEqual(darwin["arch"], "universal2")
        self.assertEqual(len(darwin["files"]), 8)
        self.assertEqual(len(darwin["fileHashes"]), 8)
        for item in darwin["fileHashes"]:
            self.assertIs(type(item["size"]), int)
            self.assertGreater(item["size"], 0)
            self.assertRegex(item["sha256"], r"^[0-9a-f]{64}$")

    def test_cmake_defines_guarded_janus_enable_coverage(self):
        cmake_txt = CMAKE_ROOT.read_text(encoding="utf-8")
        self.assertIn('option(JANUS_ENABLE_COVERAGE "Enable LLVM source-based coverage instrumentation" OFF)', cmake_txt)
        self.assertIn("-fprofile-instr-generate", cmake_txt)
        self.assertIn("-fcoverage-mapping", cmake_txt)

    def test_workflows_valid_yaml_and_preserve_windows_plus_macos(self):
        ci_txt = (WORKFLOW_DIR / "ci.yml").read_text(encoding="utf-8")
        nightly_txt = (WORKFLOW_DIR / "nightly.yml").read_text(encoding="utf-8")
        release_txt = (WORKFLOW_DIR / "release.yml").read_text(encoding="utf-8")

        for name, txt in (("ci.yml", ci_txt), ("nightly.yml", nightly_txt), ("release.yml", release_txt)):
            ok, errs, parsed = _parse_workflow_yaml(txt)
            self.assertTrue(ok, f"{name} YAML errors: {errs}")
            jobs = parsed["jobs"]
            if name == "ci.yml":
                for job in ("dependency-boundaries", "windows", "macos"):
                    self.assertIn(job, jobs)
                self.assertIn("verify-translations", ci_txt)
            elif name == "nightly.yml":
                for job in ("preflight", "windows-full-thirdparty", "macos-full-thirdparty"):
                    self.assertIn(job, jobs)
                self.assertIn("50.0", nightly_txt)
                self.assertNotIn("JANUS_ENABLE_THIRDPARTY=OFF", nightly_txt)
            elif name == "release.yml":
                for job in ("windows-release", "macos-release", "publish-release"):
                    self.assertIn(job, jobs)
                self.assertIn("make-release.py", release_txt)
                self.assertIn("verify-release.py", release_txt)
                self.assertIn("--reject-unmanifested", release_txt)

    def test_build_dmg_hardening_otool_license_and_notary_staple(self):
        dmg_txt = BUILD_DMG_SCRIPT.read_text(encoding="utf-8")
        for prefix in ("/opt/homebrew/", "/usr/local/opt/", "/usr/local/lib/", "/usr/local/Cellar/", "/Users/", "/home/"):
            self.assertIn(prefix, dmg_txt)
        for allowed in ("@rpath/", "@loader_path/", "@executable_path/", "/System/Library/", "/usr/lib/"):
            self.assertIn(allowed, dmg_txt)
        self.assertIn('! -s "${RES_DIR}/LICENSE"', dmg_txt)
        self.assertIn('! -s "${req_lic}"', dmg_txt)
        self.assertIn('! -s "${dmg_lic}"', dmg_txt)
        self.assertIn('notarize_and_staple "${NOTARY_ZIP}" "${STAGED_APP}"', dmg_txt)
        self.assertIn('notarize_and_staple "${DMG_PATH}" "${DMG_PATH}"', dmg_txt)
        self.assertNotIn('notarize_and_staple "${NOTARY_ZIP}"\n', dmg_txt)
        self.assertIn('if [[ "${staple_path}" == *.zip ]]; then', dmg_txt)

    def test_ci_macos_uses_posix_colon_prefix_path(self):
        ci_txt = CI_MACOS_SCRIPT.read_text(encoding="utf-8")
        prefix_lines = [line for line in ci_txt.splitlines() if "CMAKE_PREFIX_PATH=" in line]
        self.assertTrue(prefix_lines)
        for line in prefix_lines:
            self.assertNotIn(";", line, f"POSIX CMAKE_PREFIX_PATH must not use ';': {line}")
        self.assertIn(
            'CMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$HOME/homebrew:$HOME/homebrew/opt/libarchive:$HOME/janus-deps}"',
            ci_txt,
        )

    def test_bundle_onnxruntime_resolves_symlinked_runtime_dir(self):
        bundle_txt = BUNDLE_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("src.parent.resolve()", bundle_txt)
        mod = _load_module("bundle_macos_app_sym_mod", BUNDLE_SCRIPT)
        with tempfile.TemporaryDirectory(prefix="janus-mac-sym-") as td:
            root = Path(td)
            real_rt = root / "real_rt"
            real_rt.mkdir()
            target_ort = real_rt / "libonnxruntime.1.31.0.dylib"
            target_ort.write_bytes(b"ORT_REAL")
            link_ort = real_rt / "libonnxruntime.dylib"
            link_dir = root / "link_rt"
            frameworks = root / "Frameworks"
            try:
                link_ort.symlink_to(target_ort.name)
                link_dir.symlink_to(real_rt, target_is_directory=True)
            except OSError:
                self.skipTest("Symlinks require elevated privileges in this environment")
            mod.bundle_onnxruntime(link_dir, frameworks)
            self.assertTrue((frameworks / "libonnxruntime.1.31.0.dylib").is_file())
            self.assertTrue((frameworks / "libonnxruntime.dylib").is_symlink())
            self.assertEqual((frameworks / "libonnxruntime.dylib").readlink(), Path("libonnxruntime.1.31.0.dylib"))


if __name__ == "__main__":
    unittest.main()
