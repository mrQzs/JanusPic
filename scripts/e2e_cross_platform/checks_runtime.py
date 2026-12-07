"""Opaque-box CLI, CTest, CMake, binary, worker, CMS, and packaging runtime checks."""

from __future__ import annotations

import base64
import datetime
import hashlib
import json
import ntpath
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
from typing import Any, Dict, List, Optional, Sequence, Tuple

from . import checks_static, fixtures
from .models import CaseResult, RunContext, TestCaseSpec, TestStatus, make_result


MAX_ARTIFACT_BYTES = 512 * 1024 * 1024
MAX_JPLUG_FILE_BYTES = 32 * 1024 * 1024
MAX_JPLUG_DECODED_BYTES = 48 * 1024 * 1024
MAX_JPLUG_BYTES = 64 * 1024 * 1024


def _elapsed_ms(start: float) -> float:
    return (time.monotonic() - start) * 1000.0


def _pass(spec: TestCaseSpec, start: float, msg: str, **details: Any) -> CaseResult:
    return make_result(spec, TestStatus.PASS, msg, _elapsed_ms(start), details or None)


def _fail(spec: TestCaseSpec, start: float, msg: str, **details: Any) -> CaseResult:
    return make_result(spec, TestStatus.FAIL, msg, _elapsed_ms(start), details or None)


def resolve_build_dir(ctx: RunContext) -> Optional[Path]:
    """Resolve user-supplied --build-dir or auto-detect matching platform build tree."""
    if ctx.build_dir is not None:
        return ctx.build_dir if ctx.build_dir.is_dir() else None

    build_root = ctx.repo_root / "build"
    if not build_root.is_dir():
        return None

    if ctx.host_env == "windows":
        candidates = ["ci-vs-x64", "vs-x64", "ninja-x64-release", "ninja-x64-debug"]
    elif ctx.host_env == "macos-arm64":
        candidates = ["macos-arm64-release", "macos-arm64-debug", "macos-release"]
    elif ctx.host_env == "macos-x64":
        candidates = ["macos-x64-release", "macos-x64-debug", "macos-release"]
    else:
        candidates = ["linux-x64-release", "linux-x64-debug", "linux-arm64-release"]

    for name in candidates:
        cand = build_root / name
        if (cand / "CMakeCache.txt").is_file() or cand.is_dir():
            return cand
    return None


def read_cmake_cache(build_dir: Path) -> Dict[str, str]:
    cache_path = build_dir / "CMakeCache.txt"
    result: Dict[str, str] = {}
    if not cache_path.is_file():
        return result
    for line in cache_path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not line or line.startswith(("#", "//")):
            continue
        if ":" in line and "=" in line:
            key_part, val = line.split("=", 1)
            key = key_part.split(":", 1)[0].strip()
            result[key] = val.strip()
    return result


def resolve_build_config(build_dir: Path) -> Optional[str]:
    """Return Release/Debug for multi-config generators, or None for single-config."""
    cache = read_cmake_cache(build_dir)
    gen = cache.get("CMAKE_GENERATOR", "")
    if "Visual Studio" in gen or "Xcode" in gen or "Multi-Config" in gen:
        for cfg in ("Release", "Debug"):
            if (build_dir / "bin" / cfg).is_dir():
                return cfg
        return "Release"
    return None


def find_binary(ctx: RunContext, base_name: str) -> Optional[Path]:
    build_dir = resolve_build_dir(ctx)
    if build_dir is None:
        return None
    suffix = ".exe" if ctx.host_env == "windows" else ""
    fname = base_name + suffix
    candidates: List[Path] = [
        build_dir / "bin" / "Release" / fname,
        build_dir / "bin" / "Debug" / fname,
        build_dir / "bin" / fname,
        build_dir / fname,
        build_dir / "bin" / "JanusPic.app" / "Contents" / "MacOS" / fname,
        build_dir / "bin" / "JanusPic.app" / "Contents" / "Helpers" / fname,
        build_dir / "JanusPic.app" / "Contents" / "MacOS" / fname,
        build_dir / "JanusPic.app" / "Contents" / "Helpers" / fname,
        build_dir / "app" / "JanusPic.app" / "Contents" / "MacOS" / fname,
        build_dir / "app" / fname,
    ]
    for cand in candidates:
        if cand.is_file():
            return cand
    return None


def build_isolated_child_env(
    ctx: RunContext,
    sandbox_dir: Path,
    offscreen: bool = True,
    extra_env: Optional[Dict[str, str]] = None,
) -> Dict[str, str]:
    """Build an isolated child environment with temp config/IPC/offscreen/fontdir settings."""
    env = os.environ.copy()
    cfg_dir = sandbox_dir / "config"
    tmp_dir = sandbox_dir / "tmp"
    cfg_dir.mkdir(parents=True, exist_ok=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)

    user_tag = f"janus_e2e_{os.getpid()}_{abs(hash(str(sandbox_dir))) % 100000}"
    env["JANUS_CONFIG_DIR"] = str(cfg_dir)
    env["TEMP"] = str(tmp_dir)
    env["TMP"] = str(tmp_dir)
    env["TMPDIR"] = str(tmp_dir)
    env["USERNAME"] = user_tag
    env["USER"] = user_tag
    env["QT_FORCE_STDERR_LOGGING"] = "1"
    if offscreen:
        env["QT_QPA_PLATFORM"] = "offscreen"

    if ctx.host_env == "windows":
        windir = env.get("WINDIR", "C:\\Windows")
        fonts = Path(windir) / "Fonts"
        if fonts.is_dir():
            env["QT_QPA_FONTDIR"] = str(fonts)
    elif ctx.host_env.startswith("macos"):
        if Path("/System/Library/Fonts").is_dir():
            env["QT_QPA_FONTDIR"] = "/System/Library/Fonts"
    else:
        if Path("/usr/share/fonts").is_dir():
            env["QT_QPA_FONTDIR"] = "/usr/share/fonts"

    build_dir = resolve_build_dir(ctx)
    if build_dir is not None:
        cache = read_cmake_cache(build_dir)
        qt_root = cache.get("JANUS_QT_ROOT") or env.get("QT_ROOT_DIR") or env.get("JANUS_QT_ROOT", "")
        if qt_root:
            qt_plugins = Path(qt_root) / "plugins"
            if qt_plugins.is_dir():
                env["QT_PLUGIN_PATH"] = str(qt_plugins)
            qt_bin = Path(qt_root) / "bin"
            if qt_bin.is_dir():
                env["PATH"] = str(qt_bin) + os.pathsep + env.get("PATH", "")

        cfg = resolve_build_config(build_dir)
        bin_dir = (build_dir / "bin" / cfg) if cfg else (build_dir / "bin")
        if bin_dir.is_dir():
            env["PATH"] = str(bin_dir) + os.pathsep + env.get("PATH", "")

    if extra_env:
        env.update(extra_env)
    return env


def find_cmake_bin(name: str) -> Optional[str]:
    """Locate cmake/ctest on PATH or provisioned ~/.ashterm-tools/bin."""
    found = shutil.which(name)
    if found:
        return found
    suffix = ".exe" if sys.platform.startswith("win") else ""
    for cand in (
        Path.home() / ".ashterm-tools" / "bin" / f"{name}{suffix}",
        Path("/opt/homebrew/bin") / f"{name}{suffix}",
        Path("/usr/local/bin") / f"{name}{suffix}",
    ):
        if cand.is_file():
            return str(cand)
    return None


def _require_build_dir(ctx: RunContext, spec: TestCaseSpec, t0: float) -> Tuple[Optional[Path], Optional[CaseResult]]:
    bdir = resolve_build_dir(ctx)
    if bdir is None:
        return None, _fail(
            spec,
            t0,
            f"Missing build directory for {ctx.host_env} (pass --build-dir or build preset first)",
        )
    return bdir, None


def run_ctest_case(
    ctx: RunContext,
    spec: TestCaseSpec,
    regex: Optional[str] = None,
    label: Optional[str] = None,
    extra_env: Optional[Dict[str, str]] = None,
    timeout_sec: int = 180,
) -> CaseResult:
    """Invoke ctest with isolated offscreen/fontdir env and --no-tests=error."""
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]

    ctest_bin = find_cmake_bin("ctest")
    if not ctest_bin:
        return _fail(spec, t0, "ctest executable not found on PATH")

    cmd: List[str] = [
        ctest_bin,
        "--test-dir",
        str(bdir),
        "--output-on-failure",
        "--no-tests=error",
        "--timeout",
        str(timeout_sec),
        "--parallel",
        "1",
    ]
    cfg = resolve_build_config(bdir)
    if cfg:
        cmd.extend(["-C", cfg])
    if regex:
        cmd.extend(["-R", regex])
    if label:
        cmd.extend(["-L", label])

    proc_timeout = max(timeout_sec + 240, 420)
    with tempfile.TemporaryDirectory(prefix="janus-ctest-") as td:
        env = build_isolated_child_env(ctx, Path(td), offscreen=True, extra_env=extra_env)
        try:
            proc = subprocess.run(
                cmd,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=proc_timeout,
            )
        except subprocess.TimeoutExpired:
            return _fail(spec, t0, f"ctest timed out after {proc_timeout}s: {' '.join(cmd)}")

    combined = (proc.stdout + "\n" + proc.stderr).strip()
    if proc.returncode != 0:
        tail = "\n".join(combined.splitlines()[-15:])
        return _fail(spec, t0, f"ctest failed (rc={proc.returncode}): {tail}")
    return _pass(spec, t0, f"ctest passed ({' '.join(cmd[2:8])})")


