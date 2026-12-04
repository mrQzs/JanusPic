#!/usr/bin/env python3
"""Collect and verify LLVM/Clang source-based test coverage across Linux and macOS."""

import argparse
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys
import time
import xml.etree.ElementTree as ET


PRODUCTION_MODULES = (
    ("base", ("base/src/", "base/include/")),
    ("plugin-sdk", ("plugin-sdk/src/", "plugin-sdk/include/")),
    ("core", ("core/src/", "core/include/")),
    ("libs/imgkernel", ("libs/imgkernel/",)),
    ("libs/ai", ("libs/ai/",)),
    ("ui-kit", ("ui-kit/src/", "ui-kit/include/")),
    ("ui", ("ui/src/", "ui/include/")),
    ("app", ("app/src/",)),
    ("plugins", ("plugins/",)),
)

PROFDATA_CANDIDATES = (
    "llvm-profdata",
    "llvm-profdata-19",
    "llvm-profdata-18",
    "llvm-profdata-17",
    "llvm-profdata-16",
)
COV_CANDIDATES = (
    "llvm-cov",
    "llvm-cov-19",
    "llvm-cov-18",
    "llvm-cov-17",
    "llvm-cov-16",
)

NON_BINARY_SUFFIXES = {
    ".a", ".cmake", ".conf", ".css", ".exp", ".ilk", ".jpg", ".json", ".lib",
    ".log", ".md", ".pdb", ".png", ".profdata", ".profraw", ".py", ".qm", ".sh",
    ".svg", ".txt", ".xml",
}

THIRD_PARTY_PREFIXES = (
    "libqt", "qt6", "libonnxruntime", "onnxruntime", "libtiff", "libraw",
    "libheif", "libjxl", "libarchive", "libexif", "libturbojpeg", "libjpeg",
    "libpng", "libwebp", "libde265", "libx265", "libaom", "libdav1d",
    "libbrotli", "liblcms2", "libhwy", "libsharpyuv", "libopenjp2", "libbz2",
    "liblzma", "libzstd", "libz.", "libicu", "libxkb", "libwayland", "libxcb",
    "libssl", "libcrypto",
)


