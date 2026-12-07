"""Unit and static validation tests for Linux packaging, CI scripts, runtime-manifest, and workflows."""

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
DEB_CONTROL = REPO_ROOT / "packaging" / "linux" / "deb" / "control"
DEB_POSTINST = REPO_ROOT / "packaging" / "linux" / "deb" / "postinst"
DEB_POSTRM = REPO_ROOT / "packaging" / "linux" / "deb" / "postrm"
APPIMAGE_YML = REPO_ROOT / "packaging" / "linux" / "AppImageBuilder.yml"
BUILD_DEB_SCRIPT = REPO_ROOT / "packaging" / "linux" / "build-deb.sh"
BUILD_APPIMAGE_SCRIPT = REPO_ROOT / "packaging" / "linux" / "build-appimage.sh"
CI_LINUX_SCRIPT = REPO_ROOT / "scripts" / "ci-linux.sh"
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


class LinuxPackagingAndCiTests(unittest.TestCase):
    def test_shell_scripts_lf_shebang_and_bash_syntax(self):
        for script in (BUILD_DEB_SCRIPT, BUILD_APPIMAGE_SCRIPT, CI_LINUX_SCRIPT, DEB_POSTINST, DEB_POSTRM):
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
                if script.suffix == ".sh":
                    help_proc = subprocess.run(
                        ["bash", str(script), "--help"],
                        capture_output=True, text=True, check=False, timeout=15,
                    )
                    self.assertEqual(help_proc.returncode, 0, help_proc.stderr)

    def test_deb_control_postinst_postrm_and_appimage_builder_layout(self):
        self.assertTrue(DEB_CONTROL.is_file())
        ctl = DEB_CONTROL.read_text(encoding="utf-8")
        for field in ("Package: januspic", "Version: @VERSION@", "Architecture: @ARCH@", "Installed-Size: @INSTALLED_SIZE@", "Depends: @DEPENDS@"):
            self.assertIn(field, ctl)

        postinst = DEB_POSTINST.read_text(encoding="utf-8")
        for cmd in ("update-desktop-database", "update-mime-database", "gtk-update-icon-cache"):
            self.assertIn(cmd, postinst)

        postrm = DEB_POSTRM.read_text(encoding="utf-8")
        for cmd in ("update-desktop-database", "update-mime-database", "gtk-update-icon-cache"):
            self.assertIn(cmd, postrm)

        self.assertTrue(APPIMAGE_YML.is_file())
        yml = APPIMAGE_YML.read_text(encoding="utf-8")
        self.assertNotIn("\t", yml)
        self.assertIn("id: com.janus.JanusPic", yml)
        self.assertIn("exec: usr/bin/JanusPic", yml)

    def test_linux_packaging_scripts_hardening_and_cli_flags(self):
        deb_txt = BUILD_DEB_SCRIPT.read_text(encoding="utf-8")
        for token in (
            "--build-dir", "--output-dir", "--version", "--arch", "--qt-root",
            "--cms-cert", "--cms-key", "--cms-ca-cert",
            "JanusPic-${VERSION}-linux-${ARCH}.deb",
            "Plugins = qtplugins",
            "libqsqlmysql.so",
            "$ORIGIN/../..:$ORIGIN",
            "/home/", "/Users/", "/opt/",
            "dpkg-deb --root-owner-group --build",
            "GPL-3.0-or-later.txt",
        ):
            self.assertIn(token, deb_txt)

        appimg_txt = BUILD_APPIMAGE_SCRIPT.read_text(encoding="utf-8")
        for token in (
            "--build-dir", "--output-dir", "--version", "--arch", "--qt-root",
            "--cms-cert", "--cms-key", "--cms-ca-cert",
            "APPIMAGE_EXTRACT_AND_RUN=1",
            "JanusPic-${VERSION}-linux-${ARCH}.AppImage",
            "$ORIGIN/../lib:$ORIGIN",
            "$ORIGIN/../../../lib:$ORIGIN/../..:$ORIGIN",
            "$ORIGIN/../../lib:$ORIGIN/../..:$ORIGIN",
            "appimagetool",
            "/home/", "/Users/", "/opt/",
        ):
            self.assertIn(token, appimg_txt)

        ci_txt = CI_LINUX_SCRIPT.read_text(encoding="utf-8")
        for token in (
            "Configure", "Build", "Test", "Package", "All",
            "--skip-appimage",
            "check-dependencies.py --strict-core-portability",
            "janus_update_translations",
            "verify-translations.py",
            "CMAKE_CXX_COMPILER=clang++",
            "collect-coverage-llvm.py",
            "build-deb.sh",
            "build-appimage.sh",
        ):
            self.assertIn(token, ci_txt)

    def test_runtime_manifest_preserves_windows_darwin_and_has_linux_hashes(self):
        data = json.loads(RUNTIME_MANIFEST.read_text(encoding="utf-8"))
        self.assertEqual(data["schema"], 1)
        self.assertEqual(data["qtVersion"], "6.10.1")
        self.assertEqual(data["ffmpegVersion"], "7.1.2")
        self.assertEqual(len(data["files"]), 7)
        self.assertEqual(len(data["platforms"]["darwin"]["fileHashes"]), 8)

        linux = data["platforms"]["linux"]
        self.assertEqual(linux["arch"], "x86_64")
        self.assertEqual(len(linux["files"]), 7)
        self.assertEqual(len(linux["fileHashes"]), 7)
        for item in linux["fileHashes"]:
            self.assertIs(type(item["size"]), int)
            self.assertGreater(item["size"], 0)
            self.assertRegex(item["sha256"], r"^[0-9a-f]{64}$")
        self.assertIn("libQt6FFmpegStub-crypto.so.3", linux.get("stubLibraries", []))

    def test_workflows_include_linux_jobs_and_preserve_existing_jobs(self):
        ci_txt = (WORKFLOW_DIR / "ci.yml").read_text(encoding="utf-8")
        nightly_txt = (WORKFLOW_DIR / "nightly.yml").read_text(encoding="utf-8")
        release_txt = (WORKFLOW_DIR / "release.yml").read_text(encoding="utf-8")

        ok, errs, parsed = _parse_workflow_yaml(ci_txt)
        self.assertTrue(ok, f"ci.yml YAML errors: {errs}")
        for job in ("dependency-boundaries", "windows", "macos", "linux"):
            self.assertIn(job, parsed["jobs"])

        ok, errs, parsed = _parse_workflow_yaml(nightly_txt)
        self.assertTrue(ok, f"nightly.yml YAML errors: {errs}")
        for job in ("preflight", "windows-full-thirdparty", "macos-full-thirdparty", "linux-full-thirdparty"):
            self.assertIn(job, parsed["jobs"])
        self.assertNotIn("JANUS_ENABLE_THIRDPARTY=OFF", nightly_txt)
        self.assertIn("50.0", nightly_txt)

        ok, errs, parsed = _parse_workflow_yaml(release_txt)
        self.assertTrue(ok, f"release.yml YAML errors: {errs}")
        for job in ("windows-release", "macos-release", "linux-release", "publish-release"):
            self.assertIn(job, parsed["jobs"])
        self.assertIn("enable_linux", release_txt)

    def test_deb_shlibdeps_all_elfs_appimage_host_abi_prune_and_ort_fallback(self):
        deb_txt = BUILD_DEB_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("SHLIB_TARGETS", deb_txt)
        self.assertIn('b"\\x7fELF"', deb_txt)
        self.assertIn("lib_dest.rglob(\"*\")", deb_txt)
        self.assertIn('dpkg-shlibdeps -O -l"${LIB_DEST}" --ignore-missing-info "${SHLIB_TARGETS[@]}"', deb_txt)
        self.assertNotIn(
            'dpkg-shlibdeps -O -l"${LIB_DEST}" --ignore-missing-info "${LIB_DEST}/JanusPic" "${LIB_DEST}/JanusAiWorker" "${LIB_DEST}"/libjanus-*.so*',
            deb_txt,
        )
        self.assertIn("onnxruntime-linux-x64*", deb_txt)
        self.assertIn("onnxruntime-linux-arm64*", deb_txt)

        appimg_txt = BUILD_APPIMAGE_SCRIPT.read_text(encoding="utf-8")
        self.assertIn("HOST_ABI_EXCLUDE_PREFIXES", appimg_txt)
        self.assertIn("is_protected_bundled_lib", appimg_txt)
        for pref in ("libsystemd.so", "libgtk-3.so", "libwayland-", "libxcb", "libxkbcommon"):
            self.assertIn(pref, appimg_txt)
        self.assertIn("onnxruntime-linux-x64*", appimg_txt)
        self.assertIn("onnxruntime-linux-arm64*", appimg_txt)

    def test_cms_signing_half_specified_and_missing_paths_fail_closed(self):
        for script in (BUILD_DEB_SCRIPT, BUILD_APPIMAGE_SCRIPT):
            txt = script.read_text(encoding="utf-8")
            self.assertIn("--cms-cert and --cms-key must be provided together", txt)
            self.assertIn("--cms-ca-cert requires both --cms-cert and --cms-key", txt)

        if not sys.platform.startswith("win") and shutil.which("bash"):
            env = {
                k: v for k, v in os.environ.items()
                if k not in ("JANUS_CMS_CERT", "JANUS_CMS_KEY", "JANUS_CMS_CA_CERT", "JANUS_RELEASE_CA_CERT")
            }
            with tempfile.TemporaryDirectory(prefix="janus-linux-cms-neg-") as td:
                tdir = Path(td)
                cert = tdir / "cert.pem"
                key = tdir / "key.pem"
                ca = tdir / "ca.pem"
                cert.write_text("dummy-cert\n", encoding="utf-8")
                key.write_text("dummy-key\n", encoding="utf-8")
                ca.write_text("dummy-ca\n", encoding="utf-8")
                missing = tdir / "does-not-exist.pem"

                for script in (BUILD_DEB_SCRIPT, BUILD_APPIMAGE_SCRIPT):
                    for args in (
                        ["--cms-cert", str(cert)],
                        ["--cms-key", str(key)],
                        ["--cms-ca-cert", str(ca)],
                        ["--cms-cert", str(missing), "--cms-key", str(key)],
                        ["--cms-cert", str(cert), "--cms-key", str(missing)],
                        ["--cms-cert", str(cert), "--cms-key", str(key), "--cms-ca-cert", str(missing)],
                    ):
                        proc = subprocess.run(
                            ["bash", str(script), *args],
                            cwd=str(REPO_ROOT),
                            env=env,
                            capture_output=True, text=True, check=False, timeout=15,
                        )
                        self.assertNotEqual(proc.returncode, 0, f"{script.name} unexpectedly exited 0 for {args}")


if __name__ == "__main__":
    unittest.main()