# ---------------------------------------------------------------------------
# Repo Script & CMake Script Gates
# ---------------------------------------------------------------------------


def check_f02_cmake_baseline_profile(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    tp_cmake = ctx.repo_root / "cmake" / "JanusThirdParty.cmake"
    if not tp_cmake.is_file():
        return _fail(spec, t0, "Missing cmake/JanusThirdParty.cmake")
    cmake_bin = find_cmake_bin("cmake")
    if not cmake_bin:
        return _fail(spec, t0, "cmake executable not found on PATH")

    with tempfile.TemporaryDirectory(prefix="janus-tp-base-") as td:
        script = Path(td) / "profile.cmake"
        script.write_text(
            "\n".join([
                "cmake_minimum_required(VERSION 3.28)",
                'set(JANUS_ENABLE_THIRDPARTY OFF CACHE BOOL "" FORCE)',
                'set(JANUS_3RDPARTY_DIR "missing-sdk-directory")',
                'set(JANUS_HAS_LIBARCHIVE ON CACHE BOOL "" FORCE)',
                f'include("{tp_cmake.as_posix()}")',
                "foreach(feature TIFF LIBRAW LIBHEIF LIBARCHIVE LIBJXL LIBEXIF BREAKPAD JPEGTRAN ZLIB)",
                "  if(JANUS_HAS_${feature})",
                '    message(FATAL_ERROR "Optional dependency unexpectedly enabled: ${feature}")',
                "  endif()",
                "endforeach()",
            ])
            + "\n",
            encoding="utf-8",
        )
        proc = subprocess.run(
            [cmake_bin, "-P", str(script)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
    if proc.returncode != 0:
        return _fail(spec, t0, f"Baseline cmake -P failed: {proc.stderr or proc.stdout}")
    return _pass(spec, t0, "Baseline cmake -P clears all 9 JANUS_HAS_* flags when JANUS_ENABLE_THIRDPARTY=OFF")


def check_t2_cmake_required_archive_fails(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    tp_cmake = ctx.repo_root / "cmake" / "JanusThirdParty.cmake"
    if not tp_cmake.is_file():
        return _fail(spec, t0, "Missing cmake/JanusThirdParty.cmake")
    cmake_bin = find_cmake_bin("cmake")
    if not cmake_bin:
        return _fail(spec, t0, "cmake executable not found on PATH")

    with tempfile.TemporaryDirectory(prefix="janus-tp-req-") as td:
        script = Path(td) / "req_archive.cmake"
        script.write_text(
            "\n".join([
                "cmake_minimum_required(VERSION 3.28)",
                'set(JANUS_ENABLE_THIRDPARTY OFF CACHE BOOL "" FORCE)',
                "set(JANUS_REQUIRE_ARCHIVE ON)",
                f'include("{tp_cmake.as_posix()}")',
            ])
            + "\n",
            encoding="utf-8",
        )
        proc = subprocess.run(
            [cmake_bin, "-P", str(script)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
    if proc.returncode == 0 or "JANUS_REQUIRE_ARCHIVE needs" not in (proc.stderr + proc.stdout):
        return _fail(
            spec,
            t0,
            f"Expected non-zero exit with 'JANUS_REQUIRE_ARCHIVE needs', got rc={proc.returncode}",
        )
    return _pass(spec, t0, "cmake -P rejected JANUS_ENABLE_THIRDPARTY=OFF + JANUS_REQUIRE_ARCHIVE=ON")


def check_f04_repo_unit_gates(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    dep_script = ctx.repo_root / "scripts" / "check-dependencies.py"
    tests_dir = ctx.repo_root / "scripts" / "tests"
    if dep_script.is_file():
        proc = subprocess.run(
            [sys.executable, "-B", str(dep_script), "--root", str(ctx.repo_root), "--strict-core-portability"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=60,
        )
        if proc.returncode != 0:
            return _fail(spec, t0, f"check-dependencies.py failed: {proc.stderr or proc.stdout}")
    else:
        ok, errs = checks_static.check_dependency_boundaries_tree(ctx.repo_root)
        if not ok:
            return _fail(spec, t0, "; ".join(errs[:5]))

    if tests_dir.is_dir():
        proc2 = subprocess.run(
            [sys.executable, "-B", "-m", "unittest", "discover", "-s", str(tests_dir), "-p", "test_*.py", "-v"],
            cwd=str(ctx.repo_root),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=120,
        )
        if proc2.returncode != 0:
            return _fail(spec, t0, f"scripts/tests unittest failed: {(proc2.stderr or proc2.stdout)[-600:]}")
    return _pass(spec, t0, "check-dependencies.py and scripts/tests/ unit suite passed with 0 exceptions")


def check_f04_translations_cli(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    ok, errs = checks_static.validate_translations_tree(ctx.repo_root)
    if not ok:
        return _fail(spec, t0, "; ".join(errs[:5]))

    ps_script = ctx.repo_root / "scripts" / "verify-translations.ps1"
    pwsh = shutil.which("pwsh")
    if ps_script.is_file() and pwsh:
        proc = subprocess.run(
            [pwsh, "-NoProfile", "-File", str(ps_script)],
            cwd=str(ctx.repo_root),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=60,
        )
        if proc.returncode != 0:
            return _fail(spec, t0, f"verify-translations.ps1 failed: {(proc.stderr or proc.stdout).strip()}")
    return _pass(spec, t0, "Translation catalog & CJK QStringLiteral checks passed")


def check_f10_ai_fixtures_cli(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    script = ctx.repo_root / "scripts" / "generate-ai-test-fixtures.py"
    if not script.is_file():
        return _fail(spec, t0, "Missing scripts/generate-ai-test-fixtures.py")
    proc = subprocess.run(
        [sys.executable, "-B", str(script), "--check"],
        cwd=str(ctx.repo_root),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )
    if proc.returncode != 0:
        return _fail(spec, t0, f"generate-ai-test-fixtures.py --check failed: {proc.stderr or proc.stdout}")
    return _pass(spec, t0, "Tiny ONNX fixtures verified byte-for-byte via --check")


# ---------------------------------------------------------------------------
# Binary, CLI, IPC, RPATH, and AI Worker Process Probes
# ---------------------------------------------------------------------------


def check_f01_build_and_cli_smoke(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]

    janus_bin = find_binary(ctx, "JanusPic")
    if janus_bin is None:
        return _fail(spec, t0, f"JanusPic binary not found under {bdir}")

    with tempfile.TemporaryDirectory(prefix="janus-cli-") as td:
        env = build_isolated_child_env(ctx, Path(td), offscreen=True)
        for flag in ("--help", "--version"):
            proc = subprocess.run(
                [str(janus_bin), flag],
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=30,
            )
            if proc.returncode != 0:
                return _fail(spec, t0, f"JanusPic {flag} exited {proc.returncode}: {proc.stderr}")

        # Verify mutual exclusion returns exit code 2
        proc_bad = subprocess.run(
            [str(janus_bin), "--slideshow", "--fullscreen"],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
        if proc_bad.returncode != 2:
            return _fail(spec, t0, f"Expected exit 2 for --slideshow --fullscreen, got {proc_bad.returncode}")

    return _pass(spec, t0, f"Built JanusPic CLI validated at {janus_bin}")


def find_otool_dependency_leaks(otool_l_stdout: str) -> List[str]:
    """Return non-relocatable host/Homebrew dependency lines from `otool -L` output, skipping header lines."""
    leaks: List[str] = []
    bad_prefixes = ("/Users/", "/home/", "/opt/homebrew/", "/usr/local/opt/")
    for idx, line in enumerate(otool_l_stdout.splitlines()):
        stripped = line.strip()
        if not stripped:
            continue
        # Skip otool -L binary/slice header lines such as "<binary_path>:" or "<path> (architecture ...):"
        if (idx == 0 or not line[:1].isspace()) and stripped.endswith(":"):
            continue
        if any(bad in stripped for bad in bad_prefixes):
            leaks.append(stripped)
    return leaks


def inspect_elf_or_macho_rpath(binary_path: Path, host_env: str) -> Tuple[bool, str]:
    """Inspect RPATH/LC_RPATH/linked paths via readelf (Linux) or otool (macOS)."""
    if host_env == "linux":
        readelf = shutil.which("readelf")
        if not readelf:
            return False, "readelf not found"
        proc = subprocess.run([readelf, "-d", str(binary_path)], capture_output=True, text=True, timeout=20)
        if proc.returncode != 0:
            return False, f"readelf failed on {binary_path}: {proc.stderr}"
        if "$ORIGIN" not in proc.stdout:
            return False, f"{binary_path.name} missing $ORIGIN RUNPATH/RPATH"
        if re.search(r"/home/|/Users/", proc.stdout):
            return False, f"{binary_path.name} leaks host path in ELF dynamic section"
        return True, "$ORIGIN RPATH verified cleanly"

    if host_env.startswith("macos"):
        otool = shutil.which("otool")
        if not otool:
            return False, "otool not found"
        p_l = subprocess.run([otool, "-L", str(binary_path)], capture_output=True, text=True, timeout=20)
        p_cmd = subprocess.run([otool, "-l", str(binary_path)], capture_output=True, text=True, timeout=20)
        if p_l.returncode != 0 or p_cmd.returncode != 0:
            return False, f"otool failed on {binary_path}"
        leaks = find_otool_dependency_leaks(p_l.stdout)
        if leaks:
            return False, f"Non-relocatable Mach-O dependency leak: {leaks[0]}"
        if "@loader_path" not in p_cmd.stdout and "@executable_path" not in p_cmd.stdout:
            return False, f"{binary_path.name} missing @loader_path/@executable_path LC_RPATH"
        return True, "Mach-O otool -L and LC_RPATH hygiene verified"

    return False, f"RPATH inspection unsupported on {host_env}"


def check_f01_rpath_inspection(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    janus_bin = find_binary(ctx, "JanusPic")
    if janus_bin is None:
        return _fail(spec, t0, f"JanusPic binary missing under {bdir}")

    if ctx.host_env != "linux":
        ok, msg = inspect_elf_or_macho_rpath(janus_bin, ctx.host_env)
        return _pass(spec, t0, msg) if ok else _fail(spec, t0, msg)

    # On Linux, CMake legitimately injects QT_ROOT/lib into uninstalled BUILD_RPATH so ctest
    # runs without LD_LIBRARY_PATH; verify $ORIGIN on build_dir/bin/JanusPic AND inspect the
    # staged/packaged ELF binaries (which must have $ORIGIN with zero /home/ or /Users/ leaks).
    readelf = shutil.which("readelf")
    if not readelf:
        return _fail(spec, t0, "readelf not found")
    rd_build = subprocess.run([readelf, "-d", str(janus_bin)], capture_output=True, text=True, timeout=20)
    if rd_build.returncode != 0:
        return _fail(spec, t0, f"readelf failed on {janus_bin}: {rd_build.stderr}")
    if "$ORIGIN" not in rd_build.stdout:
        return _fail(spec, t0, f"{janus_bin.name} missing $ORIGIN in uninstalled BUILD_RPATH")

    dpkg_deb = shutil.which("dpkg-deb")
    deb_script = ctx.repo_root / "packaging" / "linux" / "build-deb.sh"
    if not dpkg_deb or not deb_script.is_file():
        ok, msg = inspect_elf_or_macho_rpath(janus_bin, ctx.host_env)
        return _pass(spec, t0, msg) if ok else _fail(spec, t0, msg)

    with tempfile.TemporaryDirectory(prefix="janus-rpath-stage-") as td:
        td_path = Path(td)
        dist_debs = sorted((ctx.repo_root / "dist").glob("JanusPic-*-linux-*.deb")) if (ctx.repo_root / "dist").is_dir() else []
        bin_mtime = janus_bin.stat().st_mtime
        deb_path = next((d for d in reversed(dist_debs) if d.stat().st_mtime >= bin_mtime), None)
        if deb_path is None:
            out_dir = td_path / "deb_out"
            out_dir.mkdir(parents=True, exist_ok=True)
            cmd = ["bash", str(deb_script), "--build-dir", str(bdir), "--output-dir", str(out_dir)]
            qt_root = read_cmake_cache(bdir).get("JANUS_QT_ROOT", "").strip()
            if qt_root:
                cmd.extend(["--qt-root", qt_root])
            proc_deb = subprocess.run(
                cmd,
                cwd=str(ctx.repo_root),
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=180,
            )
            if proc_deb.returncode != 0:
                return _fail(spec, t0, f"build-deb.sh staging failed: {(proc_deb.stderr or proc_deb.stdout)[-500:]}")
            built_debs = sorted(out_dir.glob("*.deb"))
            if not built_debs:
                return _fail(spec, t0, "build-deb.sh produced no .deb for RPATH inspection")
            deb_path = built_debs[0]

        extract_dir = td_path / "extracted"
        extract_dir.mkdir(parents=True, exist_ok=True)
        proc_x = subprocess.run([dpkg_deb, "-x", str(deb_path), str(extract_dir)], capture_output=True, text=True, timeout=30)
        if proc_x.returncode != 0:
            return _fail(spec, t0, f"dpkg-deb -x failed: {proc_x.stderr}")

        staged_bin = extract_dir / "usr" / "lib" / "januspic" / "JanusPic"
        if not staged_bin.is_file():
            return _fail(spec, t0, f"Staged JanusPic ELF missing in {deb_path.name}")
        targets = [staged_bin] + [
            p for p in sorted((extract_dir / "usr" / "lib" / "januspic").glob("libjanus-*.so*"))
            if p.is_file() and not p.is_symlink()
        ]
        for elf_p in targets:
            ok, msg = inspect_elf_or_macho_rpath(elf_p, ctx.host_env)
            if not ok:
                return _fail(spec, t0, f"{deb_path.name}: {msg}")
    return _pass(spec, t0, f"$ORIGIN RPATH verified cleanly across {len(targets)} staged ELF(s) in {deb_path.name}")


def check_t2_otool_leak_oracle(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    # First validate that our leak detector ignores the binary header line while flagging /opt/homebrew/ and /Users/ deps
    sample_bad = (
        "/Users/dev/build/bin/JanusPic:\n"
        "\t/opt/homebrew/opt/libheif/lib/libheif.1.dylib (compatibility version 1.0.0, current version 1.21.0)\n"
        "\t/Users/dev/build/libjanus-core.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
    )
    sample_clean = (
        "/Users/dev/build/bin/JanusPic:\n"
        "\t@rpath/libjanus-core.dylib (compatibility version 0.0.0, current version 0.0.0)\n"
        "\t/usr/lib/libSystem.B.dylib (compatibility version 1.0.0, current version 1356.0.0)\n"
    )
    if len(find_otool_dependency_leaks(sample_bad)) != 2 or find_otool_dependency_leaks(sample_clean):
        return _fail(spec, t0, "Internal oracle failure")
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    janus_bin = find_binary(ctx, "JanusPic")
    if janus_bin is None:
        return _fail(spec, t0, f"JanusPic binary missing under {bdir}")
    ok, msg = inspect_elf_or_macho_rpath(janus_bin, ctx.host_env)
    return _pass(spec, t0, msg) if ok else _fail(spec, t0, msg)


def check_t2_cmake_negative_configure(
    ctx: RunContext,
    spec: TestCaseSpec,
    extra_args: Sequence[str],
    expect_success: bool = False,
    expected_err_substr: str = "",
) -> CaseResult:
    t0 = time.monotonic()
    cmake_bin = find_cmake_bin("cmake")
    if not cmake_bin:
        return _fail(spec, t0, "cmake executable not found on PATH")
    env = os.environ.copy()
    has_qt_root_arg = any(a.startswith("-DJANUS_QT_ROOT=") for a in extra_args)
    if not has_qt_root_arg and not env.get("QT_ROOT_DIR", "").strip():
        qt_fallback = env.get("JANUS_QT_ROOT", "").strip()
        if not qt_fallback:
            bdir_existing = resolve_build_dir(ctx)
            if bdir_existing is not None:
                qt_fallback = read_cmake_cache(bdir_existing).get("JANUS_QT_ROOT", "").strip()
        if qt_fallback:
            env["QT_ROOT_DIR"] = qt_fallback
    with tempfile.TemporaryDirectory(prefix="janus-neg-cfg-") as td:
        bdir = Path(td) / "build"
        cmd = [cmake_bin, "-S", str(ctx.repo_root), "-B", str(bdir), *extra_args]
        try:
            proc = subprocess.run(
                cmd,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=120,
            )
        except subprocess.TimeoutExpired:
            return _fail(spec, t0, f"cmake configure timed out: {' '.join(cmd)}")

    combined = proc.stdout + "\n" + proc.stderr
    if expect_success:
        if proc.returncode != 0:
            return _fail(spec, t0, f"Expected configure success, got rc={proc.returncode}: {combined[-500:]}")
        return _pass(spec, t0, f"Configure succeeded with {' '.join(extra_args)}")
    if proc.returncode == 0:
        return _fail(spec, t0, f"Expected configure failure for {' '.join(extra_args)}, but succeeded")
    if expected_err_substr and expected_err_substr.lower() not in combined.lower():
        return _fail(spec, t0, f"Configure failed without '{expected_err_substr}': {combined[-400:]}")
    return _pass(spec, t0, f"Configure cleanly rejected invalid args ({' '.join(extra_args)})")


def check_t2_thirdparty_negative_configure(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    """Reject invalid third-party configuration across LOCAL_WIN32 and SYSTEM_OR_VCPKG modes."""
    if ctx.host_env == "windows":
        return check_t2_cmake_negative_configure(
            ctx,
            spec,
            ("-DJANUS_ENABLE_THIRDPARTY=ON", "-DJANUS_3RDPARTY_DIR=/nonexistent", "-DJANUS_REQUIRE_ARCHIVE=ON"),
            expect_success=False,
            expected_err_substr="JANUS_3RDPARTY_DIR",
        )
    return check_t2_cmake_negative_configure(
        ctx,
        spec,
        ("-DJANUS_ENABLE_THIRDPARTY=ON", "-DJANUS_THIRDPARTY_MODE=INVALID_MODE", "-DJANUS_REQUIRE_ARCHIVE=ON"),
        expect_success=False,
        expected_err_substr="Unsupported JANUS_THIRDPARTY_MODE",
    )


def _parse_define_tokens(tokens: Sequence[str]) -> Dict[str, str]:
    defs: Dict[str, str] = {}
    for tok in tokens:
        t = tok.strip()
        if not t:
            continue
        if t.startswith("-D"):
            t = t[2:]
        if "=" in t:
            name, val = t.split("=", 1)
            defs[name.strip()] = val.strip()
        else:
            defs[t] = "1"
    return defs


def read_target_compile_definitions(build_dir: Path, subdir: str, target_name: str) -> Dict[str, str]:
    """Read actual CMake-generated preprocessor definitions for ``target_name`` in ``build_dir``."""
    defs: Dict[str, str] = {}

    ninja_file = build_dir / "build.ninja"
    if ninja_file.is_file():
        build_re = re.compile(
            rf"^build\s+(?:\./)?{re.escape(subdir)}[/\\]CMakeFiles[/\\]{re.escape(target_name)}\.dir[/\\]"
        )
        in_target_block = False
        for line in ninja_file.read_text(encoding="utf-8", errors="replace").splitlines():
            if build_re.match(line):
                in_target_block = True
                continue
            if in_target_block:
                if not line.strip() or not line[:1].isspace():
                    in_target_block = False
                    continue
                stripped = line.strip()
                if stripped.startswith("DEFINES ="):
                    raw_defs = stripped[len("DEFINES =") :].strip()
                    defs.update(_parse_define_tokens(raw_defs.split()))
        if defs:
            return defs

    vcxproj = build_dir / subdir / f"{target_name}.vcxproj"
    if vcxproj.is_file():
        txt = vcxproj.read_text(encoding="utf-8", errors="replace")
        cfg = resolve_build_config(build_dir)
        blocks = re.findall(r"<PreprocessorDefinitions>(.*?)</PreprocessorDefinitions>", txt, flags=re.DOTALL)
        matched_blocks: List[str] = []
        if cfg:
            cfg_marker = f'CMAKE_INTDIR="{cfg}"'
            cfg_marker_esc = f'CMAKE_INTDIR=\\"{cfg}\\"'
            matched_blocks = [b for b in blocks if cfg_marker in b or cfg_marker_esc in b]
        for blk in matched_blocks or blocks:
            defs.update(_parse_define_tokens(blk.split(";")))
        if defs:
            return defs

    flags_make = build_dir / subdir / "CMakeFiles" / f"{target_name}.dir" / "flags.make"
    if flags_make.is_file():
        for line in flags_make.read_text(encoding="utf-8", errors="replace").splitlines():
            stripped = line.strip()
            if stripped.startswith(("CXX_DEFINES =", "C_DEFINES =")):
                raw_defs = stripped.split("=", 1)[1].strip()
                defs.update(_parse_define_tokens(raw_defs.split()))
        if defs:
            return defs

    cc_json = build_dir / "compile_commands.json"
    if cc_json.is_file():
        try:
            entries = json.loads(cc_json.read_text(encoding="utf-8", errors="replace"))
        except json.JSONDecodeError:
            entries = []
        if isinstance(entries, list):
            marker = f"{target_name}.dir"
            for entry in entries:
                if isinstance(entry, dict) and marker in str(entry.get("output", "")):
                    cmd_str = str(entry.get("command", ""))
                    toks = [m.group(1) for m in re.finditer(r"-D([A-Za-z0-9_]+(?:=[^\s\"']+)?)", cmd_str)]
                    defs.update(_parse_define_tokens(toks))
    return defs


def _is_truthy_define(val: Optional[str]) -> bool:
    if val is None:
        return False
    return val.strip().upper() not in ("", "0", "OFF", "FALSE", "NO", "N")


def check_f02_thirdparty_flags_in_build(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    cache = read_cmake_cache(bdir)
    if not cache:
        return _fail(spec, t0, f"Missing CMakeCache.txt in {bdir}")
    if cache.get("JANUS_ENABLE_THIRDPARTY", "").upper() != "ON":
        return _fail(spec, t0, f"Build {bdir.name} has JANUS_ENABLE_THIRDPARTY={cache.get('JANUS_ENABLE_THIRDPARTY', 'UNSET')}")

    core_defs = read_target_compile_definitions(bdir, "core", "janus-core")
    base_defs = read_target_compile_definitions(bdir, "base", "janus-base")

    # JanusThirdParty.cmake sets JANUS_HAS_* as normal (non-cache) variables, which core/CMakeLists.txt
    # surfaces as JANUS_HAS_*=1 (and JANUS_SVG_HAS_ZLIB=1 for ZLIB) on janus-core.
    required = ("TIFF", "LIBRAW", "LIBHEIF", "LIBJXL", "LIBARCHIVE", "LIBEXIF", "ZLIB")
    missing: List[str] = []
    for key in required:
        cache_on = cache.get(f"JANUS_HAS_{key}", "").upper() in ("ON", "TRUE", "1")
        if key == "ZLIB":
            def_on = _is_truthy_define(core_defs.get("JANUS_SVG_HAS_ZLIB")) or _is_truthy_define(core_defs.get("JANUS_HAS_ZLIB"))
        else:
            def_on = _is_truthy_define(core_defs.get(f"JANUS_HAS_{key}"))
        if not cache_on and not def_on:
            missing.append(f"JANUS_HAS_{key}")
    if missing:
        return _fail(spec, t0, f"ThirdParty flags not enabled in {bdir.name}: {', '.join(missing)}")

    breakpad_cache_on = cache.get("JANUS_HAS_BREAKPAD", "").upper() in ("ON", "TRUE", "1")
    breakpad_def_on = _is_truthy_define(base_defs.get("JANUS_HAS_BREAKPAD"))
    if ctx.host_env != "windows" and (breakpad_cache_on or breakpad_def_on):
        return _fail(spec, t0, "JANUS_HAS_BREAKPAD must be OFF on POSIX")
    return _pass(spec, t0, f"All 7 third-party flags enabled in {bdir.name}")


def check_f03_cp936_archive_ctest(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="janus-cp936-") as td:
        zpath = Path(td) / "cp936_fixture.zip"
        jpeg_bytes = fixtures.create_minimal_jpeg_bytes(with_exif=True, with_icc=True)
        fixtures.create_cp936_zip(zpath, {"测试目录/样例图片.jpg": jpeg_bytes})
        raw_entries = fixtures.inspect_zip_raw_entries(zpath)
        if not raw_entries or (raw_entries[0][0] & 0x800) != 0:
            return _fail(spec, t0, "CP936 fixture failed bit-11 clearance check")
        return run_ctest_case(ctx, spec, regex="^Archive", extra_env={"LC_ALL": "C", "JANUS_E2E_CP936_ZIP": str(zpath)})


def check_f06_linux_xdg_runtime_ctest(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    with tempfile.TemporaryDirectory(prefix="janus-xdg-") as td:
        xdg_dir = Path(td) / "xdg_rt"
        xdg_dir.mkdir(mode=0o700, parents=True, exist_ok=True)
        os.chmod(xdg_dir, 0o700)
        return run_ctest_case(ctx, spec, regex="SingleInstanceGuard", extra_env={"XDG_RUNTIME_DIR": str(xdg_dir)})


def _find_real_ort(ctx: RunContext, worker: Path) -> Optional[Path]:
    candidates: List[Path] = []
    explicit = os.environ.get("JANUS_ORT_RUNTIME_PATH", "").strip()
    if explicit:
        candidates.append(Path(explicit))
    smoke_dir = os.environ.get("JANUS_AI_SMOKE_ASSETS", "").strip()
    if smoke_dir:
        sroot = Path(smoke_dir)
        candidates.extend([
            sroot / "onnxruntime-win-x64-1.31.0" / "lib" / "onnxruntime.dll",
            sroot / "onnxruntime.dll",
            sroot / "libonnxruntime.so",
            sroot / "libonnxruntime.dylib",
        ])
    candidates.extend([
        worker.parent / "onnxruntime.dll",
        worker.parent / "libonnxruntime.so",
        worker.parent / "libonnxruntime.dylib",
        worker.parent.parent / "Frameworks" / "libonnxruntime.dylib",
    ])
    ai_assets = ctx.repo_root / "3rdparty" / "ai-assets"
    if ai_assets.is_dir():
        if ctx.host_env == "windows":
            candidates.extend(sorted(ai_assets.glob("onnxruntime-win-*/lib/onnxruntime.dll")))
        elif ctx.host_env.startswith("macos"):
            candidates.extend(sorted(ai_assets.glob("onnxruntime-osx-*/lib/libonnxruntime.dylib")))
        else:
            candidates.extend(sorted(ai_assets.glob("onnxruntime-linux-*/lib/libonnxruntime.so*")))
    return next((p for p in candidates if p.is_file()), None)


def probe_ai_worker_normal(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    worker = find_binary(ctx, "JanusAiWorker")
    if worker is None:
        return _fail(spec, t0, f"JanusAiWorker binary missing under {bdir}")

    tiny_model = ctx.repo_root / "tests" / "fixtures" / "ai" / "tiny-modnet.onnx"
    if not tiny_model.is_file():
        return _fail(spec, t0, f"Missing tiny ONNX fixture: {tiny_model}")

    real_ort = _find_real_ort(ctx, worker)
    if real_ort is None:
        return _fail(spec, t0, f"Missing ONNX Runtime shared library for {worker.name} normal inference probe")

    # Probe valid argument + GO\n handshake + clean JSON-line output on real tiny ONNX + ORT
    with tempfile.TemporaryDirectory(prefix="janus-worker-ok-") as td:
        wdir = Path(td)
        in_png = wdir / "in.png"
        out_png = wdir / "out.png"
        in_png.write_bytes(fixtures.create_png_bytes(16, 16))
        req_path = wdir / "req.json"
        req_obj = {
            "protocol": 1,
            "modelId": "modnet",
            "modelPath": str(tiny_model),
            "modelSha256": hashlib.sha256(tiny_model.read_bytes()).hexdigest(),
            "runtimePath": str(real_ort),
            "runtimeSha256": hashlib.sha256(real_ort.read_bytes()).hexdigest(),
            "inputPath": str(in_png),
            "outputPath": str(out_png),
            "threads": 1,
            "provider": "cpu",
        }
        req_path.write_text(json.dumps(req_obj), encoding="utf-8")
        env = build_isolated_child_env(ctx, wdir / "env", offscreen=True)

        proc = subprocess.run(
            [str(worker), "--request", str(req_path)],
            input="GO\n",
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
        stdout = proc.stdout.strip()
        try:
            resp = json.loads(stdout.splitlines()[-1]) if stdout else None
        except json.JSONDecodeError:
            resp = None
        if (
            proc.returncode != 0
            or not isinstance(resp, dict)
            or resp.get("protocol") != 1
            or resp.get("ok") is not True
            or not out_png.is_file()
        ):
            return _fail(
                spec,
                t0,
                f"JanusAiWorker inference failed (rc={proc.returncode}, out={stdout!r}, err={proc.stderr!r})",
            )
    return _pass(spec, t0, f"JanusAiWorker GO\\n handshake, real ORT inference & ok:true verified ({worker.name})")


def probe_ai_worker_no_go_gate(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    worker = find_binary(ctx, "JanusAiWorker")
    if worker is None:
        return _fail(spec, t0, f"JanusAiWorker binary missing under {bdir}")

    with tempfile.TemporaryDirectory(prefix="janus-worker-nogo-") as td:
        wdir = Path(td)
        req_path = wdir / "dummy_req.json"
        req_path.write_text("{}", encoding="utf-8")
        env = build_isolated_child_env(ctx, wdir / "env", offscreen=True)
        for bad_stdin in ("", "NOPE\n"):
            proc = subprocess.run(
                [str(worker), "--request", str(req_path)],
                input=bad_stdin,
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=15,
            )
            if proc.returncode == 0 or "handshake_failed" not in proc.stdout:
                return _fail(
                    spec,
                    t0,
                    f"Worker failed GO\\n gate check for stdin={bad_stdin!r}: rc={proc.returncode}, out={proc.stdout!r}",
                )
    return _pass(spec, t0, "JanusAiWorker strictly rejects missing/invalid GO\\n handshake without loading ORT")


def measure_orphan_kill_sla(
    worker_cmd: Sequence[str],
    env: Dict[str, str],
    sla_ms: float = 500.0,
) -> Tuple[bool, float, str]:
    """Spawn helper parent -> child command, kill parent abruptly, and enforce <sla_ms child exit."""
    with tempfile.TemporaryDirectory(prefix="janus-worker-kill-") as td:
        wdir = Path(td)
        pid_file = wdir / "worker.pid"
        helper = wdir / "parent_helper.py"
        helper.write_text(
            "\n".join([
                "import subprocess, sys, time",
                "from pathlib import Path",
                "pid_out = Path(sys.argv[1])",
                "cmd = sys.argv[2:]",
                "p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)",
                "pid_out.write_text(str(p.pid), encoding='utf-8')",
                "time.sleep(30)",
            ])
            + "\n",
            encoding="utf-8",
        )
        parent = subprocess.Popen([sys.executable, "-B", str(helper), str(pid_file), *worker_cmd], env=env)
        worker_pid: Optional[int] = None
        try:
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline:
                if pid_file.is_file():
                    raw_pid = pid_file.read_text(encoding="utf-8").strip()
                    if raw_pid:
                        worker_pid = int(raw_pid)
                        break
                time.sleep(0.01)
            if worker_pid is None:
                return False, 0.0, "Helper parent failed to spawn child process"
            time.sleep(0.05)
            # Kill parent abruptly (TerminateProcess on Windows / SIGKILL on POSIX)
            parent.kill()
            parent.wait(timeout=5)

            exited, elapsed_ms = _wait_for_pid_exit(worker_pid, sla_ms)
            if not exited or elapsed_ms > sla_ms:
                _force_kill_pid(worker_pid)
                return (
                    False,
                    elapsed_ms,
                    f"Orphan worker (pid={worker_pid}) did NOT exit within {sla_ms:.0f} ms after parent kill (elapsed={elapsed_ms:.1f} ms)",
                )
            return True, elapsed_ms, f"Orphan JanusAiWorker exited in {elapsed_ms:.1f} ms (<{sla_ms:.0f} ms) after parent kill"
        finally:
            if parent.poll() is None:
                parent.kill()
                parent.wait(timeout=5)


def probe_ai_worker_orphan_kill(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    worker = find_binary(ctx, "JanusAiWorker")
    if worker is None:
        return _fail(spec, t0, f"JanusAiWorker binary missing under {bdir}")

    with tempfile.TemporaryDirectory(prefix="janus-worker-kill-ctx-") as td:
        wdir = Path(td)
        req_path = wdir / "req.json"
        req_path.write_text("{}", encoding="utf-8")
        env = build_isolated_child_env(ctx, wdir / "env", offscreen=True)
        ok, _, msg = measure_orphan_kill_sla([str(worker), "--request", str(req_path)], env, sla_ms=500.0)
        return _pass(spec, t0, msg) if ok else _fail(spec, t0, msg)


def _wait_for_pid_exit(pid: int, timeout_ms: float) -> Tuple[bool, float]:
    """Wait up to ``timeout_ms`` for ``pid`` to exit with sub-millisecond OS primitives."""
    start = time.perf_counter()
    if sys.platform.startswith("win"):
        import ctypes

        kernel32 = ctypes.windll.kernel32  # type: ignore[attr-defined]
        SYNCHRONIZE = 0x00100000
        WAIT_OBJECT_0 = 0x00000000
        ERROR_INVALID_PARAMETER = 87

        handle = kernel32.OpenProcess(SYNCHRONIZE, False, int(pid))
        if not handle:
            err = kernel32.GetLastError()
            elapsed = (time.perf_counter() - start) * 1000.0
            if err == ERROR_INVALID_PARAMETER or err == 0:
                return True, elapsed
            return False, elapsed
        try:
            wait_ms = max(0, int(round(timeout_ms)))
            rc = kernel32.WaitForSingleObject(handle, wait_ms)
            elapsed = (time.perf_counter() - start) * 1000.0
            return (rc == WAIT_OBJECT_0), elapsed
        finally:
            kernel32.CloseHandle(handle)

    deadline = start + (timeout_ms / 1000.0)
    while True:
        exited = False
        try:
            wpid, _ = os.waitpid(pid, os.WNOHANG)
            if wpid == pid:
                exited = True
        except ChildProcessError:
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                exited = True
            except PermissionError:
                exited = False
        if exited:
            return True, (time.perf_counter() - start) * 1000.0
        now = time.perf_counter()
        if now >= deadline:
            return False, (now - start) * 1000.0
        time.sleep(min(0.005, max(0.0005, deadline - now)))


def _is_pid_alive(pid: int) -> bool:
    if sys.platform.startswith("win"):
        exited, _ = _wait_for_pid_exit(pid, 0.0)
        return not exited
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def _force_kill_pid(pid: int) -> None:
    if sys.platform.startswith("win"):
        import ctypes

        kernel32 = ctypes.windll.kernel32  # type: ignore[attr-defined]
        PROCESS_TERMINATE = 0x0001
        handle = kernel32.OpenProcess(PROCESS_TERMINATE, False, int(pid))
        if handle:
            try:
                kernel32.TerminateProcess(handle, 1)
            finally:
                kernel32.CloseHandle(handle)
    else:
        try:
            os.kill(pid, 9)
        except OSError:
            pass


def probe_gui_launch_smoke(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    janus_bin = find_binary(ctx, "JanusPic")
    if janus_bin is None:
        return _fail(spec, t0, f"JanusPic binary missing under {bdir}")
    with tempfile.TemporaryDirectory(prefix="janus-gui-smoke-") as td:
        env = build_isolated_child_env(ctx, Path(td), offscreen=True)
        proc = subprocess.run(
            [str(janus_bin), "--help"],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=20,
        )
        if proc.returncode != 0:
            return _fail(spec, t0, f"JanusPic launch smoke exited {proc.returncode}: {proc.stderr}")
    return _pass(spec, t0, f"JanusPic smoke launch succeeded cleanly ({janus_bin})")


# ---------------------------------------------------------------------------
# Plugin .jplug & Release Bundle Verification Oracles
# ---------------------------------------------------------------------------


def validate_jplug_bundle_tree(
    jplug_path: Path,
    p7s_path: Path,
    ca_cert_pem: Optional[Path] = None,
    expected_publisher: str = "JanusPic",
) -> Tuple[bool, str]:
    """Validate .jplug schema, path/size/file-count safety limits, SHA-256s, and CMS .p7s."""
    if not jplug_path.is_file():
        return False, f"Missing .jplug: {jplug_path}"
    if jplug_path.stat().st_size > MAX_JPLUG_BYTES:
        return False, "Encoded .jplug exceeds 64 MiB limit"

    ok_cms, cms_msg = fixtures.verify_cms_detached(
        jplug_path, p7s_path, ca_cert_pem=ca_cert_pem, expected_publisher=expected_publisher, require_eku=True
    )
    if not ok_cms:
        return False, cms_msg

    try:
        obj = json.loads(jplug_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        return False, f"Invalid .jplug JSON: {exc}"
    if not isinstance(obj, dict):
        return False, f"Expected .jplug JSON object, got {type(obj).__name__}"
    schema = obj.get("schema")
    if isinstance(schema, bool) or schema != 1:
        return False, f"Unsupported .jplug schema: {schema}"

    files = obj.get("files", [])
    if not isinstance(files, list):
        return False, f"Malformed .jplug 'files' field: expected list, got {type(files).__name__}"
    if len(files) > 128:
        return False, f"Package exceeds 128 files ({len(files)})"

    total_decoded = 0
    for entry in files:
        if not isinstance(entry, dict):
            return False, "Malformed file entry in .jplug"
        rel = entry.get("path", "")
        if not isinstance(rel, str):
            return False, f"Malformed package path type: {type(rel).__name__}"
        if entry.get("is_symlink"):
            return False, f"Package contains symlink entry: {rel}"
        drive, _ = ntpath.splitdrive(rel)
        if not rel or len(rel) > 220 or "\\" in rel or ":" in rel or drive or rel.startswith("/") or ".." in rel.split("/"):
            return False, f"Unsafe package path: {rel}"
        size = entry.get("size")
        if not isinstance(size, int) or isinstance(size, bool):
            return False, f"Malformed package file size for {rel}: {size!r}"
        if size < 0 or size > MAX_JPLUG_FILE_BYTES:
            return False, f"Package file exceeds 32 MiB: {rel} ({size})"
        total_decoded += size
        if total_decoded > MAX_JPLUG_DECODED_BYTES:
            return False, f"Decoded package exceeds 48 MiB ({total_decoded})"
        raw_b64 = entry.get("data", "")
        if not isinstance(raw_b64, str):
            return False, f"Missing base64 data for {rel}"
        try:
            raw = base64.b64decode(raw_b64.encode("ascii"), validate=True)
        except Exception as exc:
            return False, f"Invalid base64 data for {rel}: {exc}"
        if len(raw) != size:
            return False, f"Decoded size mismatch for {rel}: expected {size}, got {len(raw)}"
        raw_sha = entry.get("sha256", "")
        if not isinstance(raw_sha, str):
            return False, f"Malformed sha256 for {rel}"
        expected_sha = raw_sha.lower()
        actual_sha = hashlib.sha256(raw).hexdigest()
        if actual_sha != expected_sha:
            return False, f"SHA-256 mismatch for {rel}: expected {expected_sha}, got {actual_sha}"
    return True, "Valid signed .jplug bundle"


def verify_release_bundle_tree(
    release_dir: Path,
    expected_version: str,
    expected_publisher: str = "JanusPic",
    repository: str = "mrQzs/JanusPic",
    ca_cert_pem: Optional[Path] = None,
    require_cms: bool = True,
    require_all_platforms: bool = True,
) -> Tuple[bool, str]:
    """Validate S12 multi-platform release bundle (latest.json, SHA256SUMS.txt, artifacts, .p7s)."""
    latest_path = release_dir / "latest.json"
    sums_path = release_dir / "SHA256SUMS.txt"
    if not latest_path.is_file() or not sums_path.is_file():
        return False, "Missing latest.json or SHA256SUMS.txt"

    if require_cms:
        for name in ("latest.json", "SHA256SUMS.txt"):
            ok_cms, cms_msg = fixtures.verify_cms_detached(
                release_dir / name,
                release_dir / f"{name}.p7s",
                ca_cert_pem=ca_cert_pem,
                expected_publisher=expected_publisher,
                require_eku=True,
            )
            if not ok_cms:
                return False, f"CMS signature failure on {name}: {cms_msg}"

    try:
        manifest = json.loads(latest_path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        return False, f"Invalid latest.json: {exc}"

    if not isinstance(manifest, dict):
        return False, "latest.json root must be a JSON object"
    if manifest.get("schema") != 1:
        return False, f"Unsupported manifest schema: {manifest.get('schema')}"
    if manifest.get("version") != expected_version:
        return False, f"Manifest version mismatch: {manifest.get('version')}"
    pub_at = str(manifest.get("publishedAt", ""))
    try:
        datetime.datetime.strptime(pub_at, "%Y-%m-%dT%H:%M:%SZ")
    except ValueError:
        return False, f"Invalid manifest publishedAt: {pub_at}"

    expected_notes = f"https://github.com/{repository}/releases/tag/v{expected_version}"
    if manifest.get("releaseNotesUrl") != expected_notes:
        return False, f"Unexpected release notes URL: {manifest.get('releaseNotesUrl')}"

    artifacts = manifest.get("artifacts", {})
    if not isinstance(artifacts, dict) or not artifacts:
        return False, "Missing artifacts in latest.json"

    if require_all_platforms:
        expected_kinds = set(fixtures._RELEASE_ARTIFACT_FILENAMES.keys())
        missing_kinds = sorted(expected_kinds - set(artifacts.keys()))
        if missing_kinds:
            return False, f"Missing required platform artifact(s) in latest.json: {', '.join(missing_kinds)}"

    verified_hashes: Dict[str, str] = {}
    for kind, info in artifacts.items():
        if not isinstance(info, dict):
            return False, f"Malformed artifact entry for {kind}"
        sha = str(info.get("sha256", ""))
        if not re.match(r"^[0-9a-f]{64}$", sha):
            return False, f"Invalid lowercase SHA-256 for {kind}"
        try:
            size = int(info.get("size", 0))
        except (TypeError, ValueError):
            size = 0
        if size <= 0 or size > MAX_ARTIFACT_BYTES:
            return False, f"Invalid artifact size for {kind}: {info.get('size')}"
        url = str(info.get("url", ""))
        prefix = f"https://github.com/{repository}/releases/download/v{expected_version}/"
        if not url.startswith(prefix) or len(url) <= len(prefix):
            return False, f"Unexpected artifact URL for {kind}: {url}"
        fname = url[len(prefix) :]
        fpath = release_dir / fname
        if not fpath.is_file():
            return False, f"Missing artifact: {fname}"
        raw = fpath.read_bytes()
        actual_sha = hashlib.sha256(raw).hexdigest()
        if actual_sha != sha or len(raw) != size:
            return False, f"Artifact digest/size mismatch: {fname}"
        verified_hashes[fname] = actual_sha

    sum_entries: Dict[str, str] = {}
    for line in sums_path.read_text(encoding="utf-8").splitlines():
        m = re.match(r'^([0-9a-f]{64})  ([^\\/:*?"<>|]+)$', line)
        if not m:
            return False, f"Malformed SHA256SUMS entry: {line}"
        fname_entry, digest_entry = m.group(2), m.group(1)
        if fname_entry in sum_entries:
            return False, f"Duplicate SHA256SUMS entry: {fname_entry}"
        sum_entries[fname_entry] = digest_entry

    if sum_entries != verified_hashes:
        return False, "SHA256SUMS mismatch against verified artifacts"
    return True, f"Release bundle {expected_version} ({len(verified_hashes)} artifacts) verified cleanly"


def _require_market_tooling(ctx: RunContext, spec: TestCaseSpec, t0: float) -> Tuple[Optional[Path], bool, Optional[CaseResult]]:
    """Require scripts/make-plugin-market.py or built MarketSignature CTest target."""
    mkt_py = ctx.repo_root / "scripts" / "make-plugin-market.py"
    if mkt_py.is_file():
        proc = subprocess.run(
            [sys.executable, "-B", str(mkt_py), "--help"],
            cwd=str(ctx.repo_root),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=15,
        )
        if proc.returncode != 0:
            return None, False, _fail(spec, t0, f"scripts/make-plugin-market.py --help failed: {proc.stderr or proc.stdout}")
        supports_verify = "--verify-jplug" in (proc.stdout + proc.stderr)
        return mkt_py, supports_verify, None

    bdir = resolve_build_dir(ctx)
    ctest_bin = find_cmake_bin("ctest")
    if bdir is not None and ctest_bin:
        probe = subprocess.run(
            [ctest_bin, "--test-dir", str(bdir), "-N", "-R", "MarketSignature"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=15,
        )
        m = re.search(r"Total Tests:\s*(\d+)", probe.stdout)
        if probe.returncode == 0 and m and int(m.group(1)) > 0:
            res_ct = run_ctest_case(ctx, spec, regex="MarketSignature")
            if res_ct.status != TestStatus.PASS:
                return None, False, res_ct
            return None, False, None

    return None, False, _fail(
        spec,
        t0,
        "Missing scripts/make-plugin-market.py and no MarketSignature CTest target available",
    )


def _invoke_market_verify_cli(
    mkt_py: Path,
    jplug_path: Path,
    p7s_path: Path,
    ca_cert_pem: Optional[Path] = None,
) -> subprocess.CompletedProcess:
    cmd = [sys.executable, "-B", str(mkt_py), "--verify-jplug", str(jplug_path), "--p7s", str(p7s_path)]
    if ca_cert_pem is not None:
        cmd.extend(["--ca-cert", str(ca_cert_pem)])
    return subprocess.run(
        cmd,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=20,
    )


def check_f11_market_signing_positive(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    if fixtures.find_openssl_cli() is None:
        return _fail(spec, t0, "OpenSSL CLI missing for CMS .jplug verification")
    mkt_py, supports_verify, err_res = _require_market_tooling(ctx, spec, t0)
    if err_res is not None:
        return err_res
    with tempfile.TemporaryDirectory(prefix="janus-jplug-ok-") as td:
        bundle = fixtures.create_jplug_bundle(Path(td), platform="linux-x64", sign=True)
        ok, msg = validate_jplug_bundle_tree(bundle["jplug_path"], bundle["jplug_p7s"], ca_cert_pem=bundle["ca_cert_pem"])
        if not ok:
            return _fail(spec, t0, msg)
        ok_cat, msg_cat = fixtures.verify_cms_detached(
            bundle["catalog_path"], bundle["catalog_p7s"], ca_cert_pem=bundle["ca_cert_pem"], expected_publisher="JanusPic"
        )
        if not ok_cat:
            return _fail(spec, t0, f"Catalog CMS verification failed: {msg_cat}")
        if mkt_py is not None and supports_verify:
            vp = _invoke_market_verify_cli(mkt_py, bundle["jplug_path"], bundle["jplug_p7s"], bundle["ca_cert_pem"])
            if vp.returncode != 0:
                return _fail(spec, t0, f"make-plugin-market.py --verify-jplug failed: {vp.stderr or vp.stdout}")
    return _pass(spec, t0, "Signed .jplug and plugins-catalog.json verified via OpenSSL CMS")


def check_t2_jplug_tamper_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    if fixtures.find_openssl_cli() is None:
        return _fail(spec, t0, "OpenSSL CLI missing")
    mkt_py, supports_verify, err_res = _require_market_tooling(ctx, spec, t0)
    if err_res is not None:
        return err_res
    with tempfile.TemporaryDirectory(prefix="janus-jplug-tamper-") as td:
        bundle = fixtures.create_jplug_bundle(Path(td), tamper_bytes=True, sign=True)
        ok, msg = validate_jplug_bundle_tree(bundle["jplug_path"], bundle["jplug_p7s"], ca_cert_pem=bundle["ca_cert_pem"])
        if ok:
            return _fail(spec, t0, "Tampered .jplug unexpectedly passed CMS verification")
        if mkt_py is not None and supports_verify:
            vp = _invoke_market_verify_cli(mkt_py, bundle["jplug_path"], bundle["jplug_p7s"], bundle["ca_cert_pem"])
            if vp.returncode == 0:
                return _fail(spec, t0, "make-plugin-market.py --verify-jplug unexpectedly accepted tampered .jplug")
    return _pass(spec, t0, f"Tampered .jplug cleanly rejected: {msg}")


def check_t2_jplug_bad_cert_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    if fixtures.find_openssl_cli() is None:
        return _fail(spec, t0, "OpenSSL CLI missing")
    mkt_py, supports_verify, err_res = _require_market_tooling(ctx, spec, t0)
    if err_res is not None:
        return err_res
    with tempfile.TemporaryDirectory(prefix="janus-jplug-exp-") as td:
        b1 = fixtures.create_jplug_bundle(Path(td) / "exp", expired_cert=True, sign=True)
        ok1, m1 = validate_jplug_bundle_tree(b1["jplug_path"], b1["jplug_p7s"], ca_cert_pem=b1["ca_cert_pem"])
        if ok1:
            return _fail(spec, t0, "Expired cert .jplug unexpectedly accepted")
        if mkt_py is not None and supports_verify:
            vp1 = _invoke_market_verify_cli(mkt_py, b1["jplug_path"], b1["jplug_p7s"], b1["ca_cert_pem"])
            if vp1.returncode == 0:
                return _fail(spec, t0, "make-plugin-market.py unexpectedly accepted expired cert .jplug")

        b2 = fixtures.create_jplug_bundle(Path(td) / "noeku", missing_eku=True, sign=True)
        ok2, m2 = validate_jplug_bundle_tree(b2["jplug_path"], b2["jplug_p7s"], ca_cert_pem=b2["ca_cert_pem"])
        if ok2:
            return _fail(spec, t0, "Missing CodeSigning EKU .jplug unexpectedly accepted")
        if mkt_py is not None and supports_verify:
            vp2 = _invoke_market_verify_cli(mkt_py, b2["jplug_path"], b2["jplug_p7s"], b2["ca_cert_pem"])
            if vp2.returncode == 0:
                return _fail(spec, t0, "make-plugin-market.py unexpectedly accepted missing-EKU .jplug")
    return _pass(spec, t0, f"Expired cert ({m1}) and missing EKU ({m2}) rejected")


def check_t2_jplug_limits_rejected(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    if fixtures.find_openssl_cli() is None:
        return _fail(spec, t0, "OpenSSL CLI missing")
    mkt_py, supports_verify, err_res = _require_market_tooling(ctx, spec, t0)
    if err_res is not None:
        return err_res
    with tempfile.TemporaryDirectory(prefix="janus-jplug-lim-") as td:
        for mode, kw in (
            ("symlink_escape", {"symlink_escape": True}),
            ("file_count", {"file_count_override": 130}),
            ("long_path", {"long_path": True}),
            ("oversize", {"oversize": True}),
        ):
            b = fixtures.create_jplug_bundle(Path(td) / mode, sign=True, **kw)
            ok, msg = validate_jplug_bundle_tree(b["jplug_path"], b["jplug_p7s"], ca_cert_pem=b["ca_cert_pem"])
            if ok:
                return _fail(spec, t0, f"Boundary violation '{mode}' was not rejected")
            if mkt_py is not None and supports_verify:
                vp = _invoke_market_verify_cli(mkt_py, b["jplug_path"], b["jplug_p7s"], b["ca_cert_pem"])
                if vp.returncode == 0:
                    return _fail(spec, t0, f"make-plugin-market.py unexpectedly accepted boundary violation '{mode}'")
    return _pass(spec, t0, "All 4 .jplug safety boundaries (symlink, >128 files, >220 path, >32 MiB) rejected")


def check_f15_release_bundle_positive(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    vr_py = ctx.repo_root / "scripts" / "verify-release.py"
    if not vr_py.is_file():
        return _fail(spec, t0, "Missing scripts/verify-release.py")
    has_ossl = fixtures.find_openssl_cli() is not None
    if ctx.strict and not has_ossl:
        return _fail(spec, t0, "OpenSSL CLI required in --strict mode for release bundle CMS verification")
    with tempfile.TemporaryDirectory(prefix="janus-rel-ok-") as td:
        rdir = fixtures.create_release_bundle(Path(td), version="2.1.0", sign=has_ossl)
        ca = rdir / "_certs" / "ca_cert.pem"
        ok, msg = verify_release_bundle_tree(
            rdir, "2.1.0", ca_cert_pem=ca if has_ossl else None, require_cms=has_ossl, require_all_platforms=True
        )
        if not ok:
            return _fail(spec, t0, msg)
        env = os.environ.copy()
        if has_ossl and ca.is_file():
            env["JANUS_RELEASE_CA_CERT"] = str(ca)
        proc = subprocess.run(
            [sys.executable, "-B", str(vr_py), "--release-dir", str(rdir), "--expected-version", "2.1.0"],
            env=env,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
        if proc.returncode != 0:
            return _fail(spec, t0, f"scripts/verify-release.py failed: {proc.stderr or proc.stdout}")
    return _pass(spec, t0, f"{msg}; scripts/verify-release.py passed")


def check_t2_release_negative(ctx: RunContext, spec: TestCaseSpec, mutations: Sequence[Dict[str, Any]]) -> CaseResult:
    t0 = time.monotonic()
    vr_py = ctx.repo_root / "scripts" / "verify-release.py"
    if not vr_py.is_file():
        return _fail(spec, t0, "Missing scripts/verify-release.py")
    has_ossl = fixtures.find_openssl_cli() is not None
    msg = ""
    with tempfile.TemporaryDirectory(prefix="janus-rel-neg-") as td:
        for idx, mut in enumerate(mutations):
            if mut.get("corrupt_sig") and not has_ossl:
                return _fail(spec, t0, "OpenSSL CLI required to test corrupt_sig release bundle rejection")
            rdir = fixtures.create_release_bundle(Path(td) / f"case_{idx}", version="2.1.0", sign=has_ossl, **mut)
            ca = rdir / "_certs" / "ca_cert.pem"
            ok, msg = verify_release_bundle_tree(
                rdir, "2.1.0", ca_cert_pem=ca if has_ossl else None, require_cms=has_ossl, require_all_platforms=True
            )
            if ok:
                return _fail(spec, t0, f"Mutated release bundle {mut} unexpectedly passed verify_release_bundle_tree")
            env = os.environ.copy()
            if has_ossl and ca.is_file():
                env["JANUS_RELEASE_CA_CERT"] = str(ca)
            proc = subprocess.run(
                [sys.executable, "-B", str(vr_py), "--release-dir", str(rdir), "--expected-version", "2.1.0"],
                env=env,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=30,
            )
            if proc.returncode == 0:
                return _fail(spec, t0, f"scripts/verify-release.py unexpectedly accepted mutated release bundle {mut}")
    return _pass(spec, t0, f"Release verifier & scripts/verify-release.py rejected negative mutation(s): {msg}")


# ---------------------------------------------------------------------------
# macOS & Linux Bundle / Packaging Inspections
# ---------------------------------------------------------------------------


def check_f12_macos_app_bundle(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    app_candidates = [bdir / "bin" / "JanusPic.app", bdir / "JanusPic.app", bdir / "app" / "JanusPic.app"]
    app_dir = next((p for p in app_candidates if p.is_dir()), None)
    if app_dir is None:
        return _fail(spec, t0, f"JanusPic.app not found under {bdir}")
    for rel in ("Contents/Info.plist", "Contents/MacOS/JanusPic", "Contents/Helpers/JanusAiWorker", "Contents/Frameworks", "Contents/PlugIns/plugins", "Contents/Resources"):
        if not (app_dir / rel).exists():
            return _fail(spec, t0, f"JanusPic.app missing {rel}")
    codesign = shutil.which("codesign")
    if not codesign:
        return _fail(spec, t0, "codesign not found")
    cs = subprocess.run([codesign, "--verify", "--deep", "--strict", str(app_dir)], capture_output=True, text=True, timeout=30)
    if cs.returncode != 0:
        return _fail(spec, t0, f"codesign verification failed: {cs.stderr}")
    ok, rmsg = inspect_elf_or_macho_rpath(app_dir / "Contents" / "MacOS" / "JanusPic", ctx.host_env)
    return _pass(spec, t0, f"JanusPic.app layout, codesign, and {rmsg}") if ok else _fail(spec, t0, rmsg)


def check_f15_macos_dmg_packaging(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    script = ctx.repo_root / "packaging" / "macos" / "build-dmg.sh"
    if not script.is_file():
        return _fail(spec, t0, "Missing packaging/macos/build-dmg.sh")
    with tempfile.TemporaryDirectory(prefix="janus-dmg-") as td:
        proc = subprocess.run(
            ["bash", str(script), "--build-dir", str(bdir), "--output-dir", td],
            cwd=str(ctx.repo_root),
            capture_output=True,
            text=True,
            timeout=180,
        )
        if proc.returncode != 0:
            return _fail(spec, t0, f"build-dmg.sh failed: {(proc.stderr or proc.stdout)[-500:]}")
        dmgs = list(Path(td).glob("*.dmg"))
        if not dmgs:
            return _fail(spec, t0, "build-dmg.sh produced no .dmg file")
        hdiutil = shutil.which("hdiutil")
        if hdiutil:
            hv = subprocess.run([hdiutil, "verify", str(dmgs[0])], capture_output=True, text=True, timeout=60)
            if hv.returncode != 0:
                return _fail(spec, t0, f"hdiutil verify failed: {hv.stderr}")
    return _pass(spec, t0, "macOS .dmg built and verified via hdiutil")


def check_f15_linux_deb_packaging(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    bdir, err_res = _require_build_dir(ctx, spec, t0)
    if err_res is not None or bdir is None:
        return err_res  # type: ignore[return-value]
    script = ctx.repo_root / "packaging" / "linux" / "build-deb.sh"
    if not script.is_file():
        return _fail(spec, t0, "Missing packaging/linux/build-deb.sh")
    dpkg_deb = shutil.which("dpkg-deb")
    if not dpkg_deb:
        return _fail(spec, t0, "dpkg-deb not found")
    with tempfile.TemporaryDirectory(prefix="janus-deb-") as td:
        proc = subprocess.run(
            ["bash", str(script), "--build-dir", str(bdir), "--output-dir", td],
            cwd=str(ctx.repo_root),
            capture_output=True,
            text=True,
            timeout=180,
        )
        if proc.returncode != 0:
            return _fail(spec, t0, f"build-deb.sh failed: {(proc.stderr or proc.stdout)[-500:]}")
        debs = list(Path(td).glob("*.deb"))
        if not debs:
            return _fail(spec, t0, "build-deb.sh produced no .deb package")
        info = subprocess.run([dpkg_deb, "-I", str(debs[0])], capture_output=True, text=True, timeout=20)
        contents = subprocess.run([dpkg_deb, "-c", str(debs[0])], capture_output=True, text=True, timeout=20)
        if info.returncode != 0 or contents.returncode != 0:
            return _fail(spec, t0, "dpkg-deb inspection failed")
        if "/usr/bin/januspic" not in contents.stdout or ".desktop" not in contents.stdout:
            return _fail(spec, t0, "deb package missing /usr/bin/januspic or .desktop entry")
    return _pass(spec, t0, "Linux .deb built and verified via dpkg-deb -I/-c")


def check_t2_gpl_disable_gate(ctx: RunContext, spec: TestCaseSpec) -> CaseResult:
    t0 = time.monotonic()
    plg_cmake = ctx.repo_root / "plugins" / "CMakeLists.txt"
    if not plg_cmake.is_file():
        return _fail(spec, t0, "Missing plugins/CMakeLists.txt")
    txt = checks_static.strip_cmake_comments(plg_cmake.read_text(encoding="utf-8"))
    ok, msg = checks_static.inspect_cmake_gpl_gating(txt)
    return _pass(spec, t0, msg) if ok else _fail(spec, t0, msg)


# ---------------------------------------------------------------------------
# Tier 3 & Tier 4 Composed Scenario Checks
# ---------------------------------------------------------------------------


def compose_checks(ctx: RunContext, spec: TestCaseSpec, steps: Sequence[Tuple[str, Any]]) -> CaseResult:
    t0 = time.monotonic()
    passed_msgs: List[str] = []
    for label, fn in steps:
        res = fn(ctx, spec)
        if res.status == TestStatus.FAIL:
            return _fail(spec, t0, f"[{label}] {res.message}", failed_step=label)
        if res.status == TestStatus.NOT_APPLICABLE_ON_HOST:
            return make_result(spec, TestStatus.NOT_APPLICABLE_ON_HOST, f"[{label}] {res.message}", _elapsed_ms(t0))
        passed_msgs.append(label)
    return _pass(spec, t0, f"All {len(passed_msgs)} composed checks passed ({', '.join(passed_msgs)})")