def _find_single_tool(tool_base, candidates, explicit_path=""):
    if explicit_path and explicit_path.strip():
        candidate = Path(explicit_path)
        if not candidate.is_file():
            raise FileNotFoundError(
                f"Specified {tool_base} executable was not found: '{explicit_path}'"
            )
        return str(candidate.resolve()), [explicit_path]

    searched = []
    for name in candidates:
        searched.append(f"PATH:{name}")
        found = shutil.which(name)
        if found and Path(found).is_file():
            return str(Path(found).resolve()), searched

    if sys.platform == "darwin":
        searched.append(f"xcrun:{tool_base}")
        result = subprocess.run(
            ["xcrun", "--find", tool_base],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        if result.returncode == 0:
            resolved = (result.stdout or "").strip()
            if resolved and Path(resolved).is_file():
                return str(Path(resolved).resolve()), searched

    return None, searched


def find_llvm_tools(explicit_profdata="", explicit_cov=""):
    # Check explicit paths first so a missing explicit override fails closed
    # even when the paired auto-detected tool is unavailable.
    profdata_path, profdata_searched = _find_single_tool(
        "llvm-profdata", PROFDATA_CANDIDATES, explicit_profdata
    )
    cov_path, cov_searched = _find_single_tool(
        "llvm-cov", COV_CANDIDATES, explicit_cov
    )
    return {
        "found": bool(profdata_path and cov_path),
        "llvm_profdata": profdata_path,
        "llvm_cov": cov_path,
        "searched_paths": profdata_searched + cov_searched,
    }


def _is_candidate_binary(path):
    if not path.is_file():
        return False
    name_lower = path.name.lower()
    if any(name_lower.startswith(prefix) for prefix in THIRD_PARTY_PREFIXES):
        return False
    suffix = path.suffix.lower()
    if suffix in NON_BINARY_SUFFIXES:
        return False
    if suffix in {".so", ".dylib", ".dll", ".exe"} or ".so." in name_lower:
        return True
    return os.access(path, os.X_OK)


def discover_instrumented_objects(bin_dir):
    bin_dir = Path(bin_dir)
    if not bin_dir.is_dir():
        return []
    candidates = []
    for item in sorted(bin_dir.rglob("*")):
        if _is_candidate_binary(item):
            candidates.append(item)
    return candidates


def _resolve_repo_relative(filename, repo_root):
    normalized = str(filename).replace("\\", "/")
    path_obj = Path(filename)
    if not path_obj.is_absolute() and not (len(normalized) >= 2 and normalized[1] == ":"):
        return PurePosixPath(normalized.lstrip("./")).as_posix()

    repo_resolved = repo_root.resolve()
    try:
        return path_obj.resolve().relative_to(repo_resolved).as_posix()
    except ValueError:
        pass

    repo_posix = repo_resolved.as_posix().rstrip("/")
    if sys.platform == "win32":
        if normalized.lower().startswith(repo_posix.lower() + "/"):
            return normalized[len(repo_posix) + 1 :]
    elif normalized.startswith(repo_posix + "/"):
        return normalized[len(repo_posix) + 1 :]
    return None


def _module_for_relative_path(relative_path):
    if not relative_path:
        return None
    for module_name, prefixes in PRODUCTION_MODULES:
        if any(relative_path.startswith(prefix) for prefix in prefixes):
            return module_name
    return None


def aggregate_llvm_export(export_data, repo_root):
    repo_root = Path(repo_root)
    data_list = export_data.get("data")
    if not isinstance(data_list, list) or not data_list:
        raise ValueError("Invalid llvm-cov export JSON: missing 'data' array.")

    files_list = data_list[0].get("files")
    if not isinstance(files_list, list):
        raise ValueError("Invalid llvm-cov export JSON: missing 'files' list.")

    module_stats = {
        name: {
            "name": name,
            "lines_covered": 0,
            "lines_valid": 0,
            "branches_covered": 0,
            "branches_valid": 0,
            "files": [],
        }
        for name, _ in PRODUCTION_MODULES
    }

    total_lines_covered = 0
    total_lines_valid = 0
    total_branches_covered = 0
    total_branches_valid = 0

    for entry in files_list:
        raw_name = entry.get("filename", "")
        relative_path = _resolve_repo_relative(raw_name, repo_root)
        module_name = _module_for_relative_path(relative_path)
        if module_name is None:
            continue

        summary = entry.get("summary", {})
        lines = summary.get("lines", {})
        branches = summary.get("branches", {})
        lc = int(lines.get("covered", 0))
        lv = int(lines.get("count", 0))
        bc = int(branches.get("covered", 0))
        bv = int(branches.get("count", 0))

        if lc < 0:
            raise ValueError(
                f"Invalid coverage data for '{relative_path}': negative lines-covered ({lc})."
            )
        if lv < 0:
            raise ValueError(
                f"Invalid coverage data for '{relative_path}': negative lines-valid ({lv})."
            )

        total_lines_covered += lc
        total_lines_valid += lv
        total_branches_covered += bc
        total_branches_valid += bv

        mod = module_stats[module_name]
        mod["lines_covered"] += lc
        mod["lines_valid"] += lv
        mod["branches_covered"] += bc
        mod["branches_valid"] += bv
        mod["files"].append(
            {
                "filename": relative_path,
                "lines_covered": lc,
                "lines_valid": lv,
                "branches_covered": bc,
                "branches_valid": bv,
            }
        )

    if total_lines_covered < 0:
        raise ValueError(f"Invalid coverage summary: negative lines-covered ({total_lines_covered}).")
    if total_lines_valid <= 0:
        raise ValueError(
            f"Coverage export reports zero valid lines (lines-valid={total_lines_valid}); "
            "refusing empty coverage result."
        )

    modules = []
    for name, _ in PRODUCTION_MODULES:
        mod = module_stats[name]
        if mod["lines_valid"] <= 0:
            continue
        mod_line_pct = round((mod["lines_covered"] * 100.0) / mod["lines_valid"], 2)
        mod_branch_pct = (
            round((mod["branches_covered"] * 100.0) / mod["branches_valid"], 2)
            if mod["branches_valid"] > 0
            else 0.0
        )
        modules.append(
            {
                "name": name,
                "lines_covered": mod["lines_covered"],
                "lines_valid": mod["lines_valid"],
                "line_percent": mod_line_pct,
                "branches_covered": mod["branches_covered"],
                "branches_valid": mod["branches_valid"],
                "branch_percent": mod_branch_pct,
                "files": mod["files"],
            }
        )

    line_percent = round((total_lines_covered * 100.0) / total_lines_valid, 2)
    branch_percent = (
        round((total_branches_covered * 100.0) / total_branches_valid, 2)
        if total_branches_valid > 0
        else 0.0
    )

    return {
        "lines_covered": total_lines_covered,
        "lines_valid": total_lines_valid,
        "line_percent": line_percent,
        "branches_covered": total_branches_covered,
        "branches_valid": total_branches_valid,
        "branch_percent": branch_percent,
        "modules": modules,
    }


def assert_coverage_threshold(summary, minimum_percent):
    lines_valid = int(summary["lines_valid"])
    lines_covered = int(summary["lines_covered"])
    if lines_valid <= 0:
        raise ValueError("Coverage summary has zero valid lines.")
    actual_percent = (lines_covered * 100.0) / lines_valid
    if actual_percent < minimum_percent:
        raise RuntimeError(
            f"Core line coverage {actual_percent:.3f}% ({lines_covered}/{lines_valid}) "
            f"is below minimum threshold {minimum_percent:.2f}%."
        )


def write_cobertura_xml(summary, xml_path, repo_root):
    lines_covered = summary["lines_covered"]
    lines_valid = summary["lines_valid"]
    branches_covered = summary["branches_covered"]
    branches_valid = summary["branches_valid"]

    line_rate = lines_covered / lines_valid if lines_valid > 0 else 0.0
    branch_rate = branches_covered / branches_valid if branches_valid > 0 else 0.0

    coverage_el = ET.Element(
        "coverage",
        {
            "line-rate": f"{line_rate:.6f}",
            "branch-rate": f"{branch_rate:.6f}",
            "lines-covered": str(lines_covered),
            "lines-valid": str(lines_valid),
            "branches-covered": str(branches_covered),
            "branches-valid": str(branches_valid),
            "complexity": "0.0",
            "version": "1.0",
            "timestamp": str(int(time.time())),
        },
    )
    sources_el = ET.SubElement(coverage_el, "sources")
    source_el = ET.SubElement(sources_el, "source")
    source_el.text = Path(repo_root).resolve().as_posix()

    packages_el = ET.SubElement(coverage_el, "packages")
    for mod in summary["modules"]:
        mod_lv = mod["lines_valid"]
        mod_bv = mod["branches_valid"]
        pkg_el = ET.SubElement(
            packages_el,
            "package",
            {
                "name": mod["name"],
                "line-rate": f"{(mod['lines_covered'] / mod_lv) if mod_lv > 0 else 0.0:.6f}",
                "branch-rate": f"{(mod['branches_covered'] / mod_bv) if mod_bv > 0 else 0.0:.6f}",
                "complexity": "0.0",
            },
        )
        classes_el = ET.SubElement(pkg_el, "classes")
        for fentry in mod.get("files", []):
            flv = fentry["lines_valid"]
            fbv = fentry["branches_valid"]
            cls_el = ET.SubElement(
                classes_el,
                "class",
                {
                    "name": PurePosixPath(fentry["filename"]).name,
                    "filename": fentry["filename"],
                    "line-rate": f"{(fentry['lines_covered'] / flv) if flv > 0 else 0.0:.6f}",
                    "branch-rate": f"{(fentry['branches_covered'] / fbv) if fbv > 0 else 0.0:.6f}",
                    "complexity": "0.0",
                },
            )
            ET.SubElement(cls_el, "methods")
            ET.SubElement(cls_el, "lines")

    tree = ET.ElementTree(coverage_el)
    ET.indent(tree, space="  ")
    xml_path = Path(xml_path)
    xml_path.parent.mkdir(parents=True, exist_ok=True)
    tree.write(xml_path, encoding="utf-8", xml_declaration=True)


def write_summary_json(summary, json_path, minimum_percent):
    payload = {
        "tool": "llvm-cov",
        "lines_covered": summary["lines_covered"],
        "lines_valid": summary["lines_valid"],
        "line_percent": summary["line_percent"],
        "branches_covered": summary["branches_covered"],
        "branches_valid": summary["branches_valid"],
        "branch_percent": summary["branch_percent"],
        "minimum_percent": minimum_percent,
        "modules": [
            {
                "name": mod["name"],
                "lines_covered": mod["lines_covered"],
                "lines_valid": mod["lines_valid"],
                "line_percent": mod["line_percent"],
                "branches_covered": mod["branches_covered"],
                "branches_valid": mod["branches_valid"],
                "branch_percent": mod["branch_percent"],
            }
            for mod in summary["modules"]
        ],
    }
    json_path = Path(json_path)
    json_path.parent.mkdir(parents=True, exist_ok=True)
    json_path.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")


def run_llvm_cov_export(llvm_cov, profdata_path, objects):
    if not objects:
        raise RuntimeError("No instrumented binaries found for llvm-cov export.")

    def _invoke(obj_list):
        cmd = [
            llvm_cov,
            "export",
            "--format=text",
            "--summary-only",
            f"--instr-profile={profdata_path}",
            "--ignore-filename-regex=(?:^|/)(?:tests|build|3rdparty)/",
            str(obj_list[0]),
        ]
        for extra in obj_list[1:]:
            cmd.append(f"--object={extra}")
        return subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )

    result = _invoke(objects)
    if result.returncode != 0 and len(objects) > 1:
        err_text = result.stderr or ""
        if "No coverage data found" in err_text or "Failed to load coverage" in err_text:
            valid_objects = []
            for obj in objects:
                probe = _invoke([obj])
                if probe.returncode == 0:
                    valid_objects.append(obj)
            if not valid_objects:
                raise RuntimeError(
                    "No instrumented binaries with LLVM coverage mapping found."
                )
            result = _invoke(valid_objects)

    if result.returncode != 0:
        raise RuntimeError(
            f"llvm-cov export failed (exit {result.returncode}): {(result.stderr or '').strip()}"
        )
    return json.loads(result.stdout)


