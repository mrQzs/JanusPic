#!/usr/bin/env python3
"""Assemble, relocate, bundle licenses, and sign JanusPic.app on macOS."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys


OTOOL_DEP_RE = re.compile(r"^\s+(\S+)\s+\(compatibility version ")


def run(cmd: list[str], check: bool = True) -> subprocess.CompletedProcess[str]:
    proc = subprocess.run(cmd, check=False, capture_output=True, text=True)
    if check and proc.returncode != 0:
        if proc.stdout:
            sys.stderr.write(proc.stdout)
        if proc.stderr:
            sys.stderr.write(proc.stderr)
        raise subprocess.CalledProcessError(
            proc.returncode, cmd, output=proc.stdout, stderr=proc.stderr
        )
    return proc


def is_macho(path: Path) -> bool:
    if path.is_symlink() or not path.is_file():
        return False
    with path.open("rb") as f:
        magic = f.read(4)
    return magic in (
        b"\xfe\xed\xfa\xce",
        b"\xce\xfa\xed\xfe",
        b"\xfe\xed\xfa\xcf",
        b"\xcf\xfa\xed\xfe",
        b"\xca\xfe\xba\xbe",
        b"\xbe\xba\xfe\xca",
    )


def is_external_non_system_dep(dep: str) -> bool:
    if dep.startswith(("@rpath/", "@loader_path/", "@executable_path/")):
        return False
    if dep.startswith(("/System/Library/", "/usr/lib/")):
        return False
    return dep.startswith("/")


def normalize_file_permissions(path: Path) -> None:
    if path.is_symlink() or not path.is_file():
        return
    mode = path.stat().st_mode
    rw_mode = mode | stat.S_IRUSR | stat.S_IWUSR
    if rw_mode != mode:
        path.chmod(rw_mode)
        mode = rw_mode
    is_exec = (
        is_macho(path)
        or bool(mode & stat.S_IXUSR)
        or path.parent.name in ("MacOS", "Helpers")
        or path.suffix == ".dylib"
    )
    target_mode = 0o755 if is_exec else 0o644
    if stat.S_IMODE(mode) != target_mode:
        path.chmod(target_mode)


def normalize_tree_permissions(root: Path) -> None:
    if root.is_symlink() or not root.exists():
        return
    if root.is_file():
        normalize_file_permissions(root)
        return
    if stat.S_IMODE(root.stat().st_mode) != 0o755:
        root.chmod(0o755)
    for dirpath, dirnames, filenames in os.walk(root, topdown=True, followlinks=False):
        current = Path(dirpath)
        for dname in dirnames:
            dpath = current / dname
            if not dpath.is_symlink() and stat.S_IMODE(dpath.stat().st_mode) != 0o755:
                dpath.chmod(0o755)
        for fname in filenames:
            normalize_file_permissions(current / fname)


def copy_if_newer(src: Path, dst: Path) -> None:
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.is_symlink() or dst.is_file():
        if dst.is_symlink() or src.stat().st_mtime > dst.stat().st_mtime or src.stat().st_size != dst.stat().st_size:
            if not dst.is_symlink():
                mode = dst.stat().st_mode
                if (mode & (stat.S_IRUSR | stat.S_IWUSR)) != (stat.S_IRUSR | stat.S_IWUSR):
                    dst.chmod(mode | stat.S_IRUSR | stat.S_IWUSR)
            dst.unlink()
        else:
            normalize_file_permissions(dst)
            return
    shutil.copy2(src, dst, follow_symlinks=True)
    normalize_file_permissions(dst)


def otool_install_ids(path: Path) -> set[str]:
    proc = run(["otool", "-D", str(path)], check=True)
    ids: set[str] = set()
    for line in proc.stdout.splitlines():
        s = line.strip()
        if s and not s.endswith(":"):
            ids.add(s)
    return ids


def otool_deps(path: Path) -> list[str]:
    install_ids = otool_install_ids(path)
    proc = run(["otool", "-L", str(path)], check=True)
    deps: list[str] = []
    seen: set[str] = set()
    for line in proc.stdout.splitlines():
        m = OTOOL_DEP_RE.match(line)
        if m:
            dep = m.group(1)
            if dep in install_ids or dep in seen:
                continue
            seen.add(dep)
            deps.append(dep)
    return deps


def otool_rpaths(path: Path) -> list[str]:
    proc = run(["otool", "-l", str(path)], check=True)
    rpaths: list[str] = []
    lines = proc.stdout.splitlines()
    for idx, line in enumerate(lines):
        if line.strip() == "cmd LC_RPATH":
            for j in range(idx + 1, min(idx + 5, len(lines))):
                s = lines[j].strip()
                if s.startswith("path "):
                    rpaths.append(s[5:].split(" (offset ", 1)[0])
                    break
    return rpaths


def add_rpath_if_missing(macho: Path, rpath: str, existing: set[str]) -> None:
    norm_target = rpath.rstrip("/")
    if any(rp.rstrip("/") == norm_target for rp in existing):
        return
    normalize_file_permissions(macho)
    run(["install_name_tool", "-add_rpath", rpath, str(macho)], check=True)
    existing.add(rpath)


def collect_machos(app_dir: Path) -> list[Path]:
    contents = app_dir / "Contents"
    out: list[Path] = []
    for sub in ("MacOS", "Helpers", "Frameworks", "PlugIns", "Resources/plugins"):
        base = contents / sub
        if not base.exists() or base.is_symlink():
            continue
        for p in sorted(base.rglob("*")):
            if not p.is_symlink() and is_macho(p):
                out.append(p)
    return out


def relocate_and_bundle_deps(app_dir: Path, runtime_dir: Path) -> None:
    frameworks_dir = app_dir / "Contents" / "Frameworks"
    frameworks_dir.mkdir(parents=True, exist_ok=True)
    macos_dir = app_dir / "Contents" / "MacOS"

    source_dirs: dict[Path, Path] = {}
    external_search_dirs: list[Path] = []
    for seed in (
        runtime_dir,
        Path("/opt/homebrew/lib"),
        Path("/usr/local/lib"),
        *(Path(p) / "lib" for p in os.environ.get("CMAKE_PREFIX_PATH", "").replace(";", ":").split(":") if p.strip()),
    ):
        if seed.is_dir() and seed not in external_search_dirs:
            external_search_dirs.append(seed)

    def register_external_source(bundled_file: Path, original_file: Path) -> None:
        real_parent = original_file.resolve().parent
        source_dirs[bundled_file] = real_parent
        if real_parent.is_dir() and real_parent not in external_search_dirs:
            external_search_dirs.insert(0, real_parent)

    # Iterate until fixed point because copied 3rd-party dylibs may themselves reference other dylibs.
    processed: set[Path] = set()
    while True:
        machos = collect_machos(app_dir)
        pending = [m for m in machos if m not in processed]
        if not pending:
            break
        for macho in pending:
            processed.add(macho)
            normalize_file_permissions(macho)
            origin_dir = source_dirs.get(macho, macho.parent)
            orig_rpaths = otool_rpaths(macho)

            rpath_search_dirs: list[Path] = []
            for rp in orig_rpaths:
                expanded = rp
                if expanded.startswith("@loader_path"):
                    expanded = str(origin_dir) + expanded[len("@loader_path"):]
                elif expanded.startswith("@executable_path"):
                    expanded = str(macos_dir) + expanded[len("@executable_path"):]
                cand_dir = Path(expanded)
                if cand_dir.is_dir() and cand_dir not in rpath_search_dirs:
                    rpath_search_dirs.append(cand_dir)
            for extra_dir in (origin_dir, *external_search_dirs):
                if extra_dir.is_dir() and extra_dir not in rpath_search_dirs:
                    rpath_search_dirs.append(extra_dir)

            # Fix LC_ID_DYLIB for any dylib inside Contents/Frameworks
            if macho.parent == frameworks_dir and macho.suffix == ".dylib":
                run(["install_name_tool", "-id", f"@rpath/{macho.name}", str(macho)], check=True)

            deps = otool_deps(macho)
            needs_rpath = any(d.startswith("@rpath/") for d in deps)
            for dep in deps:
                if is_external_non_system_dep(dep):
                    needs_rpath = True
                    if ".framework/" in dep:
                        fw_rel = dep[dep.find(".framework/") - len(dep.split(".framework/")[0].rsplit("/", 1)[-1]):]
                        new_dep = f"@rpath/{fw_rel}"
                        run(["install_name_tool", "-change", dep, new_dep, str(macho)], check=True)
                        continue
                    dep_path = Path(dep)
                    if not dep_path.exists():
                        for sdir in rpath_search_dirs:
                            alt = sdir / dep_path.name
                            if alt.is_file():
                                dep_path = alt
                                break
                    if not dep_path.exists():
                        raise FileNotFoundError(f"Unbundled dependency {dep} referenced by {macho}")
                    bundled = frameworks_dir / dep_path.name
                    if not bundled.exists():
                        copy_if_newer(dep_path, bundled)
                        register_external_source(bundled, dep_path)
                        processed.discard(bundled)
                    run(["install_name_tool", "-change", dep, f"@rpath/{dep_path.name}", str(macho)], check=True)
                elif dep.startswith("@rpath/") and ".framework/" not in dep:
                    needs_rpath = True
                    rel_after = dep[len("@rpath/"):]
                    lib_name = Path(rel_after).name
                    bundled = frameworks_dir / lib_name
                    if not bundled.exists():
                        found_src: Path | None = None
                        for sdir in rpath_search_dirs:
                            for cand in (sdir / rel_after, sdir / lib_name):
                                if cand.is_file():
                                    found_src = cand
                                    break
                            if found_src is not None:
                                break
                        if found_src is None:
                            raise FileNotFoundError(f"Unbundled @rpath dependency {dep} referenced by {macho}")
                        copy_if_newer(found_src, bundled)
                        register_external_source(bundled, found_src)
                        processed.discard(bundled)
                    if dep != f"@rpath/{lib_name}":
                        run(["install_name_tool", "-change", dep, f"@rpath/{lib_name}", str(macho)], check=True)
                elif dep.startswith("@loader_path/") and ".framework/" not in dep:
                    rel_after = dep[len("@loader_path/"):]
                    if not (macho.parent / rel_after).exists():
                        cand = origin_dir / rel_after
                        if not cand.is_file():
                            for sdir in rpath_search_dirs:
                                alt = sdir / Path(rel_after).name
                                if alt.is_file():
                                    cand = alt
                                    break
                        if not cand.is_file():
                            raise FileNotFoundError(f"Unbundled @loader_path dependency {dep} referenced by {macho}")
                        needs_rpath = True
                        bundled = frameworks_dir / cand.name
                        if not bundled.exists():
                            copy_if_newer(cand, bundled)
                            register_external_source(bundled, cand)
                            processed.discard(bundled)
                        run(["install_name_tool", "-change", dep, f"@rpath/{cand.name}", str(macho)], check=True)

            existing_rpaths = set(orig_rpaths)
            for rp in list(existing_rpaths):
                if rp.startswith(("/Users/", "/opt/homebrew/", "/usr/local/")):
                    run(["install_name_tool", "-delete_rpath", rp, str(macho)], check=True)
                    existing_rpaths.discard(rp)

            if needs_rpath:
                if macho.parent.name in ("MacOS", "Helpers"):
                    add_rpath_if_missing(macho, "@executable_path/../Frameworks", existing_rpaths)
                    add_rpath_if_missing(macho, "@loader_path/../Frameworks", existing_rpaths)
                else:
                    rel_fw = os.path.relpath(frameworks_dir, macho.parent).replace("\\", "/")
                    loader_rpath = "@loader_path" if rel_fw == "." else f"@loader_path/{rel_fw}"
                    add_rpath_if_missing(macho, loader_rpath, existing_rpaths)


def copy_dir_contents(src_dir: Path, dst_dir: Path) -> None:
    if not src_dir.is_dir():
        raise FileNotFoundError(f"Required license directory missing: {src_dir}")
    dst_dir.mkdir(parents=True, exist_ok=True)
    for item in sorted(src_dir.rglob("*")):
        if item.is_symlink():
            continue
        rel = item.relative_to(src_dir)
        target = dst_dir / rel
        if item.is_dir():
            target.mkdir(parents=True, exist_ok=True)
        elif item.is_file():
            copy_if_newer(item, target)


def bundle_licenses(repo_root: Path, resources_dir: Path) -> None:
    for root_doc in ("LICENSE", "LICENSING.md"):
        src = repo_root / root_doc
        if not src.is_file():
            raise FileNotFoundError(f"Required license file missing: {src}")
        copy_if_newer(src, resources_dir / root_doc)

    licenses_out = resources_dir / "licenses"
    copy_dir_contents(repo_root / "licenses" / "snow-apps", licenses_out / "snow-apps")
    copy_dir_contents(repo_root / "licenses" / "multimedia", licenses_out / "multimedia")
    copy_dir_contents(repo_root / "libs" / "ai" / "licenses", licenses_out / "ai")


def bundle_onnxruntime(runtime_dir: Path, frameworks_dir: Path) -> None:
    frameworks_dir.mkdir(parents=True, exist_ok=True)
    candidates: list[Path] = []
    if runtime_dir.is_dir():
        candidates.extend(sorted(runtime_dir.glob("libonnxruntime*.dylib")))
    ort_env = os.environ.get("JANUS_ORT_RUNTIME_PATH", "").strip()
    if ort_env:
        ort_path = Path(ort_env)
        if ort_path.is_file() and ort_path.name.startswith("libonnxruntime") and ort_path.suffix == ".dylib":
            candidates.append(ort_path)
        elif ort_path.is_dir():
            candidates.extend(sorted(ort_path.glob("libonnxruntime*.dylib")))

    seen_names: set[str] = set()
    for src in candidates:
        if src.name in seen_names:
            continue
        seen_names.add(src.name)
        dst = frameworks_dir / src.name
        if src.is_symlink():
            resolved = src.resolve()
            if resolved.is_file() and resolved.parent == src.parent.resolve() and resolved.name.startswith("libonnxruntime"):
                if not (frameworks_dir / resolved.name).exists():
                    copy_if_newer(resolved, frameworks_dir / resolved.name)
                    seen_names.add(resolved.name)
                if dst.is_symlink() or dst.exists():
                    dst.unlink()
                dst.symlink_to(resolved.name)
                continue
            if resolved.is_file():
                copy_if_newer(resolved, dst)
        elif src.is_file():
            copy_if_newer(src, dst)


def sign_bundle(
    app_dir: Path,
    entitlements: Path | None,
    sign_identity: str = "-",
    hardened_runtime: bool = False,
) -> None:
    contents = app_dir / "Contents"
    identity = (sign_identity or "-").strip() or "-"
    use_runtime = hardened_runtime or (identity != "-")

    base_flags = ["--force", "--sign", identity]
    if use_runtime:
        base_flags.extend(["--options", "runtime"])
    if identity != "-":
        base_flags.append("--timestamp")

    # Sign nested binaries bottom-up before signing the outer .app bundle.
    nested: list[Path] = []
    for sub in ("Frameworks", "PlugIns", "Helpers", "Resources/plugins"):
        base = contents / sub
        if not base.exists() or base.is_symlink():
            continue
        for p in sorted(base.rglob("*")):
            if p.is_symlink():
                continue
            if p.suffix == ".framework" and p.is_dir():
                nested.append(p)
            elif is_macho(p) and ".framework/" not in p.as_posix():
                nested.append(p)

    # Sign standalone dylibs/helpers first, then frameworks, then main executable & bundle.
    dylibs_and_helpers = [p for p in nested if p.is_file()]
    frameworks = [p for p in nested if p.is_dir()]
    has_entitlements = bool(entitlements and entitlements.is_file())

    for item in dylibs_and_helpers:
        cmd = ["codesign", *base_flags]
        if has_entitlements and item.parent.name == "Helpers":
            cmd.extend(["--entitlements", str(entitlements)])
        cmd.append(str(item))
        run(cmd)

    for fw in frameworks:
        run(["codesign", *base_flags, str(fw)])

    main_cmd = ["codesign", *base_flags]
    if has_entitlements:
        main_cmd.extend(["--entitlements", str(entitlements)])
    main_cmd.append(str(app_dir))
    run(main_cmd)
    run(["codesign", "--verify", "--deep", "--strict", str(app_dir)])


def adhoc_sign_bundle(app_dir: Path, entitlements: Path | None) -> None:
    sign_bundle(app_dir, entitlements, sign_identity="-", hardened_runtime=False)


def main() -> int:
    default_repo_root = Path(__file__).resolve().parents[1]
    default_sign_identity = os.environ.get("APPLE_DEVELOPER_ID_APP", "").strip() or "-"

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app-dir", type=Path, required=True)
    parser.add_argument("--runtime-dir", type=Path, required=True)
    parser.add_argument("--plugin-dir", type=Path, required=True)
    parser.add_argument("--qt-root", type=Path, required=True)
    parser.add_argument("--repo-root", type=Path, default=default_repo_root)
    parser.add_argument("--entitlements", type=Path, default=None)
    parser.add_argument("--icns", type=Path, default=None)
    parser.add_argument("--sign-identity", default=default_sign_identity)
    parser.add_argument("--hardened-runtime", action="store_true")
    args = parser.parse_args()

    app_dir = args.app_dir.resolve()
    repo_root = args.repo_root.resolve()
    contents = app_dir / "Contents"
    frameworks_dir = contents / "Frameworks"
    plugins_root = contents / "PlugIns"
    plugins_link = plugins_root / "plugins"
    helpers_dir = contents / "Helpers"
    resources_dir = contents / "Resources"
    plugins_dst = resources_dir / "plugins"
    translations_dir = resources_dir / "translations"

    for d in (frameworks_dir, plugins_root, plugins_dst, helpers_dir, translations_dir):
        d.mkdir(parents=True, exist_ok=True)

    # Apple codesign rejects dotted non-bundle directories (com.janus.*) inside Contents/PlugIns.
    # Store plugins in Contents/Resources/plugins and expose Contents/PlugIns/plugins as a relative symlink.
    if plugins_link.is_dir() and not plugins_link.is_symlink():
        shutil.rmtree(plugins_link)
    if not plugins_link.is_symlink():
        if plugins_link.exists():
            plugins_link.unlink()
        plugins_link.symlink_to("../Resources/plugins")

    # 1. Copy Janus shared libraries into Contents/Frameworks
    if args.runtime_dir.is_dir():
        for dylib in sorted(args.runtime_dir.glob("libjanus-*.dylib")):
            copy_if_newer(dylib, frameworks_dir / dylib.name)

    # 1b. Copy optional ONNX Runtime dylibs if present in runtime_dir or JANUS_ORT_RUNTIME_PATH
    bundle_onnxruntime(args.runtime_dir, frameworks_dir)

    # 2. Copy built plugins into Contents/PlugIns/plugins (preserving build/bin/plugins)
    if args.plugin_dir.is_dir():
        for entry in sorted(args.plugin_dir.iterdir()):
            if not entry.is_dir():
                continue
            dst_sub = plugins_dst / entry.name
            dst_sub.mkdir(parents=True, exist_ok=True)
            for item in sorted(entry.iterdir()):
                if item.is_file():
                    copy_if_newer(item, dst_sub / item.name)

    # 3. Ensure JanusAiWorker helper is present
    worker_src = args.runtime_dir / "JanusAiWorker"
    worker_dst = helpers_dir / "JanusAiWorker"
    if worker_src.is_file():
        copy_if_newer(worker_src, worker_dst)
        worker_dst.chmod(worker_dst.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)

    # 4. Copy Qt Chinese translation catalogs, .icns, and license attributions BEFORE codesign
    qt_tr_dir = args.qt_root / "translations"
    if qt_tr_dir.is_dir():
        for qm_name in ("qt_zh_CN.qm", "qtbase_zh_CN.qm"):
            qm_src = qt_tr_dir / qm_name
            if qm_src.is_file():
                copy_if_newer(qm_src, translations_dir / qm_name)

    if args.icns and args.icns.is_file():
        copy_if_newer(args.icns, resources_dir / "JanusPic.icns")

    bundle_licenses(repo_root, resources_dir)

    # 5. Run macdeployqt for Qt frameworks & QPA plugins
    if contents.is_dir():
        normalize_tree_permissions(contents)
    macdeployqt = args.qt_root / "bin" / "macdeployqt"
    if macdeployqt.is_file():
        cmd = [str(macdeployqt), str(app_dir), "-no-strip", "-always-overwrite"]
        if worker_dst.is_file():
            cmd.append(f"-executable={worker_dst}")
        run(cmd, check=True)
    normalize_tree_permissions(contents)

    # 5b. Bundle offscreen (and minimal) Qt platform plugins and prune unused SQL drivers
    qt_platforms_dir = args.qt_root / "plugins" / "platforms"
    bundle_platforms_dir = plugins_root / "platforms"
    qoffscreen_src = qt_platforms_dir / "libqoffscreen.dylib"
    if not qoffscreen_src.is_file():
        raise FileNotFoundError(f"Required Qt platform plugin missing: {qoffscreen_src}")
    copy_if_newer(qoffscreen_src, bundle_platforms_dir / "libqoffscreen.dylib")
    qminimal_src = qt_platforms_dir / "libqminimal.dylib"
    if qminimal_src.is_file():
        copy_if_newer(qminimal_src, bundle_platforms_dir / "libqminimal.dylib")

    sqldrivers_dir = plugins_root / "sqldrivers"
    if sqldrivers_dir.is_dir():
        for item in list(sqldrivers_dir.iterdir()):
            if item.name != "libqsqlite.dylib" and not item.is_dir():
                if not item.is_symlink():
                    mode = item.stat().st_mode
                    if (mode & stat.S_IWUSR) == 0:
                        item.chmod(mode | stat.S_IWUSR)
                item.unlink()

    # 6. Relocate remaining non-system dylibs & clean LC_RPATH
    relocate_and_bundle_deps(app_dir, args.runtime_dir)
    normalize_tree_permissions(contents)

    # 7. Sign nested Mach-O items and bundle bottom-up
    sign_bundle(
        app_dir,
        args.entitlements,
        sign_identity=args.sign_identity,
        hardened_runtime=args.hardened_runtime,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