def _clean_stale_outputs(output_dir, *, clean_profiles):
    for filename in ("cobertura.xml", "coverage-summary.json"):
        target = output_dir / filename
        if target.exists():
            target.unlink()
    if clean_profiles:
        merged = output_dir / "merged.profdata"
        if merged.exists():
            merged.unlink()
        profraw_dir = output_dir / "profraw"
        if profraw_dir.is_dir():
            for raw_file in profraw_dir.glob("*.profraw"):
                raw_file.unlink()


def collect_coverage(
    *,
    repo_root,
    build_dir,
    configuration="",
    output_dir=None,
    minimum_percent=50.0,
    explicit_profdata="",
    explicit_cov="",
    test_exclude_regex="",
    test_label="",
    timeout_seconds=180,
    skip_ctest=False,
    profdata_input="",
):
    if not (0.0 <= minimum_percent <= 100.0):
        raise ValueError(f"minimum_percent must be in [0, 100], got {minimum_percent}")
    if not (1 <= timeout_seconds <= 3600):
        raise ValueError(f"timeout must be in [1, 3600], got {timeout_seconds}")

    repo_root = Path(repo_root).resolve()
    build_dir = Path(build_dir)
    if not build_dir.is_absolute():
        build_dir = repo_root / build_dir
    build_dir = build_dir.resolve()

    if output_dir is None or str(output_dir).strip() == "":
        resolved_output_dir = build_dir / "coverage"
    else:
        out_path = Path(output_dir)
        resolved_output_dir = out_path if out_path.is_absolute() else (repo_root / out_path)
    resolved_output_dir = resolved_output_dir.resolve()

    tools = find_llvm_tools(explicit_profdata=explicit_profdata, explicit_cov=explicit_cov)
    if not tools["found"]:
        checked = ", ".join(tools["searched_paths"])
        print(
            "SKIP: llvm-profdata/llvm-cov is not installed; skipping coverage collection "
            f"without fabricating results. Checked: {checked}"
        )
        return 0

    if not build_dir.is_dir():
        raise FileNotFoundError(f"Build directory does not exist: '{build_dir}'")

    if configuration and (build_dir / "bin" / configuration).is_dir():
        bin_dir = build_dir / "bin" / configuration
    elif (build_dir / "bin").is_dir():
        bin_dir = build_dir / "bin"
    else:
        raise FileNotFoundError(f"Binary directory does not exist under '{build_dir}'")

    resolved_output_dir.mkdir(parents=True, exist_ok=True)
    _clean_stale_outputs(resolved_output_dir, clean_profiles=not skip_ctest)

    if skip_ctest:
        merged_profdata = (
            Path(profdata_input).resolve()
            if profdata_input
            else (resolved_output_dir / "merged.profdata")
        )
        if not merged_profdata.is_file():
            raise FileNotFoundError(f"Specified profdata file was not found: '{merged_profdata}'")
    else:
        profraw_dir = resolved_output_dir / "profraw"
        profraw_dir.mkdir(parents=True, exist_ok=True)

        env = os.environ.copy()
        env["LLVM_PROFILE_FILE"] = str(profraw_dir / "janus-%p-%m.profraw")
        env["QT_QPA_PLATFORM"] = "offscreen"
        env["QT_FORCE_STDERR_LOGGING"] = "1"
        if "QT_QPA_FONTDIR" not in env:
            if sys.platform == "darwin" and Path("/System/Library/Fonts").is_dir():
                env["QT_QPA_FONTDIR"] = "/System/Library/Fonts"
            elif sys.platform.startswith("linux") and Path("/usr/share/fonts").is_dir():
                env["QT_QPA_FONTDIR"] = "/usr/share/fonts"
            elif sys.platform == "win32" and env.get("WINDIR"):
                win_fonts = Path(env["WINDIR"]) / "Fonts"
                if win_fonts.is_dir():
                    env["QT_QPA_FONTDIR"] = str(win_fonts)

        ctest_cmd = [
            "ctest",
            "--test-dir",
            str(build_dir),
            "--output-on-failure",
            "--no-tests=error",
            "--timeout",
            str(timeout_seconds),
            "--parallel",
            "1",
        ]
        if configuration:
            ctest_cmd.extend(["-C", configuration])
        if test_label:
            ctest_cmd.extend(["-L", test_label])
        if test_exclude_regex:
            ctest_cmd.extend(["-E", test_exclude_regex])

        ctest_res = subprocess.run(ctest_cmd, env=env, check=False)
        if ctest_res.returncode != 0:
            raise RuntimeError(f"CTest exited with code {ctest_res.returncode}")

        profraw_files = sorted(profraw_dir.glob("*.profraw"))
        if not profraw_files:
            raise RuntimeError(
                "No .profraw files generated; build with -fprofile-instr-generate -fcoverage-mapping."
            )

        merged_profdata = resolved_output_dir / "merged.profdata"
        merge_cmd = [tools["llvm_profdata"], "merge", "-sparse"]
        if len(profraw_files) <= 64:
            merge_cmd.extend(str(p) for p in profraw_files)
        else:
            input_list = resolved_output_dir / "profraw-files.txt"
            input_list.write_text(
                "\n".join(str(p) for p in profraw_files) + "\n", encoding="utf-8"
            )
            merge_cmd.append(f"--input-files={input_list}")
        merge_cmd.extend(["-o", str(merged_profdata)])

        merge_res = subprocess.run(
            merge_cmd,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            check=False,
        )
        if merge_res.returncode != 0:
            raise RuntimeError(
                f"llvm-profdata merge failed (exit {merge_res.returncode}): "
                f"{(merge_res.stderr or '').strip()}"
            )

    objects = discover_instrumented_objects(bin_dir)
    export_json = run_llvm_cov_export(tools["llvm_cov"], merged_profdata, objects)
    summary = aggregate_llvm_export(export_json, repo_root)

    cobertura_path = resolved_output_dir / "cobertura.xml"
    summary_json_path = resolved_output_dir / "coverage-summary.json"
    write_cobertura_xml(summary, cobertura_path, repo_root)
    write_summary_json(summary, summary_json_path, minimum_percent)

    print(
        f"Coverage summary: {summary['line_percent']:.2f}% lines "
        f"({summary['lines_covered']}/{summary['lines_valid']}), "
        f"{summary['branch_percent']:.2f}% branches"
    )
    for mod in summary["modules"]:
        print(f"  Module {mod['name']}: {mod['line_percent']:.2f}%")

    assert_coverage_threshold(summary, minimum_percent)
    return 0


def main(argv=None):
    default_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--build-dir",
        default="",
        help="CMake build directory (default: <repo>/build/linux-x64-debug)",
    )
    parser.add_argument(
        "--configuration",
        default="",
        help="Optional build configuration (Debug, RelWithDebInfo, Release)",
    )
    parser.add_argument(
        "--output-dir",
        default="",
        help="Coverage output directory (default: <build-dir>/coverage)",
    )
    parser.add_argument(
        "--minimum-percent",
        type=float,
        default=50.0,
        help="Minimum required unrounded line coverage percentage [0..100] (default: 50.0)",
    )
    parser.add_argument("--llvm-profdata", default="", help="Explicit path to llvm-profdata")
    parser.add_argument("--llvm-cov", default="", help="Explicit path to llvm-cov")
    parser.add_argument("--test-exclude-regex", default="", help="CTest -E exclude regex")
    parser.add_argument("--test-label", default="", help="CTest -L label filter")
    parser.add_argument(
        "--timeout",
        type=int,
        default=180,
        help="Per-test CTest timeout in seconds [1..3600] (default: 180)",
    )
    parser.add_argument(
        "--skip-ctest",
        action="store_true",
        help="Analyze existing merged.profdata (or --profdata) without re-running CTest",
    )
    parser.add_argument(
        "--profdata",
        default="",
        help="Existing .profdata file path when --skip-ctest is used",
    )
    parser.add_argument("--root", type=Path, default=default_root, help="Repository root directory")
    args = parser.parse_args(argv)

    repo_root = args.root.resolve()
    build_dir = args.build_dir or str(repo_root / "build" / "linux-x64-debug")
    try:
        return collect_coverage(
            repo_root=repo_root,
            build_dir=build_dir,
            configuration=args.configuration,
            output_dir=args.output_dir or None,
            minimum_percent=args.minimum_percent,
            explicit_profdata=args.llvm_profdata,
            explicit_cov=args.llvm_cov,
            test_exclude_regex=args.test_exclude_regex,
            test_label=args.test_label,
            timeout_seconds=args.timeout,
            skip_ctest=args.skip_ctest,
            profdata_input=args.profdata,
        )
    except Exception as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
